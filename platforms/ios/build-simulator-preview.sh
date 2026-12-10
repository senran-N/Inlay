#!/usr/bin/env bash
# Expected siblings in the working directory: Inlay, Etch, SDL, HarfBuzz.
set -euo pipefail
out=${1:?Usage: bash Inlay/platforms/ios/build-simulator-preview.sh NEW_BUILD_DIR}
if [[ $(uname -s) != Darwin ]]; then echo "Requires macOS with Xcode and the iOS Simulator SDK" >&2; exit 2; fi
[[ -d Inlay/platforms/ios && -d Etch && -d SDL && -d HarfBuzz ]]
mkdir "$out"
out=$(cd "$out" && pwd)
xcodebuild -version
sdk=$(xcrun --sdk iphonesimulator --show-sdk-path)
xcrun --sdk iphonesimulator --show-sdk-version
for repo in Inlay Etch SDL HarfBuzz; do printf '%s %s\n' "$repo" "$(git -C "$repo" rev-parse HEAD)"; done

sim=(-DCMAKE_SYSTEM_NAME=iOS "-DCMAKE_OSX_SYSROOT=$sdk" -DCMAKE_OSX_ARCHITECTURES=arm64 -DCMAKE_OSX_DEPLOYMENT_TARGET=15.0)
for mode in host simulator; do
    prefix="$out/deps-$mode"
    common=(-G Ninja -DCMAKE_BUILD_TYPE=Release "-DCMAKE_INSTALL_PREFIX=$prefix" -DCMAKE_INSTALL_INCLUDEDIR=include -DCMAKE_INSTALL_LIBDIR=lib)
    if [[ $mode == simulator ]]; then common+=("${sim[@]}"); fi
    cmake -S SDL -B "$out/sdl-$mode" "${common[@]}" -DSDL_STATIC=ON -DSDL_SHARED=OFF -DSDL_TESTS=OFF -DSDL_TEST_LIBRARY=OFF -DSDL_EXAMPLES=OFF
    cmake --build "$out/sdl-$mode" --target install --parallel 3
    cmake -S HarfBuzz -B "$out/hb-$mode" "${common[@]}" -DBUILD_SHARED_LIBS=OFF -DHB_HAVE_FREETYPE=OFF -DHB_HAVE_GLIB=OFF -DHB_HAVE_ICU=OFF -DHB_HAVE_GRAPHITE2=OFF -DHB_BUILD_SUBSET=OFF -DHB_BUILD_UTILS=OFF
    cmake --build "$out/hb-$mode" --target install --parallel 3
done
cmake -S Inlay -B "$out/host" -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_DISABLE_FIND_PACKAGE_Etch=ON \
    "-DCMAKE_PREFIX_PATH=$out/deps-host" -DINLAY_BUILD_TOOLS=ON -DINLAY_BUILD_TESTS=OFF -DINLAY_BUILD_EXAMPLES=OFF \
    -DETCH_BUILD_TESTS=OFF -DETCH_BUILD_EXAMPLES=OFF -DETCH_COMPILE_SHADERS=OFF
cmake --build "$out/host" --target inlay_dev --parallel 3
bundle="$out/sensor-monitor.inlaybundle"
"$out/host/inlay-dev" bundle Inlay/examples/sensor-monitor --transpile -o "$bundle"

cmake -S Inlay/platforms/ios -B "$out/simulator" -G Xcode "${sim[@]}" -DCMAKE_DISABLE_FIND_PACKAGE_Etch=ON \
    "-DCMAKE_PREFIX_PATH=$out/deps-simulator" "-DINLAY_IOS_APP_BUNDLE_FILE=$bundle" \
    -DCMAKE_XCODE_ATTRIBUTE_CODE_SIGNING_ALLOWED=NO -DCMAKE_XCODE_ATTRIBUTE_CODE_SIGNING_REQUIRED=NO \
    -DCMAKE_EXE_LINKER_FLAGS=-Wl,-no_adhoc_codesign
cmake --build "$out/simulator" --config Release --target InlayMobile --parallel 3
app=$(find "$out/simulator" -type d -name InlayMobile.app -prune -print)
[[ -d $app ]] || { echo "Expected one built InlayMobile.app" >&2; exit 1; }
python3 Inlay/tests/check_ios_simulator.py "$app" "$bundle"
ditto -c -k --keepParent "$app" "$out/InlayMobile-iphonesimulator.zip"
