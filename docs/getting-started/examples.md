# Examples

Freya includes example applications demonstrating various engine features.
Shared helpers live in `Examples/Common/` (`FreyaExamplesCommon`).

## IndustrialPipeLamp

Location: `Examples/IndustrialPipeLamp/`

Deferred PBR reference: lamps, animated lights, shadow-caster modes
(0–4), light gizmos (F3), and a secondary window (F10). Quality /
deferred views live in the debug overlay (F1).

The lamps use High bloom with scatter 0.90 and strength 0.55. Hide the
light gizmos with **F3**, then use **F1 → Quality → Bloom** to compare
with Off. Adjust scatter and strength under **Effects**.

Auto exposure starts off. Set `FREYA_AUTO_EXPOSURE=1` to start with it on
(`FreyaExamples::ConfigureAutoExposure`, shared in
`Examples/Common/include/FreyaExamples/AutoExposure.hpp`). At runtime, the
"Auto exposure" combo in the Freya Settings overlay (F1) switches it, and
**F5** / **F6** lower or raise the exposure bias by 0.5 EV.

Fog starts off. Set `FREYA_FOG=1` to start with analytic height fog on
(`FreyaExamples::ConfigureFog`, `Examples/Common/include/FreyaExamples/Fog.hpp`).
The "Fog" combo in the Freya Settings overlay (F1) switches it at runtime.

Screen-space reflections start off. Set `FREYA_SSR=1` to start with them on
(`FreyaExamples::ConfigureSsr`, `Examples/Common/include/FreyaExamples/Ssr.hpp`).
The "Screen-space reflections" combo in the overlay switches them at runtime.
See [Screen-space reflections](../rendering/ssr.md).

```bash
cd build/Examples/IndustrialPipeLamp
./IndustrialPipeLamp
# auto exposure on (bash):
FREYA_AUTO_EXPOSURE=1 ./IndustrialPipeLamp
# fog on (bash):
FREYA_FOG=1 ./IndustrialPipeLamp
# screen-space reflections on (bash):
FREYA_SSR=1 ./IndustrialPipeLamp
```

## SsaoDebug

Location: `Examples/SsaoDebug/`

SSAO debug scene (DamagedHelmet, Dragon, ally_ship). Quality, deferred
views, and SSAO knobs live in the debug overlay (F1).

```bash
cd build/Examples/SsaoDebug
./SsaoDebug
```

## SkinnedFox

Location: `Examples/SkinnedFox/`

Crowd skinned demo: Blend2D locomotion, layers, look/IK, CPU or GPU skin
paths, animation LOD, and `anim_prof` metrics. See
[Animation](../content/animation.md#skinnedfox-example).

```bash
cd build/Examples/SkinnedFox
./SkinnedFox
```

## CellBulbasaur

Location: `Examples/CellBulbasaur/`

Cell + edge post-process, custom G-buffer techniques (cell / triplanar /
unlit), and toggleable posts (`outline`, `color_grade`, `underwater`,
`heat_haze`, `glow`). World-space `HealthBar` / `Text` nameplates demo
`BillboardAlign::Screen` (Cell) vs `Cylindrical` (PBR). Hotkeys: `F4`–`F11`.
Ground uses a tiled albedo for triplanar (`F10`). Bloom stays available
from options.

```bash
cd build/Examples/CellBulbasaur
./CellBulbasaur
```

## GameUiShowcase

Location: `Examples/GameUiShowcase/`

Native Freya screen UI (not ImGui): HUD with player portrait (static
`CaptureSnapshot` from the paper-doll) beside HP, ability bar (**1–6**,
radial cooldown + tooltip), plus **F1** inventory with a deferred
skinned paper-doll (`UiModelPreview`, LMB orbit / auto-rotate, six equip
slots + bag DnD, **Tirar foto**), **F2** dialogue, **F3** chat, and the
**F4** showcase hub — a floating window with Basics / Inputs / Layout /
Windows / Game tabs covering every widget (buttons, checkboxes, sliders,
radio, toggle, spinbox, combobox, color edit, search, text input,
rows/margins/center/stacks, switcher, wizard, drawers, paginate, file
dialog, lists, grids, drag-drop, tooltips, popups, toasts, badges).
**Esc** closes the active panel. FlyCam respects `WantCaptureMouse`.
Fox.glb is copied from SkinnedFox; font is Noto Sans under
`Resources/Fonts/`.

```bash
cd build/Examples/GameUiShowcase
./GameUiShowcase
```

## BillboardShowcase

Location: `Examples/BillboardShowcase/`

Billboard types row (screen, cylindrical, spherical, fixed-axis, planar,
screen-size, velocity-stretch, soft-particle) plus player/enemy nameplates
with HP bars and animated damage numbers. Shares the Noto Sans font from
`GameUiShowcase/Resources/Fonts/` (copied at configure time).

```bash
cd build/Examples/BillboardShowcase
./BillboardShowcase
```

## ParticleShowcase

Location: `Examples/ParticleShowcase/`

`ParticleEmitter` / `RibbonEmitter` features: campfire, magic portal,
fountain, sparkle ring (flipbook atlas), one-shot `Burst()` on **Space**,
ribbon trails, grinder sparks, bullet traces, and velocity-stretched rain.

```bash
cd build/Examples/ParticleShowcase
./ParticleShowcase
```

## ChurchShowcase

Location: `Examples/ChurchShowcase/`

Gothic nave demonstrating opaque / transparent shadow interaction:
directional sun, pillar shadow bars, stained-glass windows (WBOIT), candle
point-lights, and an altar spot light. Hotkeys: `F3` light gizmos,
`1` sun / `2` altar / `3` all.

```bash
cd build/Examples/ChurchShowcase
./ChurchShowcase
```

## TranslucencyShowcase

Location: `Examples/TranslucencyShowcase/`

Box meshes drawn as translucent scene instances
(`SceneInstanceFlags::Translucent`), for checking how transparent geometry
is composed.

```bash
cd build/Examples/TranslucencyShowcase
./TranslucencyShowcase
```

## LightStressShowcase

Location: `Examples/LightStressShowcase/`

The animated point-light grid defaults to 16×16. Set `FREYA_STRESS_GRID=8`
for 64 lights and `FREYA_STRESS_SHADOWS=1` to start with shadows enabled.
**Space** toggles animation. Timing captures freeze the lights unless
`FREYA_STRESS_MOTION=1` selects a fixed 1/60 second step. Use
`FREYA_BENCH_SHADOWS` to override the preset during a
[GPU timing capture](../application/core.md#choosing-a-shadow-preset). The same override
works with SponzaShowcase and SkinnedFox.

```bash
cd build/Examples/LightStressShowcase
./LightStressShowcase
```

## LodShowcase

Location: `Examples/LodShowcase/`

Interactive mesh LOD inspector. Objects: the textured `ally_ship` model, a
procedural torus knot and rock, and the rock split into two meshes to expose
cracks between them.

- **Selection** (applies immediately): `meshLodPixelRef`, `meshLodStep`, GPU
  automatic selection or a forced level, and LOD0 to LOD3 side by side.
- **Generation** (press the rebuild button): LOD ratios, `targetError`,
  `uvWeight` and `normalWeight`.
- **Simplifier** (rebuilds immediately): the engine's builder (`Permissive`,
  `Prune` and `RegularizeLight`), the same simplifier with only the chosen
  flags, or
  meshoptimizer's `Permissive`, `Prune`, both, or `simplifySloppy`, which
  ignores attributes and topology. `PreserveFolds`, `ErrorClamped` and
  `RegularizeLight` can be added to every mode but the engine's and `Sloppy`.
- **Lock borders between meshes**: keeps the vertices the two halves of the
  split rock share, as model imports do; untick it to see the cracks.
- **Camera**: free flight by default (right mouse to look, WASD, Space/Q up,
  Ctrl/E down). Untick it for orbit sliders, pan towards the screen edge and
  auto rotate / zoom.
- **View**: wireframe coloured by level, and shadows (casters pick a
  level by their size in shadow texels; the forced columns hold one level).

In automatic mode the level shown on screen is estimated on the CPU with the
same formula as `CullFrustum.comp`. Each rebuild leaves the previous geometry
in `MeshPool`'s buffers, which only grow until the application exits.

```bash
cd build/Examples/LodShowcase
./LodShowcase
```

## PbrShowcase

Location: `Examples/PbrShowcase/`

One scene per PBR situation (white furnace, IBL orientation, specular
highlights, metal / roughness, clearcoat, normal maps, emissive, transmission,
area light), with fixed cameras for before / after comparisons. `daylight` and
`lamp` are scenes in [physical light units](../rendering/physical-units.md).

```sh
cd build/Examples/PbrShowcase
./PbrShowcase --list
./PbrShowcase furnace              # interactive
./PbrShowcase furnace furnace.ppm  # hidden window, one capture
```

`capture.py` renders every scene and compares two sets (needs Pillow). The
scenes and the model survey behind them are described in
[Open PBR test models](../content/pbr-modelos-abertos.md).

## Creating a new example

1. Add `Examples/<Name>/Main.cpp` and an `Examples/<Name>/Resources/`
   directory as needed. `Resources/` is mandatory when the example loads
   shaders, textures, models, or fonts: `add_freya_example` copies it into
   the example binary directory at configure time
   (`file(COPY Resources DESTINATION <bindir>)`), alongside the compiled
   shaders (`Resources/Shaders/`) and the selected IBL environment
   (`Resources/Environments/`, unless `IBL none`).
2. Add a short `CMakeLists.txt`:

```cmake
add_freya_example(MyExample SOURCES Main.cpp)
# optional: IBL studio|outdoor|both|none  (default: studio)
```

3. Register it in [Examples/CMakeLists.txt](../../Examples/CMakeLists.txt) with
   `add_subdirectory(MyExample)`.

Reuse helpers from `FreyaExamples::`:

- `FlyCam` — RMB look + WASD (options for flatten / look-gated move)
- `CreateGroundPlane` — procedural ground quad
- `FindClipContaining` — animation clip name search
- `CycleQuality` / `QualityName` — Low→…→Off quality enums
- `DebugOverlay` — panels built on the engine UI (`fra::UiContext`; Frame
  Stats and Freya Settings windows: quality, rendering, post-processing,
  CPU + per-stage GPU ms via Vulkan timestamps). Toggle with F1; scales with
  resolution like the game UI; needs
  `Resources/Fonts/NotoSans-Regular.ttf` (copied by `add_freya_example()`).
- `ConfigureLogging` — console + `*.log` file sink (`FREYA_LOG_FILE`,
  `FREYA_LOG_CONSOLE=0`)

## Debug overlay

The examples enable `FreyaExamples::DebugOverlay` on startup. It draws two
windows, both hidden together with F1:

**Frame Stats** (top-right, read-only):

- **Timing** — CPU frame/update ms, and GPU ms per `IFrameStage` from
  `Renderer::PollFrameGpuTiming` (Vulkan timestamps on desktop). This is **not**
  Mali HWCPipe (`PTILES` / late-ZS); those counters are Arm-only.
- **Frame** — render resolution, frame index / frames in flight.

**Freya Settings** (top-left):

- **Quality** — Shadow / SSAO / Bloom presets, FXAA and VSync. Expand
  **Shadow cache** for the page budget, allocation failures, dirty pages,
  local views, LOD bias and draw counts.
- **Rendering** — draw distance, ambient intensity, and (when a `LightService`
  is passed) exposure and IBL intensity.
- **Post-processing** — bloom threshold / extract scale / scatter / strength, and motion
  blur (toggle, shutter, max pixels). Toggling motion blur schedules a swapchain
  rebuild, since its pass is built in the stage's `Rebuild`.
- **Animation** — Animation LOD toggle (`AnimFlags::Lod`). Only apps that
  schedule skinning with the `fra::*AnimLod*` helpers react to it (SkinnedFox).
- **Lights** — mute each light type (`LightService::SetLightTypeFlags`).
- **Debug views** — deferred G-buffer / SSAO / shadows / emissive
  (`DeferredDebugView`; the Emissive view copies the emissive RT before
  lighting, and every debug view clears it so emissive is not added on top),
  debug draw, SSAO knobs. Views skip work they do not show: only Lit and
  Shadows run the virtual shadow map and light culling, only Lit and the SSAO
  views run SSAO, and bloom / motion blur are off while a debug view is active.
- **GPU Cull** — cull frame dump and AABB wireframe.

Settings that only apply at startup (ReverseZ, depth precision, shadow
map sizes, quantized joints) are not exposed in the overlay.

The overlay records into the renderer's shared UI draw queue on top of the
scene (no offscreen viewport target needed). FlyCam ignores mouse look while
the overlay wants mouse capture; WASD stays available.

## Running Examples

To build and run examples:

```bash
# Build from project root
cmake -B build -S . -G Ninja -DFREYA_BUILD_EXAMPLES=ON
cmake --build build

# Run an example (cwd must be the binary directory)
cd build/Examples/SkinnedFox && ./SkinnedFox
```

## OceanShowcase

Location: `Examples/OceanShowcase/`

An endless sea built with [shader passes](../shaders/shader-passes.md) and a compute
query: surface, underwater view with a waterline, and boats that float on the
wave heights read back from the GPU without water inside their hulls.

```bash
cd build/Examples/OceanShowcase
./OceanShowcase
```

RMB and WASD fly, Space/Ctrl go up and down. Hold Shift to fly 8x faster, use
the mouse wheel to set the speed and `R` to return to the boats. The arrows
drive the first boat, `C` toggles the round horizon, `H` the hull exclusion and
`1`/`2` switch between calm and rough sea.
