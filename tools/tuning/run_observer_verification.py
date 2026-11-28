"""Compare shadow observer on bounded2.5A D-axis trajectories.

No flash/reset/arming. Matching --observer24 viewer must be loaded. Raw,
legacy-filtered and observer speed, confidence and current are all sampled.
Commanded motion is a comparison reference, not independently measured truth.
"""
import argparse,json,time,datetime
from pathlib import Path
import mcuviewer_project as viewer
import run_hall_feedback as bench
from live_velocity_session import rpc

CONFIG={'mode':4,'axis':0,'amplitude':2.5,'duration':6,'voltage_limit':1.9}
NAMES=['g_tune_'+n for n in CONFIG]+['g_tune_'+n+'_seq' for n in ['apply','start','stop']]
NAMES+=viewer.SIGNALS+['g_tune_state','g_tune_reason']
NAMES+=['g_feedback_'+n for n in ['command_rpm','raw_rpm','rpm','observer_rpm','observer_confidence']]
def values():
    result=rpc('tools/call',{'name':'get_variable_value','arguments':{'variables':json.dumps(NAMES)}})
    if result.get('isError'):raise RuntimeError(result)
    data=json.loads(result['content'][0]['text']);assert all(x['ok'] for x in data),data
    return {x['n']:x['v'] for x in data}
def curves():
    output={}
    for name in viewer.SIGNALS+[n for n in NAMES if n.startswith('g_feedback_')]:
        result=rpc('tools/call',{'name':'get_curve_data','arguments':{'name':name,'max_points':10000}})
        if result.get('isError'):raise RuntimeError(result)
        output[name]=json.loads(result['content'][0]['text'])
    return output
def capture(directory,label):
    viewer.connect();live=values();assert live['g_tune_state']==0,'Manual capture requires disarmed drive'
    bench.save(directory,label+'-curves',{'live':live,'curves':curves()})
    return bench.snapshot(directory,label+'-after')
def apply(directory,label):
    s=bench.snapshot(directory,label+'-before')['signals'];assert s['g_tune_interface_version']==0x10018
    viewer.connect();viewer.tool('set_active_group',name='Live current and controls')
    viewer.tool('start_acquisition',wait_for_connection=1,single=0)
    for name,value in CONFIG.items():viewer.tool('set_variable_value',name='g_tune_'+name,value=value)
    viewer.tool('set_variable_value',name='g_tune_apply_seq',value=s['g_tune_apply_seq']+1)
    time.sleep(.15)
    s=bench.snapshot(directory,label+'-applied')['signals']
    assert s['g_tune_result']==0
    for name,value in CONFIG.items():assert abs(s['g_tune_'+name]-value)<1e-5
    viewer.connect();viewer.tool('start_acquisition',wait_for_connection=1,single=0)
    print('APPLIED:',json.dumps(CONFIG),'observer shadow only. USER arm required.')
def run(directory,label):
    s=bench.snapshot(directory,label+'-armed',True)['signals'];assert s['g_tune_interface_version']==0x10018
    for name,value in CONFIG.items():assert abs(s['g_tune_'+name]-value)<1e-5
    viewer.connect();viewer.tool('start_acquisition',wait_for_connection=1,single=0)
    for name in NAMES:
        meta=rpc('tools/call',{'name':'get_variable_value','arguments':{'name':name}})
        assert not meta.get('isError') and json.loads(meta['content'][0]['text']).get('is_sampled'),name
    time.sleep(.1);before=values();assert before['g_tune_state']==1 and before['g_tune_reason']==0
    report={'timestamp':datetime.datetime.now(datetime.timezone.utc).isoformat(),'before':before,'samples':[],'curves':{}}
    started=False
    try:
        viewer.tool('set_variable_value',name='g_tune_start_seq',value=int(before['g_tune_start_seq'])+1)
        started=True;began=time.monotonic()
        while time.monotonic()-began<CONFIG['duration']+2:
            time.sleep(.03)
            acquisition=rpc('tools/call',{'name':'get_acquisition_state','arguments':{}})
            assert not acquisition.get('isError') and json.loads(acquisition['content'][0]['text'])['state']=='RUN','Viewer stopped: live values may be stale'
            after=dict(elapsed_s=time.monotonic()-began,**values());report['samples'].append(after)
            if after['g_tune_state']==0 and after['g_tune_reason']!=0:break
        assert after['g_tune_state']==0,'Host deadline: test did not stop'
        report['after']=after
        report['curves']=curves()
        print('STOPPED:',json.dumps(after))
    except BaseException as error:
        report['error']=repr(error)
        if started:
            try:
                if values()['g_tune_state']!=0:viewer.tool('set_variable_value',name='g_tune_stop_seq',value=int(before['g_tune_stop_seq'])+1)
            except BaseException as stop_error:report['stop_error']=repr(stop_error)
        raise
    finally:
        bench.save(directory,label+'-capture',report);viewer.tool('stop_acquisition')
    return bench.snapshot(directory,label+'-after')
if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__);parser.add_argument('action',choices=['apply','run','snapshot','capture'])
    parser.add_argument('directory',type=Path);parser.add_argument('label')
    parser.add_argument('--steady',action='store_true',help='27s, shared trapezoid, +/-60RPM/ten turns each way,2.5A')
    args=parser.parse_args()
    if args.steady:CONFIG.update(mode=8,duration=27)
    if args.action=='snapshot':bench.snapshot(args.directory,args.label)
    else:globals()[args.action](args.directory,args.label)
