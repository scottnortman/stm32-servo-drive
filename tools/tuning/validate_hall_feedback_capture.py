"""Pass/fail gate on a saved commissioning run, without touching hardware."""
import json
import sys
from pathlib import Path

d = json.loads(Path(sys.argv[1]).read_text())
assert d['after']['g_tune_reason'] == 9, f"Run did not complete: stop reason {d['after']['g_tune_reason']}"
flags = d['curves']['g_feedback_flags']['values']
assert sum((int(v) & 3) == 3 for v in flags) >= 100, 'No sustained valid measured velocity'
assert not any(int(v) & (8 | 16 | 32 | 64) for v in flags[len(flags)//3:]), 'Feedback errors during motion'
print('PASS: bounded completion with sustained valid Hall speed')
