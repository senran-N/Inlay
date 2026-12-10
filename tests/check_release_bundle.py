"""Black-box release graph tests. Only the CLI under test writes a bundle."""
from hashlib import sha256
import json
import re
from pathlib import Path
import struct
import subprocess
import sys
import tempfile

cli = Path(sys.argv[1]).resolve()

def run(*args, status=0):
    result = subprocess.run([str(cli), *map(str, args)], capture_output=True, encoding="utf-8", errors="replace", timeout=45)
    assert result.returncode == status, (args, result.returncode, result.stdout, result.stderr)
    return result.stdout + result.stderr

def read_bundle(path):
    data = path.read_bytes()
    magic, version, flags, count, entry = struct.unpack_from("<4sIIII", data)
    assert magic == b"INLY" and version == 2 and entry < count
    pos, records = 52, {}
    for _ in range(count):
        n, size, kind = struct.unpack_from("<III", data, pos)
        pos += 12
        name = data[pos:pos+n].decode()
        pos += n
        assert name not in records
        records[name] = (kind, data[pos:pos+size])
        pos += size
    assert pos == len(data)
    return list(records)[entry], flags, records

with tempfile.TemporaryDirectory(prefix="inlay release ") as tmp:
    root = Path(tmp) / "notebook"
    out = Path(tmp) / "app.inlaybundle"
    run("init", root)
    for options in [(), ("--transpile",)]:
        run("bundle", root, "-o", out, *options)
        entry, flags, records = read_bundle(out)
        assert entry == "app.tsx" and bool(flags) == bool(options)
        assert set(records) == {"app.tsx", "ResultList.tsx"}, records.keys()

    platform, packaged = {
        "win32": ("windows", "notebook/app.inlaybundle"),
        "darwin": ("macos", "notebook.app/Contents/Resources/app.inlaybundle"),
        "linux": ("linux", "notebook.AppDir/usr/bin/app.inlaybundle"),
    }[sys.platform]
    publish_dir = Path(tmp) / "dist"
    def package(status=0):
        return run("package", root, "--target", platform, "--out", publish_dir, status=status)
    def assert_signed_matches(published_path, unsigned_path):
        raw = published_path.read_bytes()
        expected = unsigned_path.read_bytes()
        assert len(raw) == len(expected) + 160, (len(raw), len(expected))
        assert raw[:-160] == expected
        assert raw[-160:-144] == b"INLAY-SIGNATURE1"

    package()
    published = publish_dir / packaged
    # The single stock command must select exactly the same bytes as a transpiled release bundle,
    # followed by the 160-byte Ed25519 signature trailer.
    assert_signed_matches(published, out)

    # The same portable directory must carry the license texts its notices reference.
    licenses = published.parent / "licenses"
    required = {"Inlay": ["LICENSE", "third_party/md4c/LICENSE.md", "third_party/quickjs-ng/LICENSE", "third_party/monocypher/LICENCE.md"],
                "Etch": ["LICENSE", "third_party/slug/NOTICE", "third_party/stb_image.h"]}
    missing = []
    for project, declared in required.items():
        index = licenses / project / "THIRD_PARTY_NOTICES.md"
        links = re.findall(r"\]\((third_party/[^)]+)\)", index.read_text(encoding="utf-8"))
        for rel in sorted(set(declared + links)):
            if not (index.parent / rel).is_file():
                missing.append(f"{project}/{rel}")
    assert not missing, f"packaged notices missing: {missing}"

    def write(name, value):
        file = root / name
        file.parent.mkdir(parents=True, exist_ok=True)
        file.write_text(value, encoding="utf-8")

    # The exclusion/inclusion decision follows imports, not filenames.
    write("specs/helper.js", "export {search} from './only-here.ts';")
    write("specs/only-here.ts", "export const search = 'mOsS';")
    test = root / "app.test.js"
    test.write_text('import {search} from "./specs/helper.js";\n' + test.read_text().replace('"mOsS"', "search"))
    app = root / "app.tsx"
    original = app.read_text()
    app.write_text('import {caption} from "./ui/title";\n' + original.replace("Color notebook", "{caption}"))
    write("ui/title.ts", 'export {caption} from "../shared/production.test";')
    write("shared/production.test.ts", 'import labels from "./labels.json"; export const caption = labels.title;')
    write("shared/labels.json", '{"title":"Color notebook"}')
    write("unrelated.js", "not even valid syntax (")
    write("lazy/panel.ts", 'export {accent} from "./color"; throw Error("packing must not execute this");')
    write("lazy/color.ts", 'export const accent = "moss";')
    write("art/marker.svg", '<svg xmlns="http://www.w3.org/2000/svg" width="8" height="8"><rect width="8" height="8" fill="#779477"/></svg>')
    write("specs/private.svg", "<svg/>")
    write("inlay.release.json", json.dumps(["art/marker.svg", "lazy/panel.ts"]))
    for options in [(), ("--transpile",)]:
        run("bundle", root, "-o", out, *options)
        entry, flags, records = read_bundle(out)
        assert entry == "app.tsx" and bool(flags) == bool(options)
        assert set(records) == {"app.tsx", "ResultList.tsx", "ui/title.ts", "shared/production.test.ts",
                                "shared/labels.json", "art/marker.svg", "lazy/panel.ts", "lazy/color.ts"}, records.keys()
        assert records["art/marker.svg"][1] == (root/"art/marker.svg").read_bytes()

    package()
    assert_signed_matches(published, out)
    # The longest legal module name can still be resolved with an inferred suffix.
    stem = "m" * 124
    write(stem + ".ts", "export const edge = 'edge';")
    app.write_text(f'import "./{stem}";\n' + original)
    run("bundle", root, "-o", out, "--transpile")
    assert stem + ".ts" in read_bundle(out)[2]
    package()
    assert_signed_matches(published, out)


    def package_files():
        return {f.relative_to(publish_dir): sha256(f.read_bytes()).digest()
                for f in publish_dir.rglob("*") if f.is_file()}

    valid = out.read_bytes()
    published_before = package_files()
    app.write_text('import "./missing";\n' + original)
    assert "missing" in run("bundle", root, "-o", out, status=1) and out.read_bytes() == valid
    assert "missing" in package(status=1) and package_files() == published_before
    app.write_text(original)
    write("inlay.release.json", '["art/missing.png"]')
    assert "art/missing.png" in run("bundle", root, "-o", out, status=1) and out.read_bytes() == valid
    assert "art/missing.png" in package(status=1) and package_files() == published_before

print("Release graph: generated entry, both modes, real re-exports, native JSON, explicit resources/lazy roots, exclusions, and negative controls passed.")
