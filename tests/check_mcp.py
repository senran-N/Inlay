"""Exercise MCP over stdio with a real inlay-dev and a headless GPU."""
import base64
import json
import runpy
from pathlib import Path
import shutil
import struct
import subprocess
import sys
import tempfile
import zlib
from unittest.mock import patch


ROOT = Path(__file__).resolve().parents[1]
CLI = Path(sys.argv[1]).resolve()
RENDERER = sys.argv[2] if len(sys.argv) > 2 else 'auto'
SERVER = [sys.executable, ROOT / 'tools/inlay_mcp.py', '--inlay-dev', CLI]
VIEW = {'width': 390, 'height': 640, 'theme': 'light', 'renderer': RENDERER}


def check_scratch_cleanup():
    scratch = runpy.run_path(str(ROOT / 'tools/inlay_mcp.py'))['scratch_directory']
    busy = PermissionError('directory in use')
    busy.winerror = 32
    with tempfile.TemporaryDirectory() as parent:
        with patch('tempfile.mkdtemp', return_value=parent), patch('time.sleep'), patch('shutil.rmtree') as cleanup:
            cleanup.side_effect = [busy, None]
            with scratch() as root:
                assert root == Path(parent)
            assert cleanup.call_count == 2
            for error in (busy, PermissionError('denied')):
                cleanup.reset_mock()
                cleanup.side_effect = error
                try:
                    with scratch():
                        pass
                except PermissionError as exc:
                    assert exc is error
                else:
                    raise AssertionError('persistent cleanup failure was ignored')
                assert cleanup.call_count == (4 if error is busy else 1)


check_scratch_cleanup()


def request(key, method, **params):
    return json.dumps({'jsonrpc': '2.0', 'id': key, 'method': method, 'params': params})


def call(key, name, **args):
    return request(key, 'tools/call', name=name, arguments=args)


def exchange(project, *messages, timeout=30):
    start = request('hello', 'initialize', protocolVersion='2025-11-25', capabilities={},
                    clientInfo={'name': 'check_mcp', 'version': '1'})
    ready = '{"jsonrpc":"2.0","method":"notifications/initialized"}'
    lines = [start, ready, *messages, request(0, 'ping'), '']
    process = subprocess.run([*SERVER, '--project', project, '--timeout', str(timeout)],
                             input='\n'.join(lines).encode(), capture_output=True, timeout=90)
    assert process.returncode == 0, process.stderr
    replies = [json.loads(line) for line in process.stdout.splitlines()]
    assert len(replies) == len(messages) + 2
    assert all(reply['jsonrpc'] == '2.0' for reply in replies)
    assert replies[0]['id'] == 'hello' and 'tools' in replies[0]['result']['capabilities']
    assert replies[0]['result']['protocolVersion'] == '2025-11-25'
    assert replies[-1]['id'] == 0 and replies[-1]['result'] == {}
    return replies[1:-1]


def evidence(reply, success=True):
    result = reply['result']
    value = result['structuredContent']
    assert value['ok'] is success and result['isError'] is not success, value
    assert json.loads(result['content'][0]['text']) == value
    return value


def png(reply):
    image = reply['result']['content'][1]
    assert image['type'] == 'image' and image['mimeType'] == 'image/png'
    data = base64.b64decode(image['data'], validate=True)
    assert data[:8] == b'\x89PNG\r\n\x1a\n' and data[12:16] == b'IHDR'
    w, h, depth, color = struct.unpack_from('>IIBB', data, 16)
    assert (w, h, depth, color) == (390, 640, 8, 6)
    offset, chunks = 8, []
    while offset < len(data):
        size, kind = struct.unpack_from('>I4s', data, offset)
        end = offset + 8 + size
        assert zlib.crc32(data[offset + 4:end]) == struct.unpack_from('>I', data, end)[0]
        if kind == b'IDAT':
            chunks.append(data[offset + 8:end])
        offset = end + 4
    assert kind == b'IEND' and offset == len(data)
    rows = zlib.decompress(b''.join(chunks))
    assert len(rows) == (w * 4 + 1) * h and len(set(rows)) > 16
    return rows


counter = ROOT / 'examples/counter'
listed, api, driver, broad, literal, preview, tested = exchange(
    counter, request(1, 'tools/list'), call(2, 'inlay_api', query='ButtonProps'),
    call(3, 'inlay_api', query='expectActionable'), call(4, 'inlay_api', query='a'),
    call(5, 'inlay_api', query='../../*'), call(6, 'inlay_preview', **VIEW),
    call(7, 'inlay_test', **{**VIEW, 'theme': 'dark'}, reducedMotion=True))
assert [r['id'] for r in (listed, api, driver, broad, literal, preview, tested)] == list(range(1, 8))
tools = listed['result']['tools']
assert {tool['name'] for tool in tools} == {'inlay_api', 'inlay_preview', 'inlay_test'}
assert all(tool['inputSchema']['additionalProperties'] is False for tool in tools)
version = subprocess.check_output([CLI, '--version']).decode().strip()
info = evidence(api)
assert info['version'] == version and 'docs/API_REFERENCE.md' in info['docs']
assert any('interface ButtonProps' in hit['text'] for hit in info['matches'])
assert any(hit['file'] == 'inlay-test.d.ts' for hit in evidence(driver)['matches'])
assert evidence(broad)['truncated'] and evidence(literal)['matches'] == []
assert evidence(preview)['exitCode'] == 0
report = evidence(tested)['report']
assert report['theme'] == 'dark' and report['reduced_motion']
assert report['passed'] and report['failed'] == 0 and report['tests'][0]['ok']
assert report['event_callbacks'] > 0 and report['driver_requests'] > 0 and report['idle_js_ticks'] == 0
assert RENDERER == 'auto' or report['renderer'] == RENDERER
assert png(preview) != png(tested)
print(version, report['renderer'], report['tests'][0]['name'], 'PASS')

invalid = exchange(counter, '{', 'NaN', 'x' * 70000, '[]', request(1, 'exec'), call(2, 'run'),
                   call(3, 'inlay_test', project='..'), call(4, 'inlay_preview', width=True),
                   call(5, 'inlay_preview', renderer='--help'), call(6, 'inlay_test', height=999999),
                   call(7, 'inlay_preview', output='elsewhere.png'), call(8, 'inlay_api', query=['x']))
assert [r['error']['code'] for r in invalid] == [-32700, -32700, -32600, -32600, -32601] + [-32602] * 7

with tempfile.TemporaryDirectory(prefix='MCP project ') as tmp:
    project = Path(tmp)
    app = project / 'app.tsx'
    app.write_text('export function render(){throw Error("preview fixture")}', encoding='utf-8')
    shutil.copyfile(ROOT / 'tests/fixtures/failing_test.tsx', project / 'app.test.tsx')
    failed, broken = exchange(project, call(1, 'inlay_test', **VIEW), call(2, 'inlay_preview', **VIEW))
    failure = evidence(failed, False)['report']
    assert failure['failed'] == 1 and 'actual' in failure['tests'][0]['message']
    assert 'preview fixture' in evidence(broken, False)['diagnostics']
    app.write_text('for(let i=0;i<30;i++) console.log("x".repeat(600));'
                   'export function render(){return <Text>ok</Text>}', encoding='utf-8')
    verbose, = exchange(project, call(1, 'inlay_preview', **VIEW))
    assert evidence(verbose)['diagnosticsTruncated']
    assert len(evidence(verbose)['diagnostics']) < 18000
    (project / 'app.test.tsx').write_text(
        "import {test, expect} from 'inlay:test';"
        "for(let i=0;i<100;i++) test(i+'x'.repeat(800),()=>{expect(i).toBe(i)});", encoding='utf-8')
    oversized, = exchange(project, call(1, 'inlay_test', **VIEW))
    assert 'report.json' in evidence(oversized, False)['error']
    assert 'report' not in evidence(oversized, False)
    stopped, = exchange(project, call(1, 'inlay_preview', **VIEW), timeout=0.00001)
    assert evidence(stopped, False)['timedOut'] and len(stopped['result']['content']) == 1
    assert sorted(p.name for p in project.iterdir()) == ['app.test.tsx', 'app.tsx']
    rejected = subprocess.run([*SERVER, '--project', project / 'missing'], input=b'', capture_output=True)
    assert rejected.returncode != 0 and not rejected.stdout
print('MCP stdio, declarations, native PNGs, input rejection, failed assertion, diagnostics and timeout PASS')
