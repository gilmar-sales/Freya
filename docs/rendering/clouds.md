# Volumetric clouds

Freya can draw a procedural volumetric cloud layer over the sky. It is off by
default. Turn it on with `Renderer::SetClouds`, which takes a `CloudSettings`
(`include/Freya/Core/Atmosphere.hpp`) and applies from the next frame.

```cpp
fra::CloudSettings clouds;
clouds.enabled  = true;
clouds.coverage = 0.5f;     // 0 clear .. 1 overcast
renderer->SetClouds(clouds);
```

## Settings

| Field | Default | Meaning |
|---|---|---|
| `enabled` | `false` | Off releases the cloud pass, its noise and the weather map. |
| `coverage` | `0.45` | Fraction of the sky covered by cloud. Changes every frame at no cost. |
| `density` | `1.0` | Extinction scale. Higher is darker and more opaque. |
| `altitude` | `1500` | Bottom of the layer, world Y in metres. |
| `thickness` | `900` | Layer thickness in metres. |
| `scale` | `1.0` | Feature size multiplier of the 3D shape. Larger is broader edges. |
| `detail` | `0.5` | Edge erosion, 0..1. |
| `speed` | `10` | Drift along the global wind direction, m/s. |
| `color` | `(1,1,1)` | Albedo tint. |
| `steps` | `48` | Primary raymarch steps, clamped to 8..128. |
| `clusterExponent` | `1.9` | `b` of the size law `n(D) ~ D^-b`. Larger means more small clouds. |
| `minSize` | `300` | Smallest cloud diameter, metres. |
| `maxSize` | `4000` | Largest cloud diameter, metres. |
| `clumping` | `0.6` | 0 spreads the groups, 1 packs the clouds tightly. |
| `type` | `0.75` | Global cloud type, 0 stratus .. 1 cumulus. |
| `seed` | `1` | Seed of the weather map. |

The clouds drift with the global wind (`Renderer::SetWind`). Their speed comes
from `CloudSettings::speed`; the direction is the wind direction.

`clusterExponent`, `minSize`, `maxSize`, `clumping` and `seed` define the
distribution. Changing one rebuilds the weather map (see below). `coverage`,
`type`, `density` and the regions do not.

## Where the clouds are

Placement comes from a **weather map**, not from the 3D noise.

- The map is 1024 x 1024 texels over 64 km, repeating over the sky. It is
  rebuilt by compute (`Shaders/Volumetric/cloud_weather.comp`) only when the
  distribution or the seed change, and is wrapped toroidally so it tiles
  without a seam.
- **Groups** are Neyman-Scott (Thomas) clusters. Each 4 km parent cell holds a
  group with a probability set by the regional weight `W`. Each group has a
  few children placed by a gaussian offset (spread 1.5 km when `clumping` is
  0, 350 m when it is 1). Every child's diameter is drawn from the truncated
  power law `D = Dmin (1 - u (1 - (Dmin/Dmax)^a))^(-1/a)`, `a = b - 1`. Cells
  are searched 3 each way with wrapped ids, so the map has no seam.
- Each cloud is a disc whose radius is perturbed by a 2 km fBm and by angular
  lobes, so small clouds are not circles. Discs combine with a soft max.
- **Regional weight** `W` is a domain-warped fBm with features of 5 to 40 km.
  It sets how many groups exist, and it raises the cloud type. It is part of
  the weather map, so it drifts with the wind. The authored regions of the
  Frigga weather zones are separate and are not wind-advected.
- The map has four channels: **R** is a rank field (below), **G** is the cloud
  type and height (larger clouds are taller), **B** is density variation.

### Coverage is a rank

R is the cumulative distribution of the raw cloud field, computed by a 1024-bin
histogram and a shared-memory scan in the same compute shader. It is uniform
on 0..1, so cloud is present where `R > 1 - coverage`, and that covers the
fraction `coverage` of the sky for any coverage in 0..1. Coverage therefore
only moves a threshold: it does not rebuild the map. Regions can set their own
coverage above the global value, even when the global value is 0.

### Measured (CPU port of the same algorithm, seed 1, default distribution)

The port is a throwaway C++ program that mirrors the shader's arithmetic. It
is not part of the build.

| Coverage | Covered fraction | Blobs | Blob area p10 / p50 / p90 (km²) | p90 / p10 |
|---|---|---|---|---|
| 0.2 | 0.2000 | 340 | 0.08 / 0.35 / 6.3 | 77 |
| 0.5 | 0.5001 | 164 | 0.08 / 0.25 / 4.3 | 55 |
| 0.9 | 0.9000 | 30 | 0.07 / 0.17 / 1.4 | 19 |

At 0.9 the clear sky breaks into holes inside one connected overcast; the
largest component covers most of the tile. The seam check (mean step across the
tile edge against the mean step in the interior) shows no discontinuity at the
wrap. These numbers are of the map; the share of the sky seen on screen also
depends on the view and on the noise that sculpts each cloud.

## How it renders

- **Noise** is baked once, when clouds are first enabled: a 128³ shape volume
  (Perlin-Worley base plus Worley octaves) and a 32³ Worley detail volume. The
  march only samples them, with repeat addressing. Disabling clouds frees them.
- **March** (`Shaders/Volumetric/cloud_march.comp`) runs once per frame at half
  the render resolution, into an rgba16f image per frame in flight. Each texel
  holds the in-scattered radiance (rgb, linear HDR) and the transmittance (a).
  It is recorded in the composite stage, before the composite pass begins.
- **Column first.** Each sample reads the weather map (2D) before any 3D
  fetch. Outside the footprint the sample ends there.
- **Coverage remap.** Inside the footprint, density is the 3D billow noise
  remapped by the footprint times the vertical profile, so outlines and tops
  are billows, not the map's contour. Above a coverage of about 0.55 the gaps
  of the noise close progressively, up to an overcast sky.
- **Vertical profile** by cloud type: stratus is a thin slab (top at 22% of the
  thickness), stratocumulus rises to about 60%, cumulus reaches the top with a
  rounded cap. The type comes from the global value, the region, and the map's
  G channel.
- **Erosion.** The detail volume erodes the edges.
- **Tile breaking.** The shape tile is 2.9 km and the detail tile 730 m. Neither
  divides the 64 km map period, and the shape gets a smooth, large-period phase,
  so the 3D repeats do not line up over the sky. The base step is capped at
  160 m so grazing rays do not skip billows.
- **Steps grow with distance**: the step length goes from 1x at 4 km to 3x at
  20 km. Empty space takes double steps.
- **Lighting**: a six-step march toward the sun, shape-only, with the same
  column test. Dual-lobe Henyey-Greenstein (forward 0.8, back -0.3), three
  multiple-scattering octaves, a powder term for dark edges, and a sky-coloured
  ambient that depends on height. The sun warms towards the horizon and fades
  when it sets.
- **Integration** is analytic per step, `L += T * S * (1 - exp(-sigma dt))`.
- **Composite** (`Shaders/DeferredCompressed/composing.frag`) blends the layer
  over sky pixels only, before tonemapping: `sky * T + L`. Far geometry that
  fades into the sky (`SkyFade`) fades into the same clouded sky: the march also
  covers texels whose geometry is farther than `skyFadeStart`. The output is
  bilinearly upsampled.
- **Fog.** With `RenderFlags::Fog` on and `FogSettings::density > 0`, sky and
  clouds are seen through the same height fog as the geometry, so the horizon
  takes the fog colour and distant clouds dissolve into it. The sky ray is
  integrated over 2000 units (`kSkyFogDistance`), from `distanceStart`, with the
  same `baseHeight` and `heightFalloff`; below the horizon it counts as level.
  This applies with or without clouds, so enabling fog also changes the sky.
  Raise `heightFalloff` or lower `density` to keep more of the sky clear. The
  sun in-scatter on the sky uses the sky sun direction at unit intensity.

The layer fades out with distance (about 30 km). Rays that miss the slab are
skipped; the march stops when transmittance drops below 0.01; the step count
drops near the zenith; the start offset is dithered per pixel (static, no
temporal accumulation); and groups of texels that all see geometry return
early.

## Weather map lifecycle

- `CloudPass::Execute` compares the distribution and the seed with the values
  the map was built from. A change calls `rebuildWeather`, which idles the
  device (frames in flight may still sample the map), records four compute
  passes in one command buffer (cells, raw clusters, histogram, remap) with full
  memory barriers between them, and submits it with `SubmitAndWait`.
- Coverage, type, density, regions and drift are not inputs, so a weather cycle
  that changes them every frame never rebuilds the map.
- A rebuild costs a device idle plus the four passes. It runs only when the
  distribution or the seed change, which is rare.
- The map images are created in `GENERAL` and stay there. The march samples them
  in `GENERAL` through the scene set (binding 4).

## Sky modes and the sun

Clouds work with `SkyMode::Procedural` and with `SkyMode::Clear`. With Clear,
the cloud in-scatter is tonemapped on its own and composited over the clear
colour. The cloud colours (zenith, horizon) come from the window sky options
either way.

The sun comes from `WindowOptions::skySunDirection`. `skySunIntensity` sizes
the sky's sun disc and defaults to 0; the clouds use at least 1, so they are lit
by the sun either way.

## Limits

- Clouds appear only where the depth buffer is empty. Geometry is never
  partially covered by a cloud in front of it, and a cloud behind geometry
  is not drawn over that geometry.
- The layer is an infinite slab. There is no cloud shadowing on the ground
  and no cloud-to-geometry lighting.
- Clouds are not drawn in deferred debug views or in the UI model preview.
- Half-resolution output with bilinear upsampling. Sky edges and thin cloud
  wisps can look soft.
- The weather map has 62.5 m texels. A 300 m cloud is about five texels across,
  so its outline is coarse; the lobes and the shape sculpt only soften it.
- `scale` changes the 3D shape only. The weather map's features do not scale.
- The 2D cirrus layer was not built.
- There is no temporal reprojection, so the per-pixel dither stays static.
- The one-time noise bake runs on the graphics queue and blocks the first
  frame it is needed. Each weather map rebuild idles the device. Neither is
  measured in this document.

## Files

- `include/Freya/Core/Atmosphere.hpp`: `CloudSettings`, `CloudRegion`.
- `src/Freya/Core/Passes/CloudPass.{hpp,cpp}`: the per-frame march, the weather
  map rebuild, outputs and uniform block (`CloudUniforms`, 496 bytes, mirrored
  in the shader's `CloudBlock`). `CloudWeatherPush` mirrors the weather shader's
  push constants.
- `src/Freya/Builders/CloudPassBuilder.{hpp,cpp}`: noise bake, weather images,
  bins and cells buffers, pipelines and sets.
- `src/Freya/Core/Passes/CompositePass.{hpp,cpp}`: `SetCloudImage`, binding 5.
- `Shaders/Volumetric/cloud_noise.comp`: the 3D noise bake.
- `Shaders/Volumetric/cloud_weather.comp`: the weather map (four modes).
- `Shaders/Volumetric/cloud_march.comp`: the march.
- `Shaders/Include/cloud_regions.inc`: `CloudRegionData` and `applyRegion`.
