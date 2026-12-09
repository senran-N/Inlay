# Inlay + Etch Android Host Template

This directory builds a native Android APK powered by **Etch** (Vulkan 1.0+ / SDL3 GPU / Android `ASystemFontIterator` / TalkBack `AccessibilityNodeProvider` / IME `WindowInsets` / Haptics) and **Inlay** (QuickJS-NG TSX runtime / `.inlaybundle` asset loader / `android.webkit.WebView` underlay portal).

## Prerequisites

- Android SDK (`compileSdk 35`, `minSdk 24`) & Android NDK `29.0.14206865`
- JDK 17+ and Gradle 8.14+
- SDL3 (3.4.20+) and HarfBuzz sources or prebuilt per-ABI installs

## Build a Debug APK

```sh
# 1. Optional: pack a TSX project into app/src/main/assets/app.inlaybundle
inlay-dev bundle my-app -o platforms/android/app/src/main/assets/app.inlaybundle --transpile

# 2. Build APK (arm64-v8a + x86_64)
gradle -p platforms/android assembleDebug \
  -PinlaySdl3SrcDir=/path/to/SDL3 \
  -PinlayHarfbuzzSrcDir=/path/to/harfbuzz

# 3. Install and launch on an emulator or device
adb install -r platforms/android/app/build/outputs/apk/debug/app-debug.apk
adb shell am start -n org.inlay.mobile/.InlayMobileActivity
```

## Debug Dev-Server Bundle Pull

```sh
adb reverse tcp:8787 tcp:8787
inlay-dev serve my-app --host 127.0.0.1 --port 8787 --transpile
```

In Debug builds, `platforms/shared/mobile_host.cpp` checks `INLAY_DEV_SERVER_URL` (for example `http://127.0.0.1:8787/app.inlaybundle`) at startup and loads the latest bundle via `inlay_surface_load_bundle`, falling back to the packaged `app.inlaybundle` APK asset if unset or unreachable. For continuous in-session reload, custom hosts can also poll `inlay-dev serve`'s `/manifest.json` and fetch `/bundle.inlaybundle` between frames.

## Activity recreation

Android may recreate the Activity during startup or while the app is in use, for example when the system font size changes. The host starts a new SDL surface and loads the packaged app again. Component state such as a `useState` counter starts fresh; persist data the user expects to keep. This is not a process-restart or saved-session guarantee.

To verify the lifecycle on a **disposable x86_64 emulator**, build the template with `examples/sensor-monitor` as its bundle and install it. Point the test at a dedicated local adb server, not a personal device:

```sh
python platforms/android/tests/recreate_smoke.py --adb /path/to/adb \
  --port 15079 --serial emulator-5586 --output /tmp/inlay-recreate-new
```

The test taps the real counter, changes the guest font scale, verifies that the Activity returns in the same process and responds again, then restores the guest setting. It does not relaunch the app after changing the scale.

## Android Back

The host first lets Etch and the Inlay surface handle Back. A nested `NavigationStack`, an open overlay or an app's `useBackHandler` can consume it. A handler returning `false` declines. If nobody consumes Back, the Android host requests the system's default action instead of forcing the app to quit. On Android 12 or newer, pressing Back at the root of a task started by the launcher normally backgrounds the task; reopening its icon can resume the same live state. This is not persistent state after process death. A shell-launched Activity need not have launcher-task behavior.

Portal web history is an app choice: use its reported `canGoBack` and request its `navAction` from the app's Back handler when appropriate. The host doesn't navigate an unrelated WebView.

To check on a disposable API 36 emulator with a conventional launcher, package `examples/sensor-monitor` and install the APK, then run:

```sh
python platforms/android/tests/back_smoke.py --adb /path/to/adb --port 15079 \
  --serial emulator-5586 --bundle sensor --output /tmp/back-sensor
```

Repeat with `platforms/android/tests/fixtures/back-routing` as the packaged project and `--bundle routing`. The test opens the installed icon, sends Android Back to the live app and checks its UI after reopening the same task. The routing fixture requires exactly one owner for each Back: the child screen, the app hook, then Android.
