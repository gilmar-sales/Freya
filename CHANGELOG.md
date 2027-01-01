# Changelog

## Unreleased

### Added

- `MaterialBuilder::SetBottomFade`: dithers away the base of a cut-out, in the
  G-buffer, depth prepass and shadow passes.

## 0.102.0

### Added

- `Terrain::Sync(data, maxChunks)` and `Terrain::PendingChunks`, to build a large
  terrain over several frames.

## 0.101.0

### Added

- Explicit LOD chains: `CreateMesh`, the model imports and
  `SkinnedImportOptions::lods` accept the `MeshLod` levels after LOD0
  (simplified, pre-built geometry, model file or impostor, the last one not on
  skinned imports), each with an optional screen-size threshold.
- `textureAnisotropy` engine option and `textureMipBias` window option.

### Changed

- Skirnir `v0.27.0`.

## 0.100.0

### Added

- `WindowOptions::imageCount` and `WindowOptionsBuilder::SetImageCount`: the
  swapchain images asked for, apart from the frames in flight.

### Changed

- `frameCount` is only the frames in flight and defaults to 2 (was 3).
  `Renderer::GetFrameCount` returns it, no longer the swapchain image count.
- Calls that rebuild or destroy what a frame uses (`SetVSync`,
  `SetWindowFlags`, `RebuildSwapChain`, the SSAO, bloom and upscaler setters,
  output targets, frame stages, removing passes and queries) take effect in the
  next `BeginFrame` when made between `BeginFrame` and `Present`.
- `PollJointExtract` and `PollTiming` return the newest frame the GPU finished.
- While the surface has no size, `BeginFrame` returns instead of waiting for
  events; what is recorded is thrown away.

### Fixed

- A frame begun and never presented no longer hangs the next `BeginFrame`.
- Materials, material globals, mesh tables, terrain data and skeleton uploads
  changed while frames are in flight are copied in the next frame's command
  buffer instead of written under the GPU.
- `UpdateMesh` and the skeleton, rest pose and bone mask uploads no longer idle
  the device.
- Rebuilding the swapchain keeps the frame slot.
- Missing barriers on the auto exposure histogram and state.

## 0.99.0

### Added

- Transmission with roughness, thickness, absorption and a transmission
  texture (`KHR_materials_transmission` / `volume`).
- OpenPBR parameters: `OpenPbrSurface`, `MaterialBuilder::SetOpenPbr` and
  `SetSpecularWeight`; the importer reads IOR and specular.
- AgX and Khronos PBR Neutral tonemappers.
- Local reflection probes with box parallax correction.
- GTAO, specular occlusion and geometric specular antialiasing.
- `PbrShowcase` example.
- Physical light units per window (`LightUnits::Physical`): lux, candela,
  lumen helpers, nits and EV100, auto exposure in EV100 with pre-exposure, an
  `.hdr` environment calibrated by illuminance, and a directional light that
  drives the sun of the clouds and fog. See `docs/rendering/physical-units.md`.
- `Renderer::ResetExposure`, `LightService::GetLightRange`,
  `BillboardFlags::Nits` and `ParticleEmitter::colorInNits`.
- `PbrShowcase daylight` and `lamp` scenes.

### Changed

- Emissive is shown as authored: the x2 gain is gone. Double the factor to
  keep the old look.
- Albedo and emissive maps are sampled as sRGB, and the output uses the exact
  sRGB curve with dithering.
- Instances of `AlphaMode::Blend` materials are translucent without
  `SceneInstanceFlags::Translucent`.
- The environment is prefiltered on the GPU, and the procedural sky lights the
  scene.
- Energy-conserving specular, layered clearcoat and LTC area lights.
- The exposure now scales emissive, what glass reflects and emits, and the
  procedural sky, as it already did lit surfaces. At the default 0.7 they look
  darker than before: divide an emissive factor by the exposure to keep the old
  look. Unlit materials, billboards, particles, UI and the clear color are
  unaffected.

### Fixed

- Translucent surfaces and billboards are occluded by the depth of their own
  frame, so they stay aligned while the camera moves.
- The clear color and sky behind glass take its tint and opacity.
- GGX peak, IBL diffuse, mirrored UVs and transforms, BC5 normals, and
  metalness and emissive factors without a map.
- The device is released when the application is destroyed.
- Camera projections use the output's aspect ratio.
- SIGINT/SIGTERM close windows that cancel close requests.
- Lights, scene instances and bone matrices uploaded before `BeginFrame` no
  longer overwrite buffers that a frame in flight is still reading.
- Growing the GPU scene buffers no longer rewrites the descriptor sets of
  frames in flight, also when the upload happens in the documented order.

## 0.98.0

### Added

- Global material parameters: `MaterialPool::SetGlobalParam` writes one of
  `kMaterialGlobalParams` values that custom techniques read through
  `Include/material_globals.inc` (set 1, binding 3).
- Foliage wind and volumetric clouds (work in progress).

### Changed

- `MaterialGPU` grows from 96 to 224 bytes: `custom[8]` carries per-material
  values for custom techniques, set with `MaterialBuilder::SetCustomParam`.
  Custom shaders that declare the material table must be recompiled.

## 0.97.0

### Added

- Optional CPU frustum culling of static batches: `Renderer::SetCpuCulling`
  and `GetCpuCullStats`. Off by default; see `docs/content/assets.md`.

### Changed

- The GPU cull rejects boxes outside the frustum before transforming their
  corners.

## 0.96.2

### Fixed

- GPU animation composes each joint once per instance. Forward kinematics ran
  one pass per joint over every joint, which made the `GpuAnim` pass dominate
  the frame with a few dozen rigged characters.

## 0.96.1

### Fixed

- SSAO no longer waits for the device to go idle every frame. Each G-buffer
  has its own descriptor sets and camera buffer slice, and the AO image
  barriers wait for the previous frame's use. The wait ran the CPU and GPU
  one after the other.

## 0.96.0

### Added

- Static instance batches: `Renderer::CreateStaticInstances`,
  `UpdateStaticInstances`, `SetStaticInstancesVisible` and
  `DestroyStaticInstances` keep rarely changing instances (terrain,
  vegetation) on the GPU, out of the per-frame upload. See `docs/content/assets.md`.

### Changed

- Per-frame instances are sorted by `entityId` only. Whether an instance is
  double-sided is now a flag set by Freya, not its position.
- `SceneInstanceFlags` has three bits reserved for Freya (`DoubleSided`,
  `Static`, `Hidden`), ignored in uploads. Rebuild consumers against this
  version.

## 0.95.2

### Fixed

- The SSAO noise texture is created as RGBA8. It used a 24-bit format without
  querying support, which is invalid Vulkan usage and crashed inside
  `vkCreateImage` on an NVIDIA GPU.
- `TexturePool::CreateTextureFromMemory` expands 3-channel pixels to RGBA8
  instead of reading past the uploaded data.

### Changed

- `TexturePool::CreateTextureFromMemory` rejects channel counts other than
  1, 3 or 4.

## 0.95.1

### Fixed

- The CPU no longer waits for the previous frame on every frame when the
  swapchain has more images than there are frames in flight. The per-image
  fence belonged to a flight slot that had already been submitted again, so
  CPU and GPU ran one after the other.

## 0.95.0

### Added

- Sky fade: `FogSettings::skyFadeStart` / `skyFadeEnd` dissolve distant
  geometry into the clear color or procedural sky, hiding far silhouettes.
  Off by default, needs `RenderFlags::Fog`, window path only.

### Changed

- `FogSettings` has two more fields. Rebuild consumers against this version.

## 0.94.0

### Added

- Compute shaders: `Renderer::GetCompute()` creates any number of shaders
  with layouts reflected from SPIR-V (SPIRV-Reflect), buffers, 2D/3D images,
  command lists, indirect dispatch, per-stage scheduling, readback and hot
  reload. See `docs/shaders/compute.md`.
- `OceanShowcase` example: an endless sea, underwater view, floating boats
  with dry hulls, built with shader passes and a compute query.

### Changed

- The frame has three more stages, `ComputeAfterDepth`,
  `ComputeAfterLighting` and `ComputeBeforePost`, and `kMaxFrameGpuStages`
  is 32. Rebuild consumers against this version.

## 0.93.0

### Added

- Shader passes: `Renderer::CreatePass<Params>` draws with the application's
  shaders inside the frame (fullscreen, camera grid or generated vertices),
  with depth, blending, motion vectors, bindless textures and copies of the
  scene color and depth.
- Compute queries: `Renderer::CreateQuery<In, Out, Params>` runs a compute
  shader and reads the results back without stalling.
- `Shaders/Include/freya_pass.inc` and `freya_query.inc`, copied next to the
  compiled shaders. See `docs/shaders/shader-passes.md`.

### Changed

- The frame has two more stages, `SurfacePasses` and `ScenePasses`.
- Depth images can be copied, and the bindless textures are visible to vertex
  shaders. Rebuild consumers against this version.

## 0.92.0

### Added

- Terrain API: `TerrainData` (CPU heightfield with layer weights, holes,
  sculpting, erosion, generation, painting, raycast, RAW16 and binary
  serialisation) and `Terrain` / `TerrainPool` (chunked rendering with LODs,
  layer blending, triplanar and a brush cursor). See `docs/rendering/terrain.md`.
- `MeshPool::UpdateMesh` rewrites a mesh in place when the vertex and index
  counts are unchanged.

### Changed

- Custom material technique ids now go from 1 to 6; slot 7 is the built in
  terrain technique.
- The material descriptor set gained a storage buffer at binding 2. Rebuild
  consumers against this version.

## 0.91.1

### Fixed

- The procedural sky was upside down (zenith below, sun mirrored) when reverse-Z
  depth was on. The view ray now follows the depth convention.

## 0.91.0

### Added

- Procedural sky for the window (`WindowOptions::skyMode = SkyMode::Procedural`).
  Where no geometry is drawn, the window shows a gradient with zenith, horizon
  and ground colours, an optional sun glow and an intensity. It goes through the
  same tonemapping as the scene and is off by default (`SkyMode::Clear` keeps
  `clearColor`). Set it with `WindowOptionsBuilder::SetSkyMode`,
  `SetSkyColors`, `SetSkySun` and `SetSkyIntensity`, or write the fields live.
- `CompositePass` binds a per-frame `SkyUniforms` buffer at binding 4 of the
  composite descriptor set. Its layout must match `SkyBlock` in `composing.frag`.

## 0.90.1

### Fixed

- `WindowOptions::clearColor` now colors the sky of windows and viewport
  targets, which was always black. Only rgb is used there, and the default
  black looks as before.

## 0.90.0

A platform layer of Freya's own, so applications no longer need to call SDL.
**ABI change: rebuild every consumer against the new headers.** See
`docs/application/platform.md`.

### Added

- `Window`: state, title, position, size, opacity, icon, parent, display, hit
  test, mouse, keyboard grab and IME area methods.
- `Platform`, `Clipboard`, `Paths`, `FileDialog`, `SplashWindow`,
  `DisplayInfo`.
- Events: cancellable `WindowCloseRequestedEvent`, window focus and state,
  drag and drop, displays, clipboard, keyboard and mouse hot-plug.
- `KeyPressedEvent::layoutKey`, `modifiers` and `repeat`; `gamepad` id on
  gamepad events.
- `WindowFlags` `Maximized`, `Hidden`, `NotResizable`, `LowPixelDensity`.
- `IPlatform`: cursor visibility, custom cursor and text input area.

### Changed

- `UiContext` copy, cut and paste use the system clipboard, its shortcuts
  follow the keyboard layout, and it shows IME composition text.
- `SetFullscreen`, `SetBorderless` and `SetWindowFlags` wait for the window
  system to apply the change.

### Fixed

- Unplugged gamepads are closed; a gamepad present at startup is no longer
  opened twice.
- Gamepad axes no longer go below -1.

## 0.89.0

Models can be uploaded from worker threads, so frames continue while they load.
**ABI change: rebuild every consumer against the new headers.**

### Changed

- `MeshPool::CreateMesh`, `CommitModel`, `CommitSkinnedModel` and the
  `Create*Model*` helpers may be called from any thread. They block the caller,
  not the renderer, until the GPU has the data.
- The meshes of a model share transfer submits of about 16 MB instead of one
  submit and wait per submesh.

### Fixed

- `MeshPool` and `TexturePool` no longer share a Vulkan command pool, which
  each guarded with its own lock.

### ABI

- `MeshPool::GetMesh` returns `Mesh` by value: another thread may grow the mesh
  table.

### Migration

- `const auto& mesh = pool->GetMesh(h)` keeps working. Do not keep a pointer
  into the pool.

## 0.88.0

Secondary windows now share GPU animation state and can be observed from one
place. **ABI change: rebuild every consumer against the new headers.**

### Added

- `ApplicationEvents`, `AbstractApplication::GetApplicationEvents()` and
  `SubscribeWindow<T>` for the events of all windows.
- `Event::windowId`, `WindowId`, `kNoWindowId`.
- `Window::GetId()`, `HasKeyboardFocus()`, `IsMinimized()`.
- `IPlatform::WaitEvents()` (default: returns at once).
- `RendererAdvanced::PresentViewportOf(source)` mirrors another renderer's
  viewport target into this window without running any scene pass.

### Changed

- GPU animation clips and skeletons are shared by windows with matching
  animation settings.
- A minimized secondary window no longer blocks the whole application; its
  `UpdateSecondaryWindow` is not called while minimized.
- `UpdateSecondaryWindow` is not called for a window closed earlier in the
  same frame.

### Fixed

- Closing a secondary window now releases its renderer, swapchain and other
  scoped resources. A reference cycle kept them alive until process exit.
- A gamepad event listener may open or close windows.
- A viewport too small for the upscaler (e.g. 32x1 while an editor docks) no
  longer crashes building the sharpen pass.
- Minimizing a window while its frame was being presented no longer crashes
  building a 0x0 swapchain.

### ABI

- `Event` gained `windowId`, so every event struct changed size.
- `IPlatform` gained a virtual function.
- `Window`, `AbstractApplication` and `Renderer` gained member functions or
  friends; their object layout is unchanged.

### Migration

- `Renderer&` to a secondary window: it used to stay valid after `Close()`
  only because the renderer leaked. Hold the `skr::Arc<fra::Renderer>` from
  `GetRenderer` instead.
- `UploadSkeleton`, `UploadBakes`, `ResetClipCache` and the other overwriting
  calls now affect every window sharing the cache. Give different rigs
  distinct keys with `EnsureSkeletonResident`.
- `GetRenderer` can return `nullptr` for a window minimized during
  `RecreateDevice`, until it is restored.
- A custom loop calling `IPlatform::PumpEvents` no longer blocks inside it
  while a window is minimized; check `Window::IsMinimized()`.
- A custom `IPlatform` should implement `WaitEvents`, or a minimized main
  window makes the loop spin.
- Events an application declares or publishes itself need no change:
  `windowId` defaults to `kNoWindowId`.
