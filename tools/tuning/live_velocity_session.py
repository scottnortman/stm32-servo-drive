"""Live MCUViewer velocity session: prepare once, USER arm once, edit gains live.

Never flashes/resets/arms. Records requests, input/output and applied-gain
status while the firmware enforces current/voltage/1000 RPM/fault limits.
"""
import argparse,datetime,json,time
from pathlib import Path
from urllib.error import HTTPError
import mcuviewer_project as viewer
import run_hall_feedback as bench

LIVE=['g_velocity_'+n for n in ['target_rpm','kp','ki','step_seconds','step_enable','live_status','closed']]
LIVE+=['g_tune_'+n+'_seq' for n in ['start','stop']]+viewer.SIGNALS
LIVE+=['g_tune_'+n for n in ['state','reason','result']]
LIVE+=['g_feedback_'+n for n in ['command_rpm','rpm','raw_rpm']]

def rpc(method,params):
    try:return viewer.rpc(method,params)
    except HTTPError as error:
        if error.code!=404:raise
        viewer.connect();return viewer.rpc(method,params)

def values():
    result=rpc('tools/call',{'name':'get_variable_value','arguments':{'variables':json.dumps(LIVE)}})
    if result.get('isError'):raise RuntimeError(result)
    data=json.loads(result['content'][0]['text'])
    if not all(x['ok'] for x in data):raise RuntimeError('Live values unavailable')
    return {x['n']:x['v'] for x in data}

def prepare(directory,label,target,kp,ki,dwell=3):
    state=bench.snapshot(directory,label+'-setup')['signals']
    assert state['g_tune_interface_version']==0x10018
    assert state['g_tune_mode']==7 and state['g_tune_axis']==1
    assert state['g_tune_amplitude']==2.5 and state['g_tune_duration']==0
    assert 0<state['g_tune_voltage_limit']<=1.90001
    assert abs(target)<=30 and 0<=kp<=1 and 0<=ki<=5 and .25<=dwell<=10
    viewer.connect();viewer.tool('set_active_group',name='Live current and controls')
    viewer.tool('start_acquisition',wait_for_connection=0);time.sleep(.15)
    config={'g_velocity_target_rpm':target,'g_velocity_kp':kp,'g_velocity_ki':ki,
            'g_velocity_step_seconds':dwell,'g_velocity_step_enable':1}
    for key,value in config.items():viewer.tool('set_variable_value',name=key,value=value)
    time.sleep(.1);after=values();assert after['g_tune_state']==0
    bench.save(directory,label+'-prepared',{'config':config,'after':after})
    print('READY: continuous -A / 0 / +A waveform; zero initial velocity gains; no D startup. USER arm then START.')

def run(directory,label):
    armed=bench.snapshot(directory,label+'-armed',True)['signals']
    assert armed['g_tune_interface_version']==0x10018 and armed['g_tune_duration']==0
    viewer.connect();viewer.tool('start_acquisition',wait_for_connection=1,single=0)
    # Table-only variables are not sampled by MCUViewer. A live controls bar
    # supplies sampling subscriptions; do not trust an "ok" cached table value.
    for name in ['g_tune_state','g_tune_start_seq','g_velocity_kp']:
        raw=rpc('tools/call',{'name':'get_variable_value','arguments':{'name':name}})
        meta=json.loads(raw['content'][0]['text'])
        assert meta.get('is_sampled'),f'{name} is not being sampled; fix the live plot subscriptions'
    deadline=time.monotonic()+2
    while True:
        time.sleep(.05);before=values()
        if before['g_tune_state']==1 and before['g_tune_reason']==0:break
        if time.monotonic()>=deadline:raise RuntimeError(f'Fresh armed state unavailable: {before}')
    report={'timestamp':datetime.datetime.now(datetime.timezone.utc).isoformat(),'before':before,'samples':[],'curves':{}}
    started=False;next_print=0
    progress=directory/(label+'-progress.json')
    try:
        viewer.tool('set_variable_value',name='g_tune_start_seq',value=int(before['g_tune_start_seq'])+1)
        started=True;began=time.monotonic()
        print('LIVE continuously: -30 / 0 / +30 RPM, initial KP=KI=0. Edit gains directly. USER/STOP stops; viewer disconnect alone does not.',flush=True)
        while True:
            time.sleep(.1);sample=dict(elapsed_s=time.monotonic()-began,**values());report['samples'].append(sample)
            progress.write_text(json.dumps(sample,indent=2)+'\n')
            if sample['elapsed_s']>=next_print:
                print(json.dumps({k:sample[k] for k in ['elapsed_s','g_tune_state','g_tune_reason','g_feedback_command_rpm','g_feedback_rpm','g_velocity_kp','g_velocity_ki','g_velocity_live_status']}),flush=True);next_print+=2
            if sample['g_tune_state']==0 and sample['g_tune_reason']!=0:break
        report['after']=sample
        for name in viewer.SIGNALS+['g_feedback_command_rpm','g_feedback_rpm','g_feedback_raw_rpm','g_velocity_kp','g_velocity_ki','g_velocity_target_rpm']:
            result=rpc('tools/call',{'name':'get_curve_data','arguments':{'name':name,'max_points':10000}})
            if result.get('isError'):raise RuntimeError(result)
            report['curves'][name]=json.loads(result['content'][0]['text'])
        print('STOPPED',json.dumps(sample),flush=True)
    except BaseException as error:
        report['error']=repr(error)
        if started:
            try:viewer.tool('set_variable_value',name='g_tune_stop_seq',value=int(before['g_tune_stop_seq'])+1)
            except BaseException as stop_error:report['stop_error']=repr(stop_error)
        raise
    finally:
        bench.save(directory,label+'-capture',report);viewer.tool('stop_acquisition')

if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('action',choices=['prepare','run'])
    p.add_argument('directory',type=Path);p.add_argument('label')
    p.add_argument('--target',type=float,default=30);p.add_argument('--kp',type=float,default=0);p.add_argument('--ki',type=float,default=0)
    p.add_argument('--dwell',type=float,default=3)
    a=p.parse_args()
    if a.action=='prepare':prepare(a.directory,a.label,a.target,a.kp,a.ki,a.dwell)
    else:run(a.directory,a.label)
