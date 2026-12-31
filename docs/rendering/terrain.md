# Terrain

A heightfield terrain split in two parts: `TerrainData` (CPU) holds the
landscape and every editing operation; `Terrain` (GPU) mirrors it on screen.

```cpp
#include <Freya/Freya.hpp>

fra::TerrainData data({ .resolution = 257, .chunkSize = 64,
                        .width = 256, .depth = 256,
                        .minHeight = -64, .maxHeight = 192 });
data.Raise({ .center = { 0, 0 }, .radius = 20 }, 8.0f);

auto pool    = serviceProvider->GetService<fra::TerrainPool>();
auto terrain = pool->Create(); // nullptr past kMaxTerrains (8)

fra::TerrainLayer grass { .tint = { 0.2f, 0.4f, 0.1f } };
terrain->SetLayers(std::array { grass });

// Every frame, on the render thread.
terrain->Sync(data); // uploads only the chunks that changed
terrain->Append(instances, transform, entityId);
renderer->UploadSceneInstances(instances);
```

## Static batches

The chunk instances from `Append` only change when the terrain is edited or
moved. Put them in a static batch so the per-frame upload skips them:

```cpp
std::vector<fra::SceneInstanceUpload> instances;
terrain->Append(instances, transform, entityId);
const auto batch = renderer->CreateStaticInstances(instances);

// After `Sync` applies an edit, append again and replace the batch before the
// frame's upload ends (`Sync` may have replaced chunk meshes):
instances.clear();
terrain->Append(instances, transform, entityId);
renderer->UpdateStaticInstances(batch, instances);
```

The contract is the one in [assets.md](../content/assets.md#static-batches): an update
takes effect at the next `EndSceneInstances` or `Scene::Upload`.

## Data

The terrain is centred on its local origin. Heights are stored per sample,
holes per cell, and each sample carries the weights of up to
`kTerrainMaxLayers` (8) layers. `TerrainData` does not touch the GPU: it may be
edited on any thread, one writer at a time.

| Group | Operations |
|---|---|
| Sculpt | `Raise`, `Smooth`, `Flatten`, `Noise`, `Terrace`, `Stamp`, `Ramp` |
| Simulate | `ThermalErosion`, `HydraulicErosion`, `Generate` |
| Surface | `Paint`, `AutoPaint` (height and slope rules), `SetHoles` |
| Query | `SampleHeight`, `SampleNormal`, `SlopeDegrees`, `IsHole`, `Raycast` |
| Undo | `Capture`, `Apply` |
| Exchange | `Resample`, `ImportRaw16`, `ExportRaw16`, `Serialize`, `Deserialize` |

Brushes are circles in local XZ with a radius, a hardness (the fully affected
core) and a `TerrainFalloff`. Operations return the `TerrainRect` of samples
they changed, so an editor can record one patch per stroke.

`Revision`, `GeometryRevision` and `WeightRevision` are unique across
instances. Equal revisions mean equal content, which lets renderers, physics
and navigation rebuild only what changed, including after an undo.

## Rendering

Chunks are ordinary `MeshPool` meshes, so they use the GPU frustum and Hi-Z
culling, screen size LODs, virtual shadow maps and picking of any other
instance. Skirts hide the seams between LODs, and holes are degenerate
triangles, so editing never changes vertex or index counts
(`MeshPool::UpdateMesh`).

The surface is drawn by a built in G-buffer technique: height based layer
blending, optional triplanar projection per layer, anti tiling, large scale
colour variation and a brush outline (`Terrain::SetCursor`).

## Limits

- At most 8 terrains alive, 8 layers each, 2049 samples per side.
- Chunk mesh storage is reused by later terrains of the same chunk size, not
  freed.
- There is no streaming, spline, road or water support.
