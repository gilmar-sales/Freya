# Screen-space reflections

Screen-space reflections (SSR) add reflections of visible geometry on glossy
surfaces. They are off by default. Enable them with
`WindowOptionsBuilder::SetEnableSsr(true)` or toggle them at runtime with
`Renderer::SetSsr(bool)`. The debug overlay (F1) has a "Screen-space
reflections" combo that does the same.

```cpp
options.SetEnableSsr(true)
       .SetSsrSettings({ .maxRoughness = 0.4f,
                         .maxDistance  = 40.0f,
                         .maxSteps     = 48,
                         .thickness    = 0.5f,
                         .intensity    = 1.0f,
                         .halfRes      = true });
```

| Field          | Default | Meaning                                                                 |
|----------------|---------|-------------------------------------------------------------------------|
| `maxRoughness` | 0.4     | Surfaces at or above this roughness get no SSR. Full strength up to 60% of it. |
| `maxDistance`  | 40      | World-space length of the ray. Hits fade out over its last 20%.         |
| `maxSteps`     | 48      | Linear steps along the ray. Bisection refines the hit afterwards.       |
| `thickness`    | 0.5     | How far behind a depth surface a ray may pass and still count as a hit. |
| `intensity`    | 1.0     | Scales the confidence of a hit. The result is clamped to 1.             |
| `halfRes`      | true    | Trace at half the render resolution.                                    |

## How it works

The pass runs after the deferred lighting stage and before motion blur. It
has two parts.

1. **Trace (compute, `Shaders/DeferredCompressed/ssr.comp`).** For each pixel
   that has a non-sky, lit, PBR surface, one ray is reflected off the G-buffer
   normal and marched in screen space against the depth buffer. On a hit, the
   sample is the lit scene colour (RT3) at the hit UV. The shader writes the
   *change* that replaces the IBL specular term:

   ```
   delta = conf * (hitRadiance * specCoef * ao - iblSpecular)
   ```

   `iblSpecular` is the prefiltered IBL reflection the lighting pass already
   added, computed exactly as the lighting shader computes it. Misses write
   zero and keep the IBL reflection.

2. **Apply (`ssr_apply.vert/.frag`).** A fullscreen triangle adds `delta` to
   the scene with additive blending (`ONE`, `ONE`). The scene is never read
   and written in the same pass.

Confidence is the product of an edge fade, a roughness fade, a distance fade
and `intensity`, clamped to `[0, 1]`. The same fades are implemented on the
CPU in `src/Freya/Core/Lighting/SsrMath.hpp` and covered by
`tests/unit/Rendering/SsrMathSpec.cpp`.

## Debug view

`DeferredDebugView::SsrRaw` (overlay: "SSR Raw") shows the reflection term
alone. The lit scene is still rendered and traced, then the apply pass replaces
it with the SSR output, so everything except reflections is black. The pass
runs for this view even with `RenderFlags::Ssr` off. Negative parts of the
change to the IBL specular clamp to black, so the view shows what SSR adds on
top of IBL.

## Limits

- The march is linear in screen space. The roadmap's hierarchical Hi-Z trace
  is not implemented.
- There is no temporal accumulation or denoise. Glossy reflections are not
  blurred by cone tracing.
- Fog and volumetric fog are not applied to the SSR delta.
- A reflection can only show what is on screen. Anything outside the frustum,
  or occluded from the camera, is not reflected and falls back to IBL.
- Rays that land on a surface facing the same way as the ray are rejected, so
  a reflecting floor does not reflect itself.

## Verification

- Unit: `SsrMathSpec` covers the push block layout (32 bytes, matching the
  shader), the fades, confidence, the trace extent and the group count.
- GPU: `FreyaGpuTests --gtest_filter='Ssr.*'` renders a polished metal floor
  under a bright emitter, with SSR off and on. It reads back the lit scene and
  checks that the floor is dark without SSR and bright with it.

## Performance

Not measured. Freya has no timestamp query helper yet, so the roadmap's
"< 1 ms at 1080p, half resolution" target is unverified.
