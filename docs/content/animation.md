# Animation

Skinned character animation in Freya: Assimp load → local poses → `AnimGraph`
→ skin matrix palette → GPU vertex LBS. Namespace is `fra`
(`FREYA_NAMESPACE`).

```cpp
#include <Freya/Freya.hpp>   // poses, graph, bake, GpuAnimation, Renderer GPU anim
```

Mesh load entry points remain under [Assets](assets.md) (`MeshPool`). This
page is the full animation stack.

## Architecture

There is **no CPU vertex skinning**. Bind-pose vertices stay on the GPU;
shaders apply Linear Blend Skinning (4 influences) from a bone palette SSBO
(`bones[]` / `prevBones[]` for motion vectors).

```mermaid
flowchart LR
  load[SkinnedModel load] --> bake[Optional BakeClip]
  bake --> animGraph[AnimGraph tick]
  animGraph --> cpuPath[CPU: PoseToSkinMatrices]
  animGraph --> gpuPath[GPU: GpuAnimPass compute]
  cpuPath --> palette[BoneMatrixResources]
  gpuPath --> palette
  palette --> vs[Vertex LBS]
```

| Stage | Where |
|-------|--------|
| Load skeleton + clips | CPU (`MeshPool`) |
| Dense clip bake | CPU (`BakeClip`) |
| Graph time / transitions / events | CPU (`AnimGraph`) |
| Local pose + layers + look/IK | CPU **or** GPU compute |
| Skin matrices (`global * inverseBind`) | CPU upload **or** compute write |
| Vertex deformation | Always vertex shaders |

**Layer stack (both paths):** locomotion (Clip / Blend1D / Blend2D) → optional
masked overlay → optional additive → look-at / two-bone IK.

**GPU overlay contract:** at most **one** `OverrideMasked` and **one**
`Additive` slot per `GpuAnimInstance`. Extra same-mode layers are ignored on
GPU (first wins). CPU `SampleCurrent` can still stack more layers.

## Loading skinned models

```cpp
fra::SkinnedModel fox =
    meshPool->CreateSkinnedModelFromFile("./Resources/Models/Fox.glb");
// fox.submeshes, fox.skeleton, fox.clips
```

Assimp path skips `PreTransformVertices` and limits bone weights to 4.

| Type | Role |
|------|------|
| `SkinnedModel` | `submeshes` + shared `skeleton` + `clips` + `nodes` |
| `ModelNode` | Scene node: `name`, `parent`, `restLocal`, `joint`, `submeshes` |
| `ModelSubmesh` | Mesh + material; `skinned`, `node`, `attachJoint`, `attachTransform` |
| `SubmeshModelTransform(submesh, jointGlobals)` | Model matrix for a rigid submesh |
| `Skeleton` | `names`, `parents` (−1 = root), `inverseBind`, `restLocal` |
| `AnimationClip` | `name`, `duration`, `ticksPerSecond`, `channels`, `events` |
| `EvaluateSkeletonPose(skel, clip, t)` | One-liner: sample clip → skin matrices |
| `EnsureDefaultFootstepEvents(clip)` | If empty: Footstep.L/R ≈ 15% / 65% duration |

Static instances use `SceneInstanceUpload::boneOffset = fra::kNoSkin`.

## Local poses and blending

Headers: `Pose.hpp`.

**Types:** `JointTRS`, `LocalPose`, `BoneMask`, `RootMotionDelta`,
`Blend1DSample` / `Blend1DSpan`, `Blend2DSample` / `Blend2DTriangle`.

| API | Role |
|-----|------|
| `FindJointIndex` / `RestLocalPose` | Lookup / bind rest |
| `SampleClip` | Keyframe local pose |
| `BlendLocalPoses` | Crossfade |
| `BlendMasked` | Override with `BoneMask` |
| `BlendAdditive` | `(clip − rest)` (optional mask) |
| `EvaluateBlend1D` / `EvaluateBlend2D` | Blend spaces (+ phase sync helpers) |
| `LocalToGlobal` / `PoseToSkinMatrices` | FK → skin palette |
| `ExtractRootDelta` | Root motion from local pose |

`BoneMask`: `Resize`, `SetJoint`, `SetSubtree`, `Filled`.

## AnimGraph

State machine over clips / blend spaces with params, transitions, layers, and
optional baking.

### Tick API

| Method | Behavior |
|--------|----------|
| `Advance(dt, outEvents?)` | Transitions + phase/time; **no** pose |
| `SampleCurrent()` | Sample base (+ crossfade) then layers → `LocalPose` |
| `Evaluate(dt, outEvents?)` | `Advance` + `SampleCurrent` |

Crowd GPU skin typically calls `Advance` at **animation LOD Hz** with
accumulated `dt` (not every display frame). Clip markers fire at that tick
rate; pose bake stays on the GPU.

Params: `SetFloat` / `SetBool` / `SetTrigger`, `GetFloat` / `GetBool`.  
Layers: `SetLayerEnabled` / `SetLayerWeight` / `IsLayerEnabled`.

### Conditions and transitions

`AnimCondition` kinds: `FloatGreater`, `FloatLessEqual`, `BoolTrue`,
`BoolFalse`, `Trigger` (factories: `FloatGreater`, `FloatLessEqual`,
`BoolTrue`, `BoolFalse`, `OnTrigger`).

`Transition(from, to, condition, blendDuration = 0.2f)`.

### Layers

`AnimLayerMode::OverrideMasked` (`BlendMasked`) or `Additive`
(`BlendAdditive` vs rest).

GPU pack: `TryGetLayerGpuSlots(AnimLayerGpuSlots&)` — first masked + first
additive with weight &gt; 0. Legacy: `TryGetPrimaryLayerGpuSample`.

### Locomotion GPU pack

`TryGetLocoGpuSample(AnimLocoGpuSample&)` — up to three clips + barycentric
`wA`/`wB`/`wC` (Blend1D sets `wC = 0`). Prefer over
`TryGetBlend1DGpuSample`.

### Builder

```cpp
auto graph = fra::AnimGraphBuilder()
                 .SetSkeleton(&fox.skeleton)
                 .ParamFloat("Strafe", 0.f, -1.f, 1.f)
                 .ParamFloat("Speed", 0.f, 0.f, 2.f)
                 .Blend2DState("Loco", "Strafe", "Speed") // syncPhase=true
                 .AddBlend2DSample(0.f, 0.f, idle, true, 1.f, &bakeIdle)
                 .AddBlend2DSample(0.f, 2.f, run, true, 1.85f, &bakeRun)
                 .Layer("Upper", idle)
                 .LayerMasked(&upperMask, 0.85f)
                 .LayerBake(&bakeIdle)
                 .Layer("AddIdle", idle)
                 .LayerAdditive(0.55f, &upperMask)
                 .LayerBake(&bakeIdle)
                 .EnableBaking(30.f) // optional; ≤0 uses keyframe SampleClip
                 .Entry("Loco")
                 .Build();

graph.SetFloat("Speed", 1.35f);
std::vector<fra::FiredAnimationEvent> events;
auto local = graph.Evaluate(dt, &events);
```

States: **Clip**, **Blend1D**, **Blend2D** (`syncPhase` defaults true for
gait alignment).

Debug: `CaptureDebugSnapshot` / `ApplyDebugSnapshot`
(`AnimGraphDebugSnapshot`).

## Clip baking

| API | Notes |
|-----|--------|
| `BakedClip` | Frame-major `joints[frame * jointCount + j]` |
| `BakeClip(skel, clip, bakeHz = 30)` | `bakeHz` clamped ≥ 1 |
| `SampleBaked(skel, baked, t, loop)` | Lerp/slerp |
| `WindowOptions::animBakeHz` | Default 30; builder `SetAnimBakeHz` |

GPU upload helpers: `PackBakedClips`, `PackClipJointsFloat` /
`PackClipJointsQuant`, `MakeGpuClipHeader`, `GpuClipKey` (FNV-1a 64).

## CPU skinning path

```cpp
auto local = graph.Evaluate(dt, &events);
fra::ApplyLookAt(skel, local, model, head, target, 0.75f);
fra::SolveTwoBoneIK(skel, local, model, chain, ikTarget, pole, 0.85f);
fra::CancelRootTranslationXZ(skel, local); // after consuming root motion
auto skin = fra::PoseToSkinMatrices(skel, local);
renderer->UploadBoneMatrices(skin);

uploads.push_back({
    .transform = fra::SceneTransform::FromMatrix(model),
    .mesh = fox.submeshes[0].mesh,
    .material = fox.submeshes[0].material,
    .entityId = 1,
    .boneOffset = 0,
    .boneCount = fox.skeleton.JointCount(),
});
renderer->BeginSceneInstances();
renderer->UploadSceneInstances(uploads);
renderer->EndSceneInstances();
```

`UploadBoneMatrices` wraps `BeginBoneMatrixUploads` →
`UploadBoneMatrixUploads` → `EndBoneMatrixUploads`. For parallel ECS packing:

```cpp
renderer->BeginBoneMatrixUploads();
renderer->ReserveBoneMatrixUploads(actorCount, totalMats);
// any threads:
renderer->UploadBoneMatrixUploads(boneOffset, matSpan);
renderer->EndBoneMatrixUploads();
```

`BoneMatrixResources` holds current + previous palettes (motion vectors). Default
capacity **32768** `mat4`s. `UploadBoneMatrices` writes only the provided
span (optional `boneOffset`); it does not identity-fill the rest of the
palette. The written span is unmarked from GPU-owned FiF carry ranges.

## GPU animation path

Clips and skeletons are cached per device and shared by the renderers of all
windows with matching settings; see
[Multiple windows](../getting-started/flexibility.md#multiple-windows).

`GpuAnimPass` (frame stage before Pick/Shadow/Deferred) samples baked clips,
blends loco/layers, optional look/IK, FK, then writes skin matrices into
`BoneMatrixResources`.

### Limits

Public caps live in `include/Freya/Core/Limits.hpp`. The clip cache is no
longer a fixed size: it is configured when the renderer builds its GPU anim
pass, and the effective values are reported by
`GpuAnimationSystem::GetClipCapacity()` and `GetBakeSampleCapacity()`.

| Option (`WindowOptions` / builder) | Default | Meaning |
|-----------------------------------|--------:|---------|
| `gpuAnimClipCapacity` / `SetGpuAnimClipCapacity` | 32 | Clip header slots (1..4096) |
| `gpuAnimBakeBytes` / `SetGpuAnimBakeBytes` | 3 MiB | Shared joint sample pool, in bytes |
| `gpuAnimSkeletonCapacity` / `SetGpuAnimSkeletonCapacity` | 1024 | Skeleton atlas slots (1..4096) |

Each skeleton slot reserves about 15 KiB (parents, inverse bind, rest pose,
header and bone mask floats), so the default costs about 15 MiB. The
effective value is reported by `GpuAnimationSystem::GetSkeletonCapacity()`.

The pool holds `gpuAnimBakeBytes / stride` samples, rounded down, where the
stride is 48 B (float) or 16 B (quantized). The default gives 65536 float or
196608 quantized samples, and a clip needs `frameCount * jointCount` of them.
Invalid values (zero slots, more than 4096 slots, a pool with no whole
sample, or a buffer larger than `maxStorageBufferRange`) are rejected with a
`std::invalid_argument` before any GPU allocation. The same applies to a
skeleton capacity outside 1..4096.

For example, 256 clips of 60 frames with 64 joints (983,040 samples) fit in
`SetGpuAnimClipCapacity(256)` and `SetGpuAnimBakeBytes(16 MiB)` with
quantized joints.

| Public constant | Value |
|-----------------|------:|
| `kGpuAnimMaxJoints` | 128 |
| `kGpuAnimMaxInstances` | 2048 |
| `kGpuAnimMaxClips` | 24 (**deprecated**: legacy, not a limit) |

Internal-only (`GpuAnimPass::`, no public constant):

| Internal constant | Value |
|-------------------|------:|
| `kMaxBakedJointsFloat` | 65536 (default pool, 48 B/joint) |
| `kMaxBakedJointsQuant` | 196608 (default pool, 16 B; same VRAM as float pool) |
| `kMaxExtractJoints` | 64 |

### Quality tiers (AAA scaling)

Freya’s compute bake path is the **mid** tier. Crowds at city scale use a
different pipeline (BAT/VAT + instancing) — out of scope here.

| Tier | Technique | Typical count |
|------|-----------|---------------|
| Hero | CPU or full GPU graph (look/IK) | ~1–20 |
| Mid | `GpuAnimPass` compute bake + skeleton atlas | ~20–200 |
| Far | BAT / VAT + instancing (follow-up) | 10³–10⁴ |

### Setup and frame loop

Prefer **pre-resident clips and skeletons** at load (main thread) +
`FindClipSlot` / `FindSkeletonSlot` on the hot path. `EnsureClipResident` /
`EnsureSkeletonResident` are thread-safe (SpinLock); while instance staging
is open they only fill **free** slots (no LRU evict). Prefetch / pin still
avoids host `Copy` on the critical path. Same skeleton key → same slot
(dedup).

```cpp
auto& gpu = fra::Advanced(*renderer).GpuAnimation();
// Single-rig back-compat (writes / pins atlas slot 0):
gpu.UploadSkeleton(fra::PackSkeleton(skel));
// Multi-rig mid-tier:
// auto s0 = gpu.EnsureSkeletonResident(fra::GpuSkeletonKey("Fox"), packFox);
// gpu.PinSkeletonSlot(s0, true);
// auto s1 = gpu.EnsureSkeletonResident(fra::GpuSkeletonKey("Human"), packHuman);
// gpu.PinSkeletonSlot(s1, true);
// Load / between frames — pin every bake the parallel path will sample:
gpu.UploadClipSlot(0, fra::GpuClipKey(clipIdle->name), bakeIdle);
gpu.PinClipSlot(0, true);
gpu.UploadClipSlot(1, fra::GpuClipKey(clipWalk->name), bakeWalk);
gpu.PinClipSlot(1, true);
// ... or EnsureClipResident(key, bake) + PinClipSlot for streaming fills
gpu.UploadBoneMask(upperWeights);
gpu.UploadRestJoints(...); // atlas slot 0; or UploadRestJoints(slot, ...)
gpu.SetRigIndices(lookJ, ikRoot, ikMid, ikTip, rootJ); // patches slot 0 header
gpu.SetCopyPrevBones(true); // sparse LOD / FiF continuity
gpu.SetEnabled(true);
```

Hot path (same `EachAsync` / workers as CPU bone packing):

```cpp
gpu.BeginGpuAnimInstanceUploads();
gpu.ReserveGpuAnimInstanceUploads(expectedCount);
// any threads:
auto clipSlot = gpu.FindClipSlot(fra::GpuClipKey(clip->name));
if (clipSlot == 0xffffffffu)
    clipSlot = gpu.EnsureClipResident(key, bake); // free slots only
auto skelSlot = gpu.FindSkeletonSlot(fra::GpuSkeletonKey("Fox"));
if (skelSlot == 0xffffffffu)
    skelSlot = gpu.EnsureSkeletonResident(key, pack); // free slots only
if (clipSlot == 0xffffffffu || skelSlot == 0xffffffffu) {
    /* miss: skip / CPU fallback / Ensure on main between frames */ }
inst.clipA = clipSlot;
inst.skeletonSlot = skelSlot;
gpu.UploadGpuAnimInstanceUploads(chunkSpan);
// coordinator: join/wait for every worker before finalizing
gpu.EndGpuAnimInstanceUploads();
// Dispatch runs in the frame graph
```

`UploadInstances` wraps `BeginGpuAnimInstanceUploads` →
`UploadGpuAnimInstanceUploads` → `EndGpuAnimInstanceUploads`.
`ResetClipCache` / `UploadClipSlot` / `UploadSkeleton` (plus internal
`UploadBakes` / `EvictClipSlot`) are rejected while instance staging is
open; Ensure (clip/skeleton) may fill free slots.

Instances use aligned storage regions per flight slot; only the slot whose
fence has completed is overwritten. Resetting the clip cache
(`ResetClipCache`) and atlas skeleton replacement still wait for the device
to become idle. Clip **substitution and eviction do not**: see *Frame
leases* below. Run destructive atlas mutations on the coordinator between
submitted frames, never after recording a dispatch into an unsubmitted
command buffer.

**Mixed CPU + GPU (same frame):** upload CPU skins first, then
`UploadInstances` / `EndGpuAnimInstanceUploads` for GPU actors, with
`SetCopyPrevBones(true)`. Carry / copy-to-prev only touch GPU-owned ranges,
so hero CPU skins are not wiped. Prefer uploading only CPU-owned matrices
(not a full palette of identity padding for GPU slots). Call GPU instance
`End` after the CPU bone `End` so wild slots are re-marked the same frame.

**Multi-rig mid-tier:** up to `gpuAnimSkeletonCapacity` atlased slabs
(default 1024) of parents /
inverseBind / rest; each `GpuAnimInstance` carries `skeletonSlot`. One
Dispatch processes mixed fox + humanoid (etc.) in the same EachAsync cohort.
Far-tier crowds (BAT/VAT) remain a separate follow-up.

After toggling `AnimFlags::QuantizeJoints` (via
`SetQuantizeGpuAnimJoints()`), call
`fra::Advanced(renderer).GpuAnimation().RebuildPass()` and re-upload
skeleton / clips / mask / rest / rig.

### `GpuAnimInstance`

Per-actor job: loco `clipA/B/C`, `time*`, `wA/B/C`; flags
(`GpuAnimFlags::Loop`, `MaskedOverlay`, `Additive`, `CancelRootXZ`); mask /
additive slots; `skeletonSlot` (atlas index); `modelWorld`; look
(`lookTarget`, `lookWeight`, `lookJoint`, `lookLocalForward`, `lookMaxYaw` /
`lookMaxPitch`); IK (`ikRoot` / `Mid` / `Tip`, `ikTarget`, `ikPole`,
`ikWeight`). Disabled joint index: `0xffffffffu`.

Joint storage: `GpuFloatJoint` (48 B) or `GpuQuantJoint` (16 B,
smallest-three quat + half floats) via `AnimFlags::QuantizeJoints`.

### Skeleton atlas

Cache of `GetSkeletonCapacity()` slabs (`kGpuAnimMaxJoints` joints each). `EnsureSkeletonResident` mirrors
clip Ensure (free-slot only while staging open; LRU unpinned when closed).
`UploadSkeleton` writes / pins slot 0. `GpuSkeletonHeader` holds
`jointCount` + `rootJoint` (CancelRootXZ) per slot. `SetRigIndices`
patches slot 0’s `rootJoint` when resident.
### Clip streaming

Cache of `GetClipCapacity()` header slots sharing one sample pool of
`GetBakeSampleCapacity()` samples (see *Limits*). A clip occupies one header
for as long as it is resident. Its header index is stable; its samples may
move when it is reloaded, and instances only ever see the header index.

- `EnsureClipResident` is thread-safe. The spinlock covers table updates
  only: samples are packed before the lock is taken, the key is checked
  again, and the header is published after its samples are written.
- With staging **closed** a miss may evict **unpinned** residents, least
  recently used first, and only those not leased by a frame. Victims are
  planned on a copy and released only when a header and a contiguous run are
  both available, so a refused request leaves every resident as it was.
- With staging **open** it only fills free headers and free runs.
- `UploadClipSlot` writes into a chosen header and never evicts another clip.
  Replacing a resident keeps its samples on failure.
- `UploadBakes` is atomic: every clip is validated (source range, pool
  budget, header count, quantization format) before the cache is touched.
  A rejected batch keeps the previous cache. Clip *i* lands in header *i*,
  pinned.
- Duplicate keys are refused for direct placement (`DuplicateKey`). A miss
  for a key already resident is a hit.
- `PinClipSlot` / `ResetClipCache` are public (`GpuAnimationSystem`);
  `TouchClipSlot` / `EvictClipSlot` / `UploadBakes` are internal
  `GpuAnimPass`-only. `EvictClipSlot` refuses leased clips instead of
  waiting for the device.

**Frame leases.** A clip referenced by a staged instance is leased, and the
lease is kept by the flight slot that dispatches it until that slot's fence
signals (`RetireFrameSlot`, called from `BeginFrame`). A leased clip cannot be
evicted, removed or overwritten, so a frame never reads samples that were
replaced under it. A clip index that is not a resident header, whether on
an active or an inactive channel, is rewritten to a zeroed **null header** at
index `GetClipCapacity()`, which samples as identity. Only active resident
channels are leased. Inactive channels that point at a resident header keep
their index, since the shader ignores their samples when the weight is zero.

Failures are explicit. `EnsureClipResident` returns `0xffffffffu` on any
failure, and the counters in `GpuAnimDebugSnapshot::cache` say why:
`rejectedBusy` (leased by frames), `rejectedPinned`, `rejectedFragmented`,
`rejectedNoHeader`, `rejectedTooLarge`, `rejectedEvictionClosed` (staging is
open), `rejectedNoSpace` and `rejectedInvalid`. The retry is the caller's
decision: with two or three frames in flight, a cache that is only slightly
too small usually succeeds one or two frames later.

Prefer pre-pin at load and `FindClipSlot` in workers. Worker
`EnsureClipResident` is valid for miss/stream fill into free space;
SkinnedFox key `T` remains a main-thread streaming demo (LRU between
frames).

### Best practices and scaling

The clip cache is sized by two numbers. `gpuAnimClipCapacity` bounds how many
clips can be resident at once. `gpuAnimBakeBytes` bounds the samples those
clips occupy together. Size both from the game's working set, not from the
total clip library.

**Sizing**

- Count the clips a frame can reference at the same time (the *working set*)
  and add the pinned set. Header capacity must cover that count, plus two or
  three extra slots so that leased clips from the last frames in flight do not
  block new placements.
- A clip costs `frameCount * jointCount` samples: 48 B each with float joints,
  16 B each with quantized joints. Sum the working set to get the pool size.
  Example: 256 clips of 60 frames with 64 joints is 15 MiB quantized, or 45 MiB
  float.
- Prefer `AnimFlags::QuantizeJoints` when the pool is the bottleneck. It holds
  three times as many samples in the same bytes. Keep float joints only where
  the precision difference is visible; check it with a `ReadbackBones`
  comparison before shipping.
- Shorter clips and fewer joints per clip are the cheapest way to fit more
  distinct clips. Trim loops to the period that actually repeats, and do not
  bake joints a clip never drives.

**Loading and pinning**

- Pin every clip the game always uses (locomotion, idle, the hero's core
  set) at load with `UploadClipSlot`, then `PinClipSlot(slot, true)`. Pinned
  clips are never evicted.
- Stream only the long tail (cutscene or rare actions). Fill it with
  `EnsureClipResident` from workers only while there are free slots, and
  between frames on the main thread when a clip must be evicted.
- Upload clips at load time or between frames, never per frame. Uploads copy
  samples, and `ResetClipCache` waits for the device.
- Give stable keys: `GpuClipKey(name)` gives the same key for the same clip
  name across sessions, so `FindClipSlot` always finds it.

**Frame loop**

- Look up first, then ensure: `FindClipSlot` in the hot path, and
  `EnsureClipResident` only on a miss.
- Treat a failed ensure as a normal, per-frame outcome. Skip the actor, keep
  its last pose, or fall back to the CPU path, and retry one or two frames
  later. `rejectedBusy` clears once the frames that use the clip retire.
  `rejectedTooLarge` does not clear: the clip is larger than the pool, so
  raise `gpuAnimBakeBytes` or shorten the bake.
- Call `UpdateCamera` every frame. The light and camera uniform header is
  written there. Skipping it leaves that frame's header uninitialized, and
  shaders that read it (such as the volumetric fog compute) can fault the
  device.
- Reduce the working set before reaching for larger pools. Far actors can use
  a lower animation LOD tier (see *Animation LOD and quality*) so fewer
  distinct clips are referenced per frame.

**Watching the cache**

Read `GpuAnimDebugSnapshot` through `CaptureDebugSnapshot` once per second,
not every frame.

| Signal | Meaning | Action |
|--------|---------|--------|
| `cache.evictions` rising every frame | Working set is larger than the cache | Raise capacity or pool, or pin less |
| `cache.misses` close to `cache.hits` | Thrashing: clips are re-uploaded each frame | Same as above; check `uploadedBytes` |
| `rejectedBusy` | Clips referenced by in-flight frames hold the space | Add headroom; retry in a frame or two |
| `rejectedPinned` | Pinned clips hold the space | Unpin clips you no longer need, or raise `gpuAnimBakeBytes` |
| `rejectedFragmented` with `sampleFree` large | Free samples are split into small runs | Upload clips of similar length together; `ResetClipCache` and reload the working set at a safe point |
| `rejectedTooLarge` | A single clip exceeds the pool | Configuration error |
| `rejectedInvalid` | Bad key, shape or source | Fix the bake |

Prefer `GetClipCapacity()` and `GetBakeSampleCapacity()` for the limits.
`GetJointsPerClipSlot()` is deprecated: it is a legacy average, not a
per-clip limit.

**Known limits (as of this revision)**

- No measured numbers are published yet. The 256-clip target is sized
  analytically, and its CPU residency cost and GPU pass time have not been
  measured.
- `ResetClipCache` and replacing the skeleton atlas still wait for the device.
  Run them at load time or between frames, not in a streaming path.
- Joint extract and timing are one frame late (see below).
- Crowds at city scale (BAT/VAT with instancing) are not covered by this
  path.
- The SkinnedFox streaming demo (key `T`) runs its LRU on the main thread
  between frames.

### Joint extract and timing (N+1)

Public facade is `GpuAnimationSystem` (`SetJointExtract`); the
`SetJointExtractList` / `PollGpuAnim*` spellings are internal
(`GpuAnimPass` / `Renderer::Impl`).

| API | Role |
|-----|------|
| `GpuAnimationSystem::SetJointExtract` / `PollJointExtract` | Async copy of a few skin mats |
| `GpuAnimationSystem::PollTiming` | Carry + bake GPU timestamps |

Extract and timing are **one frame late**. Same-frame gameplay should use
CPU FK for sockets or sync `ReadbackBones` (debug / golden only). Prefer a
handful of hero joints over full-palette readback.

`DispatchImmediate` + `ReadbackBones`: sync golden compares (Fox0).

## Animation LOD and quality

Wall-clock pose update rates, independent of display FPS. Skipped frames keep
the last skin palette; playback does not freeze when you accumulate `dt`
into `Advance`.

| Field | Role |
|-------|------|
| `animFlags` (`AnimFlags::Lod`) | Master switch (default set) |
| `animLodHz[4]` | Near → Far Hz |
| `animLodExitDist[3]` / `animLodEnterDist[3]` | Hysteresis bands |
| `animBakeHz` | Dense bake rate |
| `animFlags` (`AnimFlags::QuantizeJoints`) | 16 B joint storage |

`WindowOptionsBuilder::SetAnimationQuality(AnimationQuality)` applies
presets (`ApplyAnimationQuality`):

| Quality | LOD | Hz (N→F) | Exit dists | Enter dists | bakeHz |
|---------|-----|----------|------------|-------------|--------|
| Low | on | 30/15/8/4 | 8/18/32 | 6/14/26 | 20 |
| Medium | on | 45/22/12/6 | 12/24/42 | 10/20/36 | 30 |
| High | on | 60/30/15/8 | 20/38/55 | 17/32/48 | 30 |
| Ultra / Off | off | every frame | — | — | 30 |

Helpers: `AnimLodHz`, `AnimLodMinHz`, `ConsumeAnimLodTick(accum, dt, hz)`,
`UpdateAnimLodTier(o, tier, dist)`.

Crowd pattern: gate **both** `Advance(pendingDt)` and GPU instance upload
on the same `mustEval` / LOD tick.

## Clip events

| Type / API | Role |
|------------|------|
| `AnimationEvent` | Marker on clip (`name`, `timeSec`) |
| `FiredAnimationEvent` | Fired this tick (+ `clip*`) |
| `CollectClipEvents` / `CollectFiredClipEvents` | Manual range collect |
| `Advance` / `Evaluate` `outEvents` | Markers crossed this tick |
| `AnimEventRing` | Fixed log (default 64); `Push` / `PushAll` / `CopyChronological` |

Events are always evaluated on the CPU graph tick, never inside the compute
shader.

## Look-at, IK, root motion

Header: `Rig.hpp`.

| API | Notes |
|-----|--------|
| `ApplyLookAt(...)` | weight=1, maxYaw=1.2, maxPitch=0.8, localForward=+Z; `maxYawRad < 0` disables clamp |
| `SolveTwoBoneIK(..., TwoBoneChain, target, pole, weight)` | Analytical |
| `IntegrateRootMotion(model, delta, planar=true)` | Planar XZ + yaw |
| `CancelRootTranslationXZ` | After driving the actor transform |
| `FindRootJoint` | First parentless, or −1 |
| `DrivePlanarLocomotion(..., localForward=−Z)` | In-place clips |

GPU mirrors look/IK on each `GpuAnimInstance`; shared defaults via
`GpuAnimationSystem::SetRigIndices` (`SetLookClamp` is internal
`GpuAnimPass`-only).

## Debugging

| Header | Content |
|--------|---------|
| `AnimDebug.hpp` | `SkeletonDebugSnapshot`, `PoseWorldDebugSnapshot`, `AnimEventRing` |
| `AnimGraphDebug.hpp` | `AnimGraphDebugSnapshot` (params, layers, loco, apply flags) |
| `GpuAnimDebug.hpp` | `GpuAnimDebugSnapshot` (clip cache, caps, quantize) |

Overlay draw (post-composite):

```cpp
renderer->SetDebugDrawEnabled(true);
auto& dd = renderer->GetDebugDraw();
dd.DrawSkeleton(skel, local, model, { 0.2f, 0.95f, 0.45f, 1.f });
dd.DrawLookRay(skel, local, model, head, cameraPos, { 0.3f, 0.85f, 1.f, 1.f });
dd.DrawTwoBoneIk(skel, local, model, chain.root, chain.mid, chain.tip,
                 target, pole, { 1.f, 0.55f, 0.15f, 1.f },
                 { 1.f, 0.25f, 0.35f, 1.f });
```

**SkinnedFox `anim_prof`:** ~1 Hz stdout line with CPU split
(`adv_ms` / `eval_ms` / `pack_ms` / `skin_ms` / …) and GPU timestamps
(`gpu_carry_ms` / `gpu_bake_ms`), plus `gpu_inst`, LOD histogram, and
estimated `palette_MiB`.

```bash
cd build/Examples/SkinnedFox
./SkinnedFox 2>&1 | grep anim_prof
```

## SkinnedFox example

Location: `Examples/SkinnedFox/` (binary under
`build/Examples/SkinnedFox/`). Always `cd` to the binary directory before
running (relative `./Resources/...`).

- Grid **40×25** (1000 actors), Mixamo-style Idle / Walk / Run
- Blend2D `"Loco"` on `Strafe`×`Speed`; optional Upper masked + AddIdle
  additive; fox0 look/IK
- Fox.glb look axis: local **+X** (`kLookLocalForward`)

### GPU modes (`F12`)

| Mode | Behavior |
|------|----------|
| Off | Full CPU evaluate + skin + upload |
| Fox0 | Crowd CPU; fox0 also GPU + staged golden compare |
| Crowd | GPU bake for LOD-due actors; Advance at `animLodHz` |

### Controls

| Key | Action |
|-----|--------|
| F1 | Help / status |
| F2 | Cast shadows |
| F4 | AnimGraph on/off (off = rest pose) |
| F5 | Upper masked layer |
| F6 | Additive upper |
| F7 | Look-at |
| F8 | Two-bone IK |
| F9 | Toggle quantize + `fra::Advanced(renderer).GpuAnimation().RebuildPass()` |
| F10 | Clip events / footsteps (Crowd @ `animLodHz`) |
| F11 | Cycle `AnimationQuality` |
| F12 | Cycle GPU anim mode |
| R | Root / planar locomotion drive |
| T | Stream next clip into GPU LRU ring |
| 1/2/3, Up/Down | Speed |
| Q/E | Strafe |

## Options builders

| Setter | Effect |
|--------|--------|
| `SetAnimationQuality` | LOD Hz + distance bands + bake Hz |
| `SetAnimLodEnabled` | Toggle distance LOD |
| `SetAnimBakeHz` | Dense bake rate |
| `SetQuantizeGpuAnimJoints` | 16 B vs 48 B clip joints |

Renderer helpers: `UploadBoneMatrices`; GPU anim via
`fra::Advanced(renderer).GpuAnimation()` (`RebuildPass`,
`DispatchImmediate`, `ReadbackBones`, `SetJointExtract` /
`PollJointExtract`, `PollTiming`).

## Shaders

| Path | Role |
|------|------|
| `Shaders/Anim/skin_bake.comp` | Float joint bake |
| `Shaders/Anim/skin_bake_quant.comp` | Quantized joints (`FREYA_JOINT_QUANT`) |
| `Shaders/Anim/skin_bake_body.inc` | Shared compute body |
| `Shaders/DeferredCompressed/gbuffer.vert` (etc.) | Vertex LBS from `BoneBuffer` |

Build compiles these via `cmake/CompileShaders.cmake` (do not invoke `glslc`
by hand).

## File map

| Path | Responsibility |
|------|----------------|
| `include/Freya/Asset/Skeleton.hpp` | Joint hierarchy |
| `include/Freya/Asset/AnimationClip.hpp` | Clips, events |
| `include/Freya/Asset/SkinnedModel.hpp` | Load result |
| `include/Freya/Asset/Pose.hpp` | Local pose + blend spaces |
| `include/Freya/Asset/Rig.hpp` | Look, IK, root / planar drive |
| `include/Freya/Asset/BakedAnimation.hpp` | CPU bake table |
| `include/Freya/Asset/AnimGraph.hpp` | Graph + builder + GPU sample packs |
| `include/Freya/Asset/GpuAnimation.hpp` | Instance / flags / pack / extract |
| `include/Freya/Core/GpuAnimationSystem.hpp` | Public GPU anim facade |
| `src/Freya/Asset/BoneMatrixResources.hpp` | Palette SSBO (internal) |
| `src/Freya/Core/Gpu/GpuAnimPass.hpp` | Compute bake pass (internal) |
| `include/Freya/WindowOptions.hpp` | LOD / bake / quantize |
| `include/Freya/Debug/AnimDebug.hpp` | Skeleton / pose / event ring |
| `include/Freya/Debug/AnimGraphDebug.hpp` | Graph UI snapshot |
| `include/Freya/Debug/GpuAnimDebug.hpp` | Pass cache snapshot |
| `include/Freya/Asset/MeshPool.hpp` | `CreateSkinnedModelFromFile` |
| `Examples/SkinnedFox/` | End-to-end reference |

## Design notes

- Prefer CPU FK / proxies for gameplay sockets; do not sync-read the full GPU
  palette every frame.
- Hero / cutscene actors that need stacked layers beyond the dual GPU slot
  should stay on the CPU skin path.
- Sparse Crowd updates require `SetCopyPrevBones(true)` so FiF slots do not
  flicker for actors not dispatched this frame. Carry is scoped to sticky
  GPU-owned bone ranges from `UploadInstances`; CPU `UploadBoneMatrices`
  spans are excluded so mixed CPU/GPU frames are safe.
