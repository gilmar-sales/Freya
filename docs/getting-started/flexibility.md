# Flexibility

Freya exposes configuration and composition points so apps can tune the
deferred stack without forking the renderer.

## What you can customize

| Area | Mechanism |
|------|-----------|
| Window / lighting / shadows | `WindowOptions` / `WindowOptionsBuilder` |
| Post features | `SetEnableShadows` / `SetEnableSsao` / `SetEnableBloom` / `SetEnableFxaa` |
| Auto exposure | `SetAutoExposure` / `SetAutoExposureRange` / `SetAutoExposureSpeeds`, runtime `LightService::SetAutoExposureCompensation` |
| Analytic fog | `SetEnableFog` / `SetFogSettings`, runtime `Renderer::SetFog` / `LightService::SetFogSettings` |
| SPIR-V root | `EngineOptionsBuilder::SetShaderRoot("./Resources/Shaders")` |
| Own shaders in the frame | `Renderer::CreatePass` / `CreateQuery` ([Shader passes](../shaders/shader-passes.md)) |
| Frame graph | `RendererAdvanced::InsertFrameStage` / `ReplaceFrameStage` via `fra::Advanced(*mRenderer)` (`<Freya/Advanced.hpp>`) |
| Custom post shaders | `PostProcessBuilder` + `BindMaterial` (G-buffer albedo.a IDs) |
| Custom G-buffer shaders | `MaterialTechniqueRegistry` + `MaterialBuilder::SetTechniqueId` |
| Textures from memory | `TexturePool::CreateTextureFromMemory` |
| Meshes from memory | `MeshPool::CreateMesh` (optional auto / explicit LODs) |
| Materials | `MaterialBuilder` (AO map, packed MR, unlit, double-sided) |
| Model import | `MeshPool::CreateModelFromFile` (Assimp PBR + auto mesh LODs) |

## Feature flags

```cpp
freya.WithOptions([](fra::EngineOptionsBuilder& o) {
    o.SetShaderRoot("./Resources/Shaders");
    o.SetEnableSsao(true)
     .SetEnableBloom(false)
     .SetShadowQuality(fra::ShadowQuality::High)
     .SetSsaoQuality(fra::SsaoQuality::Medium)
     .SetBloomQuality(fra::BloomQuality::Medium);
});
```

## Auto exposure

`RenderFlags::AutoExposure` (off by default) adapts the image brightness to the
scene. Each frame a compute histogram measures the luminance of the lit scene
(256 bins over `autoExposureMinEv`..`autoExposureMaxEv`, log2 units). A second
compute step averages the bins between the 50th and 95th percentile, so the
darkest and brightest tails do not steer it, and computes the exposure that
maps that average to middle grey (0.18). The exposure moves toward that target
exponentially, with `autoExposureSpeedUp` when brightening and
`autoExposureSpeedDown` when darkening.

The result is a **relative** multiplier applied by the composite before
tonemapping. The manual `exposure` still applies in lighting, so the feature
stacks on top of it. The multiplier is not read back to the CPU.

```cpp
freya.WithOptions([](fra::WindowOptionsBuilder& o) {
    o.SetAutoExposure(true)
     .SetAutoExposureRange(-8.0f, 4.0f)   // histogram range; also clamps the EV
     .SetAutoExposureSpeeds(2.0f, 1.0f)  // up / down, per second
     .SetAutoExposureCompensation(0.0f); // extra EV, see below
});

// At runtime, bias the metered exposure by +0.5 EV:
lights->SetAutoExposureCompensation(lights->GetAutoExposureCompensation() + 0.5f);
```

Notes:

- With the flag off the composite multiplies by 1.0, so the image is unchanged.
- Debug views skip the stage and are not tonemapped, so they never show it.
- Bloom is scaled by the same multiplier after extraction. Its threshold is
  still applied to the unadapted scene (see the residual roadmap).
- Runtime toggle: `Renderer::SetAutoExposure(bool)` (the Freya Settings overlay
  has an "Auto exposure" combo). The pass is always built; while off it only
  resets the multiplier to 1.0 and the adapted state to 0 EV, so re-enabling
  starts neutral. The initial state comes from `WindowOptionsBuilder`.

## Analytic fog

`RenderFlags::Fog` (off by default, `SetEnableFog` / `Renderer::SetFog`) adds
exponential height fog. Density falls off with height:

```
density(y) = density * exp(-heightFalloff * (y - baseHeight))
```

The optical depth along each view ray has a closed form, so the cost is a few
`exp` calls per pixel and no marching. Transmittance `T = exp(-depth)` blends
the surface radiance toward the fog color `color + sun in-scatter * (1 - T)`.
Fog starts at `distanceStart`. Directional lights add forward in-scatter
(Henyey-Greenstein, `g = 0.6`) scaled by `sunInScatter`.

```cpp
freya.WithOptions([](fra::WindowOptionsBuilder& o) {
    o.SetEnableFog(true)
     .SetFogSettings(fra::FogSettings{
         .density       = 0.02f,
         .heightFalloff = 0.1f,
         .baseHeight    = 0.0f,
         .distanceStart = 0.0f,
         .sunInScatter  = 0.25f,
         .color         = { 0.62f, 0.70f, 0.80f },
     });
});

// Runtime tuning (takes effect next frame):
auto fog = lights->GetFogSettings();
fog.density *= 2.0f;
lights->SetFogSettings(fog);
```

Notes:

- Fog is applied to lit radiance before exposure, in the deferred lighting
  pass and in the translucent (WBOIT) accumulation. Sky pixels are skipped, so
  the horizon is not fogged.
- The fog color is not the sky color, so distant silhouettes stay visible
  against the sky. To hide them set `skyFadeStart` / `skyFadeEnd`: between
  those view distances geometry dissolves, after tonemapping, into the sky
  behind it (clear color or procedural). Off by default, window path only.
  It uses the opaque depth, so translucents and particles fade with what is
  behind them. Keep `skyFadeEnd` below `drawDistance`:

  ```cpp
  auto fog         = lights->GetFogSettings();
  fog.skyFadeStart = 250.0f;
  fog.skyFadeEnd   = 600.0f;
  lights->SetFogSettings(fog);
  ```
- Refracted background in glass is already fogged by the opaque pass; only the
  glass surface's own lit term takes fog again, so it is not double-counted.
- Billboards (VFX, UI) are not fogged: their vertex stage does not pass a
  world position yet.
- With the flag off the light header carries `fogEnabled = 0`, and the shaders
  return the input unchanged.
- Runtime toggle: `Renderer::SetFog(bool)` (the Freya Settings overlay has a
  "Fog" combo). Examples enable it at start with `FREYA_FOG=1`.

## Quality presets

Each effect has a `Low` / `Medium` / `High` / `Ultra` / `Off` preset (same
idea as shadows). Presets write the per-effect knobs in `WindowOptions`
(startup via `WindowOptionsBuilder`); individual setters can override
afterward. At runtime prefer `Renderer::Set*Quality` over mutating
`WindowOptions` fields directly — resolution / pass rebuilds are handled
there. `Off` clears the matching `enable*` flag without wiping resolution /
strength knobs.

| API | Controls |
|-----|----------|
| `SetShadowQuality` | Choose a [VSM preset](../application/core.md#shadows) or disable shadows with `Off` |
| `SetSsaoQuality` | resolution divisor (2 on Low/Medium/High, 1 on Ultra), radius, bias, power, intensity |
| `SetBloomQuality` | resolution divisor and number of bloom levels |

Runtime (after build):

```cpp
mRenderer->SetSsaoQuality(fra::SsaoQuality::Ultra);
mRenderer->SetBloomQuality(fra::BloomQuality::High);
mRenderer->SetShadowQuality(fra::ShadowQuality::Off);
```

Changing the bloom preset rebuilds the pyramid. Low starts at quarter
resolution with four levels. Medium and High start at half resolution with
five and six levels respectively. Ultra starts at full resolution with six
levels and wider filter taps. Each level halves both axes down to 1 × 1.
Off uses a black texture in the composite.

The following controls survive preset changes and can be adjusted every
frame through the window's `WindowOptions` without rebuilding the pass.

- `SetBloomThreshold` selects bright areas in linear HDR using a soft knee.
  Set it to zero to include the entire scene.
- `SetBloomExtractScale` scales the filtered highlights before reduction.
- `SetBloomScatter` controls the halo width. Each reconstruction step mixes
  the finer level with the filtered coarser level. Zero keeps only the
  finest level and one gives all the weight to the coarsest level.
- `SetBloomStrength` scales the reconstructed glow added before tone mapping.

The first reduction applies a normalized Karis average to limit isolated
bright pixels. Subsequent reductions use a 13-tap filter. A 9-tap tent
filter reconstructs the pyramid with normalized weights so uniform regions
retain their intensity as the number of levels changes.

Disabling SSAO uses a white AO fallback. Shadow `Off` gates the pass and
clears `castShadows` in the light UBO.

Motion vectors use G-buffer velocity (current VP vs
`prevViewProjection`, plus per-instance previous model matrices). Prefer
`Renderer::BeginSceneInstances` / `UploadSceneInstances` /
`EndSceneInstances` so Freya maintains that history; drawing
without the scene-upload API will not supply correct object motion alone.
The resolve uses Uncharted/Karis anti-ghosting: dilated neighborhood
motion drives history weight, always-on soft depth disocclusion,
motion-tightened YCoCg variance clip (Karis HDR tonemap on High/Ultra),
and a soft current blend when dumping history.

## DI configure hooks

```cpp
.WithExtension<fra::FreyaExtension>([](fra::FreyaExtension& freya) {
    freya.WithOptions([](fra::WindowOptionsBuilder& o) {
        o.SetTitle("My App")
         .SetVSync(true)
         .SetShadowQuality(fra::ShadowQuality::High);
    });
})
```

Present mode, GPU type, and device extensions are chosen inside the engine
from `WindowOptions` (vsync, sample count, quality presets). Vulkan builders
are not part of the public extension API.

## Multiple windows

`AbstractApplication::CreateWindow` opens another Freya window at runtime.
Each window has its own DI scope, `Renderer` and frame loop state. The GPU
device, the assets and the animation cache are shared, so a secondary window
loads nothing a second time.

### What is shared and what is per window

| Shared (one per process or device) | Per window (scoped) |
|------------------------------------|---------------------|
| `Instance`, `PhysicalDevice`, `Device`, `IPlatform` | `Window`, `Surface`, `SwapChain`, `Renderer` |
| `MeshPool`, `TexturePool`, `MaterialPool` | `WindowOptions`, `CommandPool` |
| GPU animation clips and skeletons (see below) | GPU animation instances, bone palettes, readback, timing |
| `ApplicationEvents` (events of all windows) | `EventManager` |
| | `LightService`, `IBLService`, `ShadowPass`, `PickPass`, `IndirectDrawSystem` |

```cpp
auto window = CreateWindow([](fra::WindowOptionsBuilder& o) {
    o.SetTitle("Game View").SetWidth(1280).SetHeight(720);
});
// Mesh ids and clip slots from the main window work here too.
// Close with window->Close().
```

Use `GetMainServiceProvider()` for scoped services belonging to the main
window. Secondary windows use `GetWindowServices(*window)` /
`GetRenderer(*window)`.

### GPU animation

Renderers whose animation settings match (`AnimFlags::QuantizeJoints`,
`gpuAnimClipCapacity`, `gpuAnimBakeBytes`, `gpuAnimSkeletonCapacity`) share
one cache of clips and skeletons. A window configured differently gets a
cache of its own.

- `EnsureClipResident` / `EnsureSkeletonResident` with a key already
  resident is a hit from any window: one upload, one copy in VRAM.
- Residency, LRU, pinning and budget are properties of the cache. Frame
  leases are counted across windows: a clip that one window has staged or in
  flight cannot be evicted by another. A window that staged instances and
  stopped drawing keeps them leased until it uploads again or closes.
- Instances (`UploadInstances`), `SetEnabled`, joint extract, readback and
  timing stay per window. Each window uploads the instances it draws.
- Calls that overwrite content affect every sharing window: `ResetClipCache`,
  `UploadBakes`, `UploadClipSlot`, `UploadSkeleton` (slot 0),
  `UploadBoneMask` and `UploadRestJoints`. Windows that need different rigs
  should use `EnsureSkeletonResident` with distinct keys. After a reset,
  instances that other windows staged read the identity pose until uploaded
  again.
- `RebuildPass` empties the cache only when no other window shares it.
- Cache statistics in `CaptureDebugSnapshot` are cache-wide.

### Events and input

Every window and input event carries `windowId` (`Window::GetId()`).

```cpp
// This window only (unchanged):
GetWindowServices(*window)->GetService<fra::EventManager>();

// All windows, from any scope:
auto events = GetApplicationEvents();
events->Subscribe<fra::KeyPressedEvent>(
    [](const fra::KeyPressedEvent& e) { /* e.windowId */ });
events->SubscribeWindow<fra::MouseMoveEvent>(
    window->GetId(), [](const fra::MouseMoveEvent&) {});
```

See [Events](../application/events.md) for the delivery rules.

### Focus, mouse grab and cursor

- `Window::SetMouseGrab` / `IsMouseGrab` (grab and relative mouse mode) are
  per window. The OS applies them while the window has focus.
- `Window::HasKeyboardFocus` tells which window receives keys. To lock the
  cursor for "the active window", pick the one that returns true.
- The cursor shape (`IPlatform::SetSystemCursor`) is process-wide.

### Frame order

Each iteration of `Run`:

1. `PumpEvents` delivers the events of all windows.
2. Main window: `Update()`.
3. Closed secondary windows are released.
4. Each secondary window, in creation order: `UpdateSecondaryWindow(window)`.

Everything runs on the main thread, and each `Renderer` submits and presents
in its own `EndFrame`.

- A secondary window that draws nothing in its hook acquires and presents
  nothing, so it cannot stall the others.
- Windows with VSync each wait on their own presentation. Turn VSync off on
  secondary windows if two waits per frame lower the frame rate.
- A minimized secondary window is skipped: its hook is not called.
- A minimized main window pauses the application, as before. Events stay
  queued, so windows can still be closed meanwhile.
- After a device loss, `RecreateDevice` rebuilds every open window, whether
  or not it draws. A window minimized at that moment has no renderer
  (`GetRenderer` returns `nullptr`) until it is restored.

### Closing

`window->Close()` closes the native window; the loop then releases its scope
and GPU resources. Store `skr::Arc<fra::Renderer>` (what `GetRenderer`
returns), not a `Renderer&`, if you touch a renderer after its window may
have closed: while you hold the `Arc`, the release waits.

## Frame stages

`Renderer::EndScene` runs an ordered list of `IFrameStage` adapters
(22 stages).

`GpuAnim → Pick → DeferredGeometry → Ssao → LightCull → VirtualShadow → Volumetric → Lighting → Ssr → SurfacePasses → MotionBlur → Translucent → BillboardVfx → ScenePasses → Upscale → AutoExposure → Bloom → Composite → BillboardUi → ModelPreview → ScreenUi → DebugDraw`

```cpp
#include <Freya/Advanced.hpp>

fra::Advanced(*mRenderer).InsertFrameStage("Bloom", cell->MakeStage());
```

Apps may insert stages from a `PostProcess` instance
(`postProcess->MakeStage()`, an instance method — not a static factory)
**or** implement `IFrameStage` themselves. `Execute` / `Rebuild` receive
a public `StageContext` (Vulkan-free): options, extent, frame index,
G-buffer / HDR `GpuImageRef` taps, `DispatchCull` / `ExecuteDraws`, and
opaque `NativeCommandBuffer` / `NativeDevice` (`void*` → cast to Vulkan
in the app). `RendererAdvanced::ReplaceFrameStage` rebuilds the new
stage immediately (same as insert).

`RenderFrameContext` (pass pointers, typed `vk::` fields) remains internal
to Freya.

## Custom lighting fragment

Deferred lighting uses stock `DeferredCompressed/lighting.frag.spv`. Override
the fullscreen lighting fragment globally:

```cpp
auto* lighting =
    serviceProvider->GetService<fra::LightingTechniqueRegistry>().get();
lighting->SetFragment("Cell/lighting_cell.frag.spv");
mRenderer->RebuildSwapChain();
```

The custom SPIR-V must keep the stock descriptor layout (bindings 0–15),
push constant `debugMode`, `lighting.vert`, and additive HDR output.
`Clear()` restores the default. Shadow / pick / OIT / G-buffer stay on stock
shaders unless also customized via `MaterialTechniqueRegistry`.

## Custom post-process shaders

The deferred stack uses one G-buffer pipeline for all opaque draws. User
shaders are post-process (fullscreen) effects that sample those targets via
`PostProcess` + `InsertFrameStage`. Stock SPIR-V is compiled at CMake
time (`glslc`); `SetFragment` also accepts a GLSL source (`.frag`) that
Freya compiles at load time and can hot-reload (see [Shaders](../shaders/shaders.md)).

Put the fragment under `Shaders/<Name>/` (or your own `add_shader_target`)
and insert **before Bloom** so ACES / bloom see the result:

```cpp
#include <Freya/Advanced.hpp>

struct CellPushConstants
{
    float     bands           = 4.0f;
    float     edgeDepthScale  = 80.0f;
    float     edgeNormalScale = 2.0f;
    float     strength        = 1.0f;
    fra::Vec4 edgeColor { 0.02f, 0.02f, 0.04f, 1.0f };
    float     reverseZ   = 0.0f;
    float     shadowLift = 0.22f;
    float     edgeWidth  = 1.0f;
};

auto cell = serviceProvider->GetService<fra::PostProcessBuilder>()
                ->SetName("Cell")
                .SetFragment("Cell/cell.frag.spv")
                .SetInputs({ fra::PostProcessInput::SceneColor,
                             fra::PostProcessInput::Depth,
                             fra::PostProcessInput::Normal })
                .SetPushConstantSize(sizeof(CellPushConstants))
                .Build();

CellPushConstants params {};
params.reverseZ = fra::HasFlag(options->renderFlags,
                                 fra::RenderFlags::ReverseZ)
                      ? 1.0f
                      : 0.0f;
cell->SetPushConstants(params);
cell->BindMaterial(bodyMaterial); // albedo.a material ID; omit = all pixels
fra::Advanced(*mRenderer).InsertFrameStage("Bloom", cell->MakeStage());
```

`SetInputs` order is descriptor binding order (`set = 0`). Vertex defaults
to `DeferredCompressed/composing.vert.spv` (fullscreen triangle). Set 1 is
always G-buffer albedo (binding 0, material ID in `.a`) and a
`PostProcessMaterialMask` UBO (binding 1). `BindMaterial` / `UnbindMaterial`
/ `ClearMaterials` fill that mask (`count == 0` means every pixel). IDs
are 0–255 (G-buffer `albedo.a` is `R8G8B8A8Unorm`; IDs ≥ 256 alias). The
pass writes an HDR ping-pong image and blits back onto the current scene
HDR (OIT composite, else deferred scene color).

Push-constant layouts are app-defined POD matching the fragment shader;
Freya does not ship effect-specific constant structs.

IndustrialPipeLamp is the PBR deferred reference. Cell + edges lives in
`Examples/CellBulbasaur/` (`F4` toggles the effect on the Bulbasaur
materials, not the ground).

## Custom material G-buffer shaders

Opaque draws use stock `DeferredCompressed/gbuffer.frag` (technique 0).
Register alternate fragments that keep the same vertex inputs and G-buffer
attachments, then set the material's technique with `SetTechniqueId`:

```cpp
auto* techniques =
    serviceProvider->GetService<fra::MaterialTechniqueRegistry>().get();
const auto cellTech =
    techniques->Register("CellGBuffer", "Cell/gbuffer_cell.frag.spv");
// Rebuild deferred pipelines after Register (e.g. RebuildSwapChain).

auto mat = fra::MaterialBuilder(materialPool)
               .SetAlbedo(albedoTex)
               .SetTechniqueId(cellTech)
               .Build();
```

Up to `kMaxTechniques` (8) slots. Shadow / pick / OIT stay on stock
shaders; lighting uses `LightingTechniqueRegistry` (default stock). Custom
G-buffer fragments must still write albedo+matID, normal, PBR, emissive HDR,
and velocity. Include `Include/gbuffer.inc` and use `GBufferPackNormal` /
`GBufferPackPbr` (or `GBufferPackPbrCoat`) for locations 1 and 2 (both `vec4`;
pass `mat.optics.x` as the dielectric F0 to honor the material's IOR) and `SampleEmissive` + `kEmissiveIntensity` (1: emissive is shown as authored) for emissive; post
effects reading the normal target must decode it with `GBufferUnpackNormal`.

Stock technique frags under `Shaders/Material/`:

| SPIR-V | Role |
|--------|------|
| `Material/unlit_emissive.frag.spv` | Skip lighting; albedo+emissive → HDR |
| `Material/triplanar.frag.spv` | World-space triplanar albedo/normal |

Stock technique frags under `Shaders/Cell/`:

| SPIR-V | Role |
|--------|------|
| `Cell/gbuffer_cell.frag.spv` | Matte PBR (pairs with cell lighting / post) |
| `Cell/lighting_cell.frag.spv` | Cel-banded deferred lighting override |

Stock post frags under `Shaders/Post/` (and `Cell/`):

| SPIR-V | Inputs | Notes |
|--------|--------|-------|
| `Post/outline.frag.spv` | Scene, Depth, Normal | Depth/normal edges; `BindMaterial` optional |
| `Post/color_grade.frag.spv` | Scene | Contrast / sat / exposure / vignette / lift-gain |
| `Post/underwater.frag.spv` | Scene, Depth | Wave warp + tint + depth fog |
| `Post/heat_haze.frag.spv` | Scene, Depth | Shimmer; mask with `BindMaterial` |
| `Post/glow.frag.spv` | Scene, Depth | Item highlight aura; **requires** `BindMaterial` |
| `Post/mu_item_glow.frag.spv` | Scene, Depth | Mu Online +0…+13 tiers + wave flash; `BindMaterial` |

| `Cell/cell.frag.spv` | Scene, Depth, Normal | Cel bands + edges |

Animated effects (`underwater`, `heat_haze`) expect a `time` field in push
constants — update each frame via `SetPushConstants`.

## Scene color is pre-exposed

Custom shaders that write radiance into the scene color (shader passes,
post-processes ahead of the composite, custom lighting fragments) must scale it
by the frame's exposure, `LightService::GetExposure()`, or `lights.exposure` in
a lighting shader (`PreExpose()` in `Include/exposure.inc`). Custom G-buffer
shaders write emissive unexposed: the lighting draw exposes it. See
[Physical light units](../rendering/physical-units.md).

## Residual roadmap

Not in this release (documented for planning):

- Culled light lists for translucency (WBOIT still range-tests every light)
- HDR / wide color-space swapchain policy
- Event unsubscribe API
- Auto exposure: the bloom threshold runs on the unadapted scene; the adapted
  multiplier only scales bloom after extraction
- Fog: billboard VFX / UI are not fogged (no world position in their vertex
  stage); volumetric (froxel) fog is not in yet, and screen-space reflections
  ([SSR](../rendering/ssr.md)) are not fogged
- SSR: linear screen-space march, not hierarchical Hi-Z; no temporal denoise
  or glossy cone blur
- SSR performance is not measured: no timestamp query helper exists yet

WBOIT translucency supports physical glass: `transmission` / `ior` on
`MaterialBuilder::SetTransmission` / `SetIor` / `SetThickness` / `SetAttenuation` drive screen-space
refraction of the mipped opaque HDR plus IBL in `oit_accum` (see [assets](../content/assets.md)). Non-transmission `AlphaMode::Blend` keeps the weighted
coverage path. Instances use a dedicated MDI cull (`CullMode::Translucent`),
resolve over opaque before Bloom, then Composite tonemaps the combined
HDR scene.

See also [API boundary](api-boundary.md).
