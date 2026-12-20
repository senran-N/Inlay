"""Exercise the comparison CLI without an NSH installation or GPU."""
import io
import json
import runpy
import sys
from contextlib import redirect_stdout
from pathlib import Path
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[1]


class Process:
    pid = 0
    returncode = 0
    rounds = 0

    def __init__(self, cmd, *, cwd, stdin, stdout, stderr):
        if 'test' not in cmd:
            raise AssertionError(cmd)
        if cmd[2].endswith('.test.ts'):
            steps = Path(cmd[2]).read_text('utf-8')
            assert 'app.wait(' not in steps and 'await open(' in steps
            assert 'platform:"windows"' in steps and 'width:960,height:720' in steps
            app = Path(cmd[2]).with_name('App.tsx').read_text('utf-8')
            assert 'setMeta("closeHistory$", true)' in app
            assert '["edit","undo"]' in steps and 'i<40' in steps
            assert 'await app.waitFor("text:"+(i%2?original:inserted))' in steps
            duration = ('0.1ms', '500µs')[Process.rounds]
            stderr.write(('perf commit: 1 ops, 9ms\nperf phases: layout 2ms\n'
                          f'perf commit: 2 ops, {duration}\nperf phases: layout {duration}\n'
                          '1 passed\n').encode())
            Process.rounds += 1
        else:
            elapsed = (100, 300)[Process.rounds]
            samples = [dict(input_frame=active, layout_us=v, update_cpu_us=v,
                            frame_total_us=v + 1, phase_sum_us=v + 2)
                       for active, v in [(False, 900), (True, elapsed)]]
            stdout.write(json.dumps(dict(ok=True, failed=0, idle_js_ticks=0,
                                         frame_samples=samples)).encode())

    def poll(self):
        return self.returncode


args = ['compare_nsh_rich.py', '--nsh', str(ROOT), '--nsh-exe', sys.executable,
        '--task', 'undo', '--trace', '--rounds', '2']
output = io.StringIO()
with patch.object(sys, 'argv', args), patch('subprocess.Popen', Process), redirect_stdout(output):
    runpy.run_path(str(ROOT / 'benchmarks/compare_nsh_rich.py'))
report = json.loads(output.getvalue())
layout = report['shared_per_update_layout']
total = report['shared_per_update_total']
assert layout['inlay_frame_layout_us']['count'] == 4
assert layout['nsh_layout_phase_us']['p50'] == 300
assert total['inlay_update_cpu_us']['count'] == 2
assert total['inlay_update_cpu_us']['p50'] == 200
assert total['nsh_interaction_commit_total_us']['count'] == 2
assert total['nsh_interaction_commit_total_us']['p95'] == 480
print('PASS independent undo steps, desktop test file, mixed units, per-round mount exclusion and pooled percentiles')
