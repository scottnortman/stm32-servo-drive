"""Plot and summarize a saved measurement capture. No hardware access."""
import argparse
import json
from pathlib import Path
import zipfile
import numpy as np
import matplotlib
matplotlib.use('Agg')
import matplotlib.pyplot as plt

parser=argparse.ArgumentParser(description=__doc__)
parser.add_argument('capture',type=Path);parser.add_argument('after',type=Path)
parser.add_argument('output',type=Path)
a=parser.parse_args();run=json.loads(a.capture.read_text());after=json.loads(a.after.read_text())
curves=run['curves']
def curve(name):
    d=curves[name];return np.array(d['times']),np.array(d['values'])
t,command=curve('g_feedback_command_rpm');origin=t[0]
raw_t,raw=curve('g_feedback_raw_rpm');f_t,filtered=curve('g_feedback_rpm')
observer='g_feedback_observer_rpm' in curves
if 'g_feedback_flags' in curves:
    flag_t,flags=curve('g_feedback_flags');quality=np.interp(t,flag_t,flags).astype(int)
else:
    flag_t,flags=curve('g_feedback_observer_confidence');quality=np.full(t.shape,3)
measured=np.interp(t,f_t,filtered);instant=np.interp(t,raw_t,raw)
mask=(np.abs(command)>=15)&((quality&3)==3)
s=after['signals']
stats={'outcome_reason':s['g_tune_reason'],'amplitude_a':s['g_tune_amplitude'],
       'hall_edges':s['g_hall_capture_edges'],'hall_errors':s['g_hall_capture_errors'],
       'hall_invalid':s['g_tune_hall_invalid'],'hall_multibit':s['g_tune_hall_multibit'],
       'control_irq_max_us':s['g_repo_irq_max_cycles']/100,
       'qualified_edge_max_us':s['g_hall_capture_irq_max_cycles']/100,
       'filtered_vs_command_mae_rpm_above15':float(np.mean(np.abs(measured[mask]-command[mask]))),
       'raw_vs_command_mae_rpm_above15':float(np.mean(np.abs(instant[mask]-command[mask]))),
       'raw_peak_rpm':float(np.max(np.abs(raw))),'filtered_peak_rpm':float(np.max(np.abs(filtered))),
       'fault_irq_seen':s['g_repo_fault_irq_seen'],'fault_irq_rejected':s['g_repo_fault_irq_rejected'],
       'caveat':'Commanded field speed is not an independent shaft reference. 24 Hall transitions/turn assumed. Filtered speed holds last edge estimate until timeout.'}
if observer:
    obs_t,obs=curve('g_feedback_observer_rpm');observed=np.interp(t,obs_t,obs)
    stats['observer_peak_rpm']=float(np.max(np.abs(obs)))
    stats['observer_events']=s['g_feedback_observer_events']
    stats['observer_error']=bool(s['g_feedback_observer_flags']&8)
    for name,x,y in [('raw',raw_t,raw),('filtered',f_t,filtered),('observer',obs_t,obs)]:
        values=np.interp(t,x,y);stats[name+'_vs_command_rms_rpm_above15']=float(np.sqrt(np.mean((values[mask]-command[mask])**2)))
        usable=mask&(t>t[0]+.4)&(t<t[-1]-.4)
        lag_grid=np.arange(-.2,.401,.01)
        errors=[float(np.mean((np.interp(t[usable]+lag,x,y)-command[usable])**2)) for lag in lag_grid]
        stats[name+'_apparent_command_lag_ms']=float(round(1000*lag_grid[np.argmin(errors)]))
    stats['comparison_caveat']='RMS and apparent lag are disagreement with commanded field motion, combining real rotor lag, Hall geometry and estimator behavior. They are not independently measured estimator accuracy or bandwidth.'
    stats['control_source']='Open-loop D-axis trajectory; observer remains shadow-only'
    stats['observer_geometry']='Nominal; actual GEMS Hall transition angles not calibrated'
    stats['fore_service_max_us']=s['g_feedback_service_max_cycles']/100
    stats['field_forward_revolutions']=float(np.sum((np.maximum(command[:-1],0)+np.maximum(command[1:],0))*.5*np.diff(t))/60)
    stats['field_reverse_revolutions']=float(np.sum((np.minimum(command[:-1],0)+np.minimum(command[1:],0))*.5*np.diff(t))/60)
    rt,reference=curve('g_tune_reference');it,current=curve('g_tune_measured');active=np.interp(it,rt,reference)>2.4
    stats['mean_id_a']=float(np.mean(current[active]));stats['id_mae_a']=float(np.mean(np.abs(current[active]-2.5)))
    stats['id_peak_a']=float(np.max(current));stats['half_moves']=s['g_tune_half_moves']
    vt,voltage=curve('g_tune_voltage');stats['voltage_peak_v']=float(np.max(np.abs(voltage)))
    st,saturation=curve('g_tune_saturated');stats['saturation_samples']=int(np.count_nonzero(saturation))
    # Long flat references isolate steady ripple from startup/reversal lag.
    plateau=np.abs(command)>59.95
    edges=np.flatnonzero(np.diff(np.r_[False,plateau,False]))
    plateaus=[]
    for first,last_index in zip(edges[::2],edges[1::2]):
        if t[last_index-1]-t[first]<4:continue
        window=(t>=t[first]+1)&(t<=t[last_index-1]-.5)
        entry={'command_rpm':float(command[first]),'analysis_start_s':float(t[window][0]),'analysis_end_s':float(t[window][-1])}
        for name,x,y in [('raw',raw_t,raw),('filtered',f_t,filtered),('observer',obs_t,obs)]:
            values=np.interp(t,x,y)[window]
            entry[name]={'mean_rpm':float(np.mean(values)),'std_rpm':float(np.std(values)),
                         'min_rpm':float(np.min(values)),'max_rpm':float(np.max(values)),
                         'rms_vs_field_rpm':float(np.sqrt(np.mean((values-command[window])**2)))}
        entry['filtered_to_observer_std_ratio']=entry['filtered']['std_rpm']/entry['observer']['std_rpm']
        plateaus.append(entry)
    if plateaus:stats['steady_plateaus']=plateaus
fig,axes=plt.subplots(4 if observer else 3,1,figsize=(11,10 if observer else 8),sharex=True,layout='constrained')
axes[0].plot(t-origin,command,label='Commanded D-axis field',color='black',linewidth=1.6)
axes[0].plot(raw_t-origin,raw,label='Hall period',alpha=.45)
axes[0].plot(f_t-origin,filtered,label='Hall + 50 ms filter',linewidth=1.5)
if observer:axes[0].plot(obs_t-origin,obs,label='Tracking observer (shadow)',linewidth=1.7)
axes[0].set_ylabel('Mechanical RPM');axes[0].legend(loc='lower left',ncol=3)
current_axis=axes[2] if observer else axes[1]
for name,label in [('g_tune_reference','D reference'),('g_tune_measured','Measured D'),('g_tune_cross_current','Measured Q')]:
    x,y=curve(name)
    if observer and name!='g_tune_reference':y=np.where(np.interp(x,rt,reference)>0,y,np.nan)
    current_axis.plot(x-origin,y,label=label)
current_axis.set_ylabel('Current (A)');current_axis.legend(ncol=3)
last=axes[-1]
last.step(flag_t-origin,flags,where='post',label='Observer confidence (heuristic)' if observer else 'Feedback flags')
last.set_ylabel('Confidence' if observer else 'Flags');last.set_xlabel('Capture time (s)');last.legend()
if observer:
    axes[1].plot(t-origin,measured-command,label='Filtered minus field command',alpha=.7)
    axes[1].plot(t-origin,observed-command,label='Observer minus field command')
    axes[1].set_ylabel('Disagreement (RPM)');axes[1].legend(ncol=2)
for ax in axes:ax.grid(alpha=.2)
fig.suptitle('24 V / 2.5 A bounded D-axis test: Hall speed comparison\nCommanded field motion is a reference assumption; this is not a bandwidth measurement')
a.output.parent.mkdir(parents=True,exist_ok=True)
fig.savefig(a.output.with_suffix('.png'),dpi=170)
if observer and plateaus:
    zoom,panels=plt.subplots(len(plateaus),1,figsize=(11,6),layout='constrained',squeeze=False)
    for panel,entry in zip(panels.flat,plateaus):
        begin=entry['analysis_start_s']+1;end=begin+1.5
        for x,y,label,alpha in [(t,command,'Field command',1),(raw_t,raw,'Hall period',.5),
                                 (f_t,filtered,'Existing filter',.9),(obs_t,obs,'Tracking observer',1)]:
            window=(x>=begin)&(x<=end);panel.plot(x[window]-begin,y[window],label=label,alpha=alpha)
        panel.set(ylabel='Mechanical RPM',title=f"{entry['command_rpm']:+.0f} RPM plateau: observer SD {entry['observer']['std_rpm']:.2f} versus filter {entry['filtered']['std_rpm']:.2f} RPM")
        panel.grid(alpha=.2);panel.legend(ncol=4)
    panels[-1,0].set_xlabel('Time within steady plateau (s)')
    zoom.suptitle('Steady estimate variation at constant field command; independent shaft speed not measured')
    zoom.savefig(a.output.with_name(a.output.name+'-steady').with_suffix('.png'),dpi=170)
a.output.with_suffix('.json').write_text(json.dumps(stats,indent=2)+'\n')
with zipfile.ZipFile(a.output.with_suffix('.zip'),'w',zipfile.ZIP_DEFLATED) as z:
    z.write(a.capture,'capture.json');z.write(a.after,'after.json')
print(json.dumps(stats,indent=2))
