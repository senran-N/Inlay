#!/usr/bin/env python3
"""Time 50 awaited editor button presses per session, excluding process startup."""
import argparse, json, re, statistics, subprocess
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]

def pct(values, q):
    ordered = sorted(values)
    pos = (len(ordered) - 1) * q
    lo = int(pos); hi = min(lo + 1, len(ordered) - 1)
    return ordered[lo] + (ordered[hi] - ordered[lo]) * (pos - lo)

def samples(line):
    values = json.loads(line)
    if len(values) != 50 or any(type(v) is not int or v < 0 for v in values):
        raise SystemExit('Expected 50 nonnegative millisecond samples per run')
    return values

def summarize(values):
    return {'samples': len(values), 'p50_ms': round(pct(values, 0.5), 3), 'p95_ms': round(pct(values, 0.95), 3),
            'p99_ms': round(pct(values, 0.99), 3), 'mean_ms': round(statistics.fmean(values), 3),
            'min_ms': min(values), 'max_ms': max(values)}

def run_inlay(dev, renderer, rounds):
    all_samples = []
    for _ in range(rounds):
        proc = subprocess.run([str(dev), 'test', 'tests/fixtures/rich_compare_action.test.tsx',
                               '--renderer', renderer, '--width', '960', '--height', '720', '--json'],
                              cwd=ROOT, capture_output=True, text=True, encoding='utf-8', errors='replace', timeout=60)
        if proc.returncode != 0:
            raise SystemExit(f'Inlay {renderer} failed: {proc.stdout[-800:]}\n{proc.stderr[-800:]}')
        report = json.loads(proc.stdout)
        if not (report['ok'] and report['failed'] == 0 and report['idle_js_ticks'] == 0):
            raise SystemExit(f'Inlay {renderer} assertions failed: {report}')
        matches = re.findall(r'\[inlay-metric\] LAT_JSON=(\[[^\n]*\])', proc.stderr)
        if not matches:
            raise SystemExit('Inlay did not emit LAT_JSON: ' + proc.stderr[-500:])
        all_samples.extend(samples(matches[-1]))
    return summarize(all_samples)

def run_nsh(exe, rounds):
    all_samples = []
    for _ in range(rounds):
        proc = subprocess.run([str(exe), 'test', 'benchmarks/nsh/interaction/App.test.tsx'], cwd=ROOT,
                              capture_output=True, text=True, encoding='utf-8', errors='replace', timeout=60)
        combined = proc.stdout + proc.stderr
        if proc.returncode != 0 or '1 passed' not in combined:
            raise SystemExit(f'NSH failed: {combined[-1200:]}')
        matches = re.findall(r'LAT_JSON:(\[[^\n]*\])', combined)
        if not matches:
            raise SystemExit('NSH did not emit LAT_JSON: ' + combined[-500:])
        all_samples.extend(samples(matches[-1]))
    return summarize(all_samples)

if __name__ == '__main__':
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--nsh', type=Path, required=True)
    ap.add_argument('--nsh-exe', type=Path)
    ap.add_argument('--inlay-dev', type=Path, default=ROOT / 'build/inlay-dev.exe')
    ap.add_argument('--rounds', type=int, default=5)
    args = ap.parse_args()
    if args.rounds < 1:
        ap.error("--rounds must be positive")
    nsh = args.nsh.resolve()
    exe = args.nsh_exe or next((p for p in (nsh / 'target/release/nsh.exe', nsh / 'target/debug/nsh.exe') if p.exists()), None)
    if not exe:
        raise SystemExit('nsh executable not found')
    result = {
        'metric': 'await-wrapped UI button press latency measured with Date.now() in test harness; 50 presses per round; excludes startup',
        'rounds': args.rounds,
        'inlay_direct3d12': run_inlay(args.inlay_dev.resolve(), 'direct3d12', args.rounds),
        'inlay_vulkan': run_inlay(args.inlay_dev.resolve(), 'vulkan', args.rounds),
        'nsh_executable': str(exe.resolve()),
        'nsh': run_nsh(exe.resolve(), args.rounds),
    }
    print(json.dumps(result, indent=2))
