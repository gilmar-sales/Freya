# Freya

A Vulkan-based rendering engine powered by [Skirnir](https://github.com/gilmar-sales/Skirnir) for dependency injection.

## Features

- **Vulkan-backed rendering** - Modern graphics API with high performance
- **Deferred rendering** - G-buffer path with SSAO, bloom, and HDR composite
- **Composable frame stages** - Insert or replace steps via
  `fra::Advanced(renderer)` (`<Freya/Advanced.hpp>`)
- **Feature flags** - Toggle shadows / SSAO / Bloom and set `shaderRoot`
  via options
- **Custom render targets** - Offscreen composite via
  `fra::Advanced(renderer).SetViewportTarget` / `ClearOutputTarget`, with
  opaque Vulkan/SDL handles (`GetImGuiNativeHandles`, `GetViewportImage`) for
  hosting the scene in an application-level ImGui viewport; quality and vsync
  via `WindowOptions`
- **ImGui seam** - `fra::Advanced(renderer).BeginUI` / `EndUI` open the
  swapchain UI pass so apps draw Dear ImGui over an offscreen viewport without
  leaking `vk::`/SDL types into public headers
- **Asset management** - Meshes, textures (file or memory), and PBR materials
- **Skinned animation** - AnimGraph, bake, CPU or GPU skin palettes, LOD
  (see [Animation](content/animation.md))
- **Event system** - Flexible pub/sub event handling for window, keyboard, mouse, and gamepad
- **Builder pattern** - Fluent API plus `FreyaExtension` configure hooks
- **Skirnir integration** - IoC container for dependency injection

## Headers

```cpp
#include <Freya/Freya.hpp>    // app surface (no Vulkan / SDL types)
```

See [API boundary](getting-started/api-boundary.md) and [Flexibility](getting-started/flexibility.md).

## Dependencies

Fetched via `FetchContent` (see `CMakeLists.txt`) unless noted:

- Vulkan SDK (system install, `find_package`)
- SDL3 (`release-3.4.16`)
- Assimp (`v6.0.5`, model loading)
- Skirnir (`v0.27.0`, IoC container)
- meshoptimizer (`v1.3`, LOD / mesh optimization)
- stb_image.h / stb_truetype.h (vendored in `src/Freya/Vendor/`)
- Dear ImGui (`v1.91.8`, examples only via `Examples/Common/`)
- nlohmann_json (`v3.11.3`, examples and GPU tests)
- googletest (`v1.17.0`, tests only)

## Quick Start

```cpp
#include <Freya/Freya.hpp>

class MainApp final : public fra::AbstractApplication
{
  public:
    explicit MainApp(const fra::Ref<fra::ServiceProvider>& serviceProvider)
        : AbstractApplication(serviceProvider)
    {
        // Root singletons (shared across windows).
        mMeshPool     = serviceProvider->GetService<fra::MeshPool>();
        mTexturePool  = serviceProvider->GetService<fra::TexturePool>();
        mMaterialPool = serviceProvider->GetService<fra::MaterialPool>();
        // Scoped to the main window — resolve via GetMainServiceProvider().
        auto windowServices = GetMainServiceProvider();
        mLightService = windowServices->GetService<fra::LightService>();
        mWindowOptions = windowServices->GetService<fra::WindowOptions>();
    }

    void StartUp() override
    {
        mRenderer->ClearProjections();
        // Initialize your assets here
    }

    void Update() override
    {
        mRenderer->BeginFrame();
        mCamera.Apply(*mRenderer);
        mScene.Upload(*mRenderer);
        // Record scene instances here
        mRenderer->EndFrame();
    }

  private:
    fra::Ref<fra::MeshPool>     mMeshPool;
    fra::Ref<fra::TexturePool>  mTexturePool;
    fra::Ref<fra::MaterialPool> mMaterialPool;
    fra::Ref<fra::LightService> mLightService;
    fra::Ref<fra::WindowOptions> mWindowOptions;
    fra::Camera                 mCamera;
    fra::Scene                  mScene;
};

int main(int, const char**)
{
    return fra::RunApp<MainApp>([](fra::WindowOptionsBuilder& freyaOptions) {
        freyaOptions.SetTitle("My App")
            .SetWidth(1920)
            .SetHeight(1080)
            .SetVSync(false)
            .SetFullscreen(false);
    });
}
```

## Where to go next

| Section | Read it when you want to... |
|---------|-----------------------------|
| [Getting started](getting-started/index.md) | build, run an example, and configure a window |
| [Application](application/index.md) | understand the app lifecycle, services, input and UI |
| [Rendering](rendering/index.md) | enable or tune lighting, reflections, clouds, terrain and foliage |
| [Shaders](shaders/index.md) | write or hot-reload your own GLSL and compute work |
| [Content](content/index.md) | load meshes, textures, materials and animated characters |

Each section starts with a short index page that explains what it covers and
the order to read it in.
