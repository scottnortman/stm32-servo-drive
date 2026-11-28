"""Check encoder snapshots or count quadrature edges in a scope CSV."""
import argparse
import csv
import json
from pathlib import Path


def signed_delta(end, start):
    return (end - start + 2**31) % 2**32 - 2**31


def check_turn(before, after):
    count_delta = signed_delta(after['g_encoder_count'], before['g_encoder_count'])
    index_events = (after['g_encoder_index_events'] - before['g_encoder_index_events']) % 2**32
    index_delta = after['g_encoder_index_delta']
    overruns = (after['g_encoder_index_overruns'] - before['g_encoder_index_overruns']) % 2**32
    hall_edges = (after['g_hall_capture_edges'] - before['g_hall_capture_edges']) % 2**32
    hall_errors = (after['g_hall_capture_errors'] - before['g_hall_capture_errors']) % 2**32
    return {
        'count_delta': count_delta,
        'index_events': index_events,
        'last_index_spacing': index_delta,
        'index_overruns': overruns,
        'hall_edges': hall_edges,
        'hall_errors': hall_errors,
        'approx_counts_per_turn_from_hall_edges': round(abs(count_delta) * 24 / hall_edges, 1)
        if hall_edges and not hall_errors else None,
        'pass': (index_events >= 2 and overruns == 0 and abs(index_delta) == 5000
                 and count_delta * index_delta > 0),
    }


def verify(boot, clockwise, counterclockwise):
    for sample in (boot, clockwise, counterclockwise):
        if sample['g_tune_interface_version'] != 0x10019 or sample['g_tune_state'] != 0:
            raise ValueError('Expected the disarmed encoder acquisition image in all snapshots')
    forward = check_turn(boot, clockwise)
    reverse = check_turn(clockwise, counterclockwise)
    return {
        'clockwise': forward,
        'counterclockwise': reverse,
        'directions_opposite': forward['count_delta'] * reverse['count_delta'] < 0,
        'max_acquisition_cycles': max(s['g_encoder_acquisition_max_cycles']
                                      for s in (boot, clockwise, counterclockwise)),
        'max_sample_gap_us': max(s['g_encoder_max_gap_us']
                                 for s in (boot, clockwise, counterclockwise)),
        'pass': forward['pass'] and reverse['pass'] and forward['count_delta'] * reverse['count_delta'] < 0,
    }


def verify_scope(path, threshold):
    sequence = (0, 2, 3, 1)  # A leads B for ascending phase.
    intervals = []
    previous = None
    index_time = None
    counts = a_rises = invalid = 0
    max_step_s = 0.0
    with path.open(newline='', encoding='utf-8-sig') as stream:
        rows = csv.DictReader(stream)
        names = {name.strip().upper(): name for name in rows.fieldnames or ()}
        time_key = next((names[n] for n in ('TIME', 'TIME (S)') if n in names), None)
        channels = [names.get(a, names.get(b)) for a, b in (('A', 'CH1'), ('B', 'CH2'), ('I', 'CH3'))]
        if time_key is None or None in channels:
            raise ValueError('Expected CSV columns Time,A,B,I or Time,CH1,CH2,CH3')
        for row in rows:
            now = float(row[time_key])
            a, b, index = (float(row[name]) >= threshold for name in channels)
            phase = sequence.index(2 * a + b)
            if previous is not None:
                last_time, last_a, last_index, last_phase = previous
                dt = now - last_time
                if dt <= 0:
                    raise ValueError('Scope times must be strictly increasing and in seconds')
                max_step_s = max(max_step_s, dt)
                change = (phase - last_phase) % 4
                counts += (change == 1) - (change == 3)
                invalid += change == 2
                a_rises += a and not last_a
                if index and not last_index:
                    if index_time is not None:
                        intervals.append({'interval_s': now - index_time, 'a_rising_edges': a_rises,
                                          'quadrature_counts': counts, 'ambiguous_ab_transitions': invalid})
                    index_time = now
                    counts = a_rises = invalid = 0
            previous = now, a, index, phase
    return {'max_sample_step_s': max_step_s, 'index_intervals': intervals,
            'pass': bool(intervals) and all(r['a_rising_edges'] == 1250 and
                     abs(r['quadrature_counts']) == 5000 and not r['ambiguous_ab_transitions']
                     for r in intervals)}


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('snapshots', type=Path, nargs='*', metavar='SNAPSHOT',
                        help='Baseline, clockwise, counterclockwise, in order')
    parser.add_argument('--scope-csv', type=Path, help='Scope capture with Time,A,B,I in seconds and volts')
    parser.add_argument('--threshold', type=float, default=2.5, help='Scope logic threshold in volts')
    args = parser.parse_args()
    if args.scope_csv and not args.snapshots:
        report = verify_scope(args.scope_csv, args.threshold)
    elif not args.scope_csv and len(args.snapshots) == 3:
        report = verify(*(json.loads(path.read_text(encoding='utf-8'))['signals'] for path in args.snapshots))
    else:
        parser.error('Specify three snapshots or --scope-csv')
    print(json.dumps(report, indent=2))
    raise SystemExit(0 if report['pass'] else 1)
