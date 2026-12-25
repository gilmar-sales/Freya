# Shader passes and compute queries

A `ShaderPass` draws with your shaders inside the Freya frame. A
`ComputeQuery` runs a compute shader and reads the results back on the CPU.
Freya knows nothing about what they draw: water, lava, grass or a screen
effect are application code.

## Creating a pass

```cpp
struct SeaParams
{
    float     level  = 0.0f;
    float     height = 0.6f;
    fra::Vec3 color { 0.02f, 0.12f, 0.2f };
};

auto sea = mRenderer->CreatePass<SeaParams>({
    .vertex         = "Sea/sea.vert",
    .fragment       = "Sea/sea.frag",
    .geometry       = fra::CameraGrid { .spacing = 0.5f, .extent = 1000.0f },
    .stage          = fra::PassStage::AfterLighting,
    .depth          = fra::PassDepth::TestWrite,
    .writesVelocity = true,
});

sea->params.height = 1.5f; // uploaded every frame
sea->SetEnabled(true);
mRenderer->RemovePass(sea);
```

Shader paths are relative to `shaderRoot` (absolute paths also work) and may
name GLSL sources, which are compiled at load time and hot reloaded (see
[Shaders](shaders.md)). `CreatePass` returns `nullptr` for an invalid desc; a
shader that fails to load is fatal, like any startup shader. Passes belong to
one renderer, are used from the main thread and must be created again after a
device loss.

| `ShaderPassDesc` | Values |
|---|---|
| `geometry` | `FullscreenGeometry` (default), `CameraGrid`, `VertexCount` |
| `stage` | `AfterLighting` (surfaces), `AfterTransparency` (volumes, screen effects) |
| `depth` | `None`, `Test`, `TestWrite` |
| `blend` | `Opaque`, `Alpha`, `Additive` |
| `readsScene` | Copy color and depth to `freyaSceneColor` / `freyaSceneDepth` |
| `writesVelocity` | Fragment location 1 holds motion vectors (`AfterLighting` only) |

## Parameters

`params` is copied as is into a `scalar` layout uniform block, so the GLSL
block lists the same members in the same order with no padding:

| C++ | GLSL |
|---|---|
| `float`, `std::uint32_t`, `std::int32_t` | `float`, `uint`, `int` |
| `fra::Vec2` / `Vec3` / `Vec4`, `fra::Mat4` | `vec2` / `vec3` / `vec4`, `mat4` |
| `fra::Tex2D` | `uint`, sampled with `FREYA_TEXTURE(p.name)` |

Do not use `bool` members. Nothing checks that both declarations agree.

```cpp
params.noise.index = fra::TexturePool::BindlessIndex(handle);
```

## A minimal sea

`Sea/sea.vert`:

```glsl
#version 450
#extension GL_GOOGLE_include_directive : require
#include "freya_pass.inc"

FREYA_PARAMS { float level; float height; vec3 color; } p;

layout(location = 0) out vec3 outWorld;
layout(location = 1) out vec3 outCurrClip;
layout(location = 2) out vec3 outPrevClip;

float waveHeight(vec2 xz, float time)
{
    return p.level + p.height * 0.5 *
           (sin(xz.x * 0.25 + time) + sin(xz.y * 0.17 + time * 1.3));
}

void main()
{
    vec2 xz  = freyaGridXZ(gl_VertexIndex);
    outWorld = vec3(xz.x, waveHeight(xz, freya.time), xz.y);
    vec3 previous = vec3(xz.x, waveHeight(xz, freya.prevTime), xz.y);

    outCurrClip = freyaCurrClip(outWorld);
    outPrevClip = freyaPrevClip(previous);
    gl_Position = freya.viewProj * vec4(outWorld, 1.0);
}
```

`Sea/sea.frag`:

```glsl
#version 450
#extension GL_GOOGLE_include_directive : require
#include "freya_pass.inc"

FREYA_PARAMS { float level; float height; vec3 color; } p;

layout(location = 0) in vec3 inWorld;
layout(location = 1) in vec3 inCurrClip;
layout(location = 2) in vec3 inPrevClip;

layout(location = 0) out vec4 outColor; // linear HDR
layout(location = 1) out vec2 outVelocity;

void main()
{
    vec3 normal = normalize(cross(dFdx(inWorld), dFdy(inWorld)));
    if (normal.y < 0.0)
        normal = -normal;
    vec3  view    = normalize(freya.cameraPos - inWorld);
    float fresnel = pow(1.0 - max(dot(normal, view), 0.0), 3.0);

    outColor    = vec4(mix(p.color, vec3(0.5, 0.65, 0.8), fresnel), 1.0);
    outVelocity = freyaVelocity(inCurrClip, inPrevClip);
}
```

## What `freya_pass.inc` provides

`freya.viewProj`, `invViewProj`, `cameraPos`, `time`, `prevTime`,
`renderSize`, `reverseZ`; `freyaGridXZ`, `freyaWorldFromDepth`,
`freyaIsSky`, `freyaCurrClip` / `freyaPrevClip` / `freyaVelocity`,
`FREYA_TEXTURE`. Sun, sky and fog are not exposed: pass what the shader needs
in `params`.

`freya.time` starts at 0 with the renderer. `Renderer::SetPassTime` drives it
from the game clock.

## Compute queries

```cpp
struct SeaSample { float height; fra::Vec3 normal; };

auto query = mRenderer->CreateQuery<fra::Vec2, SeaSample, SeaParams>(
    { .shader = "Sea/query.comp", .capacity = 256 });

// each frame, after BeginFrame
if (const auto* result = query->Latest())
    ApplyBuoyancy(result->inputs, result->outputs);

query->params = sea->params;
query->Request(points, mRenderer->GetPassTime() + query->Latency());
```

```glsl
#version 450
#extension GL_GOOGLE_include_directive : require
#include "freya_query.inc"

FREYA_PARAMS { float level; float height; vec3 color; } p;

struct SeaSample { float height; vec3 normal; };
FREYA_QUERY_INPUT  { vec2 inputs[]; };
FREYA_QUERY_OUTPUT { SeaSample outputs[]; };

void main()
{
    uint i = gl_GlobalInvocationID.x;
    if (i >= freya.queryCount)
        return;
    vec2  xz = inputs[i];
    float h  = p.level + p.height * 0.5 *
              (sin(xz.x * 0.25 + freya.time) +
               sin(xz.y * 0.17 + freya.time * 1.3));
    outputs[i] = SeaSample(h, vec3(0.0, 1.0, 0.0));
}
```

`freya.time` in a query is the time passed to `Request`. Keep the wave
function in a shared `.inc` so the query and the pass cannot drift apart.

The result of a request arrives in the `BeginFrame` `LatencyFrames()` later
(the frames in flight, 3 by default). It never blocks. Asking for
`time + Latency()` at the predicted positions hides most of the delay.
Queries need the GPU: a headless server needs its own wave function.

## A complete ocean

`Examples/OceanShowcase` builds on this: the surface, an underwater pass with
a per pixel waterline, boats floating on the query results and dry hulls.
None of it needs support for water in Freya:

- The hulls stay dry because the sea fragment shader discards points inside
  each boat's volume, passed in `params`.
- The underwater pass writes `gl_FragDepth` with `PassDepth::TestWrite`, so
  open water with nothing behind it is not filled with sky by the composite.
- The round horizon is haze painted by the sea fragment shader, not a curved
  world. Moving the far vertices instead would pull the water apart from the
  hulls and everything else standing in it.

## Not covered yet

Compute passes, render textures, mesh geometry, a G-buffer stage (passes are
not lit or shadowed by Freya) and passes over the final image.
