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

## Live Wireless / USB Hot Reload (Debug)

```sh
adb reverse tcp:8787 tcp:8787
inlay-dev serve my-app --host 127.0.0.1 --port 8787 --transpile
```

When running in Debug mode with `INLAY_HMR_URL` (or default `http://127.0.0.1:8787`), the host polls `/manifest.json` and hot-reloads `/bundle.inlaybundle` via `inlay_surface_load_bundle`, preserving live `useState` state across edits.
