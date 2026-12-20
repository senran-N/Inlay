#!/usr/bin/env python3
"""Verify Back end to end with Sensor Monitor or the back-routing bundle on a disposable API 33/36 AVD."""
import argparse
import json
from pathlib import Path
import re
import subprocess
import time
import xml.etree.ElementTree as ET

APP = "org.inlay.mobile"


def require(ok, why):
    if not ok:
        raise RuntimeError(why)


def verify(a):
    require(0 < a.port < 65536 and a.port != 5037 and re.fullmatch(r"emulator-\d+", a.serial),
            "Use a dedicated localhost adb server and explicit emulator serial.")
    a.output.mkdir(parents=True, exist_ok=False)
    prefix = [str(a.adb), "-H", "127.0.0.1", "-P", str(a.port), "-s", a.serial, "shell"]

    def sh(*cmd):
        p = subprocess.run([*prefix, *cmd], capture_output=True, timeout=30,
                           text=True, encoding="utf-8", errors="replace")
        require(p.returncode == 0, f"{cmd[0]}: {p.stderr or p.stdout}")
        return p.stdout.strip()

    def foreground():
        top = [s for s in sh("dumpsys", "activity", "activities").splitlines()
               if "topResumedActivity=" in s]
        require(len(top) <= 1, f"Expected one resumed Activity: {top}")
        return top[0].strip() if top else ""

    def parse_hierarchy(xml):
        start = xml.find("<?xml")
        end = xml.rfind("</hierarchy>")
        require(start >= 0 and end >= start, "No hierarchy XML in UI dump.")
        return ET.fromstring(xml[start:end + len("</hierarchy>")])

    def inspect(stage):
        name = "/data/local/tmp/inlay-back-tree.xml"
        for _ in range(5):
            try:
                sh("rm", "-f", name)
                sh("uiautomator", "dump", name)
                xml = sh("cat", name)
                tree = parse_hierarchy(xml)
                break
            except (RuntimeError, subprocess.SubprocessError, ET.ParseError):
                time.sleep(.8)
        else:
            raise RuntimeError("uiautomator dump did not produce a hierarchy.")
        (a.output / (stage + ".xml")).write_text(xml, encoding="utf-8")
        return {n.get("content-desc"): n for n in tree.iter("node")
                if n.get("package") == APP and n.get("content-desc")}

    sizes = re.findall(r"(\d+)x(\d+)", sh("wm", "size"))
    w, h = map(int, sizes[-1])

    def tap(node):
        x1, y1, x2, y2 = map(int, re.findall(r"\d+", node.get("bounds")))
        sh("input", "tap", str((x1+x2)//2), str((y1+y2)//2))

    def launcher_icon():
        # The OS checks the actual caller is HOME. A shell-started MAIN/LAUNCHER
        # intent does not get Android's root-task background/resume behavior.
        for attempt in range(6):
            name = "/data/local/tmp/inlay-launcher.xml"
            for _retry in range(4):
                try:
                    sh("rm", "-f", name)
                    sh("uiautomator", "dump", name)
                    xml = sh("cat", name)
                    nodes = list(parse_hierarchy(xml).iter("node"))
                    break
                except (RuntimeError, subprocess.SubprocessError, ET.ParseError):
                    time.sleep(.8)
            else:
                raise RuntimeError("Cannot read launcher hierarchy.")
            (a.output / (f"launcher-{attempt}.xml")).write_text(xml, encoding="utf-8")
            icon = next((n for n in nodes if n.get("package") == home and
                         any("inlay mobile" in (n.get(label) or "").lower()
                             for label in ("text", "content-desc"))), None)
            if icon is not None:
                tap(icon)
                return
            try:
                sh("input", "swipe", str(w//2), str(h*4//5), str(w//2), str(h//5), "360")
            except (RuntimeError, subprocess.SubprocessError):
                pass
            time.sleep(1.0)
        raise RuntimeError("Cannot find the installed app icon in the guest launcher.")

    def wait_for_app():
        end = time.monotonic() + 30
        while time.monotonic() < end:
            if APP + "/" in foreground():
                return
            time.sleep(.2)
        raise RuntimeError("Launcher did not foreground the installed app.")

    result = {"mode": "key", "bundle": a.bundle, "steps": []}
    require(sh("getprop", "ro.kernel.qemu") == "1" and sh("getprop", "sys.boot_completed") == "1"
            and sh("getprop", "ro.build.version.sdk") in ("33", "36"),
            "Expected a running disposable API 33 or API 36 emulator.")
    home = sh("cmd", "package", "resolve-activity", "--brief", "-a", "android.intent.action.MAIN",
              "-c", "android.intent.category.HOME").splitlines()[-1].split("/")[0]
    require("." in home and APP != home, "Could not identify the guest launcher.")
    action = ["input", "keyevent", "KEYCODE_BACK"]
    try:
        sh("am", "force-stop", APP)  # Baseline only, never after any Back stimulus.
        sh("input", "keyevent", "KEYCODE_HOME")
        sh("logcat", "-c")
        launcher_icon()
        wait_for_app()
        until = time.monotonic() + 60
        while "Loaded packaged app.inlaybundle" not in sh("logcat", "-d", "-s", "SDL/APP:I", "*:S"):
            require(time.monotonic() < until, "The app's packaged bundle did not load.")
            time.sleep(.3)
        require(APP in foreground(), "App did not reach the foreground.")
        pid = sh("pidof", APP)
        tree = inspect("start")
        if a.bundle == "sensor":
            require("Samples received: 0" in tree and "Receive sample" in tree, "Not the fresh Sensor Monitor.")
            tap(tree["Receive sample"])
            require("Samples received: 1" in inspect("received"), "Sensor Monitor did not respond to a tap.")
            resume_label = "Samples received: 1"
        else:
            require("Child before navigation" in tree, "Missing nested navigation fixture.")
            for index, label in enumerate(["Root after navigation", "Hook handled"]):
                sh(*action)
                time.sleep(.6)
                top = foreground()
                result["steps"].append({"expect": label, "foreground": top})
                require(APP in top and label in inspect(str(index)), f"Back did not reach {label}.")
            resume_label = "Hook handled"
        sh(*action)
        until = time.monotonic() + 8
        while home + "/" not in foreground() and time.monotonic() < until:
            time.sleep(.2)
        top = foreground()
        result["steps"].append({"expect": home, "foreground": top})
        require(home + "/" in top, "Unhandled Back did not return to the guest launcher.")
        # Android 12+ moves a root LAUNCHER task to the background rather than finishing it.
        require(sh("pidof", APP) == pid, "Process lost on root Back.")
        launcher_icon()
        wait_for_app()
        require(APP in foreground() and sh("pidof", APP) == pid and resume_label in inspect("resume"),
                "Returning to the launcher task did not preserve its live state.")
        result.update(status="PASS", pid=pid, resumed=resume_label)
    except (RuntimeError, subprocess.SubprocessError, ValueError) as error:
        result.update(status="FAIL", reason=str(error))
    finally:
        try:
            log = sh("logcat", "-d", "-s", "SDL:V", "SDL/APP:V", "ActivityTaskManager:I", "WindowManager:I", "*:S")
            (a.output / "lifecycle.log").write_text(log, encoding="utf-8")
        except (RuntimeError, subprocess.SubprocessError) as exc:
            result.update(status="FAIL", log_error=str(exc))
        (a.output / "result.json").write_text(json.dumps(result, indent=2), encoding="utf-8")
    print(json.dumps(result, indent=2))
    return result["status"] == "PASS"


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--adb", required=True, type=Path)
    p.add_argument("--port", required=True, type=int)
    p.add_argument("--serial", required=True)
    p.add_argument("--bundle", required=True, choices=["sensor", "routing"])
    p.add_argument("--output", required=True, type=Path)
    raise SystemExit(not verify(p.parse_args()))
