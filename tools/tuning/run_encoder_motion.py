"""Record one bounded encoder diagnostic with MCUViewer closed and USER armed."""
import argparse
import datetime
import json
import re
import struct
import subprocess
import time
from pathlib import Path

import run_hall_feedback as bench


MOTION_DURATIONS = {30: 55, 60: 31}


def motion_profile(rpm):
    return {'g_tune_mode': 8, 'g_tune_axis': 0, 'g_tune_amplitude': 2.5,
            'g_tune_duration': MOTION_DURATIONS[rpm], 'g_tune_voltage_limit': 1.9,
            'g_motion_rpm': rpm, 'g_motion_turns': 12, 'g_motion_ramp_s': 2,
            'g_motion_dwell_s': .5}


FLOAT_NAMES = ('g_feedback_observer_rpm', 'g_feedback_rpm', 'g_feedback_raw_rpm',
               'g_feedback_command_rpm', 'g_tune_measured', 'g_tune_reference', 'g_tune_voltage')
SIGNED_NAMES = ('g_encoder_count', 'g_encoder_index_position', 'g_encoder_index_delta')
STATE_NAMES = ('g_tune_state', 'g_tune_reason', 'g_tune_half_moves', 'g_tune_saturated',
               'g_repo_irq_max_cycles', 'g_hall_capture_edges', 'g_hall_capture_errors')


def hotplug(*arguments):
    result = subprocess.run([bench.CLI, '-c', 'port=SWD', 'sn=' + bench.viewer.SERIAL,
                             'mode=HOTPLUG', 'freq=1000', *arguments],
                            capture_output=True, text=True, errors='replace', timeout=4)
    if result.returncode or 'Error:' in result.stdout or result.stderr:
        raise RuntimeError(result.stdout[-1200:] + result.stderr[-1200:])
    return result.stdout


def read_words(*arguments):
    words = {}
    for line in hotplug(*arguments).splitlines():
        match = re.fullmatch(r'0x([0-9a-fA-F]+)\s*:\s*((?:[0-9a-fA-F]{8}\s*)+)', line)
        if match:
            base = int(match[1], 16)
            words.update((base + 4 * i, int(word, 16)) for i, word in enumerate(match[2].split()))
    return words


def write_words(symbols, values):
    hotplug(*(arg for name, value in values.items() for arg in ('-w32', hex(symbols[name]), hex(value))))


def apply(folder, label, rpm=60):
    motion = motion_profile(rpm)
    symbols = json.loads((folder / 'symbols.json').read_text())
    state_address = symbols['g_tune_state']
    state = read_words('-r32', hex(state_address), '4')[state_address]
    if state == 1:
        idle = bench.snapshot(folder, label + '-armed-idle', armed=True, viewer_closed=True)['signals']
        if idle['g_tune_interface_version'] != 0x10019 or idle['g_tune_reference'] or idle['g_tune_voltage']:
            raise RuntimeError('Unexpected image or nonzero drive')
        write_words(symbols, {'g_tune_stop_seq': (idle['g_tune_stop_seq'] + 1) % 2**32})
        time.sleep(.15)
    elif state != 0:
        raise RuntimeError('Profile changes require a stopped drive')
    before = bench.snapshot(folder, label + '-disarmed', viewer_closed=True)['signals']
    if before['g_tune_interface_version'] != 0x10019:
        raise RuntimeError('Requires the encoder acquisition image')
    write_words(symbols, {name: struct.unpack('<I', struct.pack('<f', value))[0] for name, value in motion.items()})
    write_words(symbols, {'g_tune_apply_seq': (before['g_tune_apply_seq'] + 1) % 2**32})
    time.sleep(.15)
    after = bench.snapshot(folder, label + '-applied', viewer_closed=True)['signals']
    if after['g_tune_result'] or any(abs(after[name] - expected) > 1e-5 for name, expected in motion.items()):
        raise RuntimeError('D-axis profile apply did not pass')
    print(f'DTEST {rpm} 12 2 0.5 applied while disarmed; physical USER arm required')


def run(folder, label, rpm=60):
    motion = motion_profile(rpm)
    for suffix in ('-armed.json', '-motion.json', '-after.json'):
        if (folder / (label + suffix)).exists():
            raise FileExistsError('Choose a fresh label for each run')
    symbols = json.loads((folder / 'symbols.json').read_text())
    names = tuple(n for n in symbols if n.startswith('g_encoder_')) + FLOAT_NAMES + STATE_NAMES
    ranges = []
    for address in sorted({symbols[name] for name in names}):
        if ranges and address - ranges[-1][1] <= 32:
            ranges[-1] = ranges[-1][0], address
        else:
            ranges.append((address, address))
    reads = [arg for first, last in ranges for arg in ('-r32', hex(first), str(last - first + 4))]

    def sample():
        words = read_words(*reads)
        out = {}
        for name in names:
            word = words[symbols[name]]
            if name in FLOAT_NAMES:
                word = struct.unpack('<f', struct.pack('<I', word))[0]
            elif name in SIGNED_NAMES and word >= 2**31:
                word -= 2**32
            out[name] = word
        return out

    def command(name, sequence):
        # Only the existing mailbox start/stop tokens are written.
        write_words(symbols, {'g_tune_' + name + '_seq': (sequence + 1) % 2**32})

    before = bench.snapshot(folder, label + '-armed', armed=True, viewer_closed=True)['signals']
    if before['g_tune_interface_version'] != 0x10019 or before['g_tune_result'] != 0:
        raise RuntimeError('Requires the encoder acquisition image and an accepted profile')
    if any(abs(before[name] - expected) > 1e-5 for name, expected in motion.items()):
        raise RuntimeError(f'Apply DTEST {rpm} 12 2 0.5 while disarmed before arming')

    report = {'time': datetime.datetime.now(datetime.timezone.utc).isoformat(), 'before': before,
              'timing_baseline': 'Use sample counters across motion; the maximum gap also includes arming calibration',
              'samples': []}
    start = time.monotonic()
    try:
        command('start', before['g_tune_start_seq'])
        while time.monotonic() - start < motion['g_tune_duration'] + 3:
            observation = sample()
            observation['elapsed_s'] = time.monotonic() - start
            report['samples'].append(observation)
            if observation['g_tune_state'] == 0 and observation['g_tune_reason']:
                break
            time.sleep(.05)
        else:
            raise RuntimeError('Host deadline: bounded motion did not stop')
    except BaseException as error:
        report['error'] = repr(error)
        try:
            command('stop', before['g_tune_stop_seq'])
        except BaseException as stop_error:
            report['stop_error'] = repr(stop_error)
        raise
    finally:
        bench.save(folder, label + '-motion', report)

    after = bench.snapshot(folder, label + '-after', viewer_closed=True)['signals']
    if after['g_tune_reason'] != 9 or after['g_tune_half_moves'] != 2:
        raise RuntimeError(f"Motion stopped with reason {after['g_tune_reason']}, {after['g_tune_half_moves']} legs")
    print(f"Completed two legs with {len(report['samples'])} samples and "
          f"{after['g_encoder_index_events'] - before['g_encoder_index_events']} encoder index events")


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('folder', type=Path)
    parser.add_argument('label')
    parser.add_argument('--apply', action='store_true', help='Set the bounded profile with the drive disarmed')
    parser.add_argument('--rpm', type=int, choices=sorted(MOTION_DURATIONS), default=60)
    args = parser.parse_args()
    (apply if args.apply else run)(args.folder, args.label, args.rpm)
