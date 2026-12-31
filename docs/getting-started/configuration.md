# Configuration

Configure Freya using the `WindowOptionsBuilder`:

```cpp
freya.WithOptions([](fra::WindowOptionsBuilder& freyaOptions) {
    freyaOptions.SetTitle("My Window")
        .SetWidth(1920)
        .SetHeight(1080)
        .SetVSync(true)
        .SetFullscreen(false)
        .SetDrawDistance(1000.0f);
});
```

## Available options

| Option | Type | Default | Description |
|--------|------|---------|-------------|
| `title` | `std::string` | `"Freya Window"` | Window title |
| `width` | `std::uint32_t` | `800` | Window width |
| `height` | `std::uint32_t` | `600` | Window height |
| `windowFlags` | `WindowFlags` | `VSync \| Fullscreen` | Presentation flags (`SetVSync()` / `SetFullscreen()` / `SetWindowFlags()`) |
| `frameCount` | `std::uint32_t` | `2` | Frames the CPU may record ahead of the GPU |
| `imageCount` | `std::uint32_t` | `3` | Swapchain images asked for, clamped to the surface |
| `clearColor` | `fra::Vec4` | `{0,0,0,0}` | Sky color of the window (rgb); default background of model previews (rgba) |
| `drawDistance` | `float` | `1000.0f` | Render distance |
| `maxLights` | `std::uint32_t` | `1024` | Max analytical lights (clamped to `kMaxLights` = 4096) |
| `iblIntensity` | `float` | `0.7f` | Image-based lighting scale |
| `exposure` | `float` | `0.7f` | HDR exposure before the tonemapper |
| `tonemapper` | `Tonemapper` | `Aces` | `Aces`, `AgX` or `KhronosNeutral`; `Renderer::SetTonemapper` changes it at runtime |
| `environmentMapPath` | `std::string` | `./Resources/Environments/studio_small_09_4k.hdr` | Radiance `.hdr` (empty = procedural sky) |
| `ambientColor` | `fra::Vec3` | `{1,1,1}` | Flat ambient tint |
| `ambientIntensity` | `float` | `0.03f` | Flat ambient fill |
| `renderFlags` | `RenderFlags` | `Shadows \| Ssao \| Bloom` | Pipeline features (`SetEnableShadows/Ssao/Bloom()` / `WithReverseZ()`) |
| `shadowQuality` | `ShadowQuality` | `High` | Last active [shadow preset](../application/core.md#shadows). The renderer reports `Off` when `RenderFlags::Shadows` is clear. |
| `shadowMinVisibility` | `float` | `0.0f` | Minimum shadow visibility floor |
| `vsmPhysicalPages` | `std::uint32_t` | `2048` | Virtual shadow map page pool, shared by all lights (64 KiB/page, 64–4096) |
| `vsmResolutionScale` | `float` | `1.0f` | VSM texel size vs. screen pixel (2 = half res) |
| `vsmLocalTexelScale` | `float` | `2.0f` | Local texel size relative to the sun |
| `vsmMaxLocalViews` | `std::uint32_t` | `64` | Local shadow views (0–64, six per point light) |
| `vsmFilter` | `VsmFilter` | `Pcf4x4` | `Hard`, `Pcf2x2` or `Pcf4x4` |
| `depthPrecision` | `DepthPrecision` | `Standard` | D24 default; `Low` for D16, `High` for D32F via `SetDepthPrecision()` / `SetHighPrecisionDepth()` |
| `textureAnisotropy` | `float` | `16.0f` | Process-wide (`EngineOptions`): anisotropic filtering of pool textures, 1 = off (`SetTextureAnisotropy()`) |
| `shaderRoot` | `std::string` | `./Resources/Shaders` | SPIR-V directory root |
| `shaderSourceRoot` | `std::string` | `""` | GLSL tree compiled at runtime in place of matching `.spv` ([Shaders](../shaders/shaders.md)) |
| `shaderHotReload` | `bool` | `false` | Rebuild pipelines when a loaded shader file changes ([Shaders](../shaders/shaders.md)) |
| `ssaoResolutionDivisor` | `std::uint32_t` | `2` | SSAO res = full / N (1,2,4) |
| `ssaoRadius` | `float` | `0.5f` | Hemisphere radius (view-space meters) |
| `ssaoBias` | `float` | `0.025f` | View-Z acne bias |
| `ssaoPower` | `float` | `1.0f` | Occlusion curve power |
| `ssaoIntensity` | `float` | `1.0f` | Occlusion strength |
| `deferredDebugView` | `DeferredDebugView` | `None` | G-buffer / SSAO / shadow visualization |
| `bloomQuality` | `BloomQuality` | `Medium` | Pyramid preset used when bloom is enabled |
| `bloomResolutionDivisor` | `std::uint32_t` | `2` | First bloom level = output resolution / N |
| `bloomThreshold` | `float` | `0.75f` | Linear HDR threshold, 0 includes the full scene |
| `bloomExtractScale` | `float` | `1.0f` | Extract gain |
| `bloomScatter` | `float` | `0.8f` | Weight of the coarser level at each reconstruction step (0–1) |
| `bloomStrength` | `float` | `0.8f` | Bloom mix in composite |
| `meshLodPixelRef` | `float` | `128.0f` | Screen diameter (px) keeping LOD0 |
| `meshLodStep` | `float` | `1.75f` | Diameter shrink per LOD step (> 1) |
| `textureMipBias` | `float` | `0.0f` | Mip bias of material textures, added to the upscaler's; negative is sharper (-4–4, `SetTextureMipBias()`) |
| `animFlags` | `AnimFlags` | `Lod \| QuantizeJoints` | Animation features (`SetAnimLodEnabled()` / `SetQuantizeGpuAnimJoints()`) |
| `animLodHz` | `float[4]` | `{60,30,15,8}` | Pose updates/sec per tier (Near→Far) |
| `animLodExitDist` | `float[3]` | `{20,38,55}` | Leave-tier distances (meters) |
| `animLodEnterDist` | `float[3]` | `{17,32,48}` | Enter-tier distances (hysteresis) |
| `animBakeHz` | `float` | `30.0f` | Clip bake rate for `BakeClip` callers |

Use `SetShadowQuality` / `SetSsaoQuality` /
`SetBloomQuality` / `SetAnimationQuality` (`Low`–`Ultra`, plus `Off` to
disable the feature) for presets; individual setters still override fields
after the preset. Runtime mirrors live on `Renderer`.
