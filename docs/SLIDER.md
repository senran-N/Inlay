# Custom slider parts

`Slider` keeps native pointer capture, keyboard adjustment, two-thumb ranges, accessibility values and `onChangeEnd`. Style its parts directly without replacing those behaviors.

```tsx
<Slider
  id="gain"
  ariaLabel="Gain"
  value={gain}
  min={0}
  max={100}
  step={1}
  onChange={setGain}
  trackColor="#31465a"
  fillColor="#2d6cdf"
  hoverFillColor="#4d7fe0"
  activeFillColor="#2f9a68"
  thumbColor="#ffd166"
  hoverThumbColor="#ffb347"
  activeThumbColor="#ef476f"
  thumbBorderColor="#102030"
  thumbBorderWidth={2}
  trackHeight={12}
  trackRadius={2}
  thumbSize={28}
  thumbRadius={5}
  focusRingColor="#62d6ff"
/>
```

| Prop | Effect | Range |
| --- | --- | --- |
| `trackColor` | Rail behind the selected interval. | CSS color |
| `fillColor` | Selected interval in single and range sliders. `color` is the fallback. | CSS color |
| `hoverFillColor` | Selected interval while hovered. | CSS color |
| `activeFillColor` | Selected interval while pressed or dragged. | CSS color |
| `thumbColor` | Thumb fill. | CSS color |
| `hoverThumbColor` | Thumb fill while hovered. | CSS color |
| `activeThumbColor` | Thumb fill while pressed or dragged. | CSS color |
| `thumbBorderColor` | Thumb outline. | CSS color |
| `thumbBorderWidth` | Thumb outline width. Zero removes it. | 0 to 16 px |
| `trackHeight` | Rail thickness. | 2 to 64 px |
| `trackRadius` | Rail corner radius. Zero gives square ends; values above half the thickness clamp to a capsule. | 0 to 64 px |
| `thumbSize` | Thumb diameter before its interactive hover scale. | 4 to 64 px |
| `thumbRadius` | Thumb corner radius. Zero gives a square; values above half the size clamp to a circle. | 0 to 64 px |
| `focusRingColor` | Ring shown around the focused thumb. | CSS color |

Omitting a prop keeps the theme default. Colors resolve in the active light or dark theme. The focus ring follows a custom thumb radius. Range hit targets remain at least 24 logical pixels even when the visible thumb is smaller.

Native fields live on `EtchSliderDesc` and `SliderDesc`. C and C++ consumers rebuilding against this checkout receive the appended style fields; no runtime behavior changes unless a field differs from `etch_slider_desc_default()`.