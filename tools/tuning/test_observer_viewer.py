"""Offline contract for20-slot observer comparison and verification host."""
import json
from unittest.mock import patch
import mcuviewer_project as viewer
import run_observer_verification as verification

calls=[]
def fake(tool_name,**arguments):
    calls.append((tool_name,arguments));return {}
with patch.object(viewer,'connect'),patch.object(viewer,'tool',side_effect=fake):
    viewer.main(elf=viewer.ROOT/'build-bringup-arm/repo-velocity-24v.elf',observer24=True)
variables=json.loads(next(a['variables'] for n,a in calls if n=='add_variable'))
assert calls[0][0]=='new_project'
assert [a['viewport_width_ms'] for n,a in calls if n=='set_sampling'][-1]==60000
names={v['name'] for v in variables};assert len(names)==20
sampled=set()
for name,args in calls:
    if name=='add_variable_to_plot':
        selected=set(json.loads(args['variables']));assert selected<=names,(args['plot'],selected-names)
        if args['plot']!='Parameters and commands':sampled|=selected
assert names<=sampled,names-sampled
assert set(verification.NAMES)==names
assert not any(n in ['set_variable_value','start_acquisition'] for n,_ in calls)
project=json.loads((viewer.ROOT/'tools/tuning/hall-observer-24v.mcuv').read_text())
active=next(g for g in project['groups'] if g['name']=='Live current and controls')
assert all(p.get('visible',True) for p in active['plots']), 'Hidden plots stop MCUViewer sampling'
print('PASS: offline observer20-slot viewer/host contract; all controls, current and comparison signals sampled; no hardware calls')
