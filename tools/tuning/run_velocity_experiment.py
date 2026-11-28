"""Bounded Q torque / Hall velocity commissioning. Never flashes/resets/arms.

Uses existing SWD boot/arming checks and MCUViewer mailbox transport. Requires
the exact archived velocity image and fresh physical USER arming for each run.
"""
import argparse
import datetime
import json
import time
from pathlib import Path
import mcuviewer_project as viewer
import run_hall_feedback as bench

LIVE=['g_tune_'+n for n in ('mode','amplitude','duration','voltage_limit','apply_seq','start_seq','stop_seq','state','reason','result')]
LIVE+=['g_velocity_'+n for n in ('target_rpm','kp','ki')]+viewer.SIGNALS+['g_feedback_command_rpm','g_feedback_rpm']

def apply(directory,label,mode,rpm,amplitude,kp,ki):
    before=bench.snapshot(directory,label+'-preflight')['signals']
    assert before['g_tune_interface_version']==0x10012
    assert before['g_tune_axis']==1 and abs(rpm)<=30 and abs(rpm)>=15
    assert 0<=kp<=.2 and 0<=ki<=.5
    assert amplitude>0 and amplitude<=(.5 if mode==5 else 2.5)
    viewer.connect();viewer.tool('set_active_group',name='Live current and controls')
    viewer.tool('start_acquisition',wait_for_connection=0);time.sleep(.15)
    config={'g_tune_mode':mode,'g_tune_amplitude':amplitude,
            'g_tune_duration':.5 if mode==5 else 6,'g_tune_voltage_limit':1.9,
            'g_velocity_target_rpm':rpm,'g_velocity_kp':kp,'g_velocity_ki':ki}
    for key,value in config.items():viewer.tool('set_variable_value',name=key,value=value)
    viewer.tool('set_variable_value',name='g_tune_apply_seq',value=int(before['g_tune_apply_seq'])+1)
    time.sleep(.15);after=bench.values(LIVE)
    assert after['g_tune_state']==after['g_tune_result']==0,after
    for key,value in config.items():assert abs(after[key]-value)<1e-5,after
    bench.save(directory,label+'-apply',{'config':config,'after':after})
    print('APPLY PASS',json.dumps(config))

def run(directory,label,apply_label):
    armed=bench.snapshot(directory,label+'-armed',True)['signals']
    assert armed['g_tune_interface_version']==0x10012
    applied=json.loads((directory/(apply_label+'-apply.json')).read_text())['config']
    for key,value in applied.items():assert abs(armed[key]-value)<1e-5,armed
    viewer.connect();viewer.tool('start_acquisition',wait_for_connection=0);time.sleep(.15)
    before=bench.values(LIVE);assert before['g_tune_state']==1 and before['g_tune_reason']==0
    report={'timestamp':datetime.datetime.now(datetime.timezone.utc).isoformat(),'config':applied,'before':before,'samples':[],'curves':{}}
    started=False
    try:
        viewer.tool('set_variable_value',name='g_tune_start_seq',value=int(before['g_tune_start_seq'])+1)
        started=True;began=time.monotonic()
        while time.monotonic()-began<8:
            time.sleep(.03)
            sample=dict(elapsed_s=time.monotonic()-began,**bench.values(LIVE));report['samples'].append(sample)
            if sample['g_tune_state']==0 and sample['g_tune_reason']!=0:break
        assert sample['g_tune_state']==0 and sample['g_tune_reason']!=0,'Host deadline exceeded'
        report['after']=sample
        for name in viewer.SIGNALS+['g_feedback_command_rpm','g_feedback_rpm']:
            result=viewer.rpc('tools/call',{'name':'get_curve_data','arguments':{'name':name,'max_points':5000}})
            if result.get('isError'):raise RuntimeError(result)
            report['curves'][name]=json.loads(result['content'][0]['text'])
        print('RUN END',json.dumps(sample))
    except BaseException as error:
        report['error']=repr(error)
        if started:
            try:viewer.tool('set_variable_value',name='g_tune_stop_seq',value=int(before['g_tune_stop_seq'])+1)
            except BaseException as stop_error:report['stop_error']=repr(stop_error)
        raise
    finally:
        bench.save(directory,label+'-capture',report);viewer.tool('stop_acquisition')
    return report

if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('action',choices=['apply','run'])
    p.add_argument('directory',type=Path);p.add_argument('label');p.add_argument('--mode',type=int,choices=[5,6],default=5)
    p.add_argument('--rpm',type=float,default=30);p.add_argument('--amplitude',type=float,default=.25)
    p.add_argument('--kp',type=float,default=.025);p.add_argument('--ki',type=float,default=.05)
    p.add_argument('--apply-label');a=p.parse_args()
    if a.action=='apply':apply(a.directory,a.label,a.mode,a.rpm,a.amplitude,a.kp,a.ki)
    else:
        if not a.apply_label:p.error('--apply-label is required for run')
        run(a.directory,a.label,a.apply_label)
