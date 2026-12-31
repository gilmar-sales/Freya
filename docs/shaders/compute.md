# Compute shaders

`Renderer::GetCompute()` returns a `ComputeContext` that runs your own compute
shaders: any number of them, sharing buffers and images, at a chosen point of
the frame. To only read values back for gameplay code, `ComputeQuery`
([Shader passes](shader-passes.md)) is still the shorter path.

## A first shader

```glsl
#version 460

layout(local_size_x = 64) in;

layout(set = 0, binding = 0) buffer Values { float values[]; };

layout(push_constant) uniform Constants { float scale; } constants;

void main()
{
    uint i = gl_GlobalInvocationID.x;
    if (i < values.length())
        values[i] *= constants.scale;
}
```

```cpp
auto compute = mRenderer->GetCompute();
auto shader  = compute->CreateShader("App/scale.comp");
auto values  = compute->CreateBuffer<float>(1000);

values->Upload(input);
shader->Bind(0, values);
shader->SetConstants(2.0f);
shader->DispatchThreads(1000);

std::vector<float> result = values->Read(); // waits for the GPU
```

Paths are relative to `EngineOptions::shaderRoot` (absolute paths work too)
and may name a `.spv` or a GLSL source. The entry point is `main`.

## Shader interface

Freya reflects the layout from the SPIR-V. Supported in set 0:

| GLSL | Bind |
|---|---|
| `buffer` block | `ComputeBuffer` or `ComputeRawBuffer` |
| `uniform` block | `ComputeBuffer` or `ComputeRawBuffer` |
| `image2D`, `image3D` | `ComputeImage` |
| `sampler2D`, `sampler3D` | `ComputeImage` |
| `push_constant` block | `SetConstants` |

Descriptor arrays and other sets are rejected. Storage images must declare the
format of the bound image: `r32f`, `rgba16f`, `rgba32f` or `rgba8`. C++
structs must match the GLSL layout; `layout(scalar)` is the easiest way.

## Shaders and bindings

Each `ComputeShader` has its own bindings and push constants. A dispatch
captures them, so they can be changed right after. Shaders created from the
same file share one pipeline; so does `CreateBindings()`:

```cpp
auto first  = compute->CreateShader("App/blur.comp");
auto second = first->CreateBindings();
```

A dispatch throws when a binding has no resource or the constants were not set.

`Dispatch` takes workgroup counts. `DispatchThreads` takes thread counts and
rounds up, so guard the extra threads in the shader. `DispatchIndirect` reads
three `uint` workgroup counts from the start of a buffer.

## When the work runs

Dispatches are queued and recorded into the next frame, in the order they were
made within each stage:

| `ComputeStage` | Runs |
|---|---|
| `BeforeRendering` | Before any drawing (default) |
| `AfterDepth` | After the G-buffer geometry |
| `AfterLighting` | After lighting and SSR, before surface shader passes |
| `BeforePostProcess` | Before upscaling and bloom |
| `AfterRendering` | After the UI |

The stage comes from `ComputeShaderDesc::stage`. A command list overrides it
and enqueues several dispatches as one unit:

```cpp
auto list = compute->Begin();
list.DispatchThreads(simulate, count);
list.DispatchThreads(sort, count);
list.Submit(fra::ComputeStage::AfterDepth);
```

Barriers between dispatches, and between compute and rendering, are inserted
for you. Dispatches are not overlapped with each other.

`ComputeContext::Flush()` runs everything queued without drawing and waits,
for tools, loading and tests.

## Data

- `Upload` is queued and runs at `BeforeRendering`.
- `Read` flushes and waits. Use it between frames: work already recorded into
  an unfinished frame is not included.
- `ReadAsync` copies at `AfterRendering` and calls you from a later
  `BeginFrame`, without stalling.

```cpp
values->ReadAsync([this](std::span<const float> result) {
    mTotal = result.front();
});
```

## Images

```cpp
auto image = compute->CreateImage2D(
    { 512, 512, fra::ComputeFormat::RGBA8 });
paint->Bind(0, image);
paint->DispatchThreads(512, 512);

auto material = fra::MaterialBuilder(materials)
                    .SetAlbedo(image->AsTexture())
                    .Build();
```

New images are cleared to zero. `CreateImage3D` makes volumes. One dispatch
cannot both sample and write the same image. `AsTexture` returns a handle
borrowed from the image: keep the image alive while something samples it.

## Hot reload and lifetime

With shader hot reload, edited sources replace the pipelines. A source that
fails to compile, or that changes the bindings or push constant size, keeps the
previous pipeline and logs why.

Use the API from the main thread. Each window has its own context. After its
renderer is gone, or the device is lost, calls throw `std::logic_error`; create
the resources again.
