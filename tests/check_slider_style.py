#!/usr/bin/env python3
"""Render the slider parts fixture and check the custom colors reach native pixels."""
import argparse
import json
import os
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import zlib

ROOT = Path(__file__).resolve().parents[1]


def pixels(path):
    data = path.read_bytes()
    assert data[:8] == b'\x89PNG\r\n\x1a\n' and data[12:16] == b'IHDR'
    w, h, depth, color = struct.unpack_from('>IIBB', data, 16)
    assert (depth, color) == (8, 6), (depth, color)
    pos, parts = 8, []
    while pos < len(data):
        size, kind = struct.unpack_from('>I4s', data, pos)
        end = pos + 8 + size
        if kind == b'IDAT':
            parts.append(data[pos + 8:end])
        pos = end + 4
    raw = zlib.decompress(b''.join(parts))
    stride = w * 4
    out, previous = bytearray(), bytearray(stride)
    for y in range(h):
        off = y * (stride + 1)
        kind, row = raw[off], bytearray(raw[off + 1:off + 1 + stride])
        for x in range(stride):
            left = row[x - 4] if x >= 4 else 0
            up = previous[x]
            corner = previous[x - 4] if x >= 4 else 0
            if kind == 1:
                row[x] = (row[x] + left) & 255
            elif kind == 2:
                row[x] = (row[x] + up) & 255
            elif kind == 3:
                row[x] = (row[x] + ((left + up) >> 1)) & 255
            elif kind == 4:
                p = left + up - corner
                delta = min((abs(p - left), left), (abs(p - up), up), (abs(p - corner), corner))
                row[x] = (row[x] + delta[1]) & 255
            else:
                assert kind == 0, kind
        out.extend(row)
        previous = row
    return w, h, out


parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('inlay_dev', type=Path)
parser.add_argument('--renderer', choices=['auto', 'direct3d12', 'vulkan'], default='auto')
args = parser.parse_args()
with tempfile.TemporaryDirectory(prefix='inlay-slider-') as tmp:
    png = Path(tmp) / 'slider.png'
    cmd = [str(args.inlay_dev), 'test', str(ROOT / 'tests/fixtures/slider_parts.test.tsx'),
           '--width', '640', '--height', '420', '--dark', '--trace', '--json', '--out-png', str(png)]
    if args.renderer != 'auto':
        cmd += ['--renderer', args.renderer]
    result = subprocess.run(cmd, cwd=tmp, capture_output=True, timeout=60,
                            env={**os.environ, 'SDL_AUDIO_DRIVER': 'dummy'})
    report = json.loads(result.stdout.decode('utf-8', 'replace'))
    assert result.returncode == 0 and report['ok'], result.stdout[-1600:]
    assert report['passed'] == 1 and report['failed'] == 0 and report['idle_js_ticks'] == 0
    assert args.renderer == 'auto' or report['renderer'] == args.renderer
    w, h, rgba = pixels(png)
    assert (w, h) == (640, 420)
    def count(hex_rgb):
        rgb = bytes.fromhex(hex_rgb)
        return sum(rgba[i:i + 4] == rgb + b'\xff' for i in range(0, len(rgba), 4))
    required = {'31465a': 40, '2d6cdf': 40, '6a4c93': 20, '555555': 20}
    counts = {c: count(c) for c in required}
    for color, minimum in required.items():
        assert counts[color] >= minimum, (color, counts[color], minimum)
    for color in ('ffd166', 'ffffff'):
        assert count(color) >= 20, (color, count(color))
    print(report['renderer'], 'slider parts PASS', counts)