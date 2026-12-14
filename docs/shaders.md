# Shaders

Freya's stock shaders are GLSL under `Shaders/`. At build time
`cmake/CompileShaders.cmake` compiles them to SPIR-V with `glslc`
(`<build>/Resources/Shaders/<variant>/*.spv`), and every example gets a copy
next to its executable. That path is unchanged and remains the default.

On top of it, Freya embeds [shaderc](https://github.com/google/shaderc)
(glslang + SPIRV-Tools) for **runtime** GLSL → SPIR-V compilation:

- `fra::ShaderCompiler`: a public API to compile your own shaders.
- Any shader path you hand Freya may name a GLSL source instead of a `.spv`.
- **Hot reload**: edit a shader (or an `.inc` it includes) while the app
  runs and the pipelines are rebuilt in place.

The Vulkan API itself only accepts SPIR-V; the compiler is a library linked
into Freya, not a driver feature.

## Build option

| CMake option | Default | Effect |
|---|---|---|
| `FREYA_ENABLE_SHADER_COMPILER` | `ON` | Fetch and build shaderc v2026.4 (glslang / SPIRV-Tools `vulkan-sdk-1.4.363.0`) and link it into `Freya`. |

shaderc is built from source with the same GCC toolchain as Freya (the
Vulkan SDK's prebuilt shaderc is MSVC-only on Windows). Its dependencies are
compiled with `-O2 -g0` even in Debug, like every other dependency
(`FREYA_OPTIMIZE_DEPENDENCIES`), which keeps Debug executables small and
runtime compiles fast. With the option `OFF` the API still exists:
`ShaderCompiler::IsAvailable()` returns `false` and every compile fails with
a diagnostic.

## Compiling shaders yourself

```cpp
#include <Freya/Freya.hpp>

fra::ShaderCompiler compiler; // or GetService<fra::ShaderCompiler>() from the root provider

auto result = compiler.CompileFile("Shaders/MyPost/wave.frag", {
    .includeDirs = { "Shaders", "Shaders/Include" },
    .defines     = { { "WAVE_COUNT", "4" } },
});

if (!result)
    std::println(stderr, "{}", result.diagnostics);
else
    fra::ShaderCompiler::WriteSpirv("wave.frag.spv", result.spirv);
```

| `ShaderCompileOptions` field | Default | Notes |
|---|---|---|
| `stage` | `Infer` | From the extension (`.vert` `.frag` `.comp` `.geom` `.tesc` `.tese`, optionally `+ .glsl`), or `#pragma shader_stage(...)` for in-memory sources |
| `optimization` | `Performance` | `None`, `Size`, `Performance` |
| `includeDirs` | — | Searched for `#include <...>`, and for `#include "..."` after the including file's directory |
| `defines` | — | `{ name, value }`; empty value = `#define name` |
| `entryPoint` | `"main"` | |
| `debugInfo` | `false` | Keep names / debug ops (RenderDoc) |
| `warningsAsErrors` | `false` | |

`ShaderCompileResult` holds `spirv` (empty on failure), `diagnostics`,
`warningCount` / `errorCount`, and `dependencies`: the main file plus every
file it included, ready for your own file watching. `Compile(source, name)`
compiles a string; the target is always Vulkan 1.3. Compile calls are
thread-safe.

## GLSL wherever Freya takes a shader path

Every pass loads shaders through one internal path, so post-process
fragments, material techniques and the lighting override accept GLSL
directly, relative to `shaderRoot` as before:

```cpp
auto wave = serviceProvider->GetService<fra::PostProcessBuilder>()
                ->SetName("Wave")
                .SetFragment("MyPost/wave.frag") // GLSL, compiled at load time
                .SetInputs({ fra::PostProcessInput::SceneColor })
                .Build();

techniques->Register("Toon", "MyMaterials/toon.frag");
```

Resolution order for a requested `<shaderRoot>/rel`:

1. `shaderSourceRoot` is set and `<shaderSourceRoot>/rel` (with a trailing
   `.spv` dropped) is a GLSL file → compile it.
2. `rel` is a GLSL path and exists → compile it.
3. Otherwise load the `.spv` binary (validated: size and SPIR-V magic).

Include directories are the file's own directory, `shaderSourceRoot`,
`shaderSourceRoot/Include`, `shaderRoot` and `shaderRoot/Include`, the same
layout `CompileShaders.cmake` gives `glslc`. Results are cached per file, so
a shader shared by several passes or windows compiles once.

A shader that fails to compile at startup is fatal, like a missing `.spv`;
the full glslang diagnostics are logged first.

## Hot reload

```cpp
fra::RunApp<MyApp>([](fra::WindowOptionsBuilder& o) {
    o.SetShaderSourceRoot("D:/dev/MyGame/Shaders") // GLSL tree mirroring shaderRoot
     .SetShaderHotReload();
});
```

| Option | Default | Notes |
|---|---|---|
| `shaderSourceRoot` | `""` | GLSL tree compiled in place of the matching `.spv` |
| `shaderHotReload` | `false` | Watch every loaded shader file |

Both are process-wide and read from the options the application starts
with. Every 250 ms the main loop compares the modification times of each
loaded shader's files (source + includes, or the `.spv`). When one changed
it recompiles it and, if that worked, rebuilds every window's pipelines
between frames (`Renderer::RebuildSwapChain`). Editing an `.inc` reloads
every shader that includes it.

A shader that fails to recompile logs its errors once and keeps its **last
good SPIR-V**, so a typo never brings the app down; fix the file and it
reloads. Watching `.spv` files means hot reload also works without
`shaderSourceRoot`: rebuild the `Shaders` target while the app runs.

`AbstractApplication::ReloadShaders()` forces a full recompile + rebuild
(for example bound to a key) and returns `false` if anything failed.

Hot reload covers the pipelines recreated by `RebuildSwapChain`: deferred
geometry, lighting and material techniques, SSAO, translucency, billboards,
bloom, composite, post-process stages, screen UI and debug draw. Shadow
(VSM), GPU-driven culling / Hi-Z, GPU skinning and picking keep their
pipelines until restart.

### In the examples

IndustrialPipeLamp and CellBulbasaur opt in through an environment
variable, so the default run is unchanged:

```sh
cd build/Examples/CellBulbasaur
FREYA_SHADER_HOT_RELOAD=1 ./CellBulbasaur
# now edit Shaders/Post/color_grade.frag and save
```

With the variable set, the stock shaders are compiled from the repository's
`Shaders/` (`FreyaExamples::ConfigureShaderHotReload`).
