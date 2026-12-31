# Assets

Freya manages meshes, textures, and PBR materials through pool services.

These pools are **process-wide singletons** on a shared `Device`. Multiple
windows / renderers reuse the same mesh, texture, and material IDs. Scene
state (instances, lights, cull) is per-window — see [Core](../application/core.md)
multi-window.

## Handles

`MeshHandle`, `TextureHandle` and `MaterialHandle` are `AssetHandle<Tag>`
values: a 32-bit slot index plus a 32-bit generation. Destroying an asset
bumps its slot's generation, so a stale handle is rejected by `Contains` and
by draw calls even after the slot is reused. Handles of different kinds do
not convert to each other. A default-constructed handle is null.

`Index()` exists for GPU tables (bindless and instance records). It drops the
generation, so do not keep raw indices across a `Destroy`.

## MeshPool

```cpp
auto meshPool = serviceProvider->GetService<fra::MeshPool>();

// Static models: geometry + imported PBR materials (file / embedded textures,
// packed MR, glTF factors). Override per submesh when needed (e.g. lamp bulb).
auto model = meshPool->CreateModelFromFile("./Resources/Models/Helmet.glb");
for (const auto& part : model)
{
    instances.push_back({ .mesh = part.mesh,
                          .material = part.material, .entityId = id++ });
}

// Skinned: submeshes + materials, joints/weights, shared skeleton/clips.
fra::SkinnedModel fox =
    meshPool->CreateSkinnedModelFromFile("./Resources/Models/Fox.glb");
for (const auto& part : fox.submeshes)
{
    instances.push_back({ .mesh = part.mesh,
                          .material = part.material, .entityId = id++,
                          .boneOffset = 0, .boneCount = fox.skeleton.JointCount() });
}

// From memory (already CPU-side Freya vertices + uint32 indices).
// Default MeshLodBuildOptions builds up to 4 GPU LODs (shared verts / UVs).
// `MeshHandle` is a typed opaque id (`AssetHandle<MeshTag>`);
// default-constructed is null. Pool ids may be 0 — validity is an
// engaged flag, not "id != 0".
fra::MeshHandle mesh = meshPool->CreateMesh(vertices, indices);

// Opt out of auto LOD, or pass explicit index sets:
meshPool->CreateMesh(vertices, indices, { .enabled = false });
meshPool->CreateMesh(vertices, lodIndexSets);
```

Static `CreateModelFromFile` also auto-builds mesh LODs (meshoptimizer,
UV-aware). By default the builder also collapses across UV seams and hard
edges, drops small disconnected parts and favours regular triangles; turn
these off with `MeshLodBuildOptions::permissive`, `prune` and `regularize`.
Model imports also keep the vertices that submeshes share in place
(`lockSubmeshBorders`), so pieces that pick different LODs do not open cracks.
For your own split meshes use `BuildSharedVertexLocks` or `lockBorder`. A level
that removes less than 15% of the previous one is dropped, so a mesh may get
fewer than four.
Cull picks LOD from screen diameter (`lodPixelRef` / `lodStep`).
Virtual shadow casters use the same thresholds, measured in shadow texels.
Skinned imports stay LOD0-only unless you pass
`MeshLodBuildOptions{ .enabled = true }` to `CreateSkinnedModelFromFile`.

### Explicit LOD chains

`CreateMesh` and `CreateModelFromFile` (also `CreateModelFromMemory` and
`PrepareModelFrom*`) accept the list of levels after LOD0:

```cpp
meshPool->CreateMesh(vertices, indices,
    { fra::MeshLod::Simplify({ .ratio = 0.4f }).Below(200.f),
      fra::MeshLod::Geometry(lowVertices, lowIndices) });

fra::ImpostorBaker baker(GetMainServiceProvider());
meshPool->CreateModelFromFile("tree.glb",
    { fra::MeshLod::File("tree_lod1.glb"),
      fra::MeshLod::Impostor(baker, { .frameSize = 128 }).Below(40.f) });
```

The list is the whole chain: Freya adds no level of its own. An empty list
builds the automatic LODs. It holds up to 3 mesh levels, plus an optional
impostor as the last one.

| Level | Source |
|---|---|
| `Simplify` | Decimated from LOD0 with its own ratio, error and weights. Dropped, with a warning, when it removes less than 15% of the previous level. |
| `Geometry` | Your vertices and indices. Single-part meshes only. |
| `File` | A model file (model imports only). |
| `Impostor` | Baked by an `ImpostorBaker`, or a ready `ImpostorAtlas` ([Impostors](../rendering/impostors.md)). |

`Below(pixels)` sets the screen diameter under which the level is used, for
the camera and, in shadow texels, for virtual shadow casters. Explicit values
must decrease along the list. Without it, a level starts at the previous one
divided by `meshLodStep` (LOD1 at `meshLodPixelRef`); an impostor starts at
24 px. A level whose explicit value is above the computed start of the one
before it hides that earlier level.

Rules:

- All levels use the material of LOD0, so pre-built geometry must share its UV
  layout.
- Parts of a `File` level are matched to the model's parts by material name,
  then file order. Single-part files match whatever their names.
- A baked impostor needs the thread that owns the GPU and a live window, and
  the baker must outlive the call (or `CommitModel`). `CreateMesh` also needs
  the material: `MeshLod::Impostor(baker, options, material)`. Freya destroys
  the baked textures with the impostor.
- A bad chain logs an error and returns a null handle or no submeshes.
- `UpdateMesh` expects the vertices of the `Geometry` levels appended after
  those of LOD0.
- Skinned imports (`CreateSkinnedModelFromFile`, or
  `SkinnedImportOptions::lods`) take `Simplify`, `Geometry` and `File` levels,
  and reject impostors. A `File` level is read against the base rig: bones are
  found by name, so their order may differ and some may be absent, but a bone
  the model does not have is an error. It must use the same bind pose. The
  joint indices of `Geometry` levels refer to `SkinnedModel::skeleton`.

Full stack (AnimGraph, bake, CPU/GPU skin, anim LOD, look/IK): see
[Animation](animation.md). Example:

```cpp
renderer->UploadBoneMatrices(fra::EvaluateSkeletonPose(
    fox.skeleton, fox.clips[0], timeSec));
```

Static meshes leave `Vertex::joints/weights` at defaults and
`SceneInstanceUpload::boneOffset = fra::kNoSkin`. Skinned draws use a
second/prev bone palette for motion vectors.

### Two-phase import

`CreateModelFromFile` is `CommitModel(PrepareModelFromFile(path))`. Split the
two steps to look at the prepared data, or to separate the file read from the
GPU upload. Both may run on a worker thread, so frames continue during a load:

```cpp
// Any thread: reads the file, builds vertices and LOD index sets. No GPU
// objects are created.
fra::PreparedModel prepared =
    meshPool->PrepareModelFromFile("./Resources/Models/Helmet.glb");

// Any thread: creates materials, textures and meshes. Returns when the GPU has
// the data; the handles can then be drawn from the next frame on.
std::vector<fra::ModelSubmesh> parts =
    meshPool->CommitModel(std::move(prepared));
```

`PrepareModelFromMemory(bytes, "glb")` / `CreateModelFromMemory` take an
in-memory file, with `formatHint` as its extension. Only **embedded**
textures resolve. External texture paths are skipped with a warning because
there is no file location to resolve them against.

Draw submission goes through `Scene::Upload` or
`Begin`/`Upload`/`EndSceneInstances` (preferred) or the legacy `Draw` /
`DrawInstanced` helpers.

### Skinned import: nodes, rigid meshes and filters

`CreateSkinnedModelFromFile(path, options)` is
`CommitSkinnedModel(PrepareSkinnedModelFromFile(path, options))`. The prepare
step is CPU-only, so `Description()` can be inspected before any GPU object
exists. `SkinnedImportOptions` converts implicitly from
`MeshLodBuildOptions`, so existing calls still compile.

If the application supplies every material, use
`meshPool->CommitSkinnedModel(std::move(prepared), fra::MaterialImport::Skip)`.
This leaves the submesh material handles empty and skips texture decoding
and material creation. CellBulbasaur uses this path for its custom cell
and PBR materials. The default overload still imports the file's materials.

The result keeps the scene graph, not only the meshes:

- `nodes`: every node of the file in parent-first order, with `name`,
  `parent`, `restLocal` and `joint` (the skeleton index, or -1). `submeshes`
  lists the primitives each node draws.
- `submeshes`: one per mesh primitive. `name` is Assimp's mesh name, which
  gets a `-N` suffix on multi-primitive meshes, so identify a mesh by its
  node. `skinned` says whether the vertices are deformed by the skin.
- Rigid submeshes (`skinned == false`) are placed by
  `SubmeshModelTransform(submesh, LocalToGlobal(skeleton, pose))`:
  `jointGlobal[attachJoint] * attachTransform`, or just `attachTransform` when
  there is no joint ancestor. The vertices stay in their node's local space
  and must not go through the skin palette.
- Skinned submeshes have an identity `attachTransform`. Their vertices are in
  the bind space, and `PoseToSkinMatrices` places them.

Every node is kept, including nodes that only carry a transform. Joints
include the scene ancestors of animated joints, as before, so the skeleton
stays a single hierarchy. Rigid placement is consistent with the joint
globals by construction: a non-joint node's transform is folded into the
nearest joint's attachment.

`includeMesh` filters mesh references. It receives `nodeName`, `nodePath`
(`root/.../node`), `meshName` and `skinned`, and returns whether to import
that mesh. The filter never removes nodes, joints or transforms, so the rig
stays complete:

```cpp
fra::SkinnedImportOptions options;
options.includeMesh = [](const fra::SkinnedMeshInfo& info) {
    // Caller's rule: skip a control group, keep everything else.
    return info.nodePath.find("/controls/") == std::string_view::npos;
};
fra::SkinnedModel model = meshPool->CreateSkinnedModelFromFile(path, options);
```

## TexturePool

```cpp
auto texturePool = serviceProvider->GetService<fra::TexturePool>();

// nullopt when the file is missing/unreadable.
std::optional<fra::TextureHandle> fromFile =
    texturePool->CreateTextureFromFile("./Resources/Textures/albedo.png");

// 8-bit texels already in memory: 1 (R8), 3 (expanded to RGBA) or 4 channels
std::vector<std::uint8_t> rgba = /* ... */;
fra::TextureHandle fromMemory = texturePool->CreateTextureFromMemory(
    rgba.data(), width, height, /*channels=*/4);
```

Both paths create a mipmapped image and linear anisotropic sampler.

Pass `fra::TextureColorSpace::Srgb` for albedo and emissive maps. The texture
is then stored in an sRGB format, so the sampler and the mips filter in linear
light:

```cpp
auto albedo = texturePool->CreateTextureFromFile(
    "./Resources/Textures/albedo.png", fra::TextureColorSpace::Srgb);
```

The default is `Linear`, for normals, roughness, masks and UI images. Materials
accept either: a color map loaded as `Linear` is decoded in the shader, after
filtering. `MaterialPool::CreateFromTextureFiles` and the model importer load
color maps as sRGB. Create the material after the texture, so the pool can see
its format. Custom shaders that sample a material's color map should check
`kMaterialFlagSrgbAlbedo` (`Shaders/Include/material_gpu.inc`) before decoding.
Billboards, particles and the UI expect `Linear` textures.

To bind a texture outside the pool (for example an ImGui image), read its
view and sampler. The result is empty when the handle is null or stale:

```cpp
if (auto view = texturePool->GetView(handle))
{
    // view->imageView / view->sampler are opaque VkImageView / VkSampler.
    // They stay valid only while `handle` is live (see Contains).
}
```

## MaterialPool

Materials are created and edited with `MaterialBuilder`. Each
`GetService<fra::MaterialBuilder>()` call returns a fresh builder bound to the
`MaterialPool`:

```cpp
auto materialPool = serviceProvider->GetService<fra::MaterialPool>();

fra::MaterialHandle foliage = serviceProvider->GetService<fra::MaterialBuilder>()
                                  ->SetAlbedo(albedoId)
                                  .SetNormal(normalId)
                                  .SetAlphaMode(fra::AlphaMode::Mask)
                                  .SetAlphaCutoff(0.5f)
                                  .SetFlags(fra::MaterialFlags::ReceiveShadow)
                                  .SetDebugName("Foliage")
                                  .Build();

// Or construct one directly from a pool:
fra::MaterialHandle other = fra::MaterialBuilder(materialPool)
                                .SetAlbedoFactor({ 0.5f, 0.5f, 0.5f, 1.f })
                                .Build();

// Edit a live material. Apply() returns false if the handle is stale.
fra::MaterialBuilder::Edit(materialPool, foliage)
    .SetTechniqueId(techniqueId)
    .Apply();

// Missing texture slots use white or black fallbacks.
fra::MaterialHandle fromFiles = materialPool->CreateFromTextureFiles({
    "./Resources/Textures/albedo.png",
    "./Resources/Textures/normal.png",
    "./Resources/Textures/roughness.png",
    "./Resources/Textures/emissive.png",
    "./Resources/Textures/metalness.png",
    "./Resources/Textures/ao.png",
});
```

The setters cover the material fields: texture slots (`SetAlbedo`, `SetNormal`,
`SetRoughness`, `SetEmissive`, `SetMetalness`, `SetOcclusion`), factors
(`SetAlbedoFactor`, `SetRoughnessFactor`, `SetMetalnessFactor`,
`SetEmissiveFactor`, `SetAoFactor`), coverage and optics (`SetAlphaMode`,
`SetAlphaCutoff`, `SetClearcoat`, `SetClearcoatRoughness`, `SetTransmission`,
`SetIor`, `SetSpecularWeight`, `SetThickness`, `SetAttenuation`), `SetFlags` (PackedMR, Unlit, DoubleSided, ReceiveShadow),
`SetTechniqueId` and `SetDebugName`.

`SetMetalnessFactor` and `SetEmissiveFactor` work with or without a texture.
Left unset, they are 1 when the material has the matching map and 0 otherwise,
so a plain material is neither metallic nor emissive.

`AlphaMode::Opaque` / `Mask` stay in the deferred MDI camera cull. `Mask`
uses `alphaCutoff` cutout in the G-buffer **and** in the shadow pass
(bindless albedo alpha), so foliage holes do not cast solid shadows.
`AlphaMode::Blend` is filtered into the Weighted Blended OIT pass
(`CullMode::Translucent`). Instances of a Blend material go there on their own;
`SceneInstanceFlags::Translucent` is not needed. Use `albedoFactor.a` (and
albedo alpha) for coverage, and typically `castShadows = false` on glass
instances.
`transmission` (>0) enables physical glass in the OIT pass, so it needs
`AlphaMode::Blend`. A non-zero `alphaCutoff` there cuts holes and leaves the
rest fully covered (masked glass). It follows
`KHR_materials_transmission` and `KHR_materials_volume`:

- What is behind is read from a mip chain of the opaque color, so
  `SetRoughnessFactor` blurs it. An IOR near 1 blurs nothing.
- `SetThickness` (mesh units, scaled by the instance) bends the ray with
  `SetIor`. 0, the default, is a thin wall: no displacement.
- `SetAttenuation(color, distance)` absorbs along that path (Beer-Lambert).
  With a distance of 0, `color` tints at the surface instead.
- The albedo tints the transmitted light. The specular reflection stays.
- `SetTransmissionTexture` multiplies the factor by its red channel.
- `albedoFactor.a` is coverage, not glass density: keep it at 1 for clear
  glass.

The importer reads the transmission, IOR, thickness and attenuation factors and
the transmission texture (not the thickness texture). A transmissive glTF
material becomes Blend, also when it was Mask. Glass sees the opaque pass only,
not other translucent surfaces behind it.
Where nothing opaque is behind, the clear color or the sky shows through with
the glass tint and opacity, but never blurred by roughness.

`clearcoat` (>0) enables a second dielectric GGX lobe in deferred lighting
(F0=0.04). Its weight and roughness share the G-buffer channel that otherwise
holds the material AO.

G-buffer / OIT bindless set 1:

| Binding | Content |
|---------|---------|
| 0 | `sampler2D uTextures[]` (bindless heap) |
| 1 | `MaterialGPU` SSBO |

The lighting fullscreen pass uses only set 0 (G-buffer, lights, IBL,
shadows). G-buffer `albedo.a` stores an 8-bit material ID
(`id / 255`); `PostProcess::BindMaterial` masks against that channel
(IDs ≥ 256 alias).

Empty texture optionals use engine fallbacks (white or black). Alpha cutout
samples albedo alpha × `albedoFactor.a` in the G-buffer and shadow passes
(Mask). Packed metallic-roughness maps (glTF): roughness from `.g`, metal
from `.b`. AO comes from `occlusion` `.r`; with no occlusion texture it is
white (1.0), as the glTF spec requires. Only non-glTF packed ORM maps
(`PackedOcclusion`) read AO from the packed map's `.r` when no separate
occlusion texture is set. `unlit` skips deferred/OIT analytic
lights (emissive still writes scene color). `doubleSided` is lit on
back-faces via no-cull G-buffer + flipped N.

### OpenPBR

`SetOpenPbr` takes a `fra::OpenPbrSurface`, whose fields are the
[OpenPBR Surface](https://academysoftwarefoundation.github.io/OpenPBR/)
parameters Freya renders, in camelCase and with the specification's defaults:

| `OpenPbrSurface` | glTF |
|------------------|------|
| `baseColor` × `baseWeight` | `baseColorFactor` |
| `baseMetalness` | `metallicFactor` |
| `specularRoughness` | `roughnessFactor` |
| `specularIor` | `KHR_materials_ior` |
| `specularWeight` | `KHR_materials_specular.specularFactor` |
| `transmissionWeight` | `KHR_materials_transmission` |
| `transmissionColor`, `transmissionDepth` | `KHR_materials_volume` attenuation color and distance |
| `geometryThickness` | `KHR_materials_volume.thicknessFactor` |
| `coatWeight`, `coatRoughness` | `KHR_materials_clearcoat` |
| `emissionColor`, `emissionLuminance` | `emissiveFactor`, `KHR_materials_emissive_strength` |
| `geometryOpacity` | base color alpha |

The importer reads the factors in the right column. It reads the opaque IOR and
the specular factor from glTF only, and no specular, transmission or thickness
textures.

Not supported: `specular_color`, `coat_color`, `coat_ior` (always 1.5),
anisotropy, fuzz, subsurface, thin film, transmission scatter and dispersion,
and `base_diffuse_roughness`. `emissionLuminance` is not in nits: Freya has no
physical light units.

## Vertex tangents

The bitangent is `cross(normal, tangent) * tangentSign`, along increasing v.
Use -1 where the UVs are mirrored. Imported models get it from their UVs;
meshes built by hand default to +1.

## TexturePool formats and streaming

`CreateTexture(format, width, height, mipLevels)` creates an empty texture
whose levels are filled by `UploadMip` / `UploadMipAsync`. Levels can arrive
in any order, and each must be exactly `MipByteSize(format, w, h)` bytes.

| Format | Layout |
|--------|--------|
| `Rgba8Unorm` | 4 bytes per texel |
| `R8Unorm` | 1 byte per texel |
| `Rgba8Srgb`, `Bc7Srgb` | sRGB-encoded color, sizes as the `Unorm` ones |
| `Bc5Unorm`, `Bc7Unorm` | 16 bytes per 4x4 block; `textureCompressionBC` must be supported (`SupportsFormat`) |

A `Bc5Unorm` texture used as a material's normal map stores only x and y; the
shader rebuilds z. Create the material after the texture, so the pool can see
its format.

```cpp
auto tex = texturePool->CreateTexture(fra::TextureFormat::Bc7Unorm, 1024,
                                      1024, fra::FullMipChainLength(1024, 1024));
fra::UploadTicket ticket =
    texturePool->UploadMipAsync(*tex, 0, data.data(), data.size());
// Later, from any thread:
if (ticket.Status() == fra::UploadStatus::Ready) { /* usable */ }
```

`UploadMipAsync` copies the bytes before it returns, so the caller can free
its buffer at once. `UploadMip` is the same call followed by `Wait`.
`CreateTextureFromEncodedMemory` decodes PNG/JPEG bytes in memory and returns
`nullopt` for data it cannot decode.

## Telemetry and memory budget

```cpp
fra::PoolStats  textures = texturePool->GetStats();   // live, capacity, bytes
fra::PoolStats  meshes   = meshPool->GetStats();      // vertex + LOD index bytes
fra::PoolStats  mats     = materialPool->GetStats();  // count only (gpuBytes = 0)
std::uint64_t   staging  = texturePool->GetStagingBytes();

fra::GpuMemoryBudget budget = texturePool->GetGpuMemoryBudget();

// Once per frame, on the renderer thread:
texturePool->SetMemoryPressureCallback(
    [](const fra::GpuMemoryBudget& b) { /* evict, lower quality, ... */ },
    /*threshold=*/0.9);
texturePool->PollMemoryPressure();
```

`GetStats` walks the live objects, so keep it off per-draw paths.
`GpuMemoryBudget::estimated` is true when `VK_EXT_memory_budget` is not
available, so the budget is the driver's estimate. The callback fires once on
the rising edge (usage reaching the threshold), not on every poll.

Freya does not evict on its own. Releasing an asset with `Destroy` frees its
GPU memory, and the engine decides what to destroy.

## Thread safety

| API | Contract |
|-----|----------|
| `TexturePool::Create*`, `Destroy`, `Contains`, `GetStats`, `GetStagingBytes`, `GetGpuMemoryBudget` | Any thread. Table access is under the pool's lock. |
| `TexturePool::UploadMip`, `UploadMipAsync`, `UploadTicket::Status` / `Wait` | Any thread. Uploads are serialized by an upload mutex. `Wait` blocks only on the GPU fence. |
| `MaterialBuilder::Build`, `Edit`, `Apply`, `MaterialPool::Destroy`, `GetDrawInfo`, `GetStats` | Any thread. Table access is under the pool's lock. |
| `MeshPool::CreateMesh`, `Destroy`, `GetMesh`, `GetStats` | Any thread. Table access is under the pool's lock. Uploads are serialized by an upload mutex that rendering never takes; creation blocks the caller until the GPU has the data. |
| `MeshPool::PrepareModelFromFile`, `PrepareModelFromMemory` | Any thread. Reads only the file or bytes and builds CPU data. |
| `PrepareSkinnedModelFromFile`, `PreparedSkinnedModel::Description` | Any thread. Free function, CPU only. Reads the file and builds the rig and vertex data. |
| `MeshPool::CommitSkinnedModel`, `CreateSkinnedModelFromFile` | Any thread. Creates materials, textures and meshes; blocks like `CreateMesh`. |
| `MeshPool::CommitModel`, `CreateModelFromFile`, `CreateModelFromMemory` | Any thread. Creates materials, textures and meshes; blocks like `CreateMesh`. Meshes of a model share transfer submits. |
| `TexturePool::SetMemoryPressureCallback`, `PollMemoryPressure` | Renderer thread only. |
| Pipeline creation in the passes, `AbstractApplication::SavePipelineCache` | Main or renderer thread. The `VkPipelineCache` is externally synchronized by the Vulkan spec. |

`MeshPoolConcurrencySpec`, `TexturePoolConcurrencySpec` and
`TextureStreamingSpec` exercise concurrent
create/destroy and multi-threaded async uploads on a real device.

## Pipeline cache

Every pipeline is created with one `VkPipelineCache` owned by the device.
Save it at exit and seed the next run with it:

```cpp
// Save (main thread, before shutdown):
std::vector<std::byte> blob = app->SavePipelineCache();
std::ofstream("pipeline.cache", std::ios::binary)
    .write(reinterpret_cast<const char*>(blob.data()),
           static_cast<std::streamsize>(blob.size()));

// Seed (at startup):
options.SetPipelineCachePath("pipeline.cache");   // or SetPipelineCacheData(span)
```

The blob starts with the Vulkan cache header (GPU vendor, device, and
pipeline-cache UUID). A blob from another GPU or driver version is discarded
with a warning and the cache starts empty. A missing file also starts empty.

## Device recreation

When a frame throws `vk::DeviceLostError`, `AbstractApplication::Run` calls
`RecreateDevice()`. It waits for the old device, drops the renderers, evicts
the device-dependent services and registers them again, so the next resolve
builds them on a new device. `OnDeviceRecreated(epoch)` is then called.

After a recreation:

- Every handle from before is stale. Pool slot generations start from the
  device epoch (`GetDeviceEpoch()`), so an old handle never matches a new slot,
  and `Contains` returns false for it.
- Renderers are new. Fetch them again with `GetRenderer`, and recreate assets
  in `OnDeviceRecreated`.
- Pool contents are not copied. Recreate meshes, textures and materials from
  your own sources.

Loss during `StartUp` is not recovered. Use
`EngineOptionsBuilder::SetDebugForceDeviceLostFrame(n)` to simulate a loss after
`n` frames, for testing.

## Vertex

```cpp
struct Vertex
{
    fra::Vec3  position;
    fra::Vec3  color;
    fra::Vec3  normal;
    fra::Vec3  tangent;
    fra::Vec2  texCoord;
    fra::UVec4 joints { 0 };                 // bone indices (static: all 0)
    fra::Vec4  weights { 1.f, 0.f, 0.f, 0.f }; // skin weights (static: 1,0,0,0)
};
```

Static meshes leave `joints` at 0 and `weights` at (1,0,0,0); skinned
draws still gate on instance `boneOffset != kNoSkin`.

## Instancing (GPU-driven MDI)

Prefer `Scene::Upload` for application code (dirty-aware retained list).
ECS / tooling can pack packed `SceneTransform` (40 B: position, scale,
rotation) via `BeginSceneInstances` → `ReserveSceneInstances` →
`UploadSceneInstances` (thread-safe append) → `EndSceneInstances`.
The same Begin/Reserve/Upload/End staging pattern (SpinLock + atomic
slot claim) applies to lights (`LightService::BeginLightUploads`), CPU
bones (`Renderer::BeginBoneMatrixUploads`), and GPU anim instances
(`GpuAnimationSystem::BeginGpuAnimInstanceUploads`).
`ExpandTransforms` (scalar block layout) builds `mat4` on the GPU; then
frustum cull atomic-compacts visible instances into multi-draw indirect
commands.

**Contract:** prefer ascending `entityId` (Freya sorts when needed). Motion
vectors: `prevModel` is matched by `entityId` on the GPU (first frame / new ids:
`prev == model`).

```cpp
#include <Freya/Advanced.hpp>

std::vector<fra::SceneInstanceUpload> instances;
instances.push_back({ .transform = trs, .mesh = mesh, .material = mat,
                      .entityId = id, .techniqueId = 0,
                      .flags = fra::SceneInstanceFlags::CastShadows });
auto adv = fra::Advanced(*renderer);
adv.BeginSceneInstances();
adv.ReserveSceneInstances(static_cast<std::uint32_t>(instances.size()));
adv.UploadSceneInstances(instances);
adv.EndSceneInstances();
```

### Static batches

Geometry that rarely moves (terrain, vegetation, props) can live in a static
batch: its instances stay in the GPU buffers until you change them. The
per-frame upload does not copy, reorder or re-expand them.

```cpp
const auto batch = renderer->CreateStaticInstances(instances);

// Later, only when the batch changes:
renderer->UpdateStaticInstances(batch, newInstances);
renderer->SetStaticInstancesVisible(batch, false);
renderer->DestroyStaticInstances(batch);
```

- Coordinator thread only. A change takes effect at the next
  `EndSceneInstances` or `Scene::Upload`, so keep calling one of them every
  frame, even with nothing dynamic.
- An empty batch is valid. `Update` replaces the whole batch and may change
  its size.
- A null, stale or foreign handle makes the call return `false` (or a null
  handle) without effect.
- Batches are rigid: `boneOffset` is forced to `kNoSkin` and `Skinned` is
  removed.
- Batches never produce object motion vectors, even when `Update` moves them.
- A batch belongs to its renderer (window). After the device is recreated,
  create it again.
- Update or destroy a batch before destroying the meshes or materials it uses.

Static and per-frame instances draw together. `SetStaticInstancesVisible`
hides a batch without freeing it. Use per-frame uploads for anything that
moves every frame.

#### CPU culling

The GPU culls every instance. For very large static sets the CPU can first
drop whole blocks of 64 spatially close instances that are out of view:

```cpp
renderer->SetCpuCulling(true); // off by default

const auto stats = renderer->GetCpuCullStats();
// stats.visibleInstances of stats.staticInstances reach the GPU cull
```

- It covers static batches and the camera culls. Per-frame instances and the
  virtual shadow map are culled on the GPU only.
- Any change to a batch, visibility included, rebuilds the blocks on the next
  frame. A rebuild costs milliseconds at tens of thousands of instances, so
  leave it off for batches that change often.
- It adds work at small counts. Compare GPU times with
  `PollFrameGpuTiming` before turning it on.
