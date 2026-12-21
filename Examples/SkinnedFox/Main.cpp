#include <Freya/Advanced.hpp>

#include <FreyaExamples/AnimClipUtil.hpp>
#include <FreyaExamples/AutoExposure.hpp>
#include <FreyaExamples/CullAabbDebugDraw.hpp>
#include <FreyaExamples/DebugOverlay.hpp>
#include <FreyaExamples/ExampleLogging.hpp>
#include <FreyaExamples/FlyCam.hpp>
#include <FreyaExamples/Fog.hpp>
#include <FreyaExamples/GpuTimingCapture.hpp>
#include <FreyaExamples/GroundMesh.hpp>
#include <FreyaExamples/QualityCycle.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <span>
#include <string>
#include <vector>

#include "Freya/Math/Math.hpp"
namespace
{
    constexpr std::uint32_t kFoxGridX    = 40;
    constexpr std::uint32_t kFoxGridZ    = 25;
    constexpr float         kFoxSpacing  = 2.1f;
    constexpr float         kFoxScale    = 0.02f;
    constexpr float         kRunPlayback = 1.85f;
    /// Fox.glb neck→head bone axis (glTF local +X).
    constexpr fra::Vec3 kLookLocalForward { 1.f, 0.f, 0.f };

    enum class GpuAnimMode : std::uint8_t
    {
        Off,
        Fox0,
        Crowd
    };

    std::int32_t findJointAny(const fra::Skeleton& skeleton,
                              std::initializer_list<const char*>
                                  needles)
    {
        for (const char* n : needles)
        {
            const auto i = fra::FindJointIndex(skeleton, n);
            if (i >= 0)
                return i;
        }
        return -1;
    }

    float speedPreset(const std::uint32_t index)
    {
        switch (index % 5u)
        {
            case 0:
                return 0.f;
            case 1:
                return 0.55f;
            case 2:
                return 1.0f;
            case 3:
                return 1.45f;
            default:
                return 2.0f;
        }
    }

    float locoMetersPerSec(const float speed)
    {
        if (speed <= 0.1f)
            return 0.f;
        if (speed <= 1.f)
            return fra::Mix(0.f, 1.1f, speed);
        return fra::Mix(1.1f, 3.2f, std::clamp((speed - 1.f), 0.f, 1.f));
    }

    fra::BoneMask makeUpperBodyMask(const fra::Skeleton& skeleton)
    {
        fra::BoneMask mask = fra::BoneMask::Filled(skeleton.JointCount(), 0.f);

        const char* roots[] = { "Spine", "spine", "Chest", "chest",
                                "Neck",  "neck",  "Head",  "head" };
        bool        any     = false;
        for (const char* needle : roots)
        {
            const auto idx = fra::FindJointIndex(skeleton, needle);
            if (idx < 0)
                continue;
            mask.SetSubtree(skeleton, static_cast<std::uint32_t>(idx), 1.f);
            any = true;
        }

        if (!any && skeleton.JointCount() > 0)
        {
            const auto mid = skeleton.JointCount() / 2u;
            for (std::uint32_t i = mid; i < skeleton.JointCount(); ++i)
                mask.SetJoint(i, 1.f);
        }
        return mask;
    }
} // namespace

class MainApp final : public fra::AbstractApplication
{
  public:
    explicit MainApp(const fra::Ref<fra::ServiceProvider>& serviceProvider) :
        AbstractApplication(serviceProvider)
    {
        auto windowServices = GetMainServiceProvider();
        mMeshPool           = serviceProvider->GetService<fra::MeshPool>();
        mTexturePool        = serviceProvider->GetService<fra::TexturePool>();
        mMaterialPool       = serviceProvider->GetService<fra::MaterialPool>();
        mLightService       = windowServices->GetService<fra::LightService>();
        mWindowOptions      = windowServices->GetService<fra::WindowOptions>();
    }

    void StartUp() override
    {
        mCam.window             = mWindow;
        mCam.flattenForward     = false;
        mCam.requireLookToMove  = false;
        mCam.enableVerticalMove = false;
        mCam.moveSpeed          = 12.f;
        mCam.cameraPos          = { 0.f, 28.f, 55.f };
        mCam.yaw                = -90.f;
        mCam.pitch              = -28.f;
        mCam.blockMouse = [this] { return mOverlay.WantsCaptureMouse(); };
        mCam.BindInput(*mEventManager);

        if (mPlatform)
            mOverlay.Init(*mRenderer, *mWindow, GetMainServiceProvider());
        mOverlay.SetCullDumpExampleName("SkinnedFox");

        mEventManager->Subscribe<fra::KeyPressedEvent>(
            [this](const fra::KeyPressedEvent& event) {
                onKeyPressed(event.key);
            });

        mRenderer->ClearProjections();

        mSkinned =
            mMeshPool->CreateSkinnedModelFromFile("./Resources/Models/Fox.glb");
        if (mSkinned.submeshes.empty() || mSkinned.skeleton.JointCount() == 0)
        {
            std::cerr << "Failed to load Fox.glb as a skinned model\n";
            return;
        }

        const auto* idle =
            FreyaExamples::FindClipContaining(mSkinned, "Survey");
        const auto* walk = FreyaExamples::FindClipContaining(mSkinned, "Walk");
        const auto* run  = FreyaExamples::FindClipContaining(mSkinned, "Run");
        if (!idle)
            idle = mSkinned.clips.empty() ? nullptr : &mSkinned.clips[0];
        if (!walk)
            walk = idle;
        if (!run)
            run = walk;

        if (!(idle && walk && run))
        {
            std::cerr << "Fox.glb has no animation clips\n";
            return;
        }

        // Author footsteps when the asset has no markers (Fox.glb).
        for (auto& clip : mSkinned.clips)
        {
            if (clip.name.find("Walk") != std::string::npos ||
                clip.name.find("Run") != std::string::npos)
                fra::EnsureDefaultFootstepEvents(clip);
        }

        // Re-resolve pointers after mutating clips vector is safe — clips
        // storage is stable; refresh in case Ensure ran on those entries.
        idle = FreyaExamples::FindClipContaining(mSkinned, "Survey");
        walk = FreyaExamples::FindClipContaining(mSkinned, "Walk");
        run  = FreyaExamples::FindClipContaining(mSkinned, "Run");
        if (!idle)
            idle = mSkinned.clips.empty() ? nullptr : &mSkinned.clips[0];
        if (!walk)
            walk = idle;
        if (!run)
            run = walk;

        const float bakeHz = std::max(1.f, mWindowOptions->animBakeHz);
        mBakeIdle          = fra::BakeClip(mSkinned.skeleton, *idle, bakeHz);
        mBakeWalk          = fra::BakeClip(mSkinned.skeleton, *walk, bakeHz);
        mBakeRun           = fra::BakeClip(mSkinned.skeleton, *run, bakeHz);
        std::cout << "Baked clips @" << bakeHz << "Hz: idle frames="
                  << mBakeIdle.frameCount << " walk=" << mBakeWalk.frameCount
                  << " run=" << mBakeRun.frameCount << '\n';

        mClipIdle = idle;
        mClipWalk = walk;
        mClipRun  = run;

        mUpperClip = idle;
        mUpperMask = makeUpperBodyMask(mSkinned.skeleton);
        mRestPose  = fra::RestLocalPose(mSkinned.skeleton);
        buildStreamCatalog();

        uploadGpuAnimAssets();
        selfTestStreamRing();
        fra::Advanced(*mRenderer).GpuAnimation().SetCopyPrevBones(false);

        mHeadJoint       = findJointAny(mSkinned.skeleton, { "Head", "head" });
        const auto thigh = findJointAny(
            mSkinned.skeleton, { "LeftLeg01", "LeftUpLeg", "LeftUpperLeg" });
        const auto shin = findJointAny(
            mSkinned.skeleton, { "LeftLeg02", "LeftLowerLeg", "LeftShin" });
        const auto foot = findJointAny(
            mSkinned.skeleton, { "LeftFoot01", "LeftFoot", "Foot_L" });

        mIkReady = false;
        if (thigh >= 0 && shin >= 0 && foot >= 0 && thigh != shin &&
            shin != foot)
        {
            mLegChain.root = static_cast<std::uint32_t>(thigh);
            mLegChain.mid  = static_cast<std::uint32_t>(shin);
            mLegChain.tip  = static_cast<std::uint32_t>(foot);
            mIkReady       = true;
        }

        bindGpuAnimRig();

        std::cout << "Rig joints: head=" << mHeadJoint
                  << " leg=" << mLegChain.root << "/" << mLegChain.mid << "/"
                  << mLegChain.tip << (mIkReady ? " (IK ok)" : " (IK off)")
                  << '\n';

        const auto     jointCount = mSkinned.skeleton.JointCount();
        constexpr auto foxCount   = kFoxGridX * kFoxGridZ;
        const float    originX =
            -0.5f * static_cast<float>(kFoxGridX - 1) * kFoxSpacing;
        const float originZ =
            -0.5f * static_cast<float>(kFoxGridZ - 1) * kFoxSpacing;

        const float   lodMinHz      = fra::AnimLodMinHz(*mWindowOptions);
        const float   lodStaggerT   = 1.f / std::max(lodMinHz, 1.f);
        std::uint32_t upperCount    = 0;
        std::uint32_t additiveCount = 0;
        std::uint32_t lookCount     = 0;
        std::uint32_t ikCount       = 0;
        std::uint32_t rootCount     = 0;
        mFoxes.reserve(foxCount);
        for (std::uint32_t z = 0; z < kFoxGridZ; ++z)
        {
            for (std::uint32_t x = 0; x < kFoxGridX; ++x)
            {
                const std::uint32_t i = z * kFoxGridX + x;
                FoxActor            fox;
                fox.speed      = speedPreset(i);
                fox.boneOffset = i * jointCount;
                fox.lodAccum =
                    (static_cast<float>(i % 64u) / 64.f) * lodStaggerT;
                fox.useUpperLayer    = (i % 8u) == 0u || (i % 8u) == 4u;
                fox.useAdditiveLayer = (i % 8u) == 2u || (i % 8u) == 4u;
                fox.useLookAt        = mHeadJoint >= 0 && i == 0u;
                fox.useIk            = mIkReady && i == 0u;
                fox.useRootMotion    = fox.speed >= 1.5f;
                if (fox.useUpperLayer)
                    ++upperCount;
                if (fox.useAdditiveLayer)
                    ++additiveCount;
                if (fox.useLookAt)
                    ++lookCount;
                if (fox.useIk)
                    ++ikCount;
                if (fox.useRootMotion)
                    ++rootCount;

                fox.model = fra::Scale(
                    fra::Translate(
                        fra::Mat4(1.f),
                        fra::Vec3(
                            originX + static_cast<float>(x) * kFoxSpacing,
                            0.02f,
                            originZ + static_cast<float>(z) * kFoxSpacing)),
                    fra::Vec3(kFoxScale));

                fox.graph =
                    fra::AnimGraphBuilder()
                        .SetSkeleton(&mSkinned.skeleton)
                        .ParamFloat("Strafe", 0.f, -1.f, 1.f)
                        .ParamFloat("Speed", fox.speed, 0.f, 2.f)
                        .Blend2DState("Loco", "Strafe", "Speed")
                        .AddBlend2DSample(0.f, 0.f, *idle, true, 1.f,
                                          &mBakeIdle)
                        .AddBlend2DSample(-1.f, 1.f, *walk, true, 1.f,
                                          &mBakeWalk)
                        .AddBlend2DSample(1.f, 1.f, *walk, true, 1.f,
                                          &mBakeWalk)
                        .AddBlend2DSample(0.f, 2.f, *run, true, kRunPlayback,
                                          &mBakeRun)
                        .Layer("Upper", *idle)
                        .LayerMasked(&mUpperMask, 0.85f)
                        .LayerBake(&mBakeIdle)
                        .Layer("AddIdle", *idle)
                        .LayerAdditive(0.55f, &mUpperMask)
                        .LayerBake(&mBakeIdle)
                        .Entry("Loco")
                        .Build();

                syncFoxLayers(fox);
                (void) fox.graph.Evaluate(0.17f * static_cast<float>(i % 17));
                mFoxes.push_back(std::move(fox));
            }
        }

        std::cout << "Anim stack — " << foxCount << " foxes | Blend2D bake@"
                  << mWindowOptions->animBakeHz << "Hz | upper=" << upperCount
                  << " additive=" << additiveCount << " look=" << lookCount
                  << " ik=" << ikCount << " rootDrive=" << rootCount << '\n'
                  << "  1/2/3/Up/Down=Speed  Q/E=Strafe  F1=help  F2..F12\n";
        printFeatureHelp();
        printFeatureStatus();

        mGroundMesh = FreyaExamples::CreateGroundPlane(
            *mMeshPool, 0.5f, fra::Vec3(1.f, 1.f, 1.f), false);
        mGroundMaterial =
            GetMainServiceProvider()
                ->GetService<fra::MaterialBuilder>()
                ->SetAlbedoFactor({ 0.35f, 0.38f, 0.32f, 1.f })
                .SetRoughnessFactor(0.9f)
                .Build();

        auto key = fra::MakeDirectionalLight(fra::Vec3(-0.35f, -1.0f, -0.25f),
                                             fra::Vec3(1.0f, 0.97f, 0.92f),
                                             1.2f);
        fra::SetFlag(key.flags, fra::LightFlags::CastShadows, true);
        mLightService->AddLight(key);

        mCam.cameraPos = { 0.f, 28.f, 55.f };
        mCam.pitch     = -28.f;

        rebuildScene();
    }

    void Update() override
    {
        if (mCapture.Tick(*mRenderer))
        {
            mWindow->Close();
            return;
        }
        mOverlay.MarkUpdateStart();
        mOverlay.BeginFrame();

        const float dt =
            mCapture.Active() ? 1.f / 60.f : mWindow->GetDeltaTime();
        mAnimClock += dt;
        syncStrafeFromKeys();
        mCam.Update(dt);

        using Clock     = std::chrono::steady_clock;
        using SecondsF  = std::chrono::duration<double>;
        const auto tUp0 = Clock::now();

        mRenderer->BeginFrame();

        // N+1 GPU anim timing + joint extracts from last Dispatch.
        fra::GpuAnimTimingSample gpuTiming {};
        const bool               gpuTimingOk =
            fra::Advanced(*mRenderer).GpuAnimation().PollTiming(gpuTiming);
        if (mGpuAnimMode == GpuAnimMode::Crowd)
        {
            fra::GpuJointExtractSample samples[4] {};
            std::uint32_t              n = 0;
            if (fra::Advanced(*mRenderer)
                    .GpuAnimation()
                    .PollJointExtract(samples, &n) &&
                n > 0)
            {
                mGpuExtractHeadSkin = samples[0].skinMatrix;
                mGpuExtractReady    = true;
            }
        }

        const auto             jointCount = mSkinned.skeleton.JointCount();
        std::vector<fra::Mat4> allBones;
        const bool             gpuCrowd = mGpuAnimMode == GpuAnimMode::Crowd;
        const bool             gpuFox0  = mGpuAnimMode == GpuAnimMode::Fox0;
        if (!gpuCrowd)
            allBones.reserve(mFoxes.size() * jointCount);
        std::vector<fra::GpuAnimInstance> gpuInstances;
        if (gpuCrowd || gpuFox0)
            gpuInstances.reserve(gpuCrowd ? mFoxes.size() : 1);
        std::vector<fra::FiredAnimationEvent> events;
        events.reserve(8);
        auto&         debugDraw   = mRenderer->GetDebugDraw();
        const bool    drawDebug   = mRenderer->IsDebugDrawEnabled();
        std::uint32_t foxIndex    = 0;
        std::uint32_t animUpdates = 0;
        std::uint32_t lodHist[4]  = {};
        double        msAdv       = 0.0;
        double        msEval      = 0.0;
        double        msPack      = 0.0;
        double        msSkin      = 0.0;
        for (auto& fox : mFoxes)
        {
            const fra::Vec3 foxPos(fox.model[3]);
            fra::UpdateAnimLodTier(*mWindowOptions, fox.lodTier,
                                   fra::Length(foxPos - mCam.cameraPos));
            const auto tier = std::min<std::uint8_t>(fox.lodTier, 3);
            ++lodHist[tier];
            const float hz  = fra::AnimLodHz(*mWindowOptions, fox.lodTier);
            const bool  due = fra::ConsumeAnimLodTick(fox.lodAccum, dt, hz);
            const bool  forceGpuSeed = gpuCrowd && !mGpuCrowdSeeded;
            const bool  mustEval =
                due || forceGpuSeed ||
                (!gpuCrowd && fox.skinCache.size() != jointCount) ||
                (gpuFox0 && &fox == &mFoxes[0]);

            // Crowd: Advance at the same wall-clock LOD Hz as GPU skin
            // (pendingDt accumulates between ticks). Playback rate stays
            // correct; clip events fire in bursts at lod rate for far foxes.
            fox.pendingDt += dt;

            if (mEnableRootMotion && fox.useRootMotion)
            {
                fox.model = fra::DrivePlanarLocomotion(
                    fox.model, locoMetersPerSec(fox.speed), dt);
            }

            if (!mustEval)
            {
                if (!gpuCrowd)
                    allBones.insert(allBones.end(), fox.skinCache.begin(),
                                    fox.skinCache.end());
                ++foxIndex;
                continue;
            }

            ++animUpdates;
            const float stepDt = fox.pendingDt > 0.f ? fox.pendingDt : dt;
            fox.pendingDt      = 0.f;
            const bool isFox0  = gpuFox0 && &fox == &mFoxes[0];

            events.clear();
            syncFoxLayers(fox);
            if (mEnableAnimGraph && (gpuCrowd || isFox0))
            {
                // Crowd LOD tick / Fox0 golden: Advance then pack or sample.
                const auto t0 = Clock::now();
                fox.graph.Advance(stepDt, mEnableEvents ? &events : nullptr);
                msAdv += SecondsF(Clock::now() - t0).count() * 1000.0;
                if (mEnableEvents)
                {
                    mEventRing.PushAll(events);
                    for (const auto& e : events)
                    {
                        if (e.name.rfind("Footstep", 0) == 0)
                        {
                            ++fox.footsteps;
                            ++mFootstepTotal;
                        }
                    }
                }
            }

            fra::LocalPose local;
            if (gpuCrowd)
            {
                const auto           t0 = Clock::now();
                fra::GpuAnimInstance inst =
                    makeGpuAnimInstance(fox, jointCount);
                gpuInstances.push_back(inst);
                msPack += SecondsF(Clock::now() - t0).count() * 1000.0;

                if (drawDebug && foxIndex < 12u)
                {
                    const auto t1 = Clock::now();
                    local         = fox.graph.SampleCurrent();
                    msEval += SecondsF(Clock::now() - t1).count() * 1000.0;
                    debugDraw.DrawSkeleton(mSkinned.skeleton, local, fox.model,
                                           { 0.2f, 0.95f, 0.45f, 0.9f });
                }
                ++foxIndex;
                continue;
            }

            if (mEnableAnimGraph)
            {
                const auto t0 = Clock::now();
                if (isFox0)
                    local = fox.graph.SampleCurrent();
                else
                    local = fox.graph.Evaluate(
                        stepDt, mEnableEvents ? &events : nullptr);
                msEval += SecondsF(Clock::now() - t0).count() * 1000.0;
            }
            else
                local = fra::RestLocalPose(mSkinned.skeleton);

            if (mEnableEvents && !isFox0)
            {
                mEventRing.PushAll(events);
                for (const auto& e : events)
                {
                    if (e.name.rfind("Footstep", 0) == 0)
                    {
                        ++fox.footsteps;
                        ++mFootstepTotal;
                    }
                }
            }

            if (mEnableRootMotion && fox.useRootMotion)
                fra::CancelRootTranslationXZ(mSkinned.skeleton, local);

            const bool doLook =
                mEnableLookAt && fox.useLookAt && mHeadJoint >= 0;
            if (doLook)
            {
                (void) fra::ApplyLookAt(
                    mSkinned.skeleton, local, fox.model,
                    static_cast<std::uint32_t>(mHeadJoint), mCam.cameraPos,
                    0.75f, 1.2f, 0.8f, kLookLocalForward);
            }

            fra::Vec3  ikTarget {};
            fra::Vec3  ikPole {};
            const bool doIk = mEnableIk && fox.useIk && mIkReady;
            if (doIk)
            {
                const fra::Vec3 pos(fox.model[3]);
                const fra::Vec3 fwd = fra::Normalize(
                    fra::Mat3(fox.model) * fra::Vec3(0.f, 0.f, -1.f));
                const float bob =
                    0.12f *
                    std::sin(mAnimClock * 3.f +
                             static_cast<float>(fox.boneOffset) * 0.01f);
                ikTarget = pos + fwd * 0.55f + fra::Vec3(0.f, 0.15f + bob, 0.f);
                ikPole   = pos + fra::Vec3(0.25f, 0.4f, 0.f);
                (void) fra::SolveTwoBoneIK(mSkinned.skeleton, local, fox.model,
                                           mLegChain, ikTarget, ikPole, 0.85f);
            }

            if (drawDebug && (doLook || doIk || foxIndex < 12u))
            {
                debugDraw.DrawSkeleton(mSkinned.skeleton, local, fox.model,
                                       { 0.2f, 0.95f, 0.45f, 0.9f });
                if (doLook)
                {
                    debugDraw.DrawLookRay(
                        mSkinned.skeleton, local, fox.model,
                        static_cast<std::uint32_t>(mHeadJoint), mCam.cameraPos,
                        { 0.3f, 0.85f, 1.f, 1.f });
                }
                if (doIk)
                {
                    debugDraw.DrawTwoBoneIk(
                        mSkinned.skeleton, local, fox.model, mLegChain.root,
                        mLegChain.mid, mLegChain.tip, ikTarget, ikPole,
                        { 1.f, 0.55f, 0.15f, 1.f }, { 1.f, 0.2f, 0.35f, 1.f });
                }
            }
            ++foxIndex;

            if (isFox0)
            {
                const auto t0 = Clock::now();
                gpuInstances.push_back(makeGpuAnimInstance(fox, jointCount));
                msPack += SecondsF(Clock::now() - t0).count() * 1000.0;
            }

            const auto tSkin0 = Clock::now();
            fox.skinCache = fra::PoseToSkinMatrices(mSkinned.skeleton, local);
            allBones.insert(allBones.end(), fox.skinCache.begin(),
                            fox.skinCache.end());
            msSkin += SecondsF(Clock::now() - tSkin0).count() * 1000.0;
            if (isFox0)
                mGpuFox0CpuSkin = fox.skinCache;
        }
        mProfAnimUpdates += animUpdates;

        mFootstepLogTimer += dt;
        if (mEnableEvents && mFootstepLogTimer >= 2.f)
        {
            mFootstepLogTimer = 0.f;
            std::cout << "Footsteps total=" << mFootstepTotal << '\n';
        }

        const auto tBone0 = Clock::now();
        if (!gpuCrowd)
        {
            if (allBones.empty())
            {
                allBones = fra::PoseToSkinMatrices(
                    mSkinned.skeleton, fra::RestLocalPose(mSkinned.skeleton));
            }
            mRenderer->UploadBoneMatrices(allBones);
        }
        const double msBoneUpload =
            SecondsF(Clock::now() - tBone0).count() * 1000.0;

        if (!gpuInstances.empty())
        {
            fra::Advanced(*mRenderer).GpuAnimation().SetCopyPrevBones(gpuCrowd);
            fra::Advanced(*mRenderer)
                .GpuAnimation()
                .UploadInstances(gpuInstances);
            fra::Advanced(*mRenderer).GpuAnimation().SetEnabled(true);
            if (gpuCrowd && gpuInstances.size() == mFoxes.size())
                mGpuCrowdSeeded = true;
        }
        else
        {
            fra::Advanced(*mRenderer).GpuAnimation().SetEnabled(false);
            fra::Advanced(*mRenderer).GpuAnimation().UploadInstances({});
        }

        mCam.Apply(*mRenderer);

        const auto tInst0 = Clock::now();
        syncSceneInstances(jointCount);
        mScene.Upload(*mRenderer);
        const double msInstances =
            SecondsF(Clock::now() - tInst0).count() * 1000.0;

        if (mOverlay.ShowCullAabbs())
            drawCullAabbs();

        const auto  tEnd0       = Clock::now();
        const auto  gpuFrameIdx = mRenderer->GetCurrentFrameIndex();
        const float cpuFrameMs  = dt * 1000.f;
        const float cpuUpdateMs = mOverlay.ElapsedUpdateMs();
        mOverlay.Draw(*mRenderer, *mWindowOptions, cpuFrameMs, cpuUpdateMs,
                      mLightService.get());
        mOverlay.EndFrame(*mRenderer);
        const double msEndFrame =
            SecondsF(Clock::now() - tEnd0).count() * 1000.0;
        const double msUpdate = SecondsF(Clock::now() - tUp0).count() * 1000.0;

        if (mGpuAnimGoldenOnce && mGpuAnimMode == GpuAnimMode::Fox0 &&
            !mFoxes.empty())
        {
            mGpuAnimGoldenOnce = false;
            runFox0GoldenStages(gpuFrameIdx);
        }

        ++mProfFrames;
        mProfAdvMs += msAdv;
        mProfEvalMs += msEval;
        mProfPackMs += msPack;
        mProfSkinMs += msSkin;
        mProfBoneMs += msBoneUpload;
        mProfInstMs += msInstances;
        mProfEndMs += msEndFrame;
        mProfUpdateMs += msUpdate;
        mProfGpuInstSum += static_cast<std::uint32_t>(gpuInstances.size());
        for (int i = 0; i < 4; ++i)
            mProfLodSum[i] += lodHist[i];
        if (gpuTimingOk && gpuTiming.valid)
        {
            mProfGpuCarryMs += static_cast<double>(gpuTiming.carryMs);
            mProfGpuBakeMs += static_cast<double>(gpuTiming.bakeMs);
            ++mProfGpuSamples;
        }
        mProfDtSum += dt;
        mProfReportTimer += dt;
        if (mProfReportTimer >= 1.f && mProfFrames > 0)
        {
            const double n = static_cast<double>(mProfFrames);
            const double fps =
                mProfDtSum > 0.0 ? static_cast<double>(mProfFrames) / mProfDtSum
                                 : 0.0;
            const double gpuInstAvg = mProfGpuInstSum / n;
            const double paletteMiB =
                (gpuInstAvg * static_cast<double>(jointCount) * 64.0 * 2.0) /
                (1024.0 * 1024.0);
            const bool quant = fra::HasFlag(
                mWindowOptions->animFlags, fra::AnimFlags::QuantizeJoints);
            std::cout << "anim_prof mode=" << gpuAnimModeName(mGpuAnimMode)
                      << " q=" << FreyaExamples::QualityName(mAnimationQuality)
                      << " quant=" << (quant ? 1 : 0) << " fps=" << fps
                      << " adv_ms=" << (mProfAdvMs / n) << " eval_ms="
                      << (mProfEvalMs / n) << " pack_ms=" << (mProfPackMs / n)
                      << " skin_ms=" << (mProfSkinMs / n) << " boneUp_ms="
                      << (mProfBoneMs / n) << " instUp_ms=" << (mProfInstMs / n)
                      << " end_ms=" << (mProfEndMs / n)
                      << " upd_ms=" << (mProfUpdateMs / n);
            if (mProfGpuSamples > 0)
            {
                const double g = static_cast<double>(mProfGpuSamples);
                std::cout << " gpu_carry_ms=" << (mProfGpuCarryMs / g)
                          << " gpu_bake_ms=" << (mProfGpuBakeMs / g);
            }
            else
            {
                std::cout << " gpu_carry_ms=n/a gpu_bake_ms=n/a";
            }
            std::cout << " gpu_inst=" << gpuInstAvg
                      << " lod=" << (mProfLodSum[0] / n) << '/'
                      << (mProfLodSum[1] / n) << '/' << (mProfLodSum[2] / n)
                      << '/' << (mProfLodSum[3] / n)
                      << " foxes=" << mFoxes.size() << " joints=" << jointCount
                      << " animTicks=" << (mProfAnimUpdates / n)
                      << " palette_MiB=" << paletteMiB << '\n';
            mProfReportTimer = 0.f;
            mProfFrames      = 0;
            mProfAdvMs = mProfEvalMs = mProfPackMs = mProfSkinMs = 0.0;
            mProfBoneMs = mProfInstMs = mProfEndMs = mProfUpdateMs = 0.0;
            mProfGpuCarryMs = mProfGpuBakeMs = 0.0;
            mProfDtSum                       = 0.0;
            mProfAnimUpdates                 = 0;
            mProfGpuInstSum                  = 0;
            mProfGpuSamples                  = 0;
            mProfLodSum[0] = mProfLodSum[1] = mProfLodSum[2] = mProfLodSum[3] =
                0;
        }
    }

  private:
    struct FoxActor
    {
        fra::AnimGraph         graph;
        fra::Mat4              model { 1.f };
        std::vector<fra::Mat4> skinCache;
        float                  speed            = 0.f;
        float                  pendingDt        = 0.f;
        float                  lodAccum         = 0.f;
        std::uint32_t          boneOffset       = 0;
        std::uint32_t          footsteps        = 0;
        std::uint8_t           lodTier          = 0;
        bool                   useUpperLayer    = false;
        bool                   useAdditiveLayer = false;
        bool                   useLookAt        = false;
        bool                   useIk            = false;
        bool                   useRootMotion    = false;
    };

    void setSpeed(const float speed)
    {
        mSpeed = std::clamp(speed, 0.f, 3.f);
        for (auto& fox : mFoxes)
        {
            fox.speed         = mSpeed;
            fox.useRootMotion = mSpeed >= 1.5f;
            fox.graph.SetFloat("Speed", mSpeed);
            fox.graph.SetFloat("Strafe", mStrafe);
        }
        std::cout << "Speed=" << mSpeed << " Strafe=" << mStrafe << " ("
                  << mFoxes.size() << " foxes)\n";
    }

    void syncStrafeFromKeys()
    {
        float s = 0.f;
        if (mCam.IsHeld(fra::KeyCode::Q))
            s -= 1.f;
        if (mCam.IsHeld(fra::KeyCode::E))
            s += 1.f;
        s = std::clamp(s, -1.f, 1.f);
        if (std::abs(s - mStrafe) < 1e-4f)
            return;
        mStrafe = s;
        for (auto& fox : mFoxes)
            fox.graph.SetFloat("Strafe", mStrafe);
    }

    static const char* onOff(const bool v) { return v ? "ON " : "off"; }

    static const char* gpuAnimModeName(const GpuAnimMode mode)
    {
        switch (mode)
        {
            case GpuAnimMode::Off:
                return "Off";
            case GpuAnimMode::Fox0:
                return "Fox0";
            case GpuAnimMode::Crowd:
                return "Crowd";
        }
        return "?";
    }

    void printFeatureHelp() const
    {
        std::cout
            << "Feature toggles:\n"
            << "  F1  help/status\n"
            << "  F2  cast shadows (foxes)\n"
            << "  F4  AnimGraph evaluate (off = rest pose)\n"
            << "  F5  upper BlendMasked layer\n"
            << "  F6  additive upper layer\n"
            << "  F7  look-at\n"
            << "  F8  two-bone IK\n"
            << "  F9  quantize GPU bake (float ↔ 16B; rebuild pass)\n"
            << "  F10 clip events / footstep log (CPU Advance; Crowd "
               "fires at animLodHz)\n"
            << "  F11 cycle AnimationQuality "
               "(Low/Med/High/Ultra/Off)\n"
            << "  F12 GPU anim: Off → Fox0 golden → Crowd\n"
            << "  R   root/locomotion drive\n"
            << "  T   stream next clip into GPU ring (LRU)\n"
            << "Loco Blend2D (Strafe×Speed) bake @"
            << mWindowOptions->animBakeHz
            << "Hz; Q/E strafe; LOD wall-clock Hz (F11)\n"
            << "GPU bake "
            << (fra::HasFlag(mWindowOptions->animFlags,
                             fra::AnimFlags::QuantizeJoints)
                    ? "quantized"
                    : "float")
            << "; anim_prof line every 1s (CPU split + GPU "
               "carry/bake timestamps)\n"
            << "F1: Freya Debug overlay (timing / quality / SSAO views / "
               "GPU Cull > Show cull AABBs)\n";
    }

    void printFeatureStatus() const
    {
        const auto& o   = *mWindowOptions;
        const bool  lod = fra::HasFlag(o.animFlags, fra::AnimFlags::Lod);
        const bool  quant =
            fra::HasFlag(o.animFlags, fra::AnimFlags::QuantizeJoints);
        std::cout << "Features  shadow=" << onOff(mEnableShadows)
                  << " debug=" << onOff(mRenderer->IsDebugDrawEnabled())
                  << " graph=" << onOff(mEnableAnimGraph)
                  << " mask=" << onOff(mEnableUpperMask) << " add="
                  << onOff(mEnableAdditive) << " look=" << onOff(mEnableLookAt)
                  << " ik=" << onOff(mEnableIk)
                  << " root=" << onOff(mEnableRootMotion)
                  << " events=" << onOff(mEnableEvents)
                  << " animQ=" << FreyaExamples::QualityName(mAnimationQuality)
                  << " lod=" << onOff(lod) << " quant=" << onOff(quant) << '\n'
                  << "  lodHz=" << o.animLodHz[0] << '/' << o.animLodHz[1]
                  << '/' << o.animLodHz[2] << '/' << o.animLodHz[3]
                  << " exitDist=" << o.animLodExitDist[0] << '/'
                  << o.animLodExitDist[1] << '/' << o.animLodExitDist[2]
                  << '\n';
        if (!mFoxes.empty())
        {
            fra::AnimGraphDebugSnapshot snap;
            mFoxes[0].graph.CaptureDebugSnapshot(snap);
            std::cout << "  fox0 graph state=" << snap.currentState;
            if (snap.blending)
                std::cout << " -> " << snap.nextState
                          << " blend=" << snap.blendAlpha;
            std::cout << " t=" << snap.currentTime;
            if (snap.loco.valid)
                std::cout << " loco=[" << snap.loco.clipA << " " << snap.loco.wA
                          << "|" << snap.loco.clipB << " " << snap.loco.wB;
            if (snap.loco.valid && snap.loco.wC > 1e-4f)
                std::cout << "|" << snap.loco.clipC << " " << snap.loco.wC;
            if (snap.loco.valid)
                std::cout << "]";
            std::cout << " params f=" << snap.floats.size()
                      << " b=" << snap.bools.size()
                      << " layers=" << snap.layers.size() << '\n';
            for (const auto& p : snap.floats)
            {
                std::cout << "    " << p.name << "=" << p.value;
                if (p.hasRange)
                    std::cout << " [" << p.minValue << "," << p.maxValue << "]";
                std::cout << '\n';
            }
            fra::GpuAnimDebugSnapshot gs;
            fra::Advanced(*mRenderer).GpuAnimation().CaptureDebugSnapshot(gs);
            std::cout << "  gpuAnim en=" << onOff(gs.enabled)
                      << " quant=" << onOff(gs.quantizedJoints)
                      << " inst=" << gs.instanceCount
                      << " clips=" << gs.residentClips << "/" << gs.maxClips
                      << " pool=" << gs.sampleUsed << "/" << gs.sampleCapacity
                      << " evictions=" << gs.cache.evictions << '\n';
            const auto skel = fra::CaptureSkeletonDebug(mSkinned.skeleton);
            std::cout << "  skeleton joints=" << skel.JointCount()
                      << " eventRing=" << mEventRing.Size() << "/"
                      << mEventRing.Capacity() << '\n';
        }
    }

    void setAnimationQuality(const fra::AnimationQuality quality)
    {
        mAnimationQuality = quality;
        fra::ApplyAnimationQuality(*mWindowOptions, quality);
        const float staggerT =
            1.f / std::max(fra::AnimLodMinHz(*mWindowOptions), 1.f);
        for (std::uint32_t i = 0; i < mFoxes.size(); ++i)
            mFoxes[i].lodAccum =
                (static_cast<float>(i % 64u) / 64.f) * staggerT;
        std::cout << "AnimationQuality " << FreyaExamples::QualityName(quality)
                  << '\n';
        printFeatureStatus();
    }

    void cycleAnimationQuality()
    {
        setAnimationQuality(FreyaExamples::CycleQuality(mAnimationQuality));
    }

    void toggle(bool& flag, const char* name)
    {
        flag = !flag;
        std::cout << name << ' ' << (flag ? "ON" : "OFF") << '\n';
        printFeatureStatus();
    }

    void onKeyPressed(const fra::KeyCode key)
    {
        switch (key)
        {
            case fra::KeyCode::Num1:
                setSpeed(0.f);
                break;
            case fra::KeyCode::Num2:
                setSpeed(1.f);
                break;
            case fra::KeyCode::Num3:
                setSpeed(2.f);
                break;
            case fra::KeyCode::Up:
                setSpeed(mSpeed + 0.25f);
                break;
            case fra::KeyCode::Down:
                setSpeed(mSpeed - 0.25f);
                break;
            case fra::KeyCode::F1:
                printFeatureHelp();
                printFeatureStatus();
                break;
            case fra::KeyCode::F2:
                toggle(mEnableShadows, "Shadows");
                break;
            case fra::KeyCode::F4:
                toggle(mEnableAnimGraph, "AnimGraph");
                break;
            case fra::KeyCode::F5:
                toggle(mEnableUpperMask, "UpperMask");
                break;
            case fra::KeyCode::F6:
                toggle(mEnableAdditive, "Additive");
                break;
            case fra::KeyCode::F7:
                toggle(mEnableLookAt, "LookAt");
                break;
            case fra::KeyCode::F8:
                toggle(mEnableIk, "IK");
                break;
            case fra::KeyCode::F9:
                toggleQuantizeGpuAnim();
                break;
            case fra::KeyCode::F10:
                toggle(mEnableEvents, "Events");
                break;
            case fra::KeyCode::F11:
                cycleAnimationQuality();
                break;
            case fra::KeyCode::F12:
                cycleGpuAnimMode();
                break;
            case fra::KeyCode::R:
                toggle(mEnableRootMotion, "RootMotion");
                break;
            case fra::KeyCode::T:
                streamNextCatalogClip();
                break;
            default:
                break;
        }
    }

    fra::Ref<fra::MeshPool>      mMeshPool;
    fra::Ref<fra::TexturePool>   mTexturePool;
    fra::Ref<fra::MaterialPool>  mMaterialPool;
    fra::Ref<fra::LightService>  mLightService;
    fra::Ref<fra::WindowOptions> mWindowOptions;

    fra::SkinnedModel         mSkinned;
    fra::BakedClip            mBakeIdle;
    fra::BakedClip            mBakeWalk;
    fra::BakedClip            mBakeRun;
    const fra::AnimationClip* mClipIdle = nullptr;
    const fra::AnimationClip* mClipWalk = nullptr;
    const fra::AnimationClip* mClipRun  = nullptr;
    std::vector<FoxActor>     mFoxes;
    const fra::AnimationClip* mUpperClip = nullptr;
    fra::BoneMask             mUpperMask;
    fra::LocalPose            mRestPose;
    fra::TwoBoneChain         mLegChain {};

    struct StreamClipEntry
    {
        std::string    label;
        std::uint64_t  key = 0;
        fra::BakedClip bake;
    };

    std::vector<StreamClipEntry> mStreamCatalog;
    std::size_t                  mStreamCatalogIndex = 0;
    std::uint32_t                mStreamedUpperSlot  = 0xffffffffu;
    std::int32_t                 mHeadJoint          = -1;
    bool                         mIkReady            = true;
    bool                         mEnableShadows      = true;
    bool                         mEnableAnimGraph    = true;
    bool                         mEnableUpperMask    = true;
    bool                         mEnableAdditive     = true;
    bool                         mEnableLookAt       = true;
    bool                         mEnableIk           = true;
    bool                         mEnableRootMotion   = true;
    bool                         mEnableEvents       = true;
    fra::AnimationQuality  mAnimationQuality  = fra::AnimationQuality::High;
    GpuAnimMode            mGpuAnimMode       = GpuAnimMode::Off;
    bool                   mGpuAnimGoldenOnce = false;
    bool                   mGpuCrowdSeeded    = false;
    bool                   mGpuExtractReady   = false;
    fra::Mat4              mGpuExtractHeadSkin { 1.f };
    std::vector<fra::Mat4> mGpuFox0CpuSkin;

    struct GoldenFeatures
    {
        bool mask          = false;
        bool look          = false;
        bool ik            = false;
        bool lookSkipClamp = false;
    };

    // Effective clip header slots (WindowOptions::gpuAnimClipCapacity).
    std::uint32_t gpuClipCapacity()
    {
        return fra::Advanced(*mRenderer).GpuAnimation().GetClipCapacity();
    }

    // Cumulative LRU evictions from the GPU anim cache counters.
    std::uint64_t gpuAnimEvictions()
    {
        fra::GpuAnimDebugSnapshot snap;
        fra::Advanced(*mRenderer).GpuAnimation().CaptureDebugSnapshot(snap);
        return snap.cache.evictions;
    }

    void uploadGpuAnimAssets()
    {
        fra::Advanced(*mRenderer)
            .GpuAnimation()
            .UploadSkeleton(fra::PackSkeleton(mSkinned.skeleton));
        fra::Advanced(*mRenderer).GpuAnimation().ResetClipCache();

        const auto uploadPinned = [&](const std::uint32_t       slot,
                                      const fra::AnimationClip* clip,
                                      const fra::BakedClip&     bake) {
            if (!clip)
                return;
            const auto key = fra::GpuClipKey(clip->name);
            if (!fra::Advanced(*mRenderer)
                     .GpuAnimation()
                     .UploadClipSlot(slot, key, bake))
            {
                std::cout << "GPU clip slot " << slot << " (" << clip->name
                          << ") upload failed\n";
                return;
            }
            fra::Advanced(*mRenderer).GpuAnimation().PinClipSlot(slot, true);
        };
        uploadPinned(0, mClipIdle, mBakeIdle);
        uploadPinned(1, mClipWalk, mBakeWalk);
        uploadPinned(2, mClipRun, mBakeRun);

        const auto jc = mSkinned.skeleton.JointCount();
        fra::Advanced(*mRenderer)
            .GpuAnimation()
            .UploadBoneMask(fra::PackBoneMask(mUpperMask, jc));
        if (fra::HasFlag(mWindowOptions->animFlags,
                         fra::AnimFlags::QuantizeJoints))
            fra::Advanced(*mRenderer)
                .GpuAnimation()
                .UploadRestJoints(fra::PackRestJointsQuant(mRestPose, jc));
        else
            fra::Advanced(*mRenderer)
                .GpuAnimation()
                .UploadRestJoints(fra::PackRestJointsFloat(mRestPose, jc));
        std::cout
            << "GPU anim bake+mask+rest uploaded ("
            << (fra::HasFlag(mWindowOptions->animFlags,
                             fra::AnimFlags::QuantizeJoints)
                    ? "quantized 16B"
                    : "float 48B")
            << ") pinned=3 resident="
            << fra::Advanced(*mRenderer).GpuAnimation().GetResidentClipCount()
            << " clipSlots=" << gpuClipCapacity() << " sampleCapacity="
            << fra::Advanced(*mRenderer).GpuAnimation().GetBakeSampleCapacity()
            << '\n';
    }

    void buildStreamCatalog()
    {
        mStreamCatalog.clear();
        mStreamCatalogIndex = 0;
        const float bakeHz  = std::max(1.f, mWindowOptions->animBakeHz);
        const float loHz    = std::max(1.f, bakeHz * 0.5f);

        auto add = [&](const fra::AnimationClip* clip, const float hz,
                       const char* tag) {
            if (!clip)
                return;
            StreamClipEntry e;
            e.label =
                std::string(clip->name) + "@" + std::to_string(int(hz)) + tag;
            e.key  = fra::GpuClipKey(e.label);
            e.bake = fra::BakeClip(mSkinned.skeleton, *clip, hz);
            // Skip loco pins' exact bakeHz copies so T cycles extras / Lo.
            if (e.bake.frameCount > 0 && e.bake.jointCount > 0)
                mStreamCatalog.push_back(std::move(e));
        };

        for (const auto& clip : mSkinned.clips)
        {
            add(&clip, bakeHz, "");
            add(&clip, loHz, "_Lo");
        }
        // Pad with unique keys (same pose data) so cycling T past free slots
        // exercises LRU eviction of unpinned residents.
        const auto padTarget = gpuClipCapacity() + 4u;
        while (mStreamCatalog.size() < padTarget)
        {
            StreamClipEntry e;
            e.label = "Pad_" + std::to_string(mStreamCatalog.size());
            e.key   = fra::GpuClipKey(e.label);
            e.bake  = mBakeIdle;
            mStreamCatalog.push_back(std::move(e));
        }
        std::cout << "GPU stream catalog entries=" << mStreamCatalog.size()
                  << '\n';
        for (std::size_t i = 0; i < mStreamCatalog.size() && i < 12; ++i)
            std::cout << "  stream " << mStreamCatalog[i].label << " frames="
                      << mStreamCatalog[i].bake.frameCount << '\n';
        if (mStreamCatalog.size() > 12)
            std::cout << "  ... +" << (mStreamCatalog.size() - 12) << " more\n";
    }

    void streamNextCatalogClip()
    {
        if (mStreamCatalog.empty())
        {
            std::cout << "Stream: no catalog\n";
            return;
        }
        const auto& e =
            mStreamCatalog[mStreamCatalogIndex % mStreamCatalog.size()];
        ++mStreamCatalogIndex;

        const auto before =
            fra::Advanced(*mRenderer).GpuAnimation().FindClipSlot(e.key);
        const auto evictionsBefore = gpuAnimEvictions();
        const auto slot            = fra::Advanced(*mRenderer)
                                         .GpuAnimation()
                                         .EnsureClipResident(e.key, e.bake);
        if (slot == 0xffffffffu)
        {
            std::cout << "Stream FAIL " << e.label
                      << " (cache full: pinned, leased by frames, or staging)"
                         "\n";
            return;
        }
        mStreamedUpperSlot = slot;
        const bool hit     = before == slot;
        const bool evicted = gpuAnimEvictions() > evictionsBefore;
        std::cout
            << "Stream " << e.label << " -> slot=" << slot
            << (hit ? " (hit)" : " (miss/upload)")
            << (evicted ? " [LRU evict]" : "") << " resident="
            << fra::Advanced(*mRenderer).GpuAnimation().GetResidentClipCount()
            << "/" << gpuClipCapacity() << '\n';
    }

    void selfTestStreamRing()
    {
        std::uint32_t uploads = 0, hits = 0, fails = 0, evicts = 0;
        for (const auto& e : mStreamCatalog)
        {
            const auto before =
                fra::Advanced(*mRenderer).GpuAnimation().FindClipSlot(e.key);
            const auto evictionsBefore = gpuAnimEvictions();
            const auto slot            = fra::Advanced(*mRenderer)
                                             .GpuAnimation()
                                             .EnsureClipResident(e.key, e.bake);
            if (slot == 0xffffffffu)
            {
                ++fails;
                continue;
            }
            if (before == slot)
                ++hits;
            else
                ++uploads;
            evicts += static_cast<std::uint32_t>(
                gpuAnimEvictions() - evictionsBefore);
            mStreamedUpperSlot = slot;
        }
        std::cout
            << "Stream self-test uploads=" << uploads << " hits=" << hits
            << " evicts=" << evicts << " fails=" << fails << " resident="
            << fra::Advanced(*mRenderer).GpuAnimation().GetResidentClipCount()
            << "/" << gpuClipCapacity() << '\n';
    }

    void bindGpuAnimRig()
    {
        const auto root = fra::FindRootJoint(mSkinned.skeleton);
        fra::Advanced(*mRenderer)
            .GpuAnimation()
            .SetRigIndices(
                mHeadJoint >= 0 ? static_cast<std::uint32_t>(mHeadJoint)
                                : 0xffffffffu,
                mLegChain.root, mLegChain.mid, mLegChain.tip,
                root >= 0 ? static_cast<std::uint32_t>(root) : 0xffffffffu,
                kLookLocalForward);
        std::cout << "GPU anim rig indices head=" << mHeadJoint
                  << " ik=" << mLegChain.root << "/" << mLegChain.mid << "/"
                  << mLegChain.tip << " lookFwd=+X\n";
    }

    void toggleQuantizeGpuAnim()
    {
        fra::SetFlag(mWindowOptions->animFlags, fra::AnimFlags::QuantizeJoints,
                     !fra::HasFlag(mWindowOptions->animFlags,
                                   fra::AnimFlags::QuantizeJoints));
        mStreamedUpperSlot  = 0xffffffffu;
        const bool wasCrowd = mGpuAnimMode == GpuAnimMode::Crowd;
        const bool wasFox0  = mGpuAnimMode == GpuAnimMode::Fox0;
        fra::Advanced(*mRenderer).GpuAnimation().RebuildPass();
        uploadGpuAnimAssets();
        bindGpuAnimRig();
        fra::Advanced(*mRenderer).GpuAnimation().SetCopyPrevBones(false);
        if (wasCrowd || wasFox0)
            fra::Advanced(*mRenderer).GpuAnimation().SetEnabled(true);
        if (wasCrowd)
        {
            fra::GpuJointExtractRequest req;
            req.boneOffset = 0;
            req.jointIndex =
                mHeadJoint >= 0 ? static_cast<std::uint32_t>(mHeadJoint) : 0u;
            fra::Advanced(*mRenderer)
                .GpuAnimation()
                .SetJointExtract({ &req, 1 });
            mGpuExtractReady = false;
        }
        if (wasFox0)
            mGpuAnimGoldenOnce = true;
        std::cout << "QuantizeGpuAnimJoints "
                  << (fra::HasFlag(mWindowOptions->animFlags,
                                   fra::AnimFlags::QuantizeJoints)
                          ? "ON"
                          : "OFF")
                  << " (pass rebuilt)\n";
        printFeatureStatus();
    }

    void runFox0GoldenStages(const std::uint32_t frameIndex)
    {
        auto&          fox        = mFoxes[0];
        const auto     jointCount = mSkinned.skeleton.JointCount();
        const char*    names[]    = { "loco",          "+mask", "+look",
                                      "+look_noclamp", "+ik",   "full" };
        GoldenFeatures stages[]   = {
            { false, false, false, false }, { true, false, false, false },
            { false, true, false, false },  { false, true, false, true },
            { false, false, true, false },  { true, true, true, false },
        };

        std::cout << "GPU golden fox0 stages (same graph sample):\n";
        for (std::size_t s = 0; s < 6; ++s)
        {
            const auto& feat = stages[s];
            fox.graph.SetLayerEnabled("Upper", feat.mask);
            fox.graph.SetLayerEnabled("AddIdle", false);
            const auto cpuLocal = buildCpuPoseForGolden(fox, feat);
            const auto cpuSkin =
                fra::PoseToSkinMatrices(mSkinned.skeleton, cpuLocal);
            const auto inst = makeGpuAnimInstance(fox, jointCount, feat);
            if (!fra::Advanced(*mRenderer)
                     .GpuAnimation()
                     .DispatchImmediate(
                         std::span<const fra::GpuAnimInstance>(&inst, 1),
                         frameIndex))
            {
                std::cout << "  " << names[s] << ": dispatch failed\n";
                continue;
            }
            std::vector<fra::Mat4> gpuBones(jointCount);
            if (!fra::Advanced(*mRenderer)
                     .GpuAnimation()
                     .ReadbackBones(frameIndex, fox.boneOffset, gpuBones))
            {
                std::cout << "  " << names[s] << ": readback failed\n";
                continue;
            }
            float      maxAbs = 0.f;
            const auto n      = std::min(
                jointCount, static_cast<std::uint32_t>(cpuSkin.size()));
            for (std::uint32_t i = 0; i < n; ++i)
            {
                const auto d = gpuBones[i] - cpuSkin[i];
                for (int c = 0; c < 4; ++c)
                    for (int r = 0; r < 4; ++r)
                        maxAbs = std::max(maxAbs, std::abs(d[c][r]));
            }
            std::cout << "  " << names[s] << " maxAbsDiff=" << maxAbs << '\n';
        }
        syncFoxLayers(fox);
    }

    [[nodiscard]] fra::LocalPose buildCpuPoseForGolden(
        const FoxActor& fox, const GoldenFeatures& feat) const
    {
        // Layers come from graph (SetLayerEnabled before call).
        fra::LocalPose local = fox.graph.SampleCurrent();
        if (mEnableRootMotion && fox.useRootMotion)
            fra::CancelRootTranslationXZ(mSkinned.skeleton, local);
        if (feat.look && mHeadJoint >= 0)
        {
            const float yaw   = feat.lookSkipClamp ? -1.f : 1.2f;
            const float pitch = feat.lookSkipClamp ? -1.f : 0.8f;
            (void) fra::ApplyLookAt(
                mSkinned.skeleton, local, fox.model,
                static_cast<std::uint32_t>(mHeadJoint), mCam.cameraPos, 0.75f,
                yaw, pitch, kLookLocalForward);
        }
        if (feat.ik && mIkReady)
        {
            const fra::Vec3 pos(fox.model[3]);
            const fra::Vec3 fwd = fra::Normalize(
                fra::Mat3(fox.model) * fra::Vec3(0.f, 0.f, -1.f));
            const float bob =
                0.12f * std::sin(mAnimClock * 3.f +
                                 static_cast<float>(fox.boneOffset) * 0.01f);
            const fra::Vec3 ikTarget =
                pos + fwd * 0.55f + fra::Vec3(0.f, 0.15f + bob, 0.f);
            const fra::Vec3 ikPole = pos + fra::Vec3(0.25f, 0.4f, 0.f);
            (void) fra::SolveTwoBoneIK(mSkinned.skeleton, local, fox.model,
                                       mLegChain, ikTarget, ikPole, 0.85f);
        }
        return local;
    }

    void cycleGpuAnimMode()
    {
        switch (mGpuAnimMode)
        {
            case GpuAnimMode::Off:
                mGpuAnimMode       = GpuAnimMode::Fox0;
                mGpuAnimGoldenOnce = true;
                if (!mFoxes.empty())
                {
                    auto& f            = mFoxes[0];
                    f.useUpperLayer    = true;
                    f.useAdditiveLayer = false;
                    f.useLookAt        = mHeadJoint >= 0;
                    f.useIk            = mIkReady;
                }
                std::cout << "GpuAnim Fox0 (+golden staged: loco/mask/look/IK/"
                             "full)\n";
                break;
            case GpuAnimMode::Fox0:
                mGpuAnimMode     = GpuAnimMode::Crowd;
                mGpuCrowdSeeded  = false;
                mGpuExtractReady = false;
                if (!mFoxes.empty() && mHeadJoint >= 0)
                {
                    const fra::GpuJointExtractRequest req {
                        .boneOffset = mFoxes[0].boneOffset,
                        .jointIndex = static_cast<std::uint32_t>(mHeadJoint),
                    };
                    fra::Advanced(*mRenderer)
                        .GpuAnimation()
                        .SetJointExtract({ &req, 1 });
                }
                std::cout << "GpuAnim Crowd (Advance+skin at animLodHz; "
                             "layers/look/IK on GPU; fox0 head extract N+1)\n";
                break;
            case GpuAnimMode::Crowd:
                mGpuAnimMode     = GpuAnimMode::Off;
                mGpuExtractReady = false;
                fra::Advanced(*mRenderer).GpuAnimation().SetJointExtract({});
                fra::Advanced(*mRenderer).GpuAnimation().SetEnabled(false);
                fra::Advanced(*mRenderer).GpuAnimation().UploadInstances({});
                std::cout << "GpuAnim OFF (CPU)\n";
                break;
        }
    }

    [[nodiscard]] fra::GpuAnimInstance makeGpuAnimInstance(
        const FoxActor& fox, const std::uint32_t jointCount) const
    {
        GoldenFeatures feat {};
        feat.look = mEnableLookAt && fox.useLookAt && mHeadJoint >= 0;
        feat.ik   = mEnableIk && fox.useIk && mIkReady;
        return makeGpuAnimInstance(fox, jointCount, feat);
    }

    [[nodiscard]] fra::GpuAnimInstance makeGpuAnimInstance(
        const FoxActor& fox, const std::uint32_t jointCount,
        const GoldenFeatures& feat) const
    {
        fra::GpuAnimInstance inst {};
        inst.boneOffset   = fox.boneOffset;
        inst.jointCount   = jointCount;
        inst.skeletonSlot = 0;
        inst.flags        = fra::GpuAnimFlags::Loop;
        fra::AnimLocoGpuSample loco {};
        if (fox.graph.TryGetLocoGpuSample(loco) && loco.clipA)
        {
            inst.clipA = gpuClipIndex(loco.clipA);
            inst.clipB = gpuClipIndex(loco.clipB ? loco.clipB : loco.clipA);
            inst.clipC = gpuClipIndex(loco.clipC ? loco.clipC : loco.clipA);
            inst.timeA = loco.timeA;
            inst.timeB = loco.timeB;
            inst.timeC = loco.timeC;
            inst.wA    = loco.wA;
            inst.wB    = loco.wB;
            inst.wC    = loco.wC;
        }
        fra::AnimLayerGpuSlots layers {};
        if (fox.graph.TryGetLayerGpuSlots(layers))
        {
            if (layers.masked.active && layers.masked.clip)
            {
                inst.flags |= fra::GpuAnimFlags::MaskedOverlay;
                inst.clipMask   = gpuClipIndex(layers.masked.clip);
                inst.maskBase   = 0;
                inst.timeMask   = layers.masked.time;
                inst.weightMask = layers.masked.weight;
            }
            if (layers.additive.active && layers.additive.clip)
            {
                inst.flags |= fra::GpuAnimFlags::Additive;
                inst.clipAdd   = gpuClipIndex(layers.additive.clip);
                inst.timeAdd   = layers.additive.time;
                inst.weightAdd = layers.additive.weight;
                if (!layers.masked.active)
                    inst.maskBase = 0;
            }
        }
        // Fox0: preview last streamed clip as upper masked overlay.
        if (!mFoxes.empty() && &fox == &mFoxes[0] &&
            mStreamedUpperSlot != 0xffffffffu && mEnableUpperMask)
        {
            inst.flags |= fra::GpuAnimFlags::MaskedOverlay;
            inst.clipMask = mStreamedUpperSlot;
            inst.maskBase = 0;
            if (inst.weightMask <= 0.f)
            {
                inst.timeMask   = inst.timeA;
                inst.weightMask = 0.85f;
            }
        }
        inst.modelWorld = fox.model;
        if (mEnableRootMotion && fox.useRootMotion)
            inst.flags |= fra::GpuAnimFlags::CancelRootXZ;
        // Per-instance look / IK chain (defaults shared across foxes here).
        if (mHeadJoint >= 0)
            inst.lookJoint = static_cast<std::uint32_t>(mHeadJoint);
        if (mIkReady)
        {
            inst.ikRoot = mLegChain.root;
            inst.ikMid  = mLegChain.mid;
            inst.ikTip  = mLegChain.tip;
        }
        inst.lookLocalForward = kLookLocalForward;
        inst.lookMaxYaw       = feat.lookSkipClamp ? -1.f : 1.2f;
        inst.lookMaxPitch     = feat.lookSkipClamp ? -1.f : 0.8f;
        if (feat.look)
        {
            inst.lookTarget = mCam.cameraPos;
            inst.lookWeight = 0.75f;
        }
        if (feat.ik)
        {
            const fra::Vec3 pos(fox.model[3]);
            const fra::Vec3 fwd = fra::Normalize(
                fra::Mat3(fox.model) * fra::Vec3(0.f, 0.f, -1.f));
            const float bob =
                0.12f * std::sin(mAnimClock * 3.f +
                                 static_cast<float>(fox.boneOffset) * 0.01f);
            inst.ikTarget =
                pos + fwd * 0.55f + fra::Vec3(0.f, 0.15f + bob, 0.f);
            inst.ikPole   = pos + fra::Vec3(0.25f, 0.4f, 0.f);
            inst.ikWeight = 0.85f;
        }
        return inst;
    }

    void syncFoxLayers(FoxActor& fox) const
    {
        fox.graph.SetLayerEnabled("Upper",
                                  mEnableUpperMask && fox.useUpperLayer);
        fox.graph.SetLayerEnabled(
            "AddIdle", mEnableAdditive && fox.useAdditiveLayer);
    }

    /**
     * @brief Full scene rebuild (Clear+Add). Call from StartUp and when fox
     * count / submesh layout / castShadows layout identity changes.
     * entityId stays stable across rebuilds for velocity history.
     */
    void rebuildScene()
    {
        mScene.Clear();
        const auto    jointCount = mSkinned.skeleton.JointCount();
        std::uint32_t entity     = 1;
        for (const auto& fox : mFoxes)
        {
            for (const auto& part : mSkinned.submeshes)
            {
                fra::Scene::Instance inst {};
                inst.transform  = fra::SceneTransform::FromMatrix(fox.model);
                inst.mesh       = part.mesh;
                inst.material   = part.material;
                inst.entityId   = entity++;
                inst.flags      = mEnableShadows
                                      ? fra::SceneInstanceFlags::CastShadows |
                                            fra::SceneInstanceFlags::Skinned
                                      : fra::SceneInstanceFlags::Skinned;
                inst.boneOffset = fox.boneOffset;
                inst.boneCount  = jointCount;
                inst.mobility   = fra::Mobility::Dynamic;
                mScene.Add(inst);
            }
        }
        {
            fra::Scene::Instance ground {};
            ground.transform =
                fra::SceneTransform::FromMatrix(groundModelMatrix());
            ground.mesh     = mGroundMesh;
            ground.material = mGroundMaterial;
            ground.entityId = 100000u;
            ground.flags    = fra::SceneInstanceFlags::None;
            ground.mobility = fra::Mobility::Static;
            mScene.Add(ground);
        }
        mSceneFoxCount     = mFoxes.size();
        mSceneSubmeshCount = mSkinned.submeshes.size();
        mSceneCastShadows  = mEnableShadows;
    }

    void syncSceneInstances(std::uint32_t jointCount)
    {
        const bool layoutChanged =
            mSceneFoxCount != mFoxes.size() ||
            mSceneSubmeshCount != mSkinned.submeshes.size() ||
            mSceneCastShadows != mEnableShadows;
        if (layoutChanged || mScene.Size() == 0)
        {
            rebuildScene();
            return;
        }

        fra::Scene::InstanceId id = 0;
        for (const auto& fox : mFoxes)
        {
            for (std::size_t p = 0; p < mSkinned.submeshes.size(); ++p)
            {
                auto* inst = mScene.Get(id++);
                if (inst == nullptr)
                    continue;
                inst->transform  = fra::SceneTransform::FromMatrix(fox.model);
                inst->boneOffset = fox.boneOffset;
                inst->boneCount  = jointCount;
                inst->flags      = mEnableShadows
                                       ? fra::SceneInstanceFlags::CastShadows |
                                             fra::SceneInstanceFlags::Skinned
                                       : fra::SceneInstanceFlags::Skinned;
            }
        }
        // Ground is Mobility::Static — leave transform alone after rebuild.
        (void) id;
    }

    /**
     * @brief Draws the exact world-space AABB the GPU cull compute shader
     * (Shaders/GpuDriven/CullFrustum.comp) tests each instance against:
     * MeshPool's registered mesh-local aabbMin/aabbMax transformed by the
     * instance's model matrix. One box per fox submesh (Fox.glb has a
     * single submesh) plus the ground plane. Toggle via the "Show cull
     * AABBs" checkbox in the overlay "Freya Debug" panel (GPU Cull section).
     */
    void drawCullAabbs()
    {
        auto& dd = mRenderer->GetDebugDraw();
        for (const auto& fox : mFoxes)
        {
            for (const auto& part : mSkinned.submeshes)
                FreyaExamples::DrawCullAabb(
                    dd, *mMeshPool, part.mesh, fox.model,
                    fra::Vec4(0.2f, 0.9f, 1.0f, 0.5f));
        }
        FreyaExamples::DrawCullAabb(
            dd, *mMeshPool, mGroundMesh, groundModelMatrix(),
            fra::Vec4(0.6f, 0.9f, 0.4f, 0.4f));
    }

    /// Ground plane world matrix (kept in sync with retained scene instances).
    [[nodiscard]] static fra::Mat4 groundModelMatrix()
    {
        return fra::Scale(
            fra::Translate(fra::Mat4(1.f), fra::Vec3(0.f, -0.05f, 0.f)),
            fra::Vec3(120.f, 1.f, 80.f));
    }

    [[nodiscard]] std::uint32_t gpuClipIndex(
        const fra::AnimationClip* clip) const
    {
        if (!clip)
            return 0xffffffffu;
        // Pre-resident keys from uploadGpuAnimAssets; hot-path Find only.
        return fra::Advanced(*mRenderer)
            .GpuAnimation()
            .FindClipSlot(fra::GpuClipKey(clip->name));
    }

    float               mProfReportTimer  = 0.f;
    std::uint32_t       mProfFrames       = 0;
    std::uint32_t       mProfAnimUpdates  = 0;
    std::uint32_t       mProfGpuInstSum   = 0;
    std::uint32_t       mProfLodSum[4]    = {};
    double              mProfAdvMs        = 0.0;
    double              mProfEvalMs       = 0.0;
    double              mProfPackMs       = 0.0;
    double              mProfSkinMs       = 0.0;
    double              mProfBoneMs       = 0.0;
    double              mProfInstMs       = 0.0;
    double              mProfEndMs        = 0.0;
    double              mProfUpdateMs     = 0.0;
    double              mProfGpuCarryMs   = 0.0;
    double              mProfGpuBakeMs    = 0.0;
    std::uint32_t       mProfGpuSamples   = 0;
    double              mProfDtSum        = 0.0;
    float               mAnimClock        = 0.f;
    float               mSpeed            = 0.f;
    float               mStrafe           = 0.f;
    float               mFootstepLogTimer = 0.f;
    std::uint64_t       mFootstepTotal    = 0;
    fra::AnimEventRing  mEventRing { 64 };
    fra::MeshHandle     mGroundMesh {};
    fra::MaterialHandle mGroundMaterial {};
    fra::Scene          mScene;
    std::size_t         mSceneFoxCount     = 0;
    std::size_t         mSceneSubmeshCount = 0;
    bool                mSceneCastShadows  = true;

    FreyaExamples::FlyCam           mCam;
    FreyaExamples::DebugOverlay     mOverlay;
    FreyaExamples::GpuTimingCapture mCapture;
};

int main(int, const char**)
{
    return fra::RunApp<MainApp>(
        [](fra::WindowOptionsBuilder& freyaOptions) {
            FreyaExamples::ConfigureFog(freyaOptions);
            FreyaExamples::ConfigureAutoExposure(freyaOptions);
            freyaOptions.SetTitle("SkinnedFox — F1 help / F2-F12 toggles")
                .SetWidth(1600)
                .SetHeight(900)
                .SetVSync(false)
                .WithReverseZ()
                .SetIblIntensity(0.2f)
                .SetShadowQuality(fra::ShadowQuality::Medium)
                .SetAnimationQuality(fra::AnimationQuality::High)
                .SetFullscreen(false);
        },
        [](skr::LoggingExtension& l) {
            FreyaExamples::ConfigureLogging(l, "SkinnedFox.log");
        });
}
