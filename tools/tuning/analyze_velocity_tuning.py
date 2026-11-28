"""Summarize bounded velocity captures and produce standalone plots/raw ZIP."""
import argparse,json,zipfile
from pathlib import Path
import numpy as np
import matplotlib
matplotlib.use('Agg')
import matplotlib.pyplot as plt

p=argparse.ArgumentParser(description=__doc__)
p.add_argument('directory',type=Path);p.add_argument('labels',nargs='+');p.add_argument('--output',type=Path,required=True)
a=p.parse_args();fig,axes=plt.subplots(3,len(a.labels),figsize=(6*len(a.labels),8),sharex='col',squeeze=False,layout='constrained')
reports=[];archive=[]
for column,label in enumerate(a.labels):
    cp=a.directory/(label+'-capture.json');ap=a.directory/(label+'-after.json');bp=a.directory/(label+'-armed.json')
    d=json.loads(cp.read_text());s=json.loads(ap.read_text())['signals'];before=json.loads(bp.read_text())['signals'];c=d['curves']
    def curve(name):return np.array(c[name]['times']),np.array(c[name]['values'])
    x,q=curve('g_tune_measured');origin=x[0]
    t,rpm=curve('g_feedback_rpm');tc,command=curve('g_feedback_command_rpm')
    td,axis_d=curve('g_tune_cross_current');tq,q_ref=curve('g_tune_reference')
    steady=(t-origin>=3.2)&(t-origin<=5.95)
    if not steady.any():steady=np.zeros_like(t,dtype=bool)
    target=d['config']['g_velocity_target_rpm']
    report={'label':label,'target_rpm':target,'kp':d['config']['g_velocity_kp'],'ki':d['config']['g_velocity_ki'],
        'stop_reason':s['g_tune_reason'],'entered_velocity_pi':s.get('g_velocity_closed'),
        'velocity_fault':s.get('g_velocity_fault'),'fault_input_rpm':s.get('g_velocity_fault_rpm'),
        'fault_input_flags':s.get('g_velocity_fault_flags'),'hall_edges':s['g_hall_capture_edges'],
        'hall_errors':s['g_hall_capture_errors'],'hall_invalid':s['g_tune_hall_invalid']-before['g_tune_hall_invalid'],
        'hall_multibit':s['g_tune_hall_multibit']-before['g_tune_hall_multibit'],
        'fault_irq_delta':s['g_repo_fault_irq_seen']-before['g_repo_fault_irq_seen'],
        'irq_max_us':s['g_repo_irq_max_cycles']/100,'rpm_min':float(rpm.min()),'rpm_max':float(rpm.max()),
        'sampled_current_vector_peak_a':float(np.max(np.sqrt(q*q+np.interp(x,td,axis_d)**2))),
        'steady_window_s':[3.2,5.95],
        'steady_mean_rpm':float(rpm[steady].mean()) if steady.any() else None,
        'steady_std_rpm':float(rpm[steady].std()) if steady.any() else None,
        'steady_mae_rpm':float(np.mean(np.abs(rpm[steady]-target))) if steady.any() else None,
        'note':'Hall period/filter estimate; not an independent encoder reference. Current peak is a100Hz trend, not a raw peak.'}
    reports.append(report);archive += [cp,ap,bp]
    axes[0,column].plot(tc-origin,command,label='Command',color='black')
    axes[0,column].plot(t-origin,rpm,label='Hall speed');axes[0,column].set_ylabel('RPM')
    axes[0,column].set_title(f'{target:+g} RPM, Kp{report["kp"]:g} / Ki{report["ki"]:g}')
    axes[1,column].plot(tq-origin,q_ref,label='Q reference')
    axes[1,column].plot(x-origin,q,label='Measured Q',alpha=.8)
    axes[1,column].plot(td-origin,axis_d,label='Measured D');axes[1,column].set_ylabel('Current (A)')
    tv,voltage=curve('g_tune_voltage');axes[2,column].plot(tv-origin,voltage,label='Q voltage')
    axes[2,column].set_ylabel('Voltage (V)');axes[2,column].set_xlabel('Capture time (s)')
    for row in range(3):axes[row,column].grid(alpha=.2);axes[row,column].legend()
fig.suptitle('24 V Hall velocity commissioning; 2.5 A vector command cap\nD-axis startup, current-vector handoff, D-current removed over1 s')
a.output.parent.mkdir(parents=True,exist_ok=True)
fig.savefig(a.output.with_suffix('.png'),dpi=160)
a.output.with_suffix('.json').write_text(json.dumps(reports,indent=2)+'\n')
with zipfile.ZipFile(a.output.with_suffix('.zip'),'w',zipfile.ZIP_DEFLATED) as z:
    for f in archive:z.write(f,f.name)
print(json.dumps(reports,indent=2))
