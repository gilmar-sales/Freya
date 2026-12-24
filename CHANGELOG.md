# Changelog

## 0.89.0

Models can be uploaded from worker threads, so frames continue while they load.
**ABI change: rebuild every consumer against the new headers.**

### Changed

- `MeshPool::CreateMesh`, `CommitModel`, `CommitSkinnedModel` and the
  `Create*Model*` helpers may be called from any thread. They block the caller,
  not the renderer, until the GPU has the data.
- The meshes of a model share transfer submits of about 16 MB instead of one
  submit and wait per submesh.

### Fixed

- `MeshPool` and `TexturePool` no longer share a Vulkan command pool, which
  each guarded with its own lock.

### ABI

- `MeshPool::GetMesh` returns `Mesh` by value: another thread may grow the mesh
  table.

### Migration

- `const auto& mesh = pool->GetMesh(h)` keeps working. Do not keep a pointer
  into the pool.

## 0.88.0

Secondary windows now share GPU animation state and can be observed from one
place. **ABI change: rebuild every consumer against the new headers.**

### Added

- `ApplicationEvents`, `AbstractApplication::GetApplicationEvents()` and
  `SubscribeWindow<T>` for the events of all windows.
- `Event::windowId`, `WindowId`, `kNoWindowId`.
- `Window::GetId()`, `HasKeyboardFocus()`, `IsMinimized()`.
- `IPlatform::WaitEvents()` (default: returns at once).
- `RendererAdvanced::PresentViewportOf(source)` mirrors another renderer's
  viewport target into this window without running any scene pass.

### Changed

- GPU animation clips and skeletons are shared by windows with matching
  animation settings.
- A minimized secondary window no longer blocks the whole application; its
  `UpdateSecondaryWindow` is not called while minimized.
- `UpdateSecondaryWindow` is not called for a window closed earlier in the
  same frame.

### Fixed

- Closing a secondary window now releases its renderer, swapchain and other
  scoped resources. A reference cycle kept them alive until process exit.
- A gamepad event listener may open or close windows.
- A viewport too small for the upscaler (e.g. 32x1 while an editor docks) no
  longer crashes building the sharpen pass.
- Minimizing a window while its frame was being presented no longer crashes
  building a 0x0 swapchain.

### ABI

- `Event` gained `windowId`, so every event struct changed size.
- `IPlatform` gained a virtual function.
- `Window`, `AbstractApplication` and `Renderer` gained member functions or
  friends; their object layout is unchanged.

### Migration

- `Renderer&` to a secondary window: it used to stay valid after `Close()`
  only because the renderer leaked. Hold the `skr::Arc<fra::Renderer>` from
  `GetRenderer` instead.
- `UploadSkeleton`, `UploadBakes`, `ResetClipCache` and the other overwriting
  calls now affect every window sharing the cache. Give different rigs
  distinct keys with `EnsureSkeletonResident`.
- `GetRenderer` can return `nullptr` for a window minimized during
  `RecreateDevice`, until it is restored.
- A custom loop calling `IPlatform::PumpEvents` no longer blocks inside it
  while a window is minimized; check `Window::IsMinimized()`.
- A custom `IPlatform` should implement `WaitEvents`, or a minimized main
  window makes the loop spin.
- Events an application declares or publishes itself need no change:
  `windowId` defaults to `kNoWindowId`.
