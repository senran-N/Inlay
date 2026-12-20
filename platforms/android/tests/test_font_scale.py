#!/usr/bin/env python3
"""Check the Android font-scale contract and, optionally, saved Sensor Monitor UI dumps."""
import argparse
from pathlib import Path
import xml.etree.ElementTree as ET

from recreate_smoke import check_samples, read_sample

HOST = 'org.inlay.mobile.InlayMobileActivity'
ANDROID = '{http://schemas.android.com/apk/res/android}'


def test_manifest_handles_font_scale():
    manifest = Path(__file__).resolve().parents[1] / 'app/src/main/AndroidManifest.xml'
    activity = ET.parse(manifest).find(f'./application/activity[@{ANDROID}name="{HOST}"]')
    if activity is None or 'fontScale' not in activity.get(ANDROID + 'configChanges', '').split('|'):
        raise RuntimeError('Android will recreate InlayMobileActivity on a font-scale change.')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--evidence', type=Path, help='directory of saved UIAutomator XML files')
    args = parser.parse_args()
    if args.evidence:
        check_samples(*(read_sample((args.evidence / (stage + '.xml')).read_text(encoding='utf-8'))
                        for stage in ('before-config', 'after-config', 'after-tap')))
    test_manifest_handles_font_scale()
    print('PASS: font-scale manifest' + (' and Sensor Monitor UI dumps' if args.evidence else ''))
