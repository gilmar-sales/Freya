# Getting started

Everything you need to build an application on Freya: run an example, learn
the configuration surface, and know which headers and link options to use.

## Suggested reading order

1. [Examples](examples.md): run a demo to see the engine working.
2. [Configuration](configuration.md): every `WindowOptions` field and its default.
3. [Flexibility](flexibility.md): what you can customize without forking the renderer.
4. [API boundary](api-boundary.md): which headers an application includes.
5. [Shared library](shared-library.md): linking `Freya` as a shared or static library.

The last page, [Third-party notices](third-party-notices.md), lists the
licences that binary distributions must carry.

## Repository layout

```
Freya/
├── include/Freya/      # Public headers (Freya.hpp app surface, Advanced.hpp,
│                       #   Core/, Scene/, Asset/, Events/, Builders/)
├── src/Freya/          # .cpp + private headers (Asset/, Builders/, Core/,
│                       #   Containers/, Internal/, Scene/) + Vendor/
├── Examples/           # 14 demo apps + shared Examples/Common/
├── Shaders/            # GLSL in 15 variant dirs (Anim/, Billboard/, Cell/,
│                       #   Debug/, DeferredCompressed/, GpuDriven/, Ibl/,
│                       #   Impostor/, Include/, Material/, Pick/, Post/,
│                       #   Shadow/, Ui/, Volumetric/)
├── Resources/          # IBL environment maps (*.hdr)
├── tests/              # GoogleTest unit specs (no Vulkan device)
├── benchmarks/         # google-benchmark suites (opt-in)
├── cmake/              # CMake helpers (shader compilation)
└── docs/               # This site (Zensical); navigation in zensical.toml
```

## Build and run

```sh
cmake -B build -S . -G Ninja && cmake --build build --parallel
```

Examples load shaders and models through relative paths, so run them from
their own binary directory:

```sh
cd build/Examples/IndustrialPipeLamp
./IndustrialPipeLamp
```

Shared versus static linking (`FREYA_BUILD_SHARED`) is covered in
[Shared library](shared-library.md). The repository's `AGENTS.md` lists the
remaining build switches, such as tests, benchmarks and GPU tests.
