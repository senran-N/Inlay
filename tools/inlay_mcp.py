"""Local MCP stdio bridge for one trusted Inlay project and inlay-dev binary."""
import argparse
import base64
from contextlib import contextmanager
import json
from pathlib import Path
import shutil
import struct
import subprocess
import sys
import tempfile
import time


PROTOCOLS = ('2025-11-25', '2025-06-18')
DOCS = ['docs/API_REFERENCE.md', 'docs/QUICKSTART.md']
MAX_REQUEST = 64 * 1024
MAX_LOG = 8192
MAX_REPORT = 64 * 1024
MAX_PNG = 5 * 1024 * 1024
MAX_EXCERPT = 12000
VIEW = {
    'width': {'type': 'integer', 'minimum': 320, 'maximum': 2048, 'default': 1024},
    'height': {'type': 'integer', 'minimum': 240, 'maximum': 2048, 'default': 768},
    'theme': {'type': 'string', 'enum': ['light', 'dark'], 'default': 'dark'},
    'renderer': {'type': 'string', 'enum': ['auto', 'direct3d12', 'vulkan'], 'default': 'auto'},
}


def tool(name, description, properties):
    return {'name': name, 'description': description, 'inputSchema': {
        'type': 'object', 'additionalProperties': False, 'properties': properties}}


TOOLS = [
    tool('inlay_api', 'Search the TSX and inlay:test declarations from the selected binary by literal '
         'substring. Try ButtonProps, CommonProps, useState or expectActionable. Omit query for version and docs.',
         {'query': {'type': 'string', 'maxLength': 128, 'default': ''}}),
    tool('inlay_preview', 'Run the configured project headlessly and return its native PNG and diagnostics.', VIEW),
    tool('inlay_test', 'Run the existing interaction tests in the configured project. Return assertions, '
         'frame statistics, diagnostics and the last test PNG when available.',
         {**VIEW, 'reducedMotion': {'type': 'boolean', 'default': False}}),
]


def arguments(name, supplied):
    spec = next((t for t in TOOLS if t['name'] == name), None)
    if not spec:
        raise ValueError('Unknown tool. See tools/list.')
    fields = spec['inputSchema']['properties']
    if not isinstance(supplied, dict) or supplied.keys() - fields.keys():
        raise ValueError('Expected an arguments object with only: ' + ', '.join(fields))
    values = {}
    for key, rule in fields.items():
        value = supplied.get(key, rule['default'])
        if (type(value) is not type(rule['default'])
                or ('enum' in rule and value not in rule['enum'])
                or ('minimum' in rule and not rule['minimum'] <= value <= rule['maximum'])
                or ('maxLength' in rule and len(value) > rule['maxLength'])):
            raise ValueError(f'Invalid {key}. Expected {json.dumps(rule)}')
        values[key] = value
    return values


def invoke(binary, args, directory, timeout=15):
    with tempfile.TemporaryFile() as log:
        try:
            proc = subprocess.run([binary, *args], cwd=directory, stdin=subprocess.DEVNULL,
                                  stdout=log, stderr=subprocess.STDOUT, timeout=timeout)
            result = {'exitCode': proc.returncode, 'ok': proc.returncode == 0}
        except subprocess.TimeoutExpired:
            result = {'ok': False, 'error': f'inlay-dev timed out after {timeout:g}s', 'timedOut': True}
        size = log.seek(0, 2)
        log.seek(max(0, size - MAX_LOG))
        result.update(diagnostics=log.read(MAX_LOG).decode('utf-8', 'replace').strip(),
                      diagnosticsTruncated=size > MAX_LOG)
        return result


@contextmanager
def scratch_directory():
    root = Path(tempfile.mkdtemp())
    try:
        yield root
    finally:
        # Windows can briefly keep the child process's working directory open.
        for delay in (0.01, 0.05, 0.2, None):
            try:
                shutil.rmtree(root)
                break
            except OSError as exc:
                if getattr(exc, 'winerror', None) != 32 or delay is None:
                    raise
                time.sleep(delay)


def load_api(binary):
    with scratch_directory() as root:
        version = invoke(binary, ['--version'], root)
        if not version['ok'] or not version['diagnostics'].startswith('inlay-dev '):
            raise ValueError(f'Cannot identify inlay-dev: {version}')
        # types needs an entry and writes a tsconfig. Keep both out of the project.
        (root / 'app.tsx').write_text('export function render(){return <Text/>}', encoding='utf-8')
        generated = invoke(binary, ['types', root], root)
        if not generated['ok']:
            raise ValueError(f'inlay-dev types failed: {generated}')
        sources = {name: (root / '.inlay' / name).read_text(encoding='utf-8').splitlines()
                   for name in ('inlay-env.d.ts', 'inlay-test.d.ts')}
        return version['diagnostics'], sources


def lookup(sources, query):
    needle = query.strip().casefold()
    found = []
    remaining = MAX_EXCERPT
    if needle:
        for name, lines in sources.items():
            for index, line in enumerate(lines):
                if needle not in line.casefold():
                    continue
                text = line.strip()
                if 'interface ' in text and text.endswith('{'):
                    for row in lines[index + 1:]:
                        text += '\n' + row
                        if row.strip() == '}':
                            break
                if len(found) == 20 or remaining <= 0:
                    return {'matches': found, 'truncated': True}
                found.append({'file': name, 'line': index + 1, 'text': text[:remaining]})
                remaining -= len(text)
    return {'matches': found, 'truncated': remaining < 0}


def read_artifact(path, limit):
    with path.open('rb') as stream:
        data = stream.read(limit + 1)
    if len(data) > limit:
        raise ValueError(f'{path.name} exceeds {limit} bytes. Artifact omitted. Reduce view size or test output.')
    return data


def render(config, testing, view):
    with scratch_directory() as root:
        png, trace = root / 'view.png', root / 'report.json'
        if testing:
            args = ['test', config.project, '--out-trace', trace, '--out-png', png]
            if view['reducedMotion']:
                args.append('--reduced-motion')
        else:
            args = ['run', config.project, '--no-types', '--chromeless', '--headless', png]
        args += ['--width', str(view['width']), '--height', str(view['height']), '--' + view['theme']]
        if view['renderer'] != 'auto':
            args += ['--renderer', view['renderer']]
        result = invoke(config.inlay_dev, args, root, config.timeout)
        result['requested'] = view
        if result.get('timedOut'):
            return result, None
        image = None
        errors = []
        if testing:
            try:
                report = json.loads(read_artifact(trace, MAX_REPORT))
                if not isinstance(report, dict) or not isinstance(report.get('tests'), list):
                    raise ValueError('Invalid inlay-dev test report')
                result['report'] = report
                result['ok'] = result['ok'] and report.get('ok') is True
            except (OSError, ValueError, RecursionError) as exc:
                errors.append(str(exc))
        if result['ok'] or png.exists():
            try:
                data = read_artifact(png, MAX_PNG)
                header = b'\x89PNG\r\n\x1a\n\x00\x00\x00\rIHDR' + struct.pack('>II', view['width'], view['height'])
                if not data.startswith(header) or not data.endswith(b'\x00\x00\x00\x00IEND\xaeB\x60\x82'):
                    raise ValueError('Incomplete PNG or unexpected dimensions')
                image = base64.b64encode(data).decode('ascii')
            except (OSError, ValueError) as exc:
                errors.append(str(exc))
        if errors:
            result.update(ok=False, error='; '.join(errors))
        return result, image


def call(config, name, values):
    result = {'ok': True, 'version': config.version, 'docs': DOCS}
    image = None
    try:
        if config.inlay_dev.stat().st_mtime_ns != config.modified:
            raise ValueError('inlay-dev changed. Restart the server to refresh declarations.')
        if name == 'inlay_api':
            result.update(lookup(config.sources, values['query']))
        else:
            evidence, image = render(config, name == 'inlay_test', values)
            result.update(evidence)
        text = json.dumps(result, allow_nan=False)
    except (ValueError, OSError, RecursionError) as exc:
        result = {'ok': False, 'error': str(exc), 'version': config.version, 'docs': DOCS}
        text = json.dumps(result)
    content = [{'type': 'text', 'text': text}]
    if image:
        content.append({'type': 'image', 'mimeType': 'image/png', 'data': image})
    return {'isError': not result['ok'], 'content': content, 'structuredContent': result}


def error(code, message, request_id=None):
    return {'jsonrpc': '2.0', 'id': request_id, 'error': {'code': code, 'message': message}}


def dispatch(config, request):
    if (not isinstance(request, dict) or request.get('jsonrpc') != '2.0'
            or not isinstance(request.get('method'), str)):
        return error(-32600, 'Invalid JSON-RPC request')
    if 'id' not in request:
        return None
    key, method, params = request['id'], request['method'], request.get('params', {})
    if type(key) not in (int, str):
        return error(-32600, 'Expected a string or integer request ID')
    if not isinstance(params, dict):
        return error(-32602, 'Expected an object for params', key)
    if method == 'initialize':
        protocol = params.get('protocolVersion')
        if not isinstance(protocol, str):
            return error(-32602, 'Expected protocolVersion', key)
        result = {'protocolVersion': protocol if protocol in PROTOCOLS else PROTOCOLS[0],
                  'serverInfo': {'name': 'inlay', 'version': config.version.split()[1]},
                  'capabilities': {'tools': {}}}
        config.initialized = True
    elif method == 'ping':
        result = {}
    elif not config.initialized:
        return error(-32002, 'Initialize the MCP server first', key)
    elif method == 'tools/list':
        result = {'tools': TOOLS}
    elif method == 'tools/call':
        name = params.get('name')
        try:
            values = arguments(name, params.get('arguments', {}))
        except ValueError as exc:
            return error(-32602, str(exc), key)
        result = call(config, name, values)
    else:
        return error(-32601, 'Method not found', key)
    return {'jsonrpc': '2.0', 'id': key, 'result': result}


def invalid_constant(value):
    raise ValueError(f'Invalid JSON constant: {value}')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--project', type=Path, required=True, help='Trusted project directory')
    parser.add_argument('--inlay-dev', type=Path, required=True, help='Trusted executable path')
    parser.add_argument('--timeout', type=float, default=30, help='Seconds per preview or test')
    config = parser.parse_args()
    config.project = config.project.resolve()
    config.inlay_dev = config.inlay_dev.resolve()
    if not config.project.is_dir() or not config.inlay_dev.is_file() or not 0 < config.timeout <= 600:
        parser.error('Specify an existing project directory, inlay-dev file and timeout in (0, 600].')
    try:
        config.modified = config.inlay_dev.stat().st_mtime_ns
        config.version, config.sources = load_api(config.inlay_dev)
    except (OSError, ValueError) as exc:
        parser.error(str(exc))
    config.initialized = False
    stream = sys.stdin.buffer
    while line := stream.readline(MAX_REQUEST + 1):
        if len(line) > MAX_REQUEST:
            while line and not line.endswith(b'\n'):
                line = stream.readline(MAX_REQUEST + 1)
            response = error(-32600, f'Request exceeds {MAX_REQUEST} bytes')
        else:
            try:
                request = json.loads(line.decode('utf-8'), parse_constant=invalid_constant)
            except (ValueError, RecursionError):
                response = error(-32700, 'Invalid JSON')
            else:
                response = dispatch(config, request)
        if response is not None:
            sys.stdout.buffer.write(json.dumps(response).encode('utf-8') + b'\n')
            sys.stdout.buffer.flush()


if __name__ == '__main__':
    main()
