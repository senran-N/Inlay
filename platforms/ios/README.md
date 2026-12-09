# Inlay + Etch iOS / iPadOS Host Template

This directory builds a native iOS/iPadOS `.app` bundle powered by **Etch** (Metal + CoreText + VoiceOver + UIKit haptics/keyboard observer) and **Inlay** (QuickJS-NG interpreter with zero JIT + native `WKWebView` portal + `.inlaybundle` asset loading).

## Prerequisites (macOS with Xcode 15+)

- Xcode 15+ (iOS 15.0+ deployment target, Metal 2.1+)
- CMake 3.24+ and Ninja (or Xcode generator)
- SDL3 (3.4.20+) and HarfBuzz source trees or iOS static frameworks

## Unsigned Sensor Monitor build check

The `Unsigned iOS Simulator preview` workflow builds the macOS authoring CLI first, bundles Sensor Monitor, and inspects the arm64 iOS 15.0 simulator app. Its ZIP is an unsigned build artifact for inspection, not a device IPA or proof of a simulator launch. The workflow pins its Etch, SDL and HarfBuzz checkouts. On a Mac with Xcode, CMake, Ninja and Python 3, run this from the directory containing the four sibling checkouts named `Inlay`, `Etch`, `SDL`, and `HarfBuzz`:

```sh
bash Inlay/platforms/ios/build-simulator-preview.sh "$PWD/ios-preview"
```

Use a new output directory. The command checks the executable platform and minimum OS, app metadata, compiled launch screen, and exact embedded bundle before writing the ZIP.

## Build for iOS Simulator (arm64)

```sh
# 1. Optional: package your TSX app into a pre-transpiled mobile bundle
inlay-dev bundle my-app -o app.inlaybundle --transpile

# 2. Configure with CMake (Xcode generator recommended for device signing & Simulator)
cmake -S platforms/ios -B build-ios-sim -G Xcode \
  -DCMAKE_SYSTEM_NAME=iOS \
  -DCMAKE_OSX_SYSROOT=iphonesimulator \
  -DCMAKE_OSX_ARCHITECTURES=arm64 \
  -DCMAKE_OSX_DEPLOYMENT_TARGET=15.0 \
  -DINLAY_SDL3_SRC_DIR=/path/to/SDL3 \
  -DINLAY_HARFBUZZ_SRC_DIR=/path/to/harfbuzz \
  -DINLAY_IOS_APP_BUNDLE_FILE="$PWD/app.inlaybundle"

# 3. Build for iOS Simulator
cmake --build build-ios-sim --config Release -- -sdk iphonesimulator CODE_SIGNING_ALLOWED=NO
```

## Build for Physical iPhone / iPad (arm64)

```sh
cmake -S platforms/ios -B build-ios-device -G Xcode \
  -DCMAKE_SYSTEM_NAME=iOS \
  -DCMAKE_OSX_SYSROOT=iphoneos \
  -DCMAKE_OSX_ARCHITECTURES=arm64 \
  -DCMAKE_OSX_DEPLOYMENT_TARGET=15.0 \
  -DINLAY_SDL3_SRC_DIR=/path/to/SDL3 \
  -DINLAY_HARFBUZZ_SRC_DIR=/path/to/harfbuzz \
  -DINLAY_IOS_BUNDLE_ID=com.example.inlaymobile

open build-ios-device/InlayMobileIOS.xcodeproj
```

## Features Wired Automatically

- **120Hz ProMotion**: `CADisableMinimumFrameDurationOnPhone` enabled in `Info.plist.in` paired with event-driven `SDL_AppIterate` redraw gating.
- **Background Metal Safety**: `SDL_EVENT_WILL_ENTER_BACKGROUND` / `DID_ENTER_BACKGROUND` / `LOW_MEMORY` halt GPU submissions, trim Etch offscreen targets, and run QuickJS GC + image LRU eviction.
- **Safe Area & Dynamic Keyboard**: `SDL_GetWindowSafeArea` + `UIKeyboardWillChangeFrameNotification` drive `<SafeArea>`, `pt-safe`/`pb-safe`, and `pb-keyboard` with zero JS ticks.
- **Native VoiceOver & Haptics**: `etch_a11y_ios.cpp` (`UIAccessibilityElement`) and `etch_mobile_ios.cpp` (`UIImpactFeedbackGenerator` / `UISelectionFeedbackGenerator`).
- **Native WKWebView Portal**: `inlay_portal_ios.mm` (`INLAY_ENABLE_PORTAL_IOS=ON`).
