"""Verify a built, unsigned arm64 iOS Simulator .app without launching it."""
import argparse
import hashlib
from pathlib import Path
import plistlib
import re
import struct


def require(ok, message):
    if not ok:
        raise ValueError(message)


def check(app, bundle):
    plist = plistlib.loads((app / "Info.plist").read_bytes())
    header = (Path(__file__).resolve().parents[1] / "include/inlay/inlay_c.h").read_text()
    version = ".".join(re.search(r"#define INLAY_VERSION_" + key + r" (\d+)", header)[1]
                       for key in ("MAJOR", "MINOR", "PATCH"))
    for key, expected in (("CFBundleExecutable", "InlayMobile"), ("CFBundleIdentifier", "org.inlay.mobile"),
                          ("CFBundlePackageType", "APPL"), ("CFBundleShortVersionString", version),
                          ("MinimumOSVersion", "15.0"), ("UILaunchStoryboardName", "LaunchScreen")):
        require(plist.get(key) == expected, f"{key}: expected {expected!r}, found {plist.get(key)!r}")
    require(plist.get("CFBundleSupportedPlatforms") == ["iPhoneSimulator"], "not an iPhoneSimulator app")
    require(any(p.is_file() for p in (app / "LaunchScreen.storyboardc").rglob("*")), "missing compiled launch screen")
    data = (app / "app.inlaybundle").read_bytes()
    require(data and data == bundle.read_bytes(), "shipped TSX bundle differs from the host CLI output")
    require(not (app / "_CodeSignature").exists() and not (app / "embedded.mobileprovision").exists(),
            "unexpected signature directory or provisioning profile")

    image = (app / "InlayMobile").read_bytes()
    magic, cpu, _, kind, count, size, _, _ = struct.unpack_from("<8I", image)
    require((magic, cpu, kind) == (0xFEEDFACF, 0x0100000C, 2), "expected thin arm64 Mach-O executable")
    end = 32 + size
    require(end <= len(image), "truncated Mach-O load commands")
    pos, versions = 32, []
    for _ in range(count):
        cmd, length = struct.unpack_from("<II", image, pos)
        require(length >= 8 and pos + length <= end, "invalid Mach-O load command")
        require(cmd != 0x1D, "Mach-O has a code signature")
        if cmd == 0x32:  # LC_BUILD_VERSION
            require(length >= 24, "invalid LC_BUILD_VERSION")
            versions.append(struct.unpack_from("<II", image, pos + 8))
        pos += length
    require(pos == end and versions == [(7, 15 << 16)], "expected iOS Simulator 15.0, not iOS device or macOS")
    return hashlib.sha256(data).hexdigest()


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("app", type=Path); p.add_argument("bundle", type=Path)
    args = p.parse_args()
    print("Unsigned iOS 15.0 Simulator arm64 app; embedded bundle SHA-256:", check(args.app, args.bundle))
