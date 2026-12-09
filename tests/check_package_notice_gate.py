"""Drive the actual stage and CLI with an old SDK and a damaged notice manifest."""
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

cli, runner, platform, cmake, stage, deps, source = sys.argv[1:]
cli, stage = Path(cli), Path(stage)

def run(*args, expect=0):
    p = subprocess.run(args, capture_output=True, text=True, errors="replace", timeout=90)
    assert p.returncode == expect, (p.returncode, args, p.stdout, p.stderr)
    return p.stdout + p.stderr

with tempfile.TemporaryDirectory(prefix="inlay missing notices ") as name:
    root = Path(name)
    isolated = root / cli.name
    shutil.copy2(cli, isolated)
    if platform == "windows":
        for dll in cli.parent.glob("*.dll"):
            shutil.copy2(dll, root)
    private_stage = root / stage.name
    shutil.copy2(stage, private_stage)
    template = root / "inlay-runtime" / platform
    config = "inlay-runtime-notices.cmake"
    inputs = (stage.parent / config).read_text(encoding="utf-8")
    app, out = root / "Palette", root / "dist"
    for override, hint in [("set(etch_notices)", "EtchNoticeFiles.cmake"),
                           ("set(etch_notices third_party/missing/NOTICE)", "third_party/missing/NOTICE")]:
        (root / config).write_text(inputs + "\n" + override + "\n", encoding="utf-8")
        run(cmake, f"-Dmanifest={deps}", f"-Drunner={runner}", f"-Ddest={template}", f"-Dplatform={platform}",
            f"-Dsource={source}", "-P", private_stage)
        if not app.exists():
            run(isolated, "init", app)
        diagnostic = run(isolated, "package", app, "--target", platform, "--out", out, expect=1)
        assert hint in diagnostic and "SDK" in diagnostic and not out.exists(), diagnostic
