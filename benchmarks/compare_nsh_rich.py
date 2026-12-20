#!/usr/bin/env python3
"""Paired Windows CLI measurements against a local NSH checkout.
Wall times include each CLI's startup, document construction, input harness and rendering.
Windows peak working set is sampled for both child processes with GetProcessMemoryInfo.
"""
import argparse, json, re, statistics, subprocess, sys, tempfile, time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
ap = argparse.ArgumentParser(description=__doc__)
ap.add_argument('--nsh', type=Path, required=True, help='NSH repository root')
ap.add_argument('--inlay-dev', type=Path, default=ROOT / 'build/inlay-dev.exe')
ap.add_argument('--rounds', type=int, default=3)
ap.add_argument('--task', choices=['char', 'long', 'undo', 'table', 'table-edit', 'cell', 'table-resize', 'table-merge', 'table-merge-resize'], default='char')
ap.add_argument('--trace', action='store_true', help='Also collect framework-specific trace counters; these runs are not used for wall-time ranking')
ap.add_argument('--inlay-renderer', choices=['direct3d12', 'vulkan'], default=None, help='Explicit Inlay renderer; default uses inlay-dev auto selection')
ap.add_argument('--nsh-exe', type=Path, help='Explicit nsh executable; defaults to target/release then target/debug')
args = ap.parse_args()
if args.rounds < 1:
    ap.error("--rounds must be positive")
nsh = args.nsh.resolve()
x = args.nsh_exe or next((cand for cand in (nsh / 'target/release/nsh.exe', nsh / 'target/debug/nsh.exe') if cand.exists()), None)
if not x:
    raise SystemExit('nsh executable not found; build nsh-cli first')
x = x.resolve()
profile = 'release' if 'release' in x.parts else 'debug' if 'debug' in x.parts else 'custom'
# NSH document positions include the opening paragraph token. Position 21
# inserts after 20 text characters, matching Inlay's twenty Right keystrokes.
def edit_steps(undo=False):
    buttons = '["edit","undo"]' if undo else '["edit"]'
    return '''const original=("Paragraph 000000: "+"ordinary text ".repeat(6)).slice(0,80);
const inserted=original.slice(0,20)+"x"+original.slice(20);
for(const button of ''' + buttons + ''')for(let i=0;i<40;i++){
    await app.press("id:"+button);
    await app.waitFor("text:"+(i%2?original:inserted));
}'''

TASKS = {
    'char': (nsh / 'examples/bench/RichEditor.tsx', ROOT / 'tests/fixtures/rich_compare.test.tsx',
             edit_steps()),
    'long': (ROOT / 'benchmarks/nsh/LongImport.tsx', ROOT / 'tests/fixtures/rich_compare_long.test.tsx', 'await app.waitFor("id:perf-editor");'),
    'undo': (ROOT / 'benchmarks/nsh/Undo.tsx', ROOT / 'tests/fixtures/rich_compare_undo.test.tsx',
             edit_steps(undo=True)),
    'table': (ROOT / 'benchmarks/nsh/TableRender.tsx', ROOT / 'tests/fixtures/rich_compare_table.test.tsx', 'await app.waitFor("id:perf-editor");'),
    'table-edit': (ROOT / 'benchmarks/nsh/table-edit/App.tsx', ROOT / 'tests/fixtures/rich_compare_tableedit.test.tsx',
                   'for(let i=0;i<40;i++){await app.press("id:edit");await app.waitFor("text:rows:"+(42+i));}'),
    'cell': (ROOT / 'benchmarks/nsh/table-cell/App.tsx', ROOT / 'tests/fixtures/rich_compare_cell.test.tsx',
             'for(let i=0;i<40;i++){await app.press("id:edit");await app.waitFor(i%2?"text:cell:Key":"text:cell:xKey");}'),
    'table-resize': (ROOT / 'benchmarks/nsh/table-resize/App.tsx', ROOT / 'tests/fixtures/rich_compare_resize.test.tsx',
                     'await app.drag("id:perf-editor",{x:80,y:0});await app.press("id:read");await app.waitFor("text:resized");'),
    'table-merge': (ROOT / 'benchmarks/nsh/table-merge/App.tsx', ROOT / 'tests/fixtures/rich_compare_merge.test.tsx',
                    'await app.press("id:merge");await app.waitFor("text:merged");await app.press("id:split");await app.waitFor("text:split");'),
    'table-merge-resize': (ROOT / 'benchmarks/nsh/table-merge-resize/App.tsx', ROOT / 'tests/fixtures/rich_compare_merge_resize.test.tsx',
                           'await app.press("id:merge");await app.waitFor("text:merged");await app.drag("id:perf-editor",{x:80,y:0});await app.press("id:read");await app.waitFor("text:resized");'),
}
nsh_app, fixture, steps = TASKS[args.task]

if sys.platform == 'win32':
    import ctypes
    from ctypes import wintypes
    class ProcessMemoryCounters(ctypes.Structure):
        _fields_ = [('cb', wintypes.DWORD), ('PageFaultCount', wintypes.DWORD),
                    ('PeakWorkingSetSize', ctypes.c_size_t), ('WorkingSetSize', ctypes.c_size_t),
                    ('QuotaPeakPagedPoolUsage', ctypes.c_size_t), ('QuotaPagedPoolUsage', ctypes.c_size_t),
                    ('QuotaPeakNonPagedPoolUsage', ctypes.c_size_t), ('QuotaNonPagedPoolUsage', ctypes.c_size_t),
                    ('PagefileUsage', ctypes.c_size_t), ('PeakPagefileUsage', ctypes.c_size_t)]
    kernel32 = ctypes.windll.kernel32
    psapi = ctypes.windll.psapi
    kernel32.OpenProcess.restype = wintypes.HANDLE
    kernel32.CloseHandle.argtypes = [wintypes.HANDLE]
    psapi.GetProcessMemoryInfo.argtypes = [wintypes.HANDLE, ctypes.POINTER(ProcessMemoryCounters), wintypes.DWORD]

def peak_working_set(pid):
    if sys.platform != 'win32':
        return None
    handle = kernel32.OpenProcess(0x0400 | 0x0010, False, int(pid))
    if not handle:
        return None
    try:
        pmc = ProcessMemoryCounters()
        pmc.cb = ctypes.sizeof(pmc)
        if not psapi.GetProcessMemoryInfo(handle, ctypes.byref(pmc), pmc.cb):
            return None
        return int(pmc.PeakWorkingSetSize)
    finally:
        kernel32.CloseHandle(handle)

def run(cmd, cwd):
    t0 = time.perf_counter()
    with tempfile.TemporaryFile() as out, tempfile.TemporaryFile() as err:
        proc = subprocess.Popen(cmd, cwd=cwd, stdin=subprocess.DEVNULL, stdout=out, stderr=err)
        peak = 0
        while proc.poll() is None:
            sample = peak_working_set(proc.pid)
            if sample:
                peak = max(peak, sample)
            time.sleep(0.002)
        dt = time.perf_counter() - t0
        out.seek(0); err.seek(0)
        return dt, subprocess.CompletedProcess(cmd, proc.returncode,
            out.read().decode('utf-8', 'replace'), err.read().decode('utf-8', 'replace')), peak

def parse_nsh_trace(text):
    # Normalize each duration before extracting the named phases.
    units = {'ns': 0.001, 'µs': 1, 'μs': 1, 'us': 1, 'ms': 1000, 's': 1_000_000}
    def micros(match):
        return str(float(match[1]) * units[match[2]]) + 'us'
    text = re.sub(r'(\d+(?:\.\d+)?)(ns|µs|μs|us|ms|s)\b', micros, text)
    commits = [float(v) for v in re.findall(r'perf commit:\s+\d+ ops,\s+([0-9.]+)us', text)]
    phases = [{k: float(v) for k, v in re.findall(r'(\w+)\s+([0-9.]+)us', line)}
              for line in text.splitlines() if line.startswith('perf phases:')]
    if not commits or len(commits) != len(phases) or any('layout' not in p for p in phases):
        raise SystemExit('NSH trace is missing commits or layout durations')
    first = re.search(r'perf first frame: eval\s+([0-9.]+)us, total\s+([0-9.]+)us', text)
    turns = [float(v) for v in re.findall(r'perf turn:\s+([0-9.]+)us', text)]
    return {'commit_us': commits, 'phases': phases,
            'first_frame_eval_us': float(first.group(1)) if first else None,
            'first_frame_total_us': float(first.group(2)) if first else None,
            'turn_us': turns}

inlay_times, nsh_times, inlay_peaks, nsh_peaks, inlay_stats, nsh_stats = [], [], [], [], [], []
(ROOT / '.ci').mkdir(exist_ok=True)
# NSH's stdin mode inserts app.wait(1200) before every script. A test file
# resolves open() after rendering and accepts an explicit desktop viewport.
with tempfile.TemporaryDirectory(prefix='paired-', dir=ROOT / '.ci') as tmp:
    folder = Path(tmp)
    entry = folder / 'App.tsx'
    entry.write_bytes(nsh_app.read_bytes())
    test_file = folder / 'App.test.ts'

    def write_steps(body):
        test_file.write_text(
            'import {open,test} from "nsh/test";\n'
            'test("paired", async () => {\n'
            'const app = await open("./App.tsx", {platform:"windows",width:960,height:720});\n'
            + body + '\n});\n', encoding='utf-8')

    write_steps(steps)
    for _ in range(args.rounds):
        inlay_cmd = [str(args.inlay_dev), 'test', str(fixture), '--width', '960', '--height', '720']
        if args.inlay_renderer: inlay_cmd += ['--renderer', args.inlay_renderer]
        if args.trace: inlay_cmd.append('--trace')
        inlay_cmd.append('--json')
        dt, p, peak = run(inlay_cmd, ROOT)
        if p.returncode:
            raise SystemExit(f'Inlay failed:\n{p.stdout[-1200:]}\n{p.stderr[-1200:]}')
        report = json.loads(p.stdout)
        if not (report['ok'] and report['failed'] == 0 and report['idle_js_ticks'] == 0):
            raise SystemExit(f'Inlay assertions failed: {report}')
        if args.trace and not report.get('frame_samples'):
            raise SystemExit('Inlay trace has no samples. Rebuild inlay-dev.')
        inlay_times.append(dt); inlay_peaks.append(peak)
        inlay_stats.append({k: v for k, v in report.items() if k != 'tests'})
        nsh_cmd = [str(x), 'test', str(test_file)] + (['--trace'] if args.trace else [])
        dt, p, peak = run(nsh_cmd, nsh)
        if p.returncode or '1 passed' not in (p.stdout + p.stderr):
            raise SystemExit(f'NSH failed:\n{p.stdout[-1200:]}\n{p.stderr[-1200:]}')
        nsh_times.append(dt); nsh_peaks.append(peak)
        if args.trace: nsh_stats.append(parse_nsh_trace(p.stdout + '\n' + p.stderr))

def percentile(values, q):
    if not values:
        return None
    ordered = sorted(values)
    pos = (len(ordered) - 1) * q
    lo = int(pos)
    hi = min(lo + 1, len(ordered) - 1)
    return ordered[lo] + (ordered[hi] - ordered[lo]) * (pos - lo)

def pc(values):
    return {'count': len(values), 'p50': percentile(values, 0.50), 'p95': percentile(values, 0.95), 'p99': percentile(values, 0.99),
            'min': min(values) if values else None, 'max': max(values) if values else None}

def mb(values):
    return [round(v / 1048576, 2) if v else None for v in values]

shared_layout = shared_total = None
if args.trace:
    frames = [s for run in inlay_stats for s in run['frame_samples']]
    inputs = [s for s in frames if s['input_frame']]
    commits = [v for run in nsh_stats for v in run['commit_us'][1:]]
    layouts = [p['layout'] for run in nsh_stats for p in run['phases'][1:]]
    shared_layout = {
        'scope': 'All retained Etch frames and NSH layout phases after each mount.',
        'inlay_frame_layout_us': pc([s['layout_us'] for s in frames]),
        'nsh_layout_phase_us': pc(layouts),
    }
    shared_total = {
        'scope': 'Etch frames with input, callbacks or state writes after mount. NSH commits after mount. Samples are pooled by framework across rounds.',
        'inlay_update_cpu_us': pc([s['update_cpu_us'] for s in inputs]),
        'inlay_frame_total_us': pc([s['frame_total_us'] for s in inputs]),
        'inlay_frame_traced_phase_sum_us': pc([s['phase_sum_us'] for s in frames]),
        'nsh_interaction_commit_total_us': pc(commits),
    }
result = {
    'task': args.task, 'rounds': args.rounds, 'nsh_driver': 'test-file',
    'viewport': [960, 720], 'nsh_platform': 'windows',
    'inlay_wall_seconds': inlay_times, 'nsh_wall_seconds': nsh_times,
    'inlay_median_s': statistics.median(inlay_times), 'nsh_median_s': statistics.median(nsh_times),
    'shared_latency_metric': 'Elapsed seconds per CLI process, including startup, data, actions, rendering and exit.',
    'inlay_wall_percentiles_s': pc(inlay_times), 'nsh_wall_percentiles_s': pc(nsh_times),
    'inlay_peak_percentiles_mb': pc([v / 1048576 for v in inlay_peaks if v]), 'nsh_peak_percentiles_mb': pc([v / 1048576 for v in nsh_peaks if v]),
    'inlay_peak_mb': mb(inlay_peaks), 'nsh_peak_mb': mb(nsh_peaks),
    'memory_metric': 'Windows PeakWorkingSetSize in MiB, sampled every 2 ms per top-level process.',
    'trace_enabled': args.trace, 'inlay_renderer_requested': args.inlay_renderer,
    'inlay_stats': inlay_stats, 'nsh_trace': nsh_stats, 'shared_per_update_layout': shared_layout, 'shared_per_update_total': shared_total, 'nsh_executable': str(x), 'nsh_profile': profile,
    'inlay_executable': str(args.inlay_dev.resolve()),
    'profile_note': 'NSH profile inferred from the path. Verify both builds before comparing results.',
}
print(json.dumps(result, indent=2))