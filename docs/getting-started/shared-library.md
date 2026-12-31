# Shared library and exports

Freya builds as a shared library by default:

| Platform | Shared library | Import library |
|----------|----------------|----------------|
| Windows | `Freya.dll` | `Freya.dll.a` (MinGW) |
| Linux | `libFreya.so` | — |
| macOS | `libFreya.dylib` | — |

Debug builds add the `d` postfix, as the static archives already do:
`Freyad.dll`, `libFreyad.so`. The shared build also produces the internal
static archive `libFreyaStatic.a` (used by the unit tests). With
`FREYA_BUILD_SHARED=OFF` the only archive is `libFreya.a`.

Set `-DFREYA_BUILD_SHARED=OFF` to build the static archive `libFreya.a`
(`Freya.lib` with MSVC, which is not supported) instead. The public headers
and the `Freya::Freya` target are the same in both modes.

## Rebuilding after an update

Rebuild all consumers when a public C++ type changes layout. For example,
the 0.75.0 update changed `FontAtlas`. An older executable loading the new
library can corrupt memory even if it links successfully. Run
`cmake --build build --parallel` to refresh all enabled examples and their
shaders. Building only the library leaves old executables in place.

## Exported symbols

Only symbols marked with `FRA_API` are exported. The macro is defined in
`<Freya/Export.hpp>`, which the annotated public headers include:

| Build | `FRA_API` expands to |
|-------|----------------------|
| Freya.dll itself (`FRA_BUILDING_DLL`) | `__declspec(dllexport)` on Windows, `visibility("default")` elsewhere |
| Consumer of the shared library | `__declspec(dllimport)` on Windows, `visibility("default")` elsewhere |
| Static build or internal test (`FRA_STATIC`) | empty |

The library is compiled with `-fvisibility=hidden` and
`-fvisibility-inlines-hidden`, so an unannotated symbol is not visible to
other binaries on Linux and macOS. On Windows only `FRA_API` symbols appear in
the export table.

Annotated in this release:

- Frame loop and scene: `Renderer`, `RendererAdvanced`, `Scene`,
  `UiModelPreview`, `Window`, `AbstractApplication`, `FreyaExtension`,
  `IPlatform`
- Billboards, UI and effects: `BillboardDraw`, `UiContext`, `UiDraw`,
  `SplineRope`, `ParticleEmitter`, `RibbonEmitter`, `GpuAnimationSystem`
- Assets and materials: `TexturePool`, `MeshPool`, `MaterialPool`,
  `MaterialBuilder`, `PreparedModel`, `ShaderCompiler`,
  `MaterialTechniqueRegistry`, `LightingTechniqueRegistry`
- Builders and frame stages: `WindowOptionsBuilder`,
  `EngineOptionsBuilder`, `PostProcess`, `PostProcessBuilder`, `IFrameStage`
- Lighting: `LightService`, `MakePointLight`, `MakeDirectionalLight`,
  `MakeSpotLight`, `MakeAreaLight`, `EffectiveLightRange`

Engine internals (`Impl` types, passes, the Vulkan device, swap chain and
frame context) are never annotated. Templates in the headers (`RunApp`,
`EventManager`, pool helpers) stay header-only and need no export: a class
whose members are all templates or inline has no symbol to export.

### Adding an exported API

1. Add `FRA_API` to the class or free function declaration in the public
   header (`include/Freya/...`), after `class` or in front of the return type,
   and include `"Freya/Export.hpp"`.
2. Add the name to `FREYA_EXPORT_EXPECT` in `tests/exports/CMakeLists.txt`.
3. Build and run `ctest -L exports`.

Windows caps a DLL's export table at 65535 entries. Freya's exports are far
below that limit; keep new exports limited to the public surface.

## Dependencies

Vulkan, SDL3, assimp, meshoptimizer and shaderc are linked **privately**:
their static archives are compiled into `Freya.dll` / `libFreya.so`, and
consumers do not link them. The math module is header-only.

Skirnir (`skirnir::skirnir`) is a public dependency, so consumers link it
too. This matters for shared state: a Skirnir singleton defined in the library
and another defined in the executable are two different objects. Keep Skirnir
used through Freya's public API, and do not depend on process-wide Skirnir
state from outside the library.

On MinGW, `Freya.dll` links libgcc and libstdc++ statically, like the example
executables, so it has no MinGW runtime DLL dependency.

## Running a consumer on Windows

The loader finds `Freya.dll` next to the executable (or on `PATH`). Freya's
own examples and tests copy the DLL beside their executables automatically.
A consumer built with `FetchContent` must copy it itself:

```cmake
add_custom_command(TARGET MyApp POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
                $<TARGET_FILE:Freya> $<TARGET_FILE_DIR:MyApp>
        VERBATIM)
```

On Linux and macOS the build tree RPATH is set by CMake. Installed
applications need the library on their runtime search path.

## Tests

`FREYA_BUILD_SHARED=ON` adds two checks under the `exports` CTest label:

- `FreyaExports.SymbolTable` dumps the export table (`objdump -p` on Windows,
  `nm` elsewhere) and fails if an annotated name is missing or an internal
  type is exported.
- `FreyaExports.ConsumerLinks` builds a small executable against the public
  headers, links `Freya::Freya`, and runs it. This proves the import side
  resolves and that the shared library loads.

Unit and GPU tests link `Freya::Internal`, which is the static archive built
from the same objects. They need non-exported engine symbols, so they do not
use the DLL.

```sh
cmake -B build -S . -G Ninja -DFREYA_BUILD_TESTS=ON
cmake --build build --parallel --target FreyaTests FreyaSceneTests FreyaExportsConsumer
ctest --test-dir build -L exports --output-on-failure
```
