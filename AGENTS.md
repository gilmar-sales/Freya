# Freya — C++26 Vulkan Rendering Framework

## Build

- CMake 3.29+, Vulkan SDK, and **GCC 16.2** (C++26 with `-freflection`; Clang and
  MSVC are not supported). CI enforces GCC 16.2 exactly on Linux and uses the
  MinGW-w64 GCC 16.2 toolchain on Windows.
- Dependencies are fetched via `FetchContent`. Dear ImGui and nlohmann_json are
  only needed for examples (and nlohmann_json for the GPU tests).
- Pinned dependency versions:

  | Dependency | Version / Tag | Declared in |
  |---|---|---|
  | SDL3 | `release-3.4.16` | root `CMakeLists.txt` |
  | glm (tests/benchmarks only, parity oracle) | `1.0.3` | root `CMakeLists.txt` |
  | assimp | `v6.0.5` | root `CMakeLists.txt` |
  | skirnir | `v0.25.0` | root `CMakeLists.txt` |
  | meshoptimizer | `v1.3` | root `CMakeLists.txt` |
  | VMA (VulkanMemoryAllocator) | `v3.4.0` | root `CMakeLists.txt` |
  | SPIRV-Reflect | `vulkan-sdk-1.4.363.0` | root `CMakeLists.txt` |
  | shaderc | `v2026.4` | `cmake/FetchShaderc.cmake` |
  | glslang / SPIRV-Tools | `vulkan-sdk-1.4.363.0` | `cmake/FetchShaderc.cmake` |
  | SPIRV-Headers | `04fd3caa` (shaderc DEPS pin) | `cmake/FetchShaderc.cmake` |
  | Dear ImGui | `v1.91.8` | `Examples/Common/CMakeLists.txt` |
  | nlohmann_json | `v3.11.3` | `Examples/Common/CMakeLists.txt`, `tests/integration/CMakeLists.txt` |
  | googletest | `v1.17.0` | `tests/CMakeLists.txt` |
  | google-benchmark | `v1.9.5` | `benchmarks/CMakeLists.txt` |
  | stb_image.h / stb_truetype.h | vendored in `src/Freya/Vendor/` | — |

- Shared library by default (`FREYA_BUILD_SHARED`, `Freya.dll` / `libFreya.so`);
  set `-DFREYA_BUILD_SHARED=OFF` for `libFreya.a`. Only `FRA_API` symbols
  (`include/Freya/Export.hpp`) are exported; see `docs/getting-started/shared-library.md`.
  Dependencies stay `BUILD_SHARED_LIBS OFF`.
- Fetch dependencies with `freya_make_available(<name>)` (`cmake/FreyaDependencies.cmake`),
  not `FetchContent_MakeAvailable`. In Debug it builds the dependency with `-O2 -g0`
  (assimp 315 → 29 MB, example executables ~430 → ~260 MB). Freya, tests and examples
  keep full Debug flags. Opt out with `-DFREYA_OPTIMIZE_DEPENDENCIES=OFF`, or keep
  one dependency debuggable with `-DFREYA_DEBUGGABLE_DEPENDENCIES=skirnir`.
- `build/` is the active build directory and is git-ignored (`.gitignore:1`).
  A fresh clone has no `build/`; create it with CMake.
- Configure and build: `cmake -B build -S . -G Ninja && cmake --build build --parallel`.
  Ninja is used by CI, but `cmake/CompileShaders.cmake` uses only generic custom
  commands, so any generator works.
- Examples are enabled automatically when Freya is the top-level project
  (`FREYA_BUILD_EXAMPLES`); tests too (`FREYA_BUILD_TESTS`); benchmarks are off by
  default (`FREYA_BUILD_BENCHMARKS`).
- CI (`.github/workflows/cmake-multi-platform.yml`) builds Ubuntu and Windows in
  **Debug only**, then runs `ctest`. Compiles are cached with ccache
  (`hendrikmuhs/ccache-action`, one cache per OS). The root `CMakeLists.txt` uses
  ccache as the compiler launcher when it is on `PATH`, passing the PCH
  `sloppiness` it needs (ccache >= 4.8). `CMAKE_CXX_SCAN_FOR_MODULES` defaults to
  `OFF`: nothing uses C++20 modules, and the scan makes compiles uncacheable. Linux needs the X11/Wayland dev packages listed
  in the workflow. macOS, Clang and MSVC are not built.
- `compile_commands.json` is written to `build/` (`CMAKE_EXPORT_COMPILE_COMMANDS ON`).
- Validation layers are enabled in Debug and disabled when `NDEBUG` is defined
  (`src/Freya/Pch.hpp:5`).

## Running the Examples

- **Always `cd` to the example's binary directory before running.** Examples load
  shaders, textures and models through relative paths (`./Resources/...`), so the
  working directory must be the executable's own directory.
  ```sh
  cd build/Examples/IndustrialPipeLamp
  ./IndustrialPipeLamp
  ```

## Shaders

- **Do NOT compile shaders manually with glslc.** `cmake/CompileShaders.cmake`
  compiles every `.vert`/`.frag`/`.comp` under `Shaders/` to `.spv` at build time,
  into `${CMAKE_BINARY_DIR}/Resources/Shaders`. `.inc` files are tracked as
  dependencies, both per-variant directory and shared (`Shaders/Include/`). Only
  changed sources are recompiled. Edit the GLSL and rebuild.
- If `glslc` is missing, a warning is emitted and the sources are copied as-is at
  configure time. There is no precompiled `.spv` fallback.
- Runtime compilation: `FREYA_ENABLE_SHADER_COMPILER` (default `ON`) builds
  shaderc from source (`cmake/FetchShaderc.cmake`) and links it `PRIVATE` into `Freya`. Public API:
  `fra::ShaderCompiler` (`include/Freya/Asset/ShaderCompiler.hpp`). Every
  `ShaderModuleBuilder` load goes through the private `ShaderLibrary`
  (`src/Freya/Asset/`), which accepts `.spv` or GLSL paths, caches SPIR-V and
  drives hot reload (`EngineOptions::shaderSourceRoot` / `EngineOptions::shaderHotReload`,
  polled in `AbstractApplication::Run`). See `docs/shaders/shaders.md`.
- Examples opt into hot reload with `FREYA_SHADER_HOT_RELOAD=1`
  (IndustrialPipeLamp, CellBulbasaur; `FreyaExamples/ShaderHotReload.hpp`).
- The `Shaders` target is a dependency of `Freya`, so shaders build before the library.
- Shader variants (15 directories under `Shaders/`): `Anim/`, `Billboard/`, `Cell/`,
  `Debug/`, `DeferredCompressed/`, `GpuDriven/`, `Ibl/`, `Impostor/`, `Include/`, `Material/`, `Pick/`,
  `Post/`, `Shadow/`, `Ui/`, `Volumetric/`.
- Each example gets the compiled shaders from `add_freya_example()`
  (`Examples/Common/AddFreyaExample.cmake`). It calls `add_shader_outputs(...)` into
  `<example_binary_dir>/Resources/Shaders`, keeping the `<variant>/` layout, and
  copies the example's `Resources/` plus the requested IBL `.hdr` files.

## Tests

- Test sources: 77 `*Spec.cpp` files under `tests/unit/` and `tests/integration/`.
  The unit tests (`tests/README.md`) do **not** create a window, Vulkan device or
  GPU resources.
- Unit tests:
  ```sh
  cmake -B build -S . -G Ninja -DFREYA_BUILD_TESTS=ON
  cmake --build build --parallel --target FreyaTests FreyaSceneTests
  ctest --test-dir build -L unit --output-on-failure
  ```
  `FreyaSceneTests` is a separate target because `Scene.cpp` links the renderer
  upload path, which conflicts with the UI stubs used by `FreyaTests`.
- GPU integration tests (`FreyaGpuTests`, sources in `tests/integration/Rendering/`,
  fixtures in `tests/fixtures/gpu_cull/`) are opt-in with
  `-DFREYA_BUILD_GPU_TESTS=ON` (default `OFF`). They need a Vulkan ICD.
- `-freflection` is added only for GCC, and only to the test and benchmark targets,
  never to the `Freya` library.

## Project Layout

| Path | Purpose |
|---|---|
| `include/Freya/` | Public headers. Umbrella `Freya.hpp` is the app surface. Public `Builders/` holds only `WindowOptionsBuilder.hpp` and `PostProcessBuilder.hpp`; every other builder is private under `src/`. |
| `src/Freya/` | Library sources and private headers, split into `Asset/`, `Builders/`, `Containers/`, `Core/`, `Debug/`, `Internal/`, `Scene/`, and `Vendor/` (`stb_image.h`, `stb_truetype.h`). Private PCH: `src/Freya/Pch.hpp`. |
| `Examples/` | 10 demo apps (`IndustrialPipeLamp`, `SsaoDebug`, `SkinnedFox`, `CellBulbasaur`, `GameUiShowcase`, `ParticleShowcase`, `BillboardShowcase`, `ChurchShowcase`, `TranslucencyShowcase`, `LightStressShowcase`) plus the shared `Examples/Common/` (`FreyaExamplesCommon`, `add_freya_example()`). |
| `Shaders/` | GLSL sources in 15 variant directories; shared snippets in `Shaders/Include/` (`.inc`). |
| `Resources/` | IBL environment maps (`*.hdr`). Each example copies them into its own `Resources/Environments/`. Example textures and models live under each example's `Resources/`. |
| `tests/` | `unit/` (`FreyaTests`, `FreyaSceneTests`), `integration/` (`FreyaGpuTests`), `fixtures/`. See [Tests](#tests). |
| `benchmarks/` | google-benchmark suites, opt-in with `-DFREYA_BUILD_BENCHMARKS=ON`; currently `benchmarks/Animation/`. |
| `cmake/` | Build helpers, including `CompileShaders.cmake`. |
| `scripts/` | `format.sh` / `format.ps1` (see [Code Formatting](#code-formatting)). |
| `docs/` | Zensical documentation (`zensical.toml`), built with `zensical build` and deployed by `.github/workflows/docs.yml` to GitHub Pages. One folder per theme (`getting-started/`, `application/`, `rendering/`, `shaders/`, `content/`), each with an `index.md`. A new page goes in its theme folder, is added to `nav` in `zensical.toml` (a page missing from `nav` is orphaned), and links to other pages with relative paths. |

## Key Conventions

- Namespace: `FREYA_NAMESPACE` expands to `fra` (`include/Freya/Config.hpp`).
  `src/Freya/Pch.hpp` includes it, the math umbrella and the validation-layer flag.
- Math: use `Freya/Math/Math.hpp` (`fra::Vec2/3/4`, `Mat3/4`, `Quat`, `Translate`,
  `Perspective`, ...), never glm. Column-major, right-handed, radians, depth 0..1.
  `Quat` is stored `(x, y, z, w)`: its 4-argument constructor is x-first, unlike
  `glm::quat(w, x, y, z)`. glm exists only for `tests/unit/Math` parity tests
  and `benchmarks/Math`.
- Builder pattern for internal GPU objects (`src/Freya/Builders/`). The public builder
  surface is `WindowOptionsBuilder` and `PostProcessBuilder`.
- Column limit: 80 (`.clang-format`, Microsoft base style, `NamespaceIndentation: All`).
- C++26 throughout (`cxx_std_26`).
- **Shared ownership uses `skr::Arc` (Skirnir), never `std::shared_ptr`.**
  - Create with `skr::MakeArc<T>(...)`, not `std::make_shared`.
  - Use `skr::WeakArc<T>` for non-owning references, `skr::enable_arc_from_this<T>`
    with `shared_from_this()` for self-references, and `skr::ArcCast<To>(arc)` for
    explicit casts. Conversion from `Arc<Derived>` to `Arc<Base>` is implicit.
  - `skr::Arc` has no custom deleter, no `reset(ptr)` and no array support. Do not
    wrap raw pointers that need special release logic in it.
- `std::unique_ptr` is kept only for single ownership, in particular the pimpl
  `mImpl` members. Do not replace it with `skr::Arc`, and do not introduce
  `std::shared_ptr` or `std::make_shared` in new code.

## Code Formatting

- Style is enforced by `.clang-format` at the repo root.
- Format all tracked C/C++ files: `bash scripts/format.sh` (PowerShell: `scripts/format.ps1`).
- Check without modifying: `bash scripts/format.sh --check`.
- `Shaders/`, `src/Freya/Vendor/` and the top-level `vendor/` are excluded
  (`scripts/format.sh:12-14`, mirrored in `format.ps1`). `.clang-ignore` exists but the scripts do not read it.
- No format-check CI workflow exists. The optional local hook is
  `pip install pre-commit && pre-commit install`, which runs
  `bash scripts/format.sh --check` on staged files (`.pre-commit-config.yaml`).

## Application Structure

- Extend `fra::AbstractApplication`. `StartUp()` and `ShutDown()` default to no-ops;
  only `Update()` is pure virtual (`include/Freya/Core/AbstractApplication.hpp`).
- Prefer `fra::RunApp<AppT>(configureOptions, configureLogging)`
  (`include/Freya/Core/FreyaApp.hpp`) over building `skr::ApplicationBuilder` by hand
  with `WithExtension<fra::FreyaExtension>()`.
- Resolve **scoped** services (LightService, WindowOptions, EventManager) through
  `GetMainServiceProvider()`, or `GetWindowServices(*window)` for secondary windows.
  The shared pools (`MeshPool`, `TexturePool`, `MaterialPool`) are root singletons
  and can also be taken from the constructor's `serviceProvider`.
- Open extra windows with `CreateWindow` and close them with `Window::Close()`.
  Override `UpdateSecondaryWindow` and draw with `GetRenderer(*window)`
  (see IndustrialPipeLamp, F10).
- `WindowOptions` (per window, scoped): title, dimensions, `windowFlags`
  (VSync/Fullscreen), `frameCount` (frames in flight), `imageCount`, `clearColor`, `drawDistance`, `maxLights`,
  `renderFlags` (Shadows, Ssao, Bloom, ReverseZ), `animFlags` (Lod,
  QuantizeJoints), `upscaler`.
- Frames in flight: a per-slot resource may only be written between
  `BeginFrame` and `Present`. Write a buffer shared by every slot with
  `Device::Write`, never `Buffer::Copy`, and have a call that destroys what the
  frame uses go through `Renderer::Impl::deferWhileRecording`.
- `EngineOptions` (process-wide root singleton): `shaderRoot`,
  `shaderSourceRoot`, `shaderHotReload`, `pipelineCacheData` /
  `pipelineCachePath`, `debugForceDeviceLostFrame`, and
  `windowDefaultConfigure` (applied to every new window's builder before
  its own configure). Configure it with `EngineOptionsBuilder` in
  `RunApp` / `WithOptions`. Singletons must read `EngineOptions`, never
  `WindowOptions`.
- Application code includes `<Freya/Freya.hpp>`.
- Only Freya calls SDL. Expose new platform features through
  `include/Freya/Platform/` or `Window`, without `SDL_*` in public headers
  (`docs/application/platform.md`).
</content>
