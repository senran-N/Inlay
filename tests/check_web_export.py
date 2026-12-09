"""Check a real opt-in Web export against a separately bundled project, without a browser."""
from pathlib import Path
import hashlib
import re
import subprocess
import sys
import tempfile
from zipfile import ZipFile

if len(sys.argv) != 4:
    raise SystemExit("usage: python tests/check_web_export.py WEB_BUILD APP_DIR HOST_CLI")
build, app, cli = (Path(arg).resolve() for arg in sys.argv[1:])
root = build / "platforms/web"
# Deployment must not sweep unrelated files from an existing build directory.
with tempfile.TemporaryDirectory(dir=root / "site/licenses") as leftover:
    probe = Path(leftover) / "not-a-notice.txt"
    probe.write_text("local check only", encoding="utf-8")
    forbidden = probe.relative_to(root / "site").as_posix()
    subprocess.run(["cmake", "--build", str(build), "--target", "inlay_web_export"], check=True)
archive = root / "inlay-web.zip"
with tempfile.TemporaryDirectory() as tmp, ZipFile(archive) as z:
    fresh = Path(tmp) / "app.inlaybundle"
    subprocess.run([str(cli), "bundle", str(app), "--transpile", "-o", str(fresh)], check=True)
    names = z.namelist()
    assert forbidden not in names
    assert len(set(names)) == len(names) and all(not n.startswith("/") and ".." not in Path(n).parts for n in names)
    assert set(n for n in names if not n.startswith("licenses/")) == {
        "index.html", "loader.js", "inlay-web.js", "inlay-web.wasm", "app.inlaybundle"}
    assert z.read("app.inlaybundle") == fresh.read_bytes()
    assert z.read("inlay-web.wasm").startswith(b"\x00asm\x01\x00\x00\x00")
    assert z.read("licenses/font.txt").strip()
    for project in ["Etch", "Inlay"]:
        base = "licenses/" + project + "/"
        assert z.read(base + "LICENSE").strip()
        index = z.read(base + "THIRD_PARTY_NOTICES.md").decode("utf-8")
        for local in re.findall(r"\]\((third_party/[^)]+)\)", index):
            assert z.read(base + local).strip()
    for n in names:
        assert (root / "site" / n).read_bytes() == z.read(n), n
print(f"{len(names)} files; bundle matches {app.name}; ZIP SHA256 {hashlib.sha256(archive.read_bytes()).hexdigest()}")
