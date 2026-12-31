# Rendering

Lighting and environment features of the renderer. Most are off by default or
set through `WindowOptions`; each page lists its setters, defaults and limits.

## Lighting

- [Physical light units](physical-units.md): catalogue and light-meter values instead of relative units.
- [Screen-space reflections](ssr.md): reflections of visible geometry on glossy surfaces.

## Environment

- [Volumetric clouds](clouds.md): a procedural cloud layer over the sky.
- [Terrain](terrain.md): heightfield terrain with CPU editing and GPU drawing.
- [Foliage wind](wind.md): GPU sway driven by one global wind.
- [Impostors](impostors.md): distant meshes replaced by pre-rendered quads.
