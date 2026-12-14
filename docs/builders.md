# Builders

Freya uses the builder pattern to provide a fluent API for constructing engine
components. Apps configure the engine with `FreyaExtension::WithOptions`.
Vulkan device / swapchain / pass builders are internal (`src/Freya/`).

## FreyaExtension hooks

```cpp
.WithExtension<fra::FreyaExtension>([](fra::FreyaExtension& freya) {
    freya.WithOptions([](fra::WindowOptionsBuilder& o) {
        o.SetTitle("My App")
         .SetShaderRoot("./Resources/Shaders")
         .SetEnableBloom(true)
         .SetEnableFxaa(true);
    });
})
```

Shader SPIR-V paths are `shaderRoot + "/DeferredCompressed|Shadow|Pick/…"`.

## Overview

Public builders follow a consistent pattern:

```cpp
auto component = SomeBuilder(params)
    .SetProperty1(value1)
    .SetProperty2(value2)
    .Build();
```

## WindowOptionsBuilder

Configures engine options.

```cpp
freya.WithOptions([](fra::WindowOptionsBuilder& freyaOptions) {
    freyaOptions.SetTitle("My App")
        .SetWidth(1920)
        .SetHeight(1080)
        .SetVSync(false)
        .SetFullscreen(false)
        .SetDrawDistance(1000.0f)
        .SetShadowQuality(fra::ShadowQuality::Medium);
});
```

`SetShadowQuality` takes Low / Medium / High / Ultra / `Off`. `Off` skips
shadows; the other levels are recorded and reported by `GetShadowQuality`,
and all of them render the same 4×4 tent PCF.

## PostProcessBuilder

Builds a post-deferred fullscreen pass (`<Freya/Advanced.hpp>`). Obtain it
from the service provider (`Build()` returns `skr::Arc<PostProcess>`) and
insert the instance stage before Bloom via `RendererAdvanced`:

```cpp
#include <Freya/Advanced.hpp>

struct CellPushConstants { /* match your .frag push_constant */ };

auto cell = serviceProvider->GetService<fra::PostProcessBuilder>()
                ->SetName("Cell")
                .SetFragment("Cell/cell.frag.spv")
                .SetInputs({ fra::PostProcessInput::SceneColor,
                             fra::PostProcessInput::Depth,
                             fra::PostProcessInput::Normal })
                .SetPushConstantSize(sizeof(CellPushConstants))
                .Build();

fra::Advanced(*mRenderer).InsertFrameStage("Bloom", cell->MakeStage());
```

See [Flexibility](flexibility.md).
