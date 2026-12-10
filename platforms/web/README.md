# Export a browser preview (opt-in)

Start with the generated Palette or the [10,000-probe Sensor Monitor](../../examples/sensor-monitor/app.tsx). Both export as static websites with the same TSX release bundle used by the native tools. The sample uses the Inlay C API, Etch WebGPU, SDL input and a supplied font. The host supports the built-in `toggleTheme` action, synchronizes `<Router>` navigation with browser hash history (`window.location.hash`, `hashchange`, and `history.pushState`/`replaceState` via `inlay_surface_set_route_callback`, `inlay_surface_push_deep_link`, and `inlay_surface_replace_deep_link`), and reserves a 1 MiB Wasm stack for document rendering. It does not provide DOM widgets or a JavaScript imitation of the app.

**Inputs:** a native `inlay-dev` executable from this checkout, Emscripten with host Python 3.8+, a wasm32 Etch SDK with working WGSL and its installed notice manifest, the matching SDL3 WebGPU and HarfBuzz packages, and a font file with its matching attribution. Use absolute paths. In an Emscripten-enabled shell:

```sh
/path/to/inlay-dev init /work/Palette
emcmake cmake -S /src/Inlay -B /work/browser-build -G Ninja \
  -DCMAKE_BUILD_TYPE=MinSizeRel \
  -DEtch_DIR=/sdk/etch/lib/cmake/Etch \
  -DSDL3_DIR=/sdk/deps/lib/cmake/SDL3 -Dharfbuzz_DIR=/sdk/deps/lib/cmake/harfbuzz \
  -DINLAY_WEB_APP=/work/Palette -DINLAY_HOST_CLI=/path/to/inlay-dev \
  -DINLAY_WEB_FONT=/fonts/font.ttf -DINLAY_WEB_FONT_LICENSE=/fonts/LICENSE
cmake --build /work/browser-build --target inlay_web_export
python -m http.server 8000 --bind 127.0.0.1 --directory /work/browser-build/platforms/web/site
```

The portable output is **`/work/browser-build/platforms/web/inlay-web.zip`**. Unzip it at the root of a static site, including the licenses directory. The ZIP contains only the bundle, host JS/Wasm, page, loader, and declared notices. Re-exporting identical file bytes with the same tooling reproduces the archive hash. The build's `site/` directory also works for local iteration.

To export Sensor Monitor instead, use `-DINLAY_WEB_APP=/src/Inlay/examples/sensor-monitor` in the configure command and rebuild the same target. Click **Receive sample**, then type `09998` to narrow 10,000 generated probes to one. No external sensors or services are required.

For Palette, open `http://127.0.0.1:8000/` in a browser with WebGPU and WebAssembly JSPI. Type `moss` in the search field: only Moss remains. Click **Clear** to bring back all four colors. Rebuild the target after editing TSX; it invokes the native release bundler again without relinking unchanged Wasm. Keep the complete site directory together, including its notices. Serve Wasm as `application/wasm` over HTTPS or localhost.

To check an export without a GPU, use the same configured app and native CLI. This rebuilds the ZIP, compares the packaged bundle to a fresh one, and checks the shipped runtime and notice files.

```sh
python tests/check_web_export.py /work/browser-build /work/Palette /path/to/inlay-dev
```

For a Palette build, replay its interaction without opening a foreground window using Node 22+ and a local WebGPU/JSPI-enabled Chrome:

```sh
node tests/web_palette.mjs /work/browser-build/platforms/web/site /path/to/chrome /work/proof
```

Add `--embedded` to check that the first frame leaves a host-page draft focused and that clicking into the embedded app still works.

The verifier runs a loopback server at a nested URL, uses a new headless profile and checks the compositor screenshots before typing, after filtering, and after clicking Clear. The report records the actual GPU adapter and WebGPU errors. Evidence for this slice used Emscripten 7.0.3 and Chrome 158 on Windows with NVIDIA hardware.

This is an opt-in build of a hosted app. It does not add a `package --target web` command, a CPU fallback, browser accessibility/IME support, desktop host permissions or offline caching. For other projects, use only capabilities implemented by this browser host.
