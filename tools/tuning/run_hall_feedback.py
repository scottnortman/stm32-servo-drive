"""Bounded Hall measurement commissioning using the existing tuning mailbox.

Reuses MCUViewer transport and value parsing. Never flashes/resets/arms the
MCU. Requires matching interface F, saved1/2500 gains, disabled-output preflight
and physical USER arming. SWD snapshots are only allowed at zero drive.
"""
import argparse
import datetime
import json
import re
import struct
import subprocess
import time
from pathlib import Path
import mcuviewer_project as viewer
from run_current_experiment import values

CLI = 'C:/Program Files/STMicroelectronics/STM32Cube/STM32CubeProgrammer/bin/STM32_Programmer_CLI.exe'
FLOATS = {'g_tune_' + n for n in ('mode', 'axis', 'amplitude', 'kp', 'ki',
          'f_start', 'f_end', 'duration', 'voltage_limit', 'reference', 'measured',
          'cross_current', 'voltage', 'command_mech_rev')}
FLOATS.update('g_feedback_' + n for n in ('command_rpm', 'raw_rpm', 'rpm', 'position_rad'))
FLOATS.update('g_feedback_observer_'+n for n in ('rpm','position_rad','confidence','innovation_rad'))
FLOATS.update(['g_repo_theta', 'g_repo_voltage', 'g_repo_phase_amps'])
FLOATS.update('g_velocity_'+n for n in ('target_rpm','kp','ki','fault_rpm','step_rpm','step_seconds','applied_kp','applied_ki','applied_target_rpm'))
FLOATS.update('g_motion_'+n for n in ('rpm','turns','ramp_s','dwell_s'))
FEEDBACK = ['g_feedback_command_rpm', 'g_feedback_raw_rpm', 'g_feedback_rpm', 'g_feedback_flags']
LIVE = ['g_tune_' + n for n in ('state', 'reason', 'result', 'mode', 'axis',
        'amplitude', 'duration', 'voltage_limit', 'apply_seq', 'start_seq', 'stop_seq')]
LIVE += viewer.SIGNALS + FEEDBACK


def save(directory, label, report):
    path = directory / (label + '.json')
    if path.exists():
        raise FileExistsError(f'Preserve previous evidence: {path}')
    path.write_text(json.dumps(report, indent=2) + '\n', encoding='utf-8')


def snapshot(directory, label, armed=False, viewer_closed=False):
    if not viewer_closed:
        viewer.connect();viewer.tool('stop_acquisition')
    symbols = json.loads((directory / 'symbols.json').read_text())
    words, logs = {}, []
    # Snapshot scalars and guards, not the Recorder buffer. RAM span is derived
    # from exact ELF addresses instead of assuming the old image's first2 KB.
    names = {n: a for n, a in symbols.items() if n.startswith(('g_repo_', 'g_tune_', 'g_feedback_', 'g_hall_capture_', 'g_velocity_','g_hall_clock_','g_motion_','g_console_','g_encoder_'))}
    assert all(0x20000000 <= a < 0x20020000 for a in names.values()), 'Unexpected scalar placement'
    ranges = []
    for address in sorted({a & ~0xff for a in names.values()}):
        if ranges and ranges[-1][0] + ranges[-1][1] == address:
            start, size = ranges[-1];ranges[-1] = (start, size + 256)
        else: ranges.append((address, 256))
    ranges += [(0x40020400, 0x28),
              (0x40020814, 4), (0x40010044, 4), (0x40000800, 0x38), (0xe000ed28, 8)]
    if 'g_console_rx_errors' in symbols:ranges.append((0x40004408,16)) # BRR/CR only; never consume RX DR.
    if 'g_encoder_samples' in symbols:
        # Do not read TIM2 CCR3 because that acknowledges the pending index.
        ranges += [(0x40020000, 0x24), (0x40000000, 0x10), (0x40000018, 0x18)]
    for address, size in ranges:
        result = subprocess.run([CLI, '-c', 'port=SWD', 'sn=' + viewer.SERIAL,
            'mode=HOTPLUG', 'freq=1000', '-r32', hex(address), str(size)], capture_output=True, timeout=30)
        output = result.stdout.decode('utf-8', 'replace');logs.append(output)
        if result.returncode or 'Error:' in output:
            raise RuntimeError(output)
        for line in output.splitlines():
            match = re.match(r'0x([0-9A-Fa-f]+)\s*:\s*((?:[0-9A-Fa-f]{8}\s*)+)$', line)
            if match:
                for i, word in enumerate(match[2].split()):
                    words[int(match[1], 16) + 4*i] = int(word, 16)
    signals = {n: struct.unpack('<f', struct.pack('<I', words[a]))[0] if n in FLOATS else words[a]
               for n, a in names.items() if a in words}
    for name in ('g_encoder_count', 'g_encoder_index_position', 'g_encoder_index_delta'):
        if name in signals and signals[name] >= 0x80000000:
            signals[name] -= 0x100000000
    report = {'timestamp': datetime.datetime.now(datetime.timezone.utc).isoformat(),
              'signals': signals, 'registers': {hex(a): hex(v) for a, v in words.items() if a >= 0x40000000}}
    if 'g_repo_raw_trip_adc' in symbols:
        report['raw_trip_adc_counts']=[words[symbols['g_repo_raw_trip_adc']+4*i] for i in range(3)]
    save(directory, label, report)
    (directory / (label + '-readback.txt')).write_text('\n'.join(logs), encoding='utf-8')
    expected_interface=json.loads((directory/'manifest.json').read_text())['interface']
    assert expected_interface in (0x10010,0x10011,0x10012,0x10013,0x10014,0x10015,0x10016,0x10017,0x10018,0x10019)
    assert signals['g_tune_interface_version'] == expected_interface and signals['g_repo_self_test'] == 1
    if expected_interface in (0x10018, 0x10019):
        assert words[0x40004408]==54 and words[0x4000440c]&0x202c==0x202c,'921600 baud/RX not configured'
    if expected_interface == 0x10019:
        assert (words[0x40020000] & 0xf, words[0x4002000c] & 0xf, words[0x40020020] & 0xff) == (0xa, 0, 0x11)
        assert (words[0x40020400] >> 20 & 3, words[0x4002040c] >> 20 & 3, words[0x40020424] >> 8 & 15) == (2, 0, 1)
        assert words[0x40000000] & ~0x10 == 1, 'TIM2 disabled or unexpected mode'
        assert [words[a] for a in (0x40000008, 0x4000000c, 0x40000018, 0x4000001c,
                                  0x40000020, 0x40000028, 0x4000002c)] == [3, 0, 0x9191, 0x91, 0x100, 0, 0xffffffff]
        assert signals['g_encoder_samples'] > 0
    assert signals['g_tune_nv_status'] == 1 and signals['g_tune_kp'] == 1 and signals['g_tune_ki'] == 2500
    assert signals['g_tune_state'] == int(armed), signals
    assert words[0x40020814] & 0x2c0 == 0 and words[0x40010044] & 0x8000 == 0
    assert words[0x40020400] & 0x3f000 == 0 and words[0x4002040c] & 0x3f000 == 0x15000
    assert words[0x4002040c] & 12 == 0, 'nFAULT internal pulls must remain OFF'
    assert signals['g_tune_recorder_fault'] == 0 and words[0xe000ed28] == words[0xe000ed2c] == 0
    if armed:
        assert signals['g_tune_reason'] == 0 and 22000 <= signals['g_repo_bus_mv'] <= 26000
        assert signals['g_repo_fault_spi_check'] == 1
        assert signals['g_repo_ocp_control'] == signals['g_repo_ocp_verify_first'] == 0x139
    else:
        assert words[0x40020414] & 1 == 0
    print('SNAPSHOT PASS', label, json.dumps({n: v for n, v in signals.items() if n in
          ['g_tune_state', 'g_tune_reason', 'g_repo_bus_mv', 'g_hall_capture_edges', 'g_hall_capture_errors', 'g_feedback_flags']}))
    return report


def apply(directory, label, amps):
    snapshot(directory, label + '-preflight')
    viewer.connect();viewer.tool('set_active_group', name='Live current and controls')
    viewer.tool('start_acquisition', wait_for_connection=0);time.sleep(.2)
    before = values(LIVE)
    assert before['g_tune_state'] == 0
    config = dict(mode=4, axis=0, amplitude=amps, duration=6, voltage_limit=min(.6*amps+.4, 3.2))
    for key, value in config.items(): viewer.tool('set_variable_value', name='g_tune_' + key, value=value)
    viewer.tool('set_variable_value', name='g_tune_apply_seq', value=int(before['g_tune_apply_seq']) + 1)
    time.sleep(.15);after = values(LIVE)
    assert after['g_tune_state'] == after['g_tune_result'] == 0
    for key, value in config.items(): assert abs(after['g_tune_' + key] - value) < 1e-5
    save(directory, label + '-apply', after)
    print('APPLY PASS', json.dumps(config))


def run(directory, label, amps):
    snapshot(directory, label + '-armed', True)
    viewer.connect();viewer.tool('start_acquisition', wait_for_connection=0);time.sleep(.15)
    before = values(LIVE)
    expected = dict(state=1, reason=0, result=0, mode=4, axis=0, amplitude=amps,
                    duration=6, voltage_limit=min(.6*amps+.4, 3.2))
    for key, value in expected.items(): assert abs(before['g_tune_' + key] - value) < 1e-5
    report = {'timestamp': datetime.datetime.now(datetime.timezone.utc).isoformat(),
              'before': before, 'samples': [], 'curves': {}}
    started = False
    try:
        viewer.tool('set_variable_value', name='g_tune_start_seq', value=int(before['g_tune_start_seq']) + 1)
        started = True;began = time.monotonic()
        while time.monotonic() - began < 8:
            time.sleep(.1)
            sample = dict(elapsed_s=time.monotonic() - began, **values(LIVE))
            report['samples'].append(sample)
            if sample['g_tune_state'] == 0 and sample['g_tune_reason'] != 0: break
        assert sample['g_tune_state'] == 0 and sample['g_tune_reason'] != 0, 'Bounded run exceeded host deadline'
        report['after'] = sample
        for name in viewer.SIGNALS + FEEDBACK:
            result = viewer.rpc('tools/call', {'name': 'get_curve_data', 'arguments': {'name': name, 'max_points': 5000}})
            if result.get('isError'): raise RuntimeError(result)
            report['curves'][name] = json.loads(result['content'][0]['text'])
        print('RUN END', json.dumps(sample))
    except BaseException as error:
        report['error'] = repr(error)
        if started:
            try:
                viewer.tool('set_variable_value', name='g_tune_stop_seq', value=int(before['g_tune_stop_seq']) + 1)
            except BaseException as stop_error: report['stop_error'] = repr(stop_error)
        raise
    finally:
        save(directory, label + '-capture', report)
        viewer.tool('stop_acquisition')
    return report


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('action', choices=['snapshot', 'apply', 'run'])
    parser.add_argument('directory', type=Path);parser.add_argument('label')
    parser.add_argument('--amps', type=float, choices=[1, 2, 2.5], default=2.5)
    parser.add_argument('--viewer-closed', action='store_true', help='Read directly over SWD when MCUViewer is closed')
    args = parser.parse_args()
    if args.action == 'snapshot': snapshot(args.directory, args.label, viewer_closed=args.viewer_closed)
    else: globals()[args.action](args.directory, args.label, args.amps)
