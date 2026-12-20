"""Exercise the real installers offline. On Windows, use Git sh and PowerShell."""
from hashlib import sha256
import os
from pathlib import Path
import shutil
import subprocess
import tarfile
import tempfile
import zipfile

ROOT = Path(__file__).resolve().parents[1]
WINDOWS = os.name == "nt"


def check(work, windows):
    work.mkdir()
    stage = work / "release"
    cli = stage / "bin" / ("inlay-dev.exe" if windows else "inlay-dev")
    cli.parent.mkdir(parents=True)
    if windows:
        # The system tar executable accepts --version without extra dependencies.
        shutil.copyfile(Path(os.environ["SystemRoot"]) / "System32/tar.exe", cli)
        archive = work / "inlay-windows-x64.zip"
        command = [shutil.which("pwsh") or "powershell.exe", "-NoProfile", "-Command", """
            function Invoke-WebRequest($Uri, $OutFile, [switch]$UseBasicParsing) {
                Copy-Item -LiteralPath (Split-Path $Uri -Leaf) -Destination $OutFile
            }
            & $env:INSTALL_SCRIPT
        """]
    else:
        cli.write_bytes(b'#!/bin/sh\necho fake-inlay\n')
        archive = work / "inlay-macos-arm64.tar.gz"
        shell = Path(shutil.which("git")).parents[1] / "bin/sh.exe" if WINDOWS else "sh"
        command = [shell, "-c", '''
            uname() { if [ "$1" = -s ]; then echo Darwin; else echo arm64; fi; }
            curl() { while [ "$1" != -o ]; do shift; done; cp "${3##*/}" "$2"; }
            xattr() { echo "$@" >> "$PWD/xattr.log"; }
            export TMPDIR="$PWD" HOME="$PWD" INLAY_INSTALL_DIR="$PWD/$INLAY_INSTALL_DIR"
            . ./install.sh
        ''']
        # Git for Windows may check out shell scripts with CRLF.
        (work / "install.sh").write_bytes((ROOT / "scripts/install.sh").read_text().encode())

    def publish(version):
        (stage / "LICENSE").write_text(version)
        if windows:
            with zipfile.ZipFile(archive, "w") as out:
                for item in stage.rglob("*"):
                    if item.is_file():
                        out.write(item, item.relative_to(stage))
        else:
            with tarfile.open(archive, "w:gz") as out:
                out.add(stage, ".")
        digest = sha256(archive.read_bytes()).hexdigest()
        (work / "SHA256SUMS.txt").write_bytes(f"{digest}  {archive.name}\n".encode())

    def install(prefix, success):
        env = dict(os.environ, INLAY_INSTALL_DIR=prefix.name, INLAY_NO_MODIFY_PATH="1",
                   TEMP=str(work), TMP=str(work), INSTALL_SCRIPT=str(ROOT / "scripts/install.ps1"))
        if windows:
            env.pop("PSMODULEPATH", None)  # Load modules for this PowerShell version.
        result = subprocess.run(command, env=env, cwd=work, capture_output=True, timeout=30)
        assert (result.returncode == 0) == success, (prefix, result.stdout, result.stderr)
        if not success and cli.exists():
            assert b"INLAY_INSTALL_DIR" in result.stderr, result.stderr

    publish("first")
    shared = work / "shared prefix"
    unrelated = ("bin/tool", "lib/library", "share/data", "LICENSE")
    for name in unrelated:
        path = shared / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text("keep")
    install(shared, False)
    assert all((shared / name).read_text() == "keep" for name in unrelated)
    assert not (shared / cli.relative_to(stage)).exists()
    assert not (shared / ".inlay-install").exists()

    install(work / "new", True)
    assert (work / "new" / cli.relative_to(stage)).is_file()

    prefix = work / "private [prefix]"
    prefix.mkdir()
    install(prefix, True)
    assert (prefix / "LICENSE").read_text() == "first"
    (prefix / "notes").write_text("keep")
    (stage / "notes").write_text("unexpected")
    publish("second")
    install(prefix, True)
    assert (prefix / "notes").read_text() == "keep"
    assert (prefix / "LICENSE").read_text() == "second"
    assert (prefix / cli.relative_to(stage)).is_file()
    marker = prefix / ".inlay-install"
    owner = marker.read_bytes()
    marker.write_text("unrelated")
    publish("third")
    install(prefix, False)
    assert (prefix / "LICENSE").read_text() == "second"
    marker.write_bytes(owner)

    # A late conflict must leave the existing bin directory intact.
    if windows or not WINDOWS:  # Git sh treats Windows junctions as ordinary directories.
        link = prefix / "share"
        if WINDOWS:
            subprocess.run(["cmd", "/c", "mklink", "/J", str(link), str(shared)], check=True, capture_output=True)
        else:
            link.symlink_to(shared, target_is_directory=True)
        sentinel = prefix / "bin/previous"
        sentinel.write_text("keep")
        try:
            install(prefix, False)
            assert sentinel.read_text() == "keep"
        finally:
            if WINDOWS:
                link.rmdir()
            else:
                link.unlink()

    cli.unlink()
    publish("incomplete")
    install(prefix, False)
    assert (prefix / "LICENSE").read_text() == "second"
    assert (prefix / cli.relative_to(stage)).is_file()
    assert not (work / "xattr.log").exists()


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as tmp:
        for windows in ([False, True] if WINDOWS else [False]):
            name = "install.ps1" if windows else "install.sh"
            check(Path(tmp) / name, windows)
            print(f"{name} passed")
