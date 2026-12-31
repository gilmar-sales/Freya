# Core

The core module contains fundamental engine components.

## AbstractApplication

Base class for all Freya applications. Inherits from `skr::IApplication` and provides the main application loop.

```cpp
class MyApp final : public fra::AbstractApplication
{
    void Update() override; // only pure virtual; StartUp/ShutDown default to no-ops
};
```

### Lifecycle Methods

- `StartUp()` - Called once before the main loop begins (default: no-op)
- `Update()` - Called every frame (pure virtual, must be implemented)
- `ShutDown()` - Called once after the main loop ends (default: no-op)
- `Run()` - Starts the main application loop

### Protected Members

| Member | Type | Description |
|--------|------|-------------|
| `mWindow` | `skr::Arc<Window>` | Main window |
| `mRenderer` | `skr::Arc<Renderer>` | Main window renderer |
| `mEventManager` | `skr::Arc<EventManager>` | Main window event manager |
| `mDeltaTime` | `float` | Time since last frame (seconds) |
| `mMainScope` | `skr::Arc<skr::ServiceScope>` | Skirnir scope for the main window |

### Multi-window

Each window is a Skirnir **service scope**. Shared across windows (singletons):
`IPlatform`, `Instance`, `Device`, `MeshPool`, `TexturePool`, `MaterialPool`.
Per window (scoped): `Window`, `Surface`, `SwapChain`, `CommandPool`,
`Renderer`, `LightService`, `IndirectDrawSystem`, shadows / pick / IBL.

```cpp
// Resolve scoped services from the main window scope (not the root provider).
auto lights = GetMainServiceProvider()->GetService<fra::LightService>();

// F10-style secondary view with its own camera / lights, shared meshes.
auto game = CreateWindow([](fra::WindowOptionsBuilder& o) {
    o.SetTitle("Game").SetWidth(1280).SetHeight(720).SetFullscreen(false);
});

void UpdateSecondaryWindow(const skr::Arc<fra::Window>& window) override
{
    auto renderer = GetRenderer(*window);
    auto lights = GetWindowServices(*window)->GetService<fra::LightService>();
    // ... upload instances using the shared MeshPool, then EndFrame()
}

// Close with the window itself — the app loop tears down its scope.
game->Close();
```

`Run()` pumps platform events once per frame, updates the main window, then
each live secondary window. `Window::Close()` (or the OS close button)
destroys the native window immediately; the next frame drops the window
scope.

**Bootstrap:** resolve `Device` / `PhysicalDevice` for the first time from a
window scope (AbstractApplication does this). Do not resolve them from the
root provider — `DeviceBuilder` needs a `Surface`.

## Renderer

Main rendering coordinator. Handles frame management, swap chain, and an
ordered list of `IFrameStage` adapters that drive the deferred stack.

```cpp
mRenderer->BeginFrame();
// Camera::Apply / lights → Scene::Upload
mRenderer->EndFrame(); // EndScene + Present
```

## Scene (retained GPU proxy)

`fra::Scene` is the app-facing retained instance list. Prefer it over raw
Begin/Upload/End (Advanced / ECS). Instances store packed world-space
`SceneTransform` (position, scale, rotation); the GPU expands TRS→`mat4`
before cull.

```cpp
fra::Scene::Instance ground {};
ground.mesh     = groundMesh;
ground.material = groundMat;
ground.mobility = fra::Mobility::Static; // do not SetTransform every frame
scene.Add(ground);

fra::Scene::Instance actor {};
actor.mesh     = mesh;
actor.material = mat;
actor.mobility = fra::Mobility::Dynamic; // default
auto id = scene.Add(actor);

// Per frame: mutate dynamics, then Upload (dirty-aware).
scene.SetTransform(id, model); // mat4 or SceneTransform
scene.Upload(*renderer);
```

| State | What `Upload` does |
|-------|--------------------|
| Unchanged | FiF slot commit only (skip rebuild / skip Copy if slot current) |
| Transforms / bones / flags | Begin/Reserve/Upload/End with packed TRS |
| Add / Remove / Clear | Full rebuild + sort by `entityId` |

Draw submission remains GPU-driven (ExpandTransforms → compute cull → MDI).
`Mobility` is a contract hint: static props should stay off the per-frame
`SetTransform`/`Get` path so the scene can stay clean.

For ECS parallel packing without a retained list:

```cpp
renderer->BeginSceneInstances();
renderer->ReserveSceneInstances(expectedCount);
// any threads:
renderer->UploadSceneInstances(chunkSpan); // cumulative, thread-safe
// coordinator: join/wait for every worker before finalizing
renderer->EndSceneInstances();
```

`Begin`/`Reserve`/`End` run on the coordinator. `End` is not a worker join;
late uploads are a contract violation. The same join requirement applies to
light and bone upload windows.

Geometry that never moves can skip the per-frame upload altogether with a
static batch (`renderer->CreateStaticInstances(...)`, see
[assets.md](../content/assets.md#static-batches)). It stays on the GPU until changed.

## Frame path
### Frame stages

Default order:

`GpuAnim → Pick → DeferredGeometry → Ssao → LightCull → VirtualShadow → Volumetric → Lighting → Ssr → MotionBlur → Translucent → BillboardVfx → Upscale → AutoExposure → Bloom → Composite → BillboardUi → ModelPreview → ScreenUi → DebugDraw`

```cpp
#include <Freya/Advanced.hpp>

fra::Advanced(*mRenderer).InsertFrameStage("Bloom", cell->MakeStage());
```

`InsertFrameStage(beforeName, stage)` / `ReplaceFrameStage(name, stage)`
live on `fra::RendererAdvanced` (via `fra::Advanced(renderer)`), not on
`Renderer`.

See [Flexibility](../getting-started/flexibility.md).

### Frames in flight

Calls that rebuild or destroy what the frame uses (`SetVSync`,
`SetWindowFlags`, `RebuildSwapChain`, the quality and upscaler setters, output
targets, frame stages, removing passes and queries) can be made at any time:
between `BeginFrame` and `Present` they take effect in the next `BeginFrame`.
A frame that was begun and never presented is dropped by the next one.

### Key Methods

| Method | Description |
|--------|-------------|
| `BeginFrame()` | Start a new frame |
| `EndScene()` | Run frame stages |
| `Present()` | Submit the command buffer and present |
| `EndFrame()` | `EndScene()` + `Present()` |
| `RebuildSwapChain()` | Recreate swap chain (e.g., on resize) |
| `SetVSync(bool)` / `SetWindowFlags(WindowFlags)` | Enable/disable vertical sync / set presentation flags |
| `SetDrawDistance(float)` | Set render distance |
| `Begin/Reserve/Upload/EndSceneInstances` | Cumulative TRS upload (prefer `Scene::Upload`) |
| `Begin/Reserve/Upload/EndBoneMatrixUploads` | Cumulative CPU bone palette upload |
| `GetCurrentFrameIndex()` | Get current frame index |
| `GetFrameCount()` | Get the frames in flight |
| `CalculateProjectionMatrix(float near, float far)` | Calculate projection matrix |
| `ClearProjections()` | Clear all projection matrices |
| `GetBillboardDraw()` | CPU billboard queue for the frame |
| `GetUiDraw()` / `GetUiContext()` | Screen-space game UI ([ui.md](ui.md)) |

Frame-graph customization (`InsertFrameStage` / `ReplaceFrameStage`) and GPU
skinning (`Advanced(renderer).GpuAnimation()`) live on `fra::RendererAdvanced`
via `fra::Advanced(renderer)` (`<Freya/Advanced.hpp>`). Scene drawing goes
through `Scene::Upload` or `Begin/Upload/EndSceneInstances`.

Apps that do not customize the frame graph can keep calling `EndFrame()`.

## BillboardDraw

Per-frame queue of camera-facing quads (`Renderer::GetBillboardDraw()`).
Cleared each `BeginFrame`. Use `Quad` / `Quads` for raw instances, or
helpers:

| Helper | Notes |
|--------|-------|
| `Quads(span)` | Batch append under one lock (used by `ParticleEmitter`) |
| `ConnectedQuad` / `ConnectedQuads(span)` | Explicit-corner strip segments with shared edges (seamless) |
| `Strip(points, style, camRight, camUp)` | Miter-joined camera-facing ribbon through centerline points (used by `SplineRope`, `RibbonEmitter`) |
| `HealthBar(pos, w, h, fill01, bg, fg, align = Cylindrical)` | Background + left-aligned fill; same clip/blend/layer path |
| `Text(pos, utf8, font, height, color, …, align = Cylindrical)` | SDF glyphs via `FontAtlas |

**Thread-safety:** concurrent `Quad` / `Quads` / `ConnectedQuad` /
`ConnectedQuads` / `Strip` / `HealthBar` / `Text` from worker threads is
safe (`SpinLock`). `HealthBar`, `Text`, `Quads`, `ConnectedQuads`, and
`Strip` hold one lock for the whole multi-quad submit so a snapshot never
sees a partial strip or nameplate. Readers must use `Snapshot(out)` /
`SnapshotConnected(out)` (copies under lock) — the Vfx/Ui frame stages do
this before packing GPU instances. Each queue is soft-capped at
`MaxQuads()` (connected queue: default `1 << 14`, see
`kDefaultMaxConnectedQuads`).

Raw `Billboard::align` defaults to `Screen`; the `HealthBar` / `Text`
helpers default to `Cylindrical`.

**Alignment modes** (`BillboardAlign`):

| Mode | Description |
|------|-------------|
| `Screen` | View-plane aligned (camera right/up axes). |
| `Cylindrical` | Yaw-only, world Y up. Default for nameplates. |
| `Spherical` | Per-instance point-toward-camera (correct at wide FOV). |
| `FixedAxis` | Cylindrical with custom up axis (`Billboard::axisUp`). |
| `Planar` | Flat on a surface; `axisUp` is the surface normal. |

**Extra features:**
- `screenSpaceSize = true` — `size` is treated as NDC half-extents; the billboard stays the same pixel size regardless of distance. Useful for map pins and waypoints.
- `velocityStretch = true` — the quad's long axis aligns with `velocity`; length grows by `length(velocity) * velocityStretchScale`. For sparks, tracers, rain.
- `softParticle = true` — alpha fades where the billboard intersects geometry (reads depth via subpass input attachment). `softFadeRange` controls the NDC transition width.

Call sites that omit `align` keep cylindrical nameplates.

```cpp
auto& bb = mRenderer->GetBillboardDraw();
bb.HealthBar(head, 0.85f, 0.08f, hp, bg, fg); // cylindrical
bb.HealthBar(head, 0.85f, 0.08f, hp, bg, fg, fra::BillboardAlign::Screen);
```

## Connected strips

Independent rotated quads leave gaps (or double-blended overlaps) where
segments meet at an angle. `Strip` builds a seamless ribbon instead: each
`StripPoint` carries a centerline position, full width, color, and `u`;
`StripStyle` carries the shared texture/blend/layer plus a miter limit.
Joints use mitered edges shared bitwise between neighbours, with a bevel
fallback on hairpin turns. The quads land in the `ConnectedBillboard`
queue (`SnapshotConnected`), rendered by a dedicated vertex shader
(`billboard_connected.vert`) in the same Vfx/Ui passes.

```cpp
std::vector<fra::StripPoint> pts;
for (const auto& sample : centerline)
    pts.push_back({ sample.pos, sample.width, sample.color, sample.u });
fra::StripStyle style {};
style.blend = fra::BillboardBlend::Alpha;
draw.Strip(pts, style, camRight, camUp);
```

`SplineRope::Submit` samples its Catmull-Rom spline into a `Strip`
(tapered width, gradient color, `growT` tip trim, `uvRepeat` tiling), and
`RibbonEmitter::Tick` submits its trail the same way (with transposed UVs
to keep the legacy U-across / V-along orientation).

## Screen UI

World-space nameplates stay on `BillboardDraw`. For HUD / menus, use
[`GetUiContext()` / `GetUiDraw()`](ui.md) (screen-space, after tonemap).

## ParticleEmitter

CPU emitter that simulates live particles and pushes Vfx billboards via
`BillboardDraw::Quads`. Call `Tick` from one thread per emitter; different
emitters may Tick concurrently against a shared `BillboardDraw`.

```cpp
mFire.Tick(dt, mRenderer->GetBillboardDraw());
```

## Window

Window management and input handling. Events are routed by `IPlatform`
(`SdlPlatform`) so multiple windows do not steal each other's input.

```cpp
mWindow->IsRunning();      // Check if window is running
mWindow->Update();         // Advance timing / FPS title (events via PumpEvents)
mWindow->GetDeltaTime();   // Get delta time in seconds
```

## UniformBuffer

Uniform buffer for shader data.

## LightService

Manages analytical lights (point, directional, spot, area) and uploads them
each frame to a small header UBO plus a `GpuLight` storage buffer used by
DeferredCompressed lighting and translucency.

`WindowOptions::maxLights` (default 1024, clamped to `kMaxLights` = 4096)
caps how many lights `AddLight` accepts.

### Tiled lighting

Directional and area lights reach every pixel. Point and spot lights have a
finite **range** (`Light::range`): they fade smoothly to zero there and are
culled beyond it. Before lighting, `light_cull.comp` splits the screen into
16x16-pixel tiles, bounds each tile with its opaque depth, and lists the
point/spot lights whose range touches it (up to 256 per tile). The lighting
pass then shades only the lights in its pixel's tile, so its cost follows
the lights that actually reach a pixel, not the total light count.

`Light::range = 0` (default) derives the range from color, intensity and
radius: the distance where the light falls below 1% of unit radiance. That
keeps the look of the old unbounded falloff, but bright lights get long
ranges; set an explicit, smaller range on dense light fields so culling can
drop them.

### Light types

| Type | Factory | Notes |
|------|---------|--------|
| Point | `MakePointLight(pos, color, radius, intensity)` | Attenuates by distance |
| Directional | `MakeDirectionalLight(dir, color, intensity)` | Direction is normalized |
| Spot | `MakeSpotLight(pos, dir, color, radius, innerRad, outerRad, intensity)` | Cone angles in radians; stored as cosines |
| Area | `MakeAreaLight(center, normal, tangent, halfW, halfH, color, intensity)` | Rect panel; LTC in deferred and translucent lighting |

Spot/inner and outer cutoffs on `Light` are **cosines** of the cone half-angles.
The spot factory converts radians for you.

For area lights, `outerCutoff` stores half-width and `halfHeight` the half-extent
along the bitangent (`cross(normal, tangent)`).

### GPU packing

`LightUniformBuffer` (std140 header): `viewPosition`, `cameraForward`,
`lightCount`, `globalLightCount`, `iblIntensity`, `exposure`.

`GpuLight[]` (std430, `Shaders/Include/light_data.inc`). Only live, enabled
lights are packed: directional / area first (`[0, globalLightCount)`), then
point / spot.

- `positionType` — xyz position / area center, **w = LightType**
- `colorRadius` — rgb color, w radius
- `directionInner` — xyz direction / area normal, w innerCutoff (cos)
- `outerIntensity` — x outerCutoff (spot cos) or halfWidth (area), y intensity, z halfHeight (area), **w = shadow flag** (1 when shadows are enabled **and** `castShadows`)
- `tangentRange` — xyz area tangent, w range (0 = unbounded)
- `idPad` — x stable light id (`LightHandle` index), used to match shadow slots

Set `LightFlags::CastShadows` on directional / spot / point lights that should
cast shadows (virtual shadow maps). Area lights never cast shadows. Shadow budgets and quality
come from `WindowOptions` (see Shadows below).

### Usage

```cpp
auto lights = serviceProvider->GetService<fra::LightService>();

lights->AddLight(fra::MakeDirectionalLight(
    fra::Vec3(-0.4f, -1.0f, -0.3f), fra::Vec3(1.0f), 0.4f));

const fra::LightHandle point =
    lights->AddLight(fra::MakePointLight(
        fra::Vec3(0.0f, 5.0f, 0.0f),
        fra::Vec3(1.0f, 0.4f, 0.3f),
        50.0f,
        0.5f));

const fra::LightHandle spot =
    lights->AddLight(fra::MakeSpotLight(
        fra::Vec3(0.0f, 8.0f, 4.0f),
        fra::Vec3(0.0f, -1.0f, -0.5f),
        fra::Vec3(0.9f, 0.95f, 1.0f),
        60.0f,
        fra::Radians(12.0f),
        fra::Radians(22.0f),
        1.0f));

lights->AddLight(fra::MakeAreaLight(
    fra::Vec3(0.0f, 6.0f, 0.0f),
    fra::Vec3(0.0f, -1.0f, 0.0f),
    fra::Vec3(1.0f, 0.0f, 0.0f),
    3.0f,
    1.5f,
    fra::Vec3(1.0f, 0.95f, 0.9f),
    4.0f));

// Per-frame: position-only or full replace (LightHandle, not raw indices)
lights->UpdateLightPosition(point, fra::Vec3(2.0f, 5.0f, 0.0f));

if (const auto* current = lights->GetLight(spot))
{
    fra::Light updated = *current;
    updated.position   = fra::Vec3(1.0f, 6.0f, 2.0f);
    updated.direction  = fra::Normalize(-updated.position);
    // Light::type is fra::LightType (enum), not float
    lights->UpdateLight(spot, updated);
}
```

For ECS parallel light updates (same staging contract as scene instances):

```cpp
lights->BeginLightUploads();
lights->ReserveLightUploads(expectedCount);
// any threads:
lights->UploadLightUploads(chunkSpan); // LightUpload{handle, light}
lights->EndLightUploads(); // applies to host pool
// Renderer::UpdateCamera still packs the UBO
```

`UpdateLight` / `UpdateLightPosition` remain valid single-thread helpers; when
a staging window is open they enqueue into the same staging buffer.

`AddLight` returns a null `LightHandle` when the pool is full (`operator bool` /
`IsValid()`). `RemoveLight` / `UpdateLight` / `GetLight` take handles.
Do not call `AddLight` / `RemoveLight` / `ClearLights` concurrently with
`UploadLightUploads` without external sync.

`Renderer::UpdateCamera` refreshes the light UBO for the current frame when
the light service is present (also uploads `iblIntensity` for IBL).

## IBLService (internal, src-only)

Not part of the public headers — resolved as a scoped service inside the
engine. Provides split-sum image-based lighting: a specular **cube map** with
GGX prefiltered mips (roughness → LOD, six 256 px faces at mip 0), a
convolved irradiance map, a BRDF integration LUT, and the fitted LTC tables of
Heitz et al. ([license](../getting-started/third-party-notices.md)) used by rectangular area
lights. An area light's `intensity` is the radiance of its panel. Built at
startup from `WindowOptions::environmentMapPath` (Radiance `.hdr` via
`stbi_loadf`; maps wider than 1024px are downsampled). The specular cube is
baked on the GPU (`IblBaker`): the equirect is resampled into a mipmapped cube,
and each GGX sample reads the mip covering its solid angle (filtered importance
sampling). Sample it with the reflection direction
(`texture(samplerCube, R)`). The CPU bakes (irradiance, BRDF LUT) are cached
(cache version 5). Default path is
`./Resources/Environments/studio_small_09_4k.hdr` (copied from the repo-root
`Resources/` into example binary dirs). Set the path to empty to force the
procedural sky; if the file is missing, the procedural sky is used as well.

With `skyMode == SkyMode::Procedural` the environment is the sky that is drawn
(`SetSkyColors`, `SetSkyIntensity`) and the environment file is ignored, so
background and lighting agree. The sun disk stays out: add a directional light
for the sun. Clouds and fog do not light the scene.

| Resource | Role |
|----------|------|
| Environment | Specular IBL: `textureLod` on a `samplerCube` (GGX prefiltered mips) |
| Irradiance | Diffuse IBL (CPU hemisphere convolution) |
| BRDF LUT | Specular split-sum scale/bias |
| LTC matrix/ampl | Linearly Transformed Cosines for area lights |

Configure with `SetIblIntensity` / `SetEnvironmentMapPath` on
`WindowOptionsBuilder`. Deferred lighting bindings 7–9 sample IBL; 10–11 are LTC.

## Output transform

The composite multiplies by the exposure, applies the tonemapper
(`WindowOptions::tonemapper`), encodes with the sRGB curve and dithers by up to
half a code before the 8-bit store.

| `Tonemapper` | Look |
|--------------|------|
| `Aces` (default) | Filmic ACES fit: contrasty, saturated colors shift in the highlights |
| `AgX` | Soft roll-off that holds hues; flatter midtones |
| `KhronosNeutral` | Base colors stay as authored; only highlights compress |

## Reflection probes

`Renderer::SetReflectionProbe(slot, probe)` places a local specular environment
in one of `kMaxReflectionProbes` (4) slots. Surfaces inside the probe's box
reflect its environment instead of the global one, the ray intersected with the
box so the reflection stays in place (parallax correction). It fades in over
`blendDistance` from the faces; where boxes overlap, the lower slot covers the
higher one. The opaque, translucent and SSR paths all use it.

```cpp
fra::ReflectionProbe room;
room.position           = { 0.0f, 1.5f, 0.0f }; // where the .hdr was captured
room.boxMin             = { -4.0f, 0.0f, -3.0f };
room.boxMax             = { 4.0f, 3.0f, 3.0f };
room.environmentMapPath = "./Resources/Environments/room.hdr";
renderer->SetReflectionProbe(0, room);
```

The environment is an equirectangular `.hdr` you provide (rendered offline or
captured elsewhere): the engine does not capture the scene. Diffuse light stays
the global environment's. Setting a probe waits for the GPU, so do it when a
level loads. UI model previews share the probes of their window.

## Shadows

Every shadowed light uses a **virtual shadow map** (`VirtualShadowMap`,
owned by `ShadowPass`), rendered in the `VirtualShadow` frame stage after
the geometry pass and the light culling, because it needs the frame's
depth, normals and light tiles.

| Light | Virtual map | Budget |
|-------|-------------|--------|
| Directional | 12 camera-centered clipmap levels, `8 m · 2^k` wide, 64×64 pages each (8192²) | first shadow-casting directional light |
| Spot | one perspective view, mips of 32×32 … 1×1 pages (4096² at mip 0) | 1 view |
| Point | six cube-face views, same mip chain | 6 views |

Up to 64 spot/point views per frame go to the shadow-casting lights
nearest the camera (a light reaching the camera first). A light keeps its
view slots while it stays selected, so its cached pages survive.

How it works:

- Visible pixels **mark** the pages their filter reads: the sun's level
  that matches the pixel footprint, and for each shadowed spot/point light
  in the pixel's light tile, its view (cube face) and mip.
- Marked pages get a physical 128² page from one pool shared by all lights
  (`vsmPhysicalPages`, default 2048 × 64 KiB = 128 MiB) and are rendered
  once.
- Pages stay **cached**. A page is re-rendered only when a caster moved
  over it (or is skinned), the clipmap scrolled it out, it went unused for
  a while, or its light moved / turned / grew its range. Changing the sun
  direction or the instance set drops the whole cache.
- Casters are drawn with one indirect draw for all levels and views,
  clipped to the dirty pages of each; the fragment shader `atomicMin`s
  depth into the physical page.
- If the pool runs out of pages, every shadow's resolution is lowered a
  little (feedback from the failed allocations) and raised again slowly
  once the pool has room.
- If a page is missing, lighting tries a coarser level or mip.

### Choosing a shadow preset

| Preset | Pages | Pool per window | Sun texel scale | Local multiplier | Local views | Filter |
|---|---:|---:|---:|---:|---:|---|
| Off | 0 | Disabled | — | — | 0 | Disabled |
| Low | 512 | 32 MiB | 2 | 2 | 6 | Hard |
| Medium | 1024 | 64 MiB | 1.5 | 2 | 24 | 2×2 PCF |
| High (default) | 2048 | 128 MiB | 1 | 2 | 64 | 4×4 tent PCF |
| Ultra | 4096 | 256 MiB | 0.75 | 1.5 | 64 | 4×4 tent PCF |

The sun scale targets screen pixels per texel. Local lights multiply this
value by the local multiplier. Larger values request coarser shadows.
Lights outside the view budget still illuminate surfaces. Zero local views
keeps directional shadows only. `SetShadowMinVisibility` is independent.

```cpp
renderer.SetShadowQuality(fra::ShadowQuality::Low);
auto settings = renderer.GetVsmSettings();
settings.filter = fra::VsmFilter::Pcf2x2;
renderer.SetVsmSettings(settings);
```

Active pools are clamped to 64–4096 pages and rounded down to rows of 64.
Scales are clamped to 0.05–64. Invalid or nonpositive scales use the High
defaults. `GetShadowQuality()` reports the base preset or Off.
`GetVsmSettings()` includes overrides. Changing the pool size can briefly
keep both images alive until earlier frames retire. Under device memory
pressure Freya retries with fewer rows, then disables shadows if needed.
Off uses a 1×1 placeholder and retains the management buffers and pipelines.

`GetVsmStats()` returns a delayed GPU sample. Check `valid` before reading
allocations, failures, free and dirty pages, views, LOD bias and draw counts.
The examples show these under **Rendering quality → Shadow cache**.
The GPU timer reports tile culling separately as `LightCull`. For a
repeatable comparison run from the LightStressShowcase binary directory.

```sh
FREYA_BENCH_SHADOWS=Medium FREYA_STRESS_GRID=8 FREYA_STRESS_MOTION=1 \
  FREYA_BENCH_WARMUP=120 FREYA_BENCH_FRAMES=240 FREYA_BENCH_OUT=bench.csv \
  ./LightStressShowcase
```

`VirtualShadow+Lighting` sums the two times per frame before computing
percentiles. The capture records the active profile and total allocation
failures across measured samples. To compare against Off with volumetric
fog enabled, also check the Volumetric stage.

Lighting binds the virtual shadow map's uniforms, page table, pool,
levels and light-to-view table (21–26).

## DeferredCompressedPass (internal, src-only)

Balanced G-buffer (20 B/px of color with velocity) plus HDR scene color:
depth pre-pass, then G-buffer. SSAO runs after geometry; lighting is a
separate additive fullscreen pass, followed by translucency and bloom.

| RT | Format | Contents |
|----|--------|----------|
| Albedo | `RGBA8_SRGB` | albedo RGB, material ID (A) |
| Normal | `A2B10G10R10` | octahedral normal (RG, 10+10), roughness(8)\|variant(2) (B), shading flags (A) |
| PBR | `RGBA8` | metalness (R); AO, or clearcoat(4)\|coat roughness(4) when coated (G); sqrt of the dielectric F0 (B) |
| Scene color | `B10G11R11` | emissive HDR, then lighting accumulation |
| Velocity | `RG16F` | UV-space motion |

Packing lives in `Shaders/Include/gbuffer.inc` (`GBufferPackNormal`,
`GBufferUnpackNormal`, ...). Octahedral normals must not be sampled with a
linear filter.
