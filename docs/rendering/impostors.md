# Impostors

An impostor replaces a distant mesh with a quad that shows a pre-rendered view
of it. `fra::ImpostorBaker` renders an object from a grid of octahedral view
directions into texture atlases, and `MeshPool::SetImpostor` makes the atlas
the level after the last mesh LOD.

An impostor can also be the last entry of an
[explicit LOD chain](../content/assets.md#explicit-lod-chains).

## Baking

Bake while loading, after a window exists, on the thread that owns the GPU.

```cpp
std::vector<fra::ImpostorBakePart> parts;
for (const auto& submesh : meshPool->CreateModelFromFile("tree.glb"))
    parts.push_back({ .mesh = submesh.mesh, .material = submesh.material });

fra::ImpostorBaker baker(GetMainServiceProvider());
const auto result = baker.Bake(parts, { .mode = fra::ImpostorMode::Hemisphere,
                                        .gridSize  = 8,
                                        .frameSize = 64 });
```

All parts of an object go into one call, so they share one atlas and one
bounding sphere. Release the textures with `TexturePool::Destroy`.

| Option | Default | Meaning |
|---|---|---|
| `mode` | `Hemisphere` | `Hemisphere` for objects on the ground, `Sphere` for objects seen from any side. |
| `gridSize` | 8 | Frames per atlas side (2 to 32). |
| `frameSize` | 64 | Texels per frame side (power of two, 8 to 1024). |
| `supersample` | 4 | Samples per texel side (1 to 4). |
| `keepPixels` | `false` | Also return the texels, for tools and tests. |

`gridSize * frameSize * supersample` is limited to 8192. A bake with the
defaults renders 2048x2048 and stores three 512x512 RGBA8 atlases.

## Drawing

```cpp
std::vector<fra::MeshHandle> meshes; // the meshes of `parts`, same order
meshPool->SetImpostor(meshes, result->atlas, 24.0f);
```

Below that screen diameter, in pixels and measured like the mesh LODs on the
bounds of the whole object, the camera view draws one quad instead of the
parts. The switch is decided per instance on the GPU, and all impostors of the
frame are one instanced indirect draw. The quad writes albedo, normal,
material, depth and velocity to the G-buffer, so lighting, shadow receiving
and SSAO work as on the mesh.

- Instance every part of the object with the same transform. The first mesh of
  the list draws the quad, so its material must be opaque or mask.
- The parts must have been baked with identity transforms.
- A mesh belongs to one object. The impostor shows the baked materials
  whatever material an instance uses, and does not follow later material edits.
- Call `ClearImpostor` before destroying the atlas textures.
- Up to 256 objects can have an impostor.

What impostors do not do yet:

- The switch is immediate, with no dithered cross-fade.
- Only the nearest frame is sampled: the image jumps when the view direction
  crosses to another frame. There is no parallax.
- Shadow casting and picking still use the meshes. Shadow casters pick a LOD by
  their size in shadow texels, not by what the camera shows.
- Custom G-buffer material techniques and clearcoat are lost in the impostor.
- Model previews draw the meshes.

## Atlas layout

| Map | RGB | A |
|---|---|---|
| `albedo` | base colour, sRGB encoded | coverage |
| `normalDepth` | object-space normal, `n * 0.5 + 0.5` | depth |
| `material` | roughness, metalness, occlusion | unused |

The textures are unorm: decode albedo from sRGB in the shader. Depth is linear
along the frame direction, 0 at `center + direction * radius` and 1 at
`center - direction * radius`.

Frame `(column, row)` looks along `-ImpostorFrameDirection(column, row,
gridSize, mode)`, with the image axes of `ImpostorFrameBasis`. Frames sit on
the grid vertices of the octahedral square (`Freya/Asset/Impostor.hpp`), so any
direction lies between baked frames. A frame spans `frameHalfExtent` to each
side of `center`.

## Filtering

- Coverage comes from the supersampled render.
- Empty texels take the colour of the nearest covered texel of the same frame.
- Mips are built per frame, down to 4x4 texels, and keep the fraction of
  texels that pass an alpha test at 0.5.

## Limits

- LOD0 is baked. Blend materials are skipped and emissive is not captured.
- Skinned meshes are baked in their bind pose.
- The bounding sphere comes from the mesh bounds, so frames have some unused
  border, more so for elongated objects.
