"""Capture and replay through the CLI. Every corrupt input must fail closed."""
import pathlib
import subprocess
import sys
import tempfile

cli = pathlib.Path(sys.argv[1]).resolve()
with tempfile.TemporaryDirectory() as tmp:
    folder = pathlib.Path(tmp)
    entry = folder / 'app.tsx'
    session = folder / 'session.rec'
    output = folder / 'out.png'

    def run(code, *args):
        result = subprocess.run([cli, 'run', entry, '--chromeless', *args],
                                capture_output=True, timeout=30)
        text = result.stdout + result.stderr
        assert result.returncode == code, (args, result.returncode, text)
        return text

    entry.write_text('export function render(){return <Text>Test</Text>}', encoding='utf8')
    run(0, '--record-session', session, '--headless', output)
    original = session.read_bytes()
    run(2, '--record-session', session, '--headless', output)
    assert original == session.read_bytes()
    assert b'Replay PASS' in run(0, '--replay-session', session, '--headless', output)
    invalid = folder / 'changed.rec'
    for content, reason in [
        (original[:-4], b'incomplete capture'),
        (original.replace(b'F 1 ', b'F 2 ', 1), b'invalid frame'),
        (original.replace(b'F 1 ', b'X redacted-text\nF 1 ', 1), b'redacted'),
        (original.replace(b'C 1 ', b'A 2048 123 0\nC 1 ', 1), b'state slot'),
        (original.replace(b'C 1 0 ', b'C 1 1 ', 1), b'fault outcome'),
        (original.replace(b'F 1 ', b'T 0 0 0 1 xx\nF 1 ', 1), b'invalid text'),
    ]:
        invalid.write_bytes(content)
        assert reason in run(1, '--replay-session', invalid), reason
    entry.write_text('export function render(){return <Text>Changed</Text>}', encoding='utf8')
    assert b'source changed' in run(1, '--replay-session', session)
    entry.write_text('export function render(){throw Error("replay fixture")}', encoding='utf8')
    failure = folder / 'fault.rec'
    run(1, '--record-session', failure, '--headless', output)
    assert b'Fault reproduced at frame 1' in run(0, '--replay-session', failure)
    relocated = folder / 'copy' / 'app.tsx'
    relocated.parent.mkdir()
    relocated.write_bytes(entry.read_bytes())
    entry = relocated
    assert b'Fault reproduced at frame 1' in run(0, '--replay-session', failure)
    # Unmodified Windows SDL sessions captured in a 150%-scale window. Write
    # exact entry bytes, independent of checkout CRLF conversion and location.
    for app, code, expected in [
        ("export function render(){const [n,set]=useState(0);return <Button id=\"action\" cls=\"w-full h-full\" onClick={()=>{set(n+1)}}>{'Count '+n}</Button>}", 'valid', b'reproduced_error=0'),
        ("export function render(){const [n,set]=useState(0);return <Button id=\"action\" cls=\"w-full h-full\" onClick={()=>{throw Error('recorded-ui-failure')}}>{'Count '+n}</Button>}", 'fault', b'Fault reproduced at frame 25'),
    ]:
        entry.write_bytes(app.encode('utf8'))
        recorded = pathlib.Path(__file__).parent / 'fixtures' / ('session_' + code + '.rec')
        session.write_bytes(recorded.read_bytes().replace(b'\r\n', b'\n'))
        assert expected in run(0, '--replay-session', session)
        if code == 'valid':
            log = session.read_bytes()
            assert b'A 2048 ' in log
            invalid.write_bytes(log.replace(b'A 2048 ', b'A 2048 9', 1))
            assert b'state slot' in run(1, '--replay-session', invalid)
