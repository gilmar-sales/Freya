# Services

Freya registers services via Skirnir. Resolve **scoped** services
(`Window`, `Renderer`, `EventManager`, `LightService`, `WindowOptions`) from
the window scope — `GetMainServiceProvider()` (or `GetWindowServices(*window)`
for secondary windows). Asset pools are process-wide **singletons** and can be
taken from the root provider:

| Service | Lifetime | Description |
|---------|----------|-------------|
| `Window` | Scoped (per window) | Window management |
| `Renderer` | Scoped (per window) | Main renderer |
| `EventManager` | Scoped (per window) | Event system |
| `LightService` | Scoped (per window) | Point / directional / spot / area lights |
| `WindowOptions` | Scoped (per window) | Engine configuration |
| `MeshPool` | Singleton | Mesh asset management |
| `TexturePool` | Singleton | Texture asset management |
| `MaterialPool` | Singleton | Material asset management |

Advanced operations — frame stages (`InsertFrameStage` / `ReplaceFrameStage`),
viewport targets (`SetViewportTarget` / `ClearOutputTarget`), the ImGui seam
(`BeginUI` / `EndUI`, `GetImGuiNativeHandles`, `GetViewportImage`) — are not
`Renderer` members: use `fra::Advanced(renderer)` from
`<Freya/Advanced.hpp>` (`Core/RendererAdvanced.hpp`). Environment lighting and
shadow-map internals live in `src/` only and are not named public services.
