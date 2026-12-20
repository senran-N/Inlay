#!/usr/bin/env python3
"""Check a font-scale change on a disposable x86_64 emulator with Sensor Monitor installed."""
import argparse
import json
from pathlib import Path
import re
import subprocess
import time
from typing import NamedTuple
import xml.etree.ElementTree as ET

APP = "org.inlay.mobile"


def require(condition, reason):
    if not condition:
        raise RuntimeError(reason)


class Sample(NamedTuple):
    count: int
    height: int
    button: tuple


def parse_hierarchy(xml):
    start = xml.find("<?xml")
    end = xml.rfind("</hierarchy>")
    require(start >= 0 and end >= start, "No hierarchy XML in UI dump.")
    return ET.fromstring(xml[start:end + len("</hierarchy>")])


def read_sample(xml):
    nodes = [n for n in parse_hierarchy(xml).iter("node") if n.get("package") == APP]
    counter = next((n for n in nodes if re.fullmatch(r"Samples received: \d+", n.get("content-desc", ""))), None)
    button = next((n for n in nodes if n.get("class") == "android.widget.Button" and
                   n.get("content-desc") == "Receive sample"), None)
    require(counter is not None and button is not None, "Missing Sensor Monitor counter or button.")
    _, top, _, bottom = map(int, re.findall(r"-?\d+", counter.get("bounds")))
    x1, y1, x2, y2 = map(int, re.findall(r"-?\d+", button.get("bounds")))
    center = (str((x1 + x2) // 2), str((y1 + y2) // 2))
    return Sample(int(counter.get("content-desc").split(": ")[1]), bottom - top, center)


def check_samples(before, after, tapped):
    counts = (before.count, after.count, tapped.count)
    require(counts == (1, 1, 2), f"Expected sample counts (1, 1, 2), got {counts}.")
    require(after.height != before.height, "Counter text did not resize after the font-scale change.")


def check(adb, port, serial, output, expect_recreation=False):
    require(0 < port < 65536 and port != 5037 and re.fullmatch(r"emulator-\d+", serial),
            "Use a dedicated localhost adb server and explicit emulator serial.")
    output.mkdir(parents=True, exist_ok=False)
    base = [str(adb), "-H", "127.0.0.1", "-P", str(port), "-s", serial, "shell"]

    def shell(*args, optional=False):
        result = subprocess.run([*base, *args], capture_output=True, text=True,
                                encoding="utf-8", errors="replace", timeout=30)
        if not optional and result.returncode:
            raise RuntimeError(f"adb {args[0]} failed: {result.stderr.strip() or result.stdout.strip()}")
        return result.stdout.strip()

    def timeline():
        return shell("logcat", "-d", "-s", "SDL:V", "SDL/APP:V", "AndroidRuntime:I",
                     "ActivityTaskManager:I", "*:S")

    def pid():
        return shell("pidof", APP, optional=True)

    def foreground():
        return any(APP in line and "topResumedActivity=" in line
                   for line in shell("dumpsys", "activity", "activities").splitlines())

    def ui(name):
        for attempt in range(3):
            for retry in range(5):
                try:
                    shell("rm", "-f", "/data/local/tmp/inlay-lifecycle.xml", optional=True)
                    shell("uiautomator", "dump", "/data/local/tmp/inlay-lifecycle.xml", optional=True)
                    xml = shell("cat", "/data/local/tmp/inlay-lifecycle.xml", optional=True)
                    if xml.lstrip().startswith("<?xml") or "<?xml" in xml:
                        break
                except subprocess.TimeoutExpired:
                    pass
                time.sleep(.8)
            else:
                raise RuntimeError("uiautomator dump did not produce a hierarchy.")
            tree = parse_hierarchy(xml)
            # Android 13 can show a one-time immersive-mode confirmation over the app
            # when the system bars are hidden again after a configuration change.
            ack = next((n for n in tree.iter("node")
                        if n.get("text") == "Got it" and n.get("class") == "android.widget.Button"), None)
            if ack is None:
                break
            (output / (name + "-system-dialog.xml")).write_text(xml, encoding="utf-8")
            x1, y1, x2, y2 = map(int, re.findall(r"-?\d+", ack.get("bounds")))
            shell("input", "tap", str((x1 + x2) // 2), str((y1 + y2) // 2))
            time.sleep(.5)
        (output / (name + ".xml")).write_text(xml, encoding="utf-8")
        return read_sample(xml)

    def wait(predicate):
        deadline = time.monotonic() + 60
        while time.monotonic() < deadline:
            text = timeline()
            if predicate(text):
                return text
            time.sleep(.4)
        (output / "timeout.log").write_text(timeline(), encoding="utf-8")
        raise RuntimeError("Timed out waiting for Android lifecycle or packaged bundle.")

    require(shell("getprop", "ro.kernel.qemu") == "1" or shell("getprop", "ro.boot.qemu") == "1",
            "Refusing a physical device.")
    require(shell("getprop", "sys.boot_completed") == "1" and
            shell("getprop", "ro.product.cpu.abi") == "x86_64", "Unexpected or unbooted guest.")
    original = shell("settings", "get", "system", "font_scale")
    target = "1.05" if original != "null" and float(original) >= 1.15 else "1.25"
    result = {"target_font_scale": target, "original_font_scale": original}
    try:
        # Establish a fresh initial process. Nothing restarts the app after the stimulus.
        shell("am", "force-stop", APP)
        shell("logcat", "-c")
        shell("am", "start", "-W", "-n", APP + "/.InlayMobileActivity")
        wait(lambda text: "Loaded packaged app.inlaybundle" in text)
        require(foreground(), "Initial Activity did not reach the foreground.")
        initial = ui("initial")
        require(initial.count == 0, "Unexpected initial sample counter.")
        shell("input", "tap", *initial.button)
        before = ui("before-config")
        require(before.count == 1, "Initial interaction failed.")
        result["pid_before"] = pid()
        require(result["pid_before"].isdigit(), "No running process before font change.")

        shell("logcat", "-c")
        shell("settings", "put", "system", "font_scale", target)
        if expect_recreation:
            log = wait(lambda text: "onDestroy()" in text and "onCreate()" in text and
                       ("activity finished" in text or "Loaded packaged app.inlaybundle" in text))
        else:
            log = wait(lambda text: "onConfigurationChanged()" in text or "onDestroy()" in text)
        (output / "lifecycle.log").write_text(log, encoding="utf-8")
        if expect_recreation:
            require(log.index("onDestroy()") < log.rindex("onCreate()"),
                    "Did not observe an Activity creation following its destruction.")
            require("Loaded packaged app.inlaybundle" in log[log.rindex("onCreate()"):],
                    "Recreated Activity did not load the actual bundle.")
        else:
            require("onDestroy()" not in log and "onCreate()" not in log,
                    "Font-scale change restarted the Activity.")
        require(shell("settings", "get", "system", "font_scale") == target,
                "Guest font-scale change did not apply.")
        result["pid_after"] = pid()
        require(result["pid_after"] == result["pid_before"] and foreground(),
                "The app exited or lost the foreground during the font-scale change.")

        after = ui("after-config")
        shell("input", "tap", *after.button)
        tapped = ui("after-tap")
        if expect_recreation:
            require(tapped.count == after.count + 1, "Recreated app no longer responds.")
            result.update(after_recreation=after.count)
        else:
            check_samples(before, after, tapped)
            result.update(after_config=after.count)
        result.update(status="PASS", before_change=before.count, after_tap=tapped.count)
    except (RuntimeError, subprocess.SubprocessError, ValueError, ET.ParseError) as exc:
        result.update(status="FAIL", reason=str(exc))
    finally:
        try:
            accepted = (original,) if original != "null" else ("null", "1.0")
            if original == "null":
                # Android 13 answers delete with the default 1.0 rather than null.
                shell("settings", "delete", "system", "font_scale", optional=True)
                if shell("settings", "get", "system", "font_scale") not in accepted:
                    shell("settings", "put", "system", "font_scale", "1.0")
            else:
                shell("settings", "put", "system", "font_scale", original)
            deadline = time.monotonic() + 5
            while time.monotonic() < deadline and shell("settings", "get", "system", "font_scale") not in accepted:
                time.sleep(.2)
            require(shell("settings", "get", "system", "font_scale") in accepted,
                    "Failed to restore the guest font scale.")
        finally:
            (output / "result.json").write_text(json.dumps(result, indent=2), encoding="utf-8")
    print(json.dumps(result, indent=2))
    return result["status"] == "PASS"


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--adb", type=Path, required=True)
    parser.add_argument("--port", type=int, required=True, help="dedicated, non-default adb server")
    parser.add_argument("--serial", required=True, help="disposable emulator only")
    parser.add_argument("--output", type=Path, required=True, help="new evidence directory")
    parser.add_argument("--expect-recreation", action="store_true",
                        help="test an APK built without fontScale in configChanges")
    args = parser.parse_args()
    raise SystemExit(not check(args.adb, args.port, args.serial, args.output, args.expect_recreation))
