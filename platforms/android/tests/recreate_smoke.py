#!/usr/bin/env python3
"""Check real Activity recreation on a disposable x86_64 emulator with Sensor Monitor installed."""
import argparse
import json
from pathlib import Path
import re
import subprocess
import time
import xml.etree.ElementTree as ET

APP = "org.inlay.mobile"


def require(condition, reason):
    if not condition:
        raise RuntimeError(reason)


def check(adb, port, serial, output):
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
        shell("uiautomator", "dump", "/data/local/tmp/inlay-lifecycle.xml")
        xml = shell("cat", "/data/local/tmp/inlay-lifecycle.xml")
        (output / (name + ".xml")).write_text(xml, encoding="utf-8")
        nodes = [n for n in ET.fromstring(xml).iter("node") if n.get("package") == APP]
        counter = next((m for n in nodes if
                        (m := re.fullmatch(r"Samples received: (\d+)", n.get("content-desc", "")))), None)
        button = next((n for n in nodes if n.get("class") == "android.widget.Button" and
                       n.get("content-desc") == "Receive sample"), None)
        require(counter and button is not None, "Missing Sensor Monitor counter or button.")
        x1, y1, x2, y2 = map(int, re.findall(r"\d+", button.get("bounds")))
        return int(counter[1]), (str((x1 + x2) // 2), str((y1 + y2) // 2))

    def wait(predicate):
        deadline = time.monotonic() + 20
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
    target = "1.05" if original == "1.25" else "1.25"
    result = {"target_font_scale": target, "original_font_scale": original}
    try:
        # Establish a fresh initial process. Nothing restarts the app after the stimulus.
        shell("am", "force-stop", APP)
        shell("logcat", "-c")
        shell("am", "start", "-W", "-n", APP + "/.InlayMobileActivity")
        wait(lambda text: "Loaded packaged app.inlaybundle" in text)
        require(foreground(), "Initial Activity did not reach the foreground.")
        count, button = ui("initial")
        require(count == 0, "Unexpected initial sample counter.")
        shell("input", "tap", *button)
        require(ui("before-config")[0] == 1, "Initial interaction failed.")
        result["pid_before"] = pid()
        require(result["pid_before"].isdigit(), "No running process before font change.")

        shell("logcat", "-c")
        shell("settings", "put", "system", "font_scale", target)
        log = wait(lambda text: "onDestroy()" in text and "onCreate()" in text and
                   ("activity finished" in text or "Loaded packaged app.inlaybundle" in text))
        (output / "lifecycle.log").write_text(log, encoding="utf-8")
        require(log.index("onDestroy()") < log.rindex("onCreate()"),
                "Did not observe an Activity creation following its destruction.")
        require(shell("settings", "get", "system", "font_scale") == target,
                "Guest font-scale change did not apply.")
        result["pid_after"] = pid()
        require(result["pid_after"] == result["pid_before"] and foreground(),
                "Android recreated the Activity, but the app exited or lost the foreground.")
        require("Loaded packaged app.inlaybundle" in log[log.rindex("onCreate()"):],
                "Recreated Activity did not load the actual bundle.")

        count, button = ui("after-config")
        shell("input", "tap", *button)
        updated, _ = ui("after-tap")
        require(updated == count + 1, "Recreated app no longer responds.")
        result.update(status="PASS", before_change=1, after_recreation=count, after_tap=updated)
    except (RuntimeError, subprocess.SubprocessError, ValueError) as exc:
        result.update(status="FAIL", reason=str(exc))
    finally:
        if original == "null":
            shell("settings", "delete", "system", "font_scale")
        else:
            shell("settings", "put", "system", "font_scale", original)
        require(shell("settings", "get", "system", "font_scale") == original,
                "Failed to restore the guest font scale.")
        (output / "result.json").write_text(json.dumps(result, indent=2), encoding="utf-8")
    print(json.dumps(result, indent=2))
    return result["status"] == "PASS"


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--adb", type=Path, required=True)
    parser.add_argument("--port", type=int, required=True, help="dedicated, non-default adb server")
    parser.add_argument("--serial", required=True, help="disposable emulator only")
    parser.add_argument("--output", type=Path, required=True, help="new evidence directory")
    args = parser.parse_args()
    raise SystemExit(not check(args.adb, args.port, args.serial, args.output))
