#include <Freya/Advanced.hpp>
#include <Freya/Freya.hpp>
#include <Freya/Math/Math.hpp>

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <exception>
#include <string>
#include <vector>

// GPU anim clip cache on the device: eviction, relocation of sample ranges,
// and frame leases. Every clip has one joint whose translation.x equals its
// key number, so a readback tells which clip's samples the GPU actually read.

namespace
{
    constexpr std::uint32_t kClipHeaders = 4;
    constexpr std::uint32_t kClipFrames  = 2;
    // Four clips of two samples each fill the pool exactly.
    constexpr std::uint32_t kPoolSamples = 8;
    constexpr std::uint32_t kQuantStride = 16;

    struct CacheState
    {
        std::string error;
        // Immediate path (DispatchImmediate + ReadbackBones).
        bool          poseMatchesEachClip = false;
        bool          lruVictimIsOldest   = false;
        std::uint64_t evictionsSeen       = 0;
        // Frame path (leases held by staged and in-flight instances).
        bool          firstFillStaged          = false;
        bool          rejectedWhileLeased      = false;
        std::uint32_t busyRejectsWhileWaiting  = 0;
        bool          retiredInTime            = false;
        std::uint32_t framesUntilRetired       = 0;
        bool          oldestEvictedAfterRetire = false;
    };

    CacheState* gState = nullptr;

    fra::BakedClip MakeClip(const float x)
    {
        fra::BakedClip clip;
        clip.duration   = 1.f;
        clip.frameDt    = 0.5f;
        clip.jointCount = 1;
        clip.frameCount = kClipFrames;
        clip.joints.assign(kClipFrames, fra::JointTRS {});
        for (auto& joint : clip.joints)
            joint.translation = { x, 0.f, 0.f };
        return clip;
    }

    std::uint64_t Key(const std::uint32_t n)
    {
        return fra::GpuClipKey("clip" + std::to_string(n));
    }

    fra::GpuSkeletonPack OneJointSkeleton()
    {
        fra::GpuSkeletonPack sk;
        sk.jointCount  = 1;
        sk.parents     = { -1 };
        sk.inverseBind = { fra::Mat4(1.f) };
        return sk;
    }

    fra::GpuAnimInstance InstanceFor(const std::uint32_t header,
                                     const std::uint32_t boneOffset)
    {
        fra::GpuAnimInstance inst;
        inst.boneOffset = boneOffset;
        inst.jointCount = 1;
        inst.clipA      = header;
        inst.wA         = 1.f;
        return inst;
    }

    std::uint64_t Evictions(fra::GpuAnimationSystem& gpu)
    {
        fra::GpuAnimDebugSnapshot snap;
        gpu.CaptureDebugSnapshot(snap);
        return snap.cache.evictions;
    }

    std::uint64_t BusyRejects(fra::GpuAnimationSystem& gpu)
    {
        fra::GpuAnimDebugSnapshot snap;
        gpu.CaptureDebugSnapshot(snap);
        return snap.cache.rejectedBusy;
    }

    float PoseX(fra::GpuAnimationSystem& gpu, const std::uint32_t header)
    {
        const auto inst = InstanceFor(header, 0);
        if (!gpu.DispatchImmediate(std::span(&inst, 1), 0))
            return -1.f;
        std::vector<fra::Mat4> out(1);
        if (!gpu.ReadbackBones(0, 0, std::span<fra::Mat4>(out)))
            return -1.f;
        return out[0][3].x;
    }

    /// Immediate path: relocation and LRU victim choice on the device.
    class ImmediateApp final : public fra::AbstractApplication
    {
      public:
        explicit ImmediateApp(const skr::Arc<skr::ServiceProvider>& services) :
            AbstractApplication(services)
        {
        }

        void StartUp() override
        {
            auto& s   = *gState;
            auto& gpu = fra::Advanced(*mRenderer).GpuAnimation();
            try
            {
                gpu.SetEnabled(true);
                gpu.UploadSkeleton(OneJointSkeleton());

                for (std::uint32_t k = 1; k <= 4; ++k)
                    if (gpu.EnsureClipResident(Key(k), MakeClip(float(k))) ==
                        0xffffffffu)
                        s.error = "initial fill failed";

                // Key 5 must evict key 1, the least recently used clip.
                if (gpu.EnsureClipResident(Key(5), MakeClip(5.f)) ==
                    0xffffffffu)
                    s.error = "eviction placement failed";
                s.evictionsSeen     = Evictions(gpu);
                s.lruVictimIsOldest = gpu.FindClipSlot(Key(1)) == 0xffffffffu &&
                                      s.evictionsSeen == 1;

                // Every resident clip must still read its own pose from the
                // (possibly relocated) sample range.
                bool ok = true;
                for (std::uint32_t k = 2; k <= 5; ++k)
                {
                    const auto h = gpu.FindClipSlot(Key(k));
                    ok           = ok && h != 0xffffffffu &&
                                   std::abs(PoseX(gpu, h) - float(k)) < 1e-3f;
                }

                // Re-admitting key 1 evicts the now oldest clip, key 2.
                if (gpu.EnsureClipResident(Key(1), MakeClip(1.f)) ==
                    0xffffffffu)
                    s.error = "re-admission failed";
                const auto h1 = gpu.FindClipSlot(Key(1));
                ok            = ok && h1 != 0xffffffffu &&
                                std::abs(PoseX(gpu, h1) - 1.f) < 1e-3f;
                ok            = ok && gpu.FindClipSlot(Key(2)) == 0xffffffffu;
                s.poseMatchesEachClip = ok;
                s.evictionsSeen       = Evictions(gpu);
            }
            catch (const std::exception& e)
            {
                s.error = e.what();
            }
        }

        void Update() override { mWindow->Close(); }
    };

    /// Frame path: staged instances hold their clips until the slot retires.
    class LeaseApp final : public fra::AbstractApplication
    {
      public:
        explicit LeaseApp(const skr::Arc<skr::ServiceProvider>& services) :
            AbstractApplication(services)
        {
        }

        void StartUp() override
        {
            auto& gpu = fra::Advanced(*mRenderer).GpuAnimation();
            gpu.SetEnabled(true);
            gpu.UploadSkeleton(OneJointSkeleton());
        }

        void Update() override
        {
            auto& s   = *gState;
            auto& gpu = fra::Advanced(*mRenderer).GpuAnimation();
            if (!s.error.empty() || mFrame >= kMaxFrames || s.retiredInTime)
            {
                mWindow->Close();
                return;
            }

            mRenderer->BeginFrame();
            if (mFrame == 0)
            {
                for (std::uint32_t k = 1; k <= kClipHeaders; ++k)
                    if (gpu.EnsureClipResident(Key(k), MakeClip(float(k))) ==
                        0xffffffffu)
                        s.error = "fill failed";

                std::vector<fra::GpuAnimInstance> insts;
                for (std::uint32_t k = 1; k <= kClipHeaders; ++k)
                    insts.push_back(
                        InstanceFor(gpu.FindClipSlot(Key(k)), k - 1));
                gpu.UploadInstances(insts);
                s.firstFillStaged = true;

                // Full cache, every clip referenced by the staged frame.
                const auto r = gpu.EnsureClipResident(Key(5), MakeClip(5.f));
                s.rejectedWhileLeased =
                    r == 0xffffffffu && BusyRejects(gpu) >= 1;
            }
            else
            {
                // Drop the references; the slot still holds them in flight.
                gpu.UploadInstances({});
                const auto r = gpu.EnsureClipResident(Key(5), MakeClip(5.f));
                if (r != 0xffffffffu)
                {
                    s.retiredInTime      = true;
                    s.framesUntilRetired = static_cast<std::uint32_t>(mFrame);
                    s.oldestEvictedAfterRetire =
                        gpu.FindClipSlot(Key(1)) == 0xffffffffu;
                }
                else
                {
                    ++s.busyRejectsWhileWaiting;
                }
            }
            mRenderer->EndFrame();
            ++mFrame;
        }

      private:
        static constexpr std::uint32_t kMaxFrames = 40;
        std::uint32_t                  mFrame     = 0;
    };

    constexpr std::uint32_t kAtlasSkeletons = 12;

    struct AtlasState
    {
        std::string   error;
        std::uint32_t capacity     = 0;
        std::uint32_t posesMatched = 0;
    };

    AtlasState* gAtlasState = nullptr;

    /// Each skeleton's inverse bind lifts its joint by the skeleton index, so
    /// the readback tells which atlas slab the shader read.
    class AtlasApp final : public fra::AbstractApplication
    {
      public:
        explicit AtlasApp(const skr::Arc<skr::ServiceProvider>& services) :
            AbstractApplication(services)
        {
        }

        void StartUp() override
        {
            auto& s   = *gAtlasState;
            auto& gpu = fra::Advanced(*mRenderer).GpuAnimation();
            gpu.SetEnabled(true);
            s.capacity = gpu.GetSkeletonCapacity();

            const auto clip = gpu.EnsureClipResident(Key(1), MakeClip(1.f));
            for (std::uint32_t k = 0; k < kAtlasSkeletons; ++k)
            {
                auto skeleton           = OneJointSkeleton();
                skeleton.inverseBind[0] = fra::Translate(
                    fra::Mat4(1.f), fra::Vec3(0.f, float(k), 0.f));
                const auto slot = gpu.EnsureSkeletonResident(
                    fra::GpuSkeletonKey("skeleton" + std::to_string(k)),
                    skeleton);
                if (slot == 0xffffffffu)
                {
                    s.error = "skeleton placement failed";
                    return;
                }

                auto inst         = InstanceFor(clip, 0);
                inst.skeletonSlot = slot;
                std::vector<fra::Mat4> out(1);
                if (!gpu.DispatchImmediate(std::span(&inst, 1), 0) ||
                    !gpu.ReadbackBones(0, 0, std::span<fra::Mat4>(out)))
                {
                    s.error = "readback failed";
                    return;
                }
                if (std::abs(out[0][3].y - float(k)) < 1e-3f)
                    ++s.posesMatched;
            }
        }

        void Update() override { mWindow->Close(); }
    };

    enum class Mode
    {
        Immediate,
        FrameLeases
    };

    constexpr std::uint32_t kFloatStride = 48;

    bool gQuantize = true;

    void Configure(fra::FreyaExtension freya)
    {
        freya.WithOptions([](fra::EngineOptionsBuilder& options) {
            options.SetShaderRoot(FREYA_SHADER_ROOT);
            const auto stride = gQuantize ? kQuantStride : kFloatStride;
            options.SetTitle("Freya gpu anim cache")
                .SetWidth(64)
                .SetHeight(64)
                .SetVSync(false)
                .SetQuantizeGpuAnimJoints(gQuantize)
                .SetGpuAnimClipCapacity(kClipHeaders)
                .SetGpuAnimBakeBytes(kPoolSamples * stride);
        });
    }

    void RunApp(CacheState& state, const Mode mode, const bool quantize)
    {
        gState    = &state;
        gQuantize = quantize;
        try
        {
            auto builder =
                skr::ApplicationBuilder().WithExtension<fra::FreyaExtension>(
                    Configure);
            if (mode == Mode::Immediate)
                builder.Build<ImmediateApp>()->Run();
            else
                builder.Build<LeaseApp>()->Run();
        }
        catch (const std::exception& error)
        {
            state.error = error.what();
        }
        gState = nullptr;
    }
} // namespace

TEST(GpuAnimCache, RelocatedClipsReadTheirOwnPoseAndLruVictimIsOldest)
{
    CacheState state;
    RunApp(state, Mode::Immediate, true);
    EXPECT_TRUE(state.error.empty()) << state.error;
    EXPECT_TRUE(state.lruVictimIsOldest);
    EXPECT_TRUE(state.poseMatchesEachClip);
    // One eviction for key 5, one more for the re-admission of key 1.
    EXPECT_EQ(state.evictionsSeen, 2u);
}

TEST(GpuAnimCache, StagedAndInFlightClipsAreNotEvictedUntilTheSlotRetires)
{
    CacheState state;
    RunApp(state, Mode::FrameLeases, true);
    EXPECT_TRUE(state.error.empty()) << state.error;
    EXPECT_TRUE(state.firstFillStaged);
    EXPECT_TRUE(state.rejectedWhileLeased);
    EXPECT_TRUE(state.retiredInTime);
    EXPECT_TRUE(state.oldestEvictedAfterRetire);
    // Retirement arrives after the flight slots cycle, not in the same frame.
    EXPECT_GE(state.framesUntilRetired, 1u);
    EXPECT_LE(state.framesUntilRetired, 6u);
}

// Same relocation check on the full-precision (48 B) joint format.
TEST(GpuAnimCache, RelocatedClipsReadTheirOwnPoseInFloatFormat)
{
    CacheState state;
    RunApp(state, Mode::Immediate, false);
    EXPECT_TRUE(state.error.empty()) << state.error;
    EXPECT_TRUE(state.lruVictimIsOldest);
    EXPECT_TRUE(state.poseMatchesEachClip);
    EXPECT_EQ(state.evictionsSeen, 2u);
}

TEST(GpuAnimCache, SkeletonsPastTheEighthSlotReadTheirOwnAtlasSlab)
{
    AtlasState state;
    gAtlasState = &state;
    gQuantize   = true;
    try
    {
        skr::ApplicationBuilder()
            .WithExtension<fra::FreyaExtension>(Configure)
            .Build<AtlasApp>()
            ->Run();
    }
    catch (const std::exception& error)
    {
        state.error = error.what();
    }
    gAtlasState = nullptr;

    EXPECT_TRUE(state.error.empty()) << state.error;
    EXPECT_EQ(state.capacity, 1024u);
    EXPECT_EQ(state.posesMatched, kAtlasSkeletons);
}

namespace
{
    constexpr std::uint32_t kFkJoints = fra::kGpuAnimMaxJoints;

    struct FkState
    {
        std::string error;
        float       maxError = 1e9f;
    };

    FkState* gFkState = nullptr;

    // A binary tree stored under a scrambled index order, so many parents have
    // a higher index than their children, plus one cross-order root.
    fra::Skeleton ScrambledSkeleton()
    {
        const auto slot = [](const std::uint32_t node) {
            return (node * 37u + 91u) % kFkJoints;
        };
        fra::Skeleton sk;
        sk.parents.assign(kFkJoints, -1);
        sk.names.assign(kFkJoints, "j");
        sk.inverseBind.assign(kFkJoints, fra::Mat4(1.f));
        for (std::uint32_t node = 1; node < kFkJoints; ++node)
        {
            // First 40 nodes form a chain (deep), the rest branch off it.
            const auto parent      = node < 40 ? node - 1 : node / 3;
            sk.parents[slot(node)] = static_cast<std::int32_t>(slot(parent));
        }
        return sk;
    }

    class FkApp final : public fra::AbstractApplication
    {
      public:
        explicit FkApp(const skr::Arc<skr::ServiceProvider>& services) :
            AbstractApplication(services)
        {
        }

        void StartUp() override
        {
            auto& s   = *gFkState;
            auto& gpu = fra::Advanced(*mRenderer).GpuAnimation();
            gpu.SetEnabled(true);

            const auto     skeleton = ScrambledSkeleton();
            fra::LocalPose local;
            local.joints.assign(kFkJoints, fra::JointTRS {});
            for (std::uint32_t i = 0; i < kFkJoints; ++i)
            {
                const float half = 0.001f * static_cast<float>(i % 7);
                local.joints[i].translation = { 0.1f, 0.01f * float(i % 5),
                                                0.f };
                local.joints[i].rotation =
                    fra::Quat(std::cos(half), 0.f, 0.f, std::sin(half));
            }

            fra::BakedClip clip;
            clip.duration   = 1.f;
            clip.frameDt    = 0.5f;
            clip.jointCount = kFkJoints;
            clip.frameCount = 2;
            for (std::uint32_t f = 0; f < clip.frameCount; ++f)
                clip.joints.insert(clip.joints.end(), local.joints.begin(),
                                   local.joints.end());

            const auto slot = gpu.EnsureSkeletonResident(
                fra::GpuSkeletonKey("fk"), fra::PackSkeleton(skeleton));
            const auto header =
                gpu.EnsureClipResident(fra::GpuClipKey("fk"), clip);
            if (slot == 0xffffffffu || header == 0xffffffffu)
            {
                s.error = "placement failed";
                return;
            }

            auto inst         = InstanceFor(header, 0);
            inst.jointCount   = kFkJoints;
            inst.skeletonSlot = slot;

            std::vector<fra::Mat4> out(kFkJoints);
            if (!gpu.DispatchImmediate(std::span(&inst, 1), 0) ||
                !gpu.ReadbackBones(0, 0, std::span<fra::Mat4>(out)))
            {
                s.error = "readback failed";
                return;
            }

            const auto expected = fra::LocalToGlobal(skeleton, local);
            s.maxError          = 0.f;
            for (std::uint32_t i = 0; i < kFkJoints; ++i)
                for (int c = 0; c < 4; ++c)
                    for (int r = 0; r < 4; ++r)
                        s.maxError = std::max(
                            s.maxError,
                            std::abs(out[i][c][r] - expected[i][c][r]));
        }

        void Update() override { mWindow->Close(); }
    };

    void ConfigureFk(fra::FreyaExtension freya)
    {
        freya.WithOptions([](fra::EngineOptionsBuilder& options) {
            options.SetShaderRoot(FREYA_SHADER_ROOT);
            options.SetTitle("Freya gpu anim fk")
                .SetWidth(64)
                .SetHeight(64)
                .SetVSync(false)
                .SetQuantizeGpuAnimJoints(gQuantize)
                .SetGpuAnimClipCapacity(kClipHeaders)
                .SetGpuAnimBakeBytes(1024 * 1024);
        });
    }

    void CheckFk(const bool quantize, const float tolerance)
    {
        FkState state;
        gFkState  = &state;
        gQuantize = quantize;
        try
        {
            skr::ApplicationBuilder()
                .WithExtension<fra::FreyaExtension>(ConfigureFk)
                .Build<FkApp>()
                ->Run();
        }
        catch (const std::exception& error)
        {
            state.error = error.what();
        }
        gFkState = nullptr;

        EXPECT_TRUE(state.error.empty()) << state.error;
        EXPECT_LT(state.maxError, tolerance);
    }
} // namespace

TEST(GpuAnimCache, ForwardKinematicsMatchesCpuWhenParentsFollowChildren)
{
    CheckFk(false, 1e-3f);
}

TEST(GpuAnimCache, ForwardKinematicsMatchesCpuWithQuantizedJoints)
{
    CheckFk(true, 0.2f);
}
