# Physical light units

A window uses either relative lighting units (the default) or physical ones,
where a scene is described with catalogue and light meter values and exposed
like a camera.

```cpp
o.SetLightUnits(fra::LightUnits::Physical)
    .SetEv100(fra::Ev100FromCamera(16.0f, 1.0f / 125.0f, 100.0f));
```

**One world unit is one metre**, as in glTF.

## Units

| What | Relative | Physical |
|---|---|---|
| Directional light `color * intensity` | unitless | lux |
| Point / spot light | scaled by `radius` | candela; `radius` is ignored |
| Area light | unitless radiance | nits (cd/m²) |
| Emissive factor × map | radiance | nits, as glTF defines it |
| Ambient intensity | unitless | lux |
| Procedural sky colors × intensity, sky sun glow | radiance | nits |
| Fog and volumetric ambient colors | radiance | nits |
| `.hdr` environment | × `iblIntensity` | nits, or calibrated to a lux value |
| Exposure | `exposure` multiplier | EV100 |

In a Physical window `SetExposure` and `SetIblIntensity` have no effect.

`Freya/Core/Photometry.hpp` converts lumens: `LumensToCandela` (point),
`SpotLumensToCandela` (the cone angle does not change the brightness) and
`AreaLumensToNits`.

## Typical values

Orders of magnitude, to start from:

| Scene | Value |
|---|---|
| Direct sunlight | 100 000 lux |
| Overcast day | 1 000 to 10 000 lux |
| Office | 300 to 500 lux |
| Living room at night | 20 to 100 lux |
| 800 lm bulb (a 60 W incandescent) | `LumensToCandela(800)` ≈ 64 cd |
| Clear sky | about 8 000 nits |
| Overcast sky | about 2 000 nits |
| Sunny day | EV100 15 |
| Overcast | EV100 12 to 13 |
| Lit interior | EV100 6 to 8 |

A white surface under `E` lux shows about `E / π` nits. An emissive factor of
1 is 1 nit, which is black in daylight: give lamps and screens real values.
The G-buffer stores emissive in `B10G11R11`, so it tops out near 65 000 nits.

## Exposure

`exposure = 1 / (1.2 * 2^EV100)`. One stop more of EV100 halves the image.

With `SetAutoExposure(true)` the scene is metered in EV100
(`log2(average nits) + 3`, K = 12.5) inside `SetAutoExposureEv100Range`
(-4 to 18), adapting with `SetAutoExposureSpeeds` and offset by
`SetAutoExposureCompensation`. `SetEv100` then only seeds the metering. Call
`Renderer::ResetExposure()` after a camera cut.

The metered exposure is read back and applied to a later frame before anything
is written (pre-exposure), so half float targets cover a lamp and the sun.

Only what is in the scene color is metered: the sky the composite paints where
there is no geometry is not.

## Lights

Point and spot lights fall off with the inverse square of the distance. Set
`Light::range` where you can. Left at 0, a light ends where its illuminance
drops below `SetLightCutoffLux` (0.1), whatever the exposure;
`LightService::GetLightRange` returns it.

## Sky, sun and environment

The first enabled directional light is the sun: it lights and tints the
clouds, places the sky's sun glow and feeds the sun in-scatter of the fog.

An `.hdr` map usually has no absolute scale. `SetEnvironmentIlluminance(lux)`
scales it so a surface facing up receives that much from it; reflection probes
take the same scale. A map with the sun baked in adds to the directional light:
a warning is logged when its peak is far above its mean.

## What stays relative to the exposure

Unlit materials, billboards, particles, UI and the clear color keep their
authored brightness, whatever the EV100.

- For a surface that emits a given number of nits, use a lit material with a
  black albedo and an emissive factor.
- For Vfx billboards, ribbons and ropes, set `BillboardFlags::Nits`; for
  particles, `ParticleEmitter::colorInNits`.

A screen filled with exposure-relative content has no luminance of its own,
and auto exposure drifts toward a limit of its range over it.

## Migrating a scene

1. Make sure the scene is in metres.
2. `SetLightUnits(fra::LightUnits::Physical)` and pick an EV100, or turn auto
   exposure on.
3. Give each light real values; drop the tuned `radius`.
4. Raise hand-made emissive factors to nits. Materials live in a shared pool:
   the same factor looks very different in a Relative and a Physical window.
5. Give fog colors and ambient in nits and lux.
6. Calibrate the environment with `SetEnvironmentIlluminance`.

`PbrShowcase daylight` and `PbrShowcase lamp` are two small physical scenes.
