# Builders

Freya uses the builder pattern to provide a fluent API for constructing engine
components. Apps configure the engine with `FreyaExtension::WithOptions`.
Vulkan device / swapchain / pass builders are internal (`src/Freya/`).

## FreyaExtension hooks

```cpp
.WithExtension<fra::FreyaExtension>([](fra::FreyaExtension& freya) {
    freya.WithOptions([](fra::FreyaOptionsBuilder& o) {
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

## FreyaOptionsBuilder

Configures engine options.

```cpp
freya.WithOptions([](fra::FreyaOptionsBuilder& freyaOptions) {
    freyaOptions.SetTitle("My App")
        .SetWidth(1920)
        .SetHeight(1080)
        .SetVSync(false)
        .SetSampleCount(8)
        .SetFullscreen(false)
        .SetDrawDistance(1000.0f)
        .SetShadowQuality(fra::ShadowQuality::Medium);
});
```

`SetShadowQuality` applies Low / Medium / High / Ultra / `Off`. With
virtual shadow maps only the filter is affected: Low/Medium use a 2×2 PCF,
High/Ultra a 4×4 tent. `Off` skips shadows. Individual setters can still
override fields after the preset.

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
