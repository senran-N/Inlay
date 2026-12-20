"""Compare two inlay-dev builds on identical editor fixtures, alternating order."""
import argparse
import json
from pathlib import Path
import statistics
import subprocess
import time

ROOT = Path(__file__).resolve().parents[1]
FIXTURES = {'char': 'rich_compare', 'undo': 'rich_compare_undo', 'long': 'rich_compare_long',
            'history': 'rich_history', 'sparse': 'rich_sparse'}


def session(exe, fixture, renderer, trace, output):
    cmd = [str(exe), 'test', f'tests/fixtures/{fixture}.test.tsx', '--width', '960',
           '--height', '720', '--renderer', renderer, '--json']
    if trace:
        cmd.append('--trace')
    start = time.perf_counter()
    proc = subprocess.run(cmd, cwd=ROOT, capture_output=True, timeout=60)
    wall = time.perf_counter() - start
    output.write_bytes(proc.stdout)
    if proc.returncode:
        raise SystemExit(f'{output}: {proc.stderr[-500:]!r}')
    report = json.loads(proc.stdout)
    if not report['ok'] or report['idle_js_ticks'] or report['renderer'] != renderer:
        raise SystemExit(f'Failed session: {output}')
    stats = dict(wall=wall, frames=report['total_frames'], nodes=report['node_count'],
                 callbacks=report['event_callbacks'])
    if trace:
        active = [s['update_cpu_us'] for s in report['frame_samples'] if s['input_frame']]
        if not active and fixture != 'rich_compare_long':
            raise SystemExit(f'Missing input samples: {output}')
        stats.update(samples=len(active), sum_ms=sum(active) / 1000,
                     peak_mib=report['peak_working_set_bytes'] / 1048576)
        for p in ('p50', 'p95', 'p99'):
            stats[p] = report[f'update_cpu_{p}_us']
    return stats


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--before', type=Path, required=True)
    parser.add_argument('--after', type=Path, default=ROOT / 'build/inlay-dev.exe')
    parser.add_argument('--out', type=Path, required=True, help='New directory for raw reports and rows.json')
    parser.add_argument('--rounds', type=int, default=5)
    parser.add_argument('--tasks', nargs='+', choices=FIXTURES, default=list(FIXTURES))
    args = parser.parse_args()
    if args.rounds < 1:
        parser.error('--rounds must be positive')
    builds = {'before': args.before.resolve(strict=True), 'after': args.after.resolve(strict=True)}
    args.out.mkdir(parents=True, exist_ok=False)
    rows = []
    print('wall: seconds; p50/p95/p99: input update CPU in microseconds; sum_ms: input update CPU in milliseconds')
    for task in args.tasks:
        fixture = FIXTURES[task]
        for renderer in ('direct3d12', 'vulkan'):
            for trace in (False, True):
                pairs = []
                for n in range(args.rounds):
                    pair = {}
                    for side in (reversed(builds) if n % 2 else builds):
                        dest = args.out / f'{task}-{renderer}-{trace}-{n}-{side}.json'
                        pair[side] = session(builds[side], fixture, renderer, trace, dest)
                        rows.append(dict(task=task, renderer=renderer, trace=trace, run=n,
                                         side=side, **pair[side]))
                    for key in ('frames', 'nodes', 'callbacks', 'samples'):
                        if pair['before'].get(key) != pair['after'].get(key):
                            raise SystemExit(f'{task} {renderer} run {n}: different {key}; inspect {args.out}')
                    pairs.append(pair)
                metrics = ('p50', 'p95', 'p99', 'sum_ms') if trace else ('wall',)
                for metric in metrics:
                    if trace and not any(p['before']['samples'] for p in pairs):
                        continue
                    print(task, renderer, metric, end='')
                    for side in builds:
                        values = [p[side][metric] for p in pairs]
                        print(f' {side}={statistics.median(values):.3f} [{min(values):.3f}, {max(values):.3f}]', end='')
                    print()
    (args.out / 'rows.json').write_text(json.dumps(rows, indent=2), encoding='utf-8')


if __name__ == '__main__':
    main()
