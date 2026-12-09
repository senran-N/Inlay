"""Offline, GPU-free smoke for the same stock Palette package on desktop and Web.

Run in an activated, prewarmed Emscripten environment. Supply installed SDKs,
their local dependencies and a licensed font; this tool never provisions them.
The web SDK and native SDK may have different install prefixes or doc paths.
"""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
from urllib.parse import urlsplit


def hashes(root):
    return {p.relative_to(root).as_posix(): hashlib.sha256(p.read_bytes()).hexdigest()
            for p in sorted(root.rglob("*")) if p.is_file()}


def check_notices(resources, etch_docs, inlay_docs):
    counts = {}
    for project, docs in (("Etch", etch_docs), ("Inlay", inlay_docs)):
        root = resources / "licenses" / project
        expected = hashes(docs)
        if "THIRD_PARTY_NOTICES.md" not in expected or hashes(root) != expected:
            raise ValueError(f"{project} license tree differs from installed SDK: {root}")
        text = (root / "THIRD_PARTY_NOTICES.md").read_text(encoding="utf-8")
        links = set(re.findall(r"\[[^\]]*\]\(([^)]+)\)", text))
        for link in links:
            url = urlsplit(link)
            if not url.scheme and not url.netloc and url.path and not (root / url.path).is_file():
                raise ValueError(f"broken {project} notice link: {link}")
        counts[project] = len(expected)
    return counts


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    for name in ("cli", "source", "web-sdk", "web-deps", "native-etch-docs", "web-etch-docs",
                 "inlay-docs", "font", "font-license", "work", "web-build"):
        p.add_argument("--" + name, required=True, type=lambda s: Path(s).resolve())
    a = p.parse_args()
    env = dict(os.environ, EM_FROZEN_CACHE="1")
    def run(*args, child_env=env):
        subprocess.run([str(x) for x in args], env=child_env, cwd=a.work, check=True)
    target, resources = {"win32": ("windows", "Palette"), "darwin": ("macos", "Palette.app/Contents/Resources"),
                         "linux": ("linux", "Palette.AppDir/usr/bin")}[sys.platform]
    a.work.mkdir(parents=True, exist_ok=False)
    app, dest = a.work / "Palette", a.work / "native"
    native_env = {k: v for k, v in os.environ.items() if k.upper() in {
        "SYSTEMROOT", "WINDIR", "TMP", "TEMP", "TMPDIR", "USERPROFILE", "APPDATA", "LOCALAPPDATA", "HOME", "LANG"}}
    native_env["PATH"] = str(Path(os.environ["SystemRoot"]) / "System32") if os.name == "nt" else "/usr/bin:/bin"
    run(a.cli, "init", app, child_env=native_env)
    run(a.cli, "package", app, "--target", target, "--out", dest, child_env=native_env)
    native = dest / resources
    run(shutil.which("emcmake") or "emcmake", "cmake", "-S", a.source, "-B", a.web_build, "-G", "Ninja", "-DCMAKE_BUILD_TYPE=MinSizeRel",
        "-DFETCHCONTENT_FULLY_DISCONNECTED=ON", f"-DEtch_DIR={a.web_sdk}/lib/cmake/Etch",
        f"-DCMAKE_PREFIX_PATH={a.web_deps}", f"-DSDL3_DIR={a.web_deps}/lib/cmake/SDL3",
        f"-Dharfbuzz_DIR={a.web_deps}/lib/cmake/harfbuzz", f"-DINLAY_HOST_CLI={a.cli}",
        f"-DINLAY_WEB_APP={app}", f"-DINLAY_WEB_FONT={a.font}", f"-DINLAY_WEB_FONT_LICENSE={a.font_license}")
    run("cmake", "--build", a.web_build, "--target", "inlay_web_app")
    web = a.web_build / "platforms/web/site"
    for name in ("index.html", "loader.js", "inlay-web.js"):
        if not (web / name).stat().st_size:
            raise ValueError(f"empty site entry: {name}")
    if (web / "inlay-web.wasm").read_bytes()[:8] != b"\0asm\1\0\0\0":
        raise ValueError("not a version-one WebAssembly module")
    bundle = (native / "app.inlaybundle").read_bytes()
    if not bundle or (web / "app.inlaybundle").read_bytes() != bundle:
        raise ValueError("native/web release bundles differ")
    counts = {"native": check_notices(native, a.native_etch_docs, a.inlay_docs),
              "web": check_notices(web, a.web_etch_docs, a.inlay_docs)}
    if (web / "licenses/font.txt").read_bytes() != a.font_license.read_bytes():
        raise ValueError("font attribution differs")
    print(json.dumps(dict(notices=counts, bundle_sha256=hashlib.sha256(bundle).hexdigest(),
                          native=str(native), site=str(web)), indent=2))


if __name__ == "__main__":
    main()
