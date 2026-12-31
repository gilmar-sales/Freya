# Foliage wind

Foliage sways on the GPU. The CPU sets one global wind; each instance opts in
with a weight and a pivot height packed into its flags.

## API

- `fra::WindSettings` (`include/Freya/Core/Atmosphere.hpp`): `direction` (world
  XZ), `strength` (metres of sway for a 1 m plant, 0 = off), `speed` (gust
  travel, m/s), `gustStrength` (0..1), `gustSize` (metres between gust fronts),
  `turbulence` (0..1, leaf flutter).
- `fra::PackWind(flags, weight, pivotHeight)` returns the instance flags with
  wind bits set. `weight` 0..1; `pivotHeight` is the height of the instance
  pivot above the plant base, in metres.

## Flag layout

| Bits  | Content                                              |
|-------|------------------------------------------------------|
| 0..7  | Existing `SceneInstanceFlags`                        |
| 8..15 | Wind weight, `weight * 255`. 0 = no wind            |
| 16..31| Pivot height above the plant base, centimetres       |

`Shaders/Include/wind.inc` decodes these bits. The base of a plant sits at
`instanceOrigin.y - pivotHeight`. Vertices at or below the base do not move.

## Shader side

`windDisplace(worldPos, instanceOrigin, flags, windParams, offset, windExtra,
clock, weights)` lives in `Shaders/Include/wind.inc`. It takes the uniform values
as arguments, so it does not depend on a block name. It is applied in the
G-buffer, depth prepass and OIT vertex shaders, after skinning and the model
matrix.

`weights` is `Vertex::weights`. The vertex shaders pass `inWeights` only for
rigid instances (`boneOffset == 0xFFFFFFFF`) and `vec4(0)` otherwise, because
bone weights are never foliage data.

## Analysed foliage

`Freya/Asset/FoliageAnalysis.hpp` writes the foliage data of a rigid mesh into
`Vertex::weights` on import, from geometry only (see `Freya/Asset/FoliageAnalysis.hpp`):

| `weights.w` | Meaning | Motion |
|---|---|---|
| `-2` | Model without leaves (`kFoliageStatic`) | none |
| `-1` | Analysed (`kFoliageAnalysed`) | see below |
| `>= 0` | Not analysed: generated grass, primitives | the original path |

For analysed meshes, `weights.y` is the leaf weight and `weights.z` the card
phase:

- **Trunk, branch, rooted base (`y = 0`):** `kTrunkShare` (0.25) of the main
  bending, no flutter. A 5 m trunk at strength 0.08 m moves 27 cm peak, against
  108 cm before.
- **Leaf or blade tip (`y > 0`):** the branch bending at the same height, plus at
  most `kLeafSlack` (0.04 m) of the rest of the full bending, so a card stays
  within 4 cm of its branch. Then a per-card motion: 4 cm along the wind and 2 cm
  across it, both scaled by `strength / 0.08 * weights.y`, plus 1.5 cm vertical.
  Gusts raise the motion by up to 60%.
- **Blade root (`y = 0`):** trunk rule. It sits at the ground, so it does not move.

Turbulence does not affect analysed meshes; cards move by the per-card motion.

- Weight 0 or strength 0 returns `worldPos` unchanged, with no arithmetic.
- `depth.vert` and `gbuffer.vert` compute `gl_Position` the same way and both
  declare `invariant gl_Position`. The depth-equal G-buffer pass depends on it.
- Motion vectors use the previous position with last frame's gust offset and
  clock (`windOffset.zw`, `windExtra.w`). Static batches, where the previous
  model matrix equals the current one, still get motion from the wind.

## Uniforms

The `ProjectionUniformBuffer` ends with three vec4s after `renderParams`:

- `windParams`: xy unit direction (XZ), z strength, w gust strength.
- `windOffset`: xy distance the gusts travelled, zw the same one frame ago.
- `windExtra`: x gust size, y turbulence, z wind clock (s), w clock one frame
  ago.

std140 offsets: `windParams` 400, `windOffset` 416, `windExtra` 432.

## Technique

Based on GPU Gems 3 ch.16 (Crysis vegetation).

1. **Main bending.** The displacement scales with `h*h/(h+1)*2`, where `h` is
   the height above the base. It is cantilever-like near the root and linear
   for tall plants, and equals 1 at `h = 1`.
2. **Gusts.** Smooth 2D value noise (integer hash, no textures) sampled at
   `(plantXZ - gustOffset) / gustSize`. Gust fronts travel downwind with the
   offset.
3. **Sway.** A smoothed triangle wave, with a per-plant phase from the noise.
   The crosswind part is about 25% of the main sway. Terms use the plant XZ,
   so all parts of one plant move together.
4. **Flutter.** A faster, per-point wave scaled by `turbulence`, and by
   `saturate(h)`.
5. **Clamp and length.** The horizontal reach is clamped to `0.5 * h`. The point
   is lowered by `|d|^2 / (2 * max(h, 0.1))`, so blades bend instead of
   stretching.

Analysed foliage (see above) uses steps 1 to 3 and 5, with the trunk share and the
leaf slack. It skips step 4 and adds the per-card motion, which uses two
triangle waves phased by `weights.z`.

Numbers from the CPU port (`wind.inc` in float64, strength 0.08 m, gust 0.5,
peak over the clock):

| Height | Trunk | Leaf | Blade tip | Blade mid | Today (grass path) |
|---|---|---|---|---|---|
| 0.5 m | 1.1 cm | 8.8 cm | 9.8 cm | 7.0 cm | 4.8 cm |
| 2 m | 8.6 cm | 16.9 cm | 17.9 cm | 15.1 cm | 35.2 cm |
| 5 m | 26.9 cm | 35.0 cm | 35.6 cm | 33.0 cm | 107.7 cm |

Leaf main bending minus trunk: at most 1.3 cm at 0.5 m and 4.0 cm at 2 m and 5 m.
Card motion peak: 4.8 cm at strength 0.08; it scales with strength, so 18 cm at
0.30 m.

## Limitations

- **Shadows stay static.** Virtual shadow map pages are cached, so the shadow
  shader does not apply wind (`vsm_raster.vert` is unchanged). Shadows of moving
  foliage lag the visible geometry.
- **Culling bounds are not expanded.** A plant can sway out of its static
  bounding box by up to about `strength` metres.
- **Picking does not apply wind** (`pick.vert` is unchanged).
- **Sway is capped at half the plant height.** A 1 m plant with
  `strength = 1` moves at most 0.5 m, because of the clamp.
