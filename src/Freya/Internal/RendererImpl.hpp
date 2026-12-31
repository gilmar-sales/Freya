#pragma once

#include "Freya/Core/Renderer.hpp"
#include "Freya/Math/Math.hpp"

#include "Freya/Asset/BoneMatrixResources.hpp"
#include "Freya/Asset/MeshPool.hpp"
#include "Freya/Asset/SceneInstanceUpload.hpp"
#include "Freya/Builders/BufferBuilder.hpp"
#include "Freya/Builders/RenderTargetBuilder.hpp"
#include "Freya/Core/Billboard/BillboardPass.hpp"
#include "Freya/Core/Frame/RenderFrameContext.hpp"
#include "Freya/Core/Gpu/GpuAnimPass.hpp"
#include "Freya/Core/Gpu/IndirectDrawSystem.hpp"
#include "Freya/Core/GpuAnimationSystem.hpp"
#include "Freya/Core/IFrameStage.hpp"
#include "Freya/Core/LightService.hpp"
#include "Freya/Core/Passes/AutoExposurePass.hpp"
#include "Freya/Core/Passes/BloomPass.hpp"
#include "Freya/Core/Passes/CloudPass.hpp"
#include "Freya/Core/Passes/CompositePass.hpp"
#include "Freya/Core/Passes/DebugDrawPass.hpp"
#include "Freya/Core/Passes/DeferredCompressedPass.hpp"
#include "Freya/Core/Passes/MotionBlurPass.hpp"
#include "Freya/Core/Passes/PickPass.hpp"
#include "Freya/Core/Passes/ShaderPassHost.hpp"
#include "Freya/Core/Passes/ShadowPass.hpp"
#include "Freya/Core/Passes/SsaoPass.hpp"
#include "Freya/Core/Passes/SsrPass.hpp"
#include "Freya/Core/Passes/TranslucentPass.hpp"
#include "Freya/Core/Passes/VolumetricPass.hpp"
#include "Freya/Core/RendererUi.hpp"
#include "Freya/Core/Ui/UiPass.hpp"
#include "Freya/Core/UiContext.hpp"
#include "Freya/Core/UiDraw.hpp"
#include "Freya/Core/UiModelPreview.hpp"
#include "Freya/Core/Upscale/IUpscaler.hpp"
#include "Freya/Core/Upscale/SharpenPass.hpp"
#include "Freya/Core/Upscale/VelocityDilatePass.hpp"
#include "Freya/Core/Vulkan/CommandPool.hpp"
#include "Freya/Core/Vulkan/Device.hpp"
#include "Freya/Core/Vulkan/Instance.hpp"
#include "Freya/Core/Vulkan/PhysicalDevice.hpp"
#include "Freya/Core/Vulkan/RenderTarget.hpp"
#include "Freya/Core/Vulkan/SwapChain.hpp"
#include "Freya/Debug/CullFrameDump.hpp"
#include "Freya/Events/EventManager.hpp"
#include "Freya/Internal/SynchronizedState.hpp"

#include <chrono>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace FREYA_NAMESPACE
{
    class Buffer;
    class UiModelPreview;

    /// Flags the LightService reads each frame: its shadow gate and the fog
    /// switch. Every call site goes through here, so changing shadow quality
    /// cannot clear the fog bit (or the other way round).
    inline RenderFlags LightServiceRenderFlags(const WindowOptions& options)
    {
        RenderFlags flags = RenderFlags::None;
        if (HasFlag(options.renderFlags, RenderFlags::Shadows))
            flags |= RenderFlags::Shadows;
        if (HasFlag(options.renderFlags, RenderFlags::Fog))
            flags |= RenderFlags::Fog;
        if (HasFlag(options.renderFlags, RenderFlags::VolumetricFog))
            flags |= RenderFlags::VolumetricFog;
        return flags;
    }

    class Renderer::Impl
    {
      public:
        Impl(const skr::Arc<Instance>&               instance,
             const skr::Arc<Surface>&                surface,
             const skr::Arc<PhysicalDevice>&         physicalDevice,
             const skr::Arc<Device>&                 device,
             const skr::Arc<SwapChain>&              swapChain,
             const skr::Arc<DeferredCompressedPass>& deferredPass,
             const skr::Arc<BloomPass>&              bloomPass,
             const skr::Arc<SsaoPass>&               ssaoPass,
             const skr::Arc<CompositePass>&          compositePass,
             const skr::Arc<DebugDrawPass>&          debugDrawPass,
             const skr::Arc<GpuAnimPass>&            gpuAnimPass,
             const skr::Arc<CommandPool>&            commandPool,
             const skr::Arc<LightService>&           lightService,
             const skr::Arc<ShadowPass>&             shadowPass,
             const skr::Arc<PickPass>&               pickPass,
             const skr::Arc<skr::ServiceProvider>&   serviceProvider,
             const skr::Arc<WindowOptions>&          freyaOptions,
             const skr::Arc<EventManager>&           eventManager);

        ~Impl();

        void                     BeginFrame();
        void                     EndScene();
        void                     Present();
        void                     EndFrame();
        skr::Arc<ComputeContext> GetCompute();
        void                     RebuildSwapChain();

        void NextSubpass();
        void BindSubpass(std::uint32_t subpass);
        void AdvanceSubpass(std::uint32_t subpass);

        vk::PipelineLayout GetActivePipelineLayout() const;
        vk::RenderPass     GetActiveRenderPass() const;

        void SetShadowQuality(ShadowQuality quality);
        void SetSsaoQuality(SsaoQuality quality);
        void SetDeferredDebugView(DeferredDebugView view);
        void SetSsaoRadius(float radius);
        void SetSsaoBias(float bias);
        void SetSsaoPower(float power);
        void SetSsaoIntensity(float intensity);
        void SetBloomQuality(BloomQuality quality);
        void SetUpscaler(UpscalerKind kind);
        void SetUpscalerQuality(UpscalerQuality quality);
        void SetSharpness(float sharpness);
        void SetVSync(bool vSync);
        void SetWindowFlags(WindowFlags flags);
        void SetDrawDistance(float drawDistance);

        void SetOutputTarget(const skr::Arc<RenderTarget>& target);
        void ClearOutputTarget();

        [[nodiscard]] vk::RenderPass    GetUIRenderPass();
        [[nodiscard]] vk::CommandBuffer GetCommandBuffer();
        [[nodiscard]] void*             NativeCommandBuffer();
        [[nodiscard]] void*             NativeDevice();

        [[nodiscard]] bool               BeginUI();
        void                             EndUI();
        [[nodiscard]] ImGuiNativeHandles GetImGuiNativeHandles();
        [[nodiscard]] ImGuiViewportImage GetViewportImage();
        [[nodiscard]] bool               PresentViewportOf(Impl& source);
        [[nodiscard]] bool SetViewportTarget(std::uint32_t width,
                                             std::uint32_t height);
        [[nodiscard]] bool RequestViewportCapture();
        [[nodiscard]] bool TryConsumeViewportCapture(ViewportCapture& out);

        void BeginSceneInstances();
        void ReserveSceneInstances(std::uint32_t count);
        void UploadSceneInstances(std::span<const SceneInstanceUpload> uploads);
        void SetCpuCulling(bool enabled);
        [[nodiscard]] bool         IsCpuCullingEnabled() const;
        [[nodiscard]] CpuCullStats GetCpuCullStats() const;
        void                       EndSceneInstances();
        void                       CommitSceneFrame();

        [[nodiscard]] StaticInstancesHandle CreateStaticInstances(
            std::span<const SceneInstanceUpload> instances);
        bool UpdateStaticInstances(
            StaticInstancesHandle                handle,
            std::span<const SceneInstanceUpload> instances);
        bool SetStaticInstancesVisible(StaticInstancesHandle handle,
                                       bool                  visible);
        bool DestroyStaticInstances(StaticInstancesHandle handle);

        void UploadBoneMatrices(std::span<const Mat4> bones);
        // clang-format off
        void UploadBoneMatrices(std::uint32_t              boneOffset,
                                std::span<const Mat4> bones);
        // clang-format on
        void BeginBoneMatrixUploads();
        void ReserveBoneMatrixUploads(std::uint32_t uploadCount,
                                      std::uint32_t totalMatrices);
        // clang-format off
        void UploadBoneMatrixUploads(std::uint32_t              boneOffset,
                                     std::span<const Mat4> bones);
        // clang-format on
        void EndBoneMatrixUploads();

        void ExecuteDrawCommands(
            bool          bindMaterials   = true,
            std::uint32_t techniqueFilter = kTechniqueFilterAll);
        void ExecutePickDrawCommands();
        void DispatchCull(const Mat4& viewProj, CullMode mode,
                          std::uint32_t techniqueFilter = kTechniqueFilterAll);
        void DispatchCullBatch(std::span<const CullRequest> requests);

        void RequestPick(std::uint32_t x, std::uint32_t y);
        bool TryConsumePickResult(std::uint32_t& outEntityId);

        void RequestCullFrameDump();
        bool TryConsumeCullFrameDump(CullFrameSnapshot& out);

        bool AddPass(const skr::Arc<ShaderPassBase>& pass);
        void RemovePass(const skr::Arc<ShaderPassBase>& pass);
        bool AddQuery(const skr::Arc<ComputeQueryBase>& query);
        void RemoveQuery(const skr::Arc<ComputeQueryBase>& query);
        void SetPassTime(float seconds);
        [[nodiscard]] float GetPassTime() const;

        bool InsertFrameStage(const char* beforeName, FrameStagePtr stage);
        bool ReplaceFrameStage(const char* name, FrameStagePtr stage);

        Mat4 MakeProjection(float fovRadians, float aspect, float near,
                            float far) const;

        /// Width over height of the image shown: what every camera
        /// projection is built with.
        float outputAspect() const;
        void  fitProjectionsToOutput();

        void ClearProjections();
        Mat4 CalculateProjectionMatrix(float near, float far) const;

        void UpdateProjection(ProjectionUniformBuffer& projectionUniformBuffer);

        void UpdateCamera(const Vec3& position, const Vec3& target,
                          const Vec3& up);

        void UpdateCamera(const Vec3& position, const Vec3& target,
                          const Vec3& up, float fovRadians, float nearPlane,
                          float farPlane);

        void SetAmbient(const Vec3& color, float intensity);
        bool SetReflectionProbe(std::uint32_t          slot,
                                const ReflectionProbe& probe);
        void ClearReflectionProbe(std::uint32_t slot);

        void AddModelPreview(UiModelPreview* preview);
        void RemoveModelPreview(UiModelPreview* preview);

        void RebuildGpuAnimPass();

        /// For a window that was closed: drops the references back to its
        /// service scope and the clip leases, so both can be released.
        void ReleaseWindowScope();

        /// A rebuild was skipped because the surface had no size (window
        /// minimized); BeginFrame retries it.
        bool mSwapChainStale = false;

        bool ReadbackGpuAnimBones(std::uint32_t   frameIndex,
                                  std::uint32_t   boneOffset,
                                  std::span<Mat4> out);

        bool DispatchGpuAnimImmediate(
            std::span<const GpuAnimInstance> instances,
            std::uint32_t                    frameIndex);

        void SetGpuAnimJointExtract(
            std::span<const GpuJointExtractRequest> requests);

        bool PollGpuAnimJointExtract(std::span<GpuJointExtractSample> out,
                                     std::uint32_t* outCount = nullptr);

        bool PollGpuAnimTiming(GpuAnimTimingSample& out);

        bool PollFrameGpuTiming(FrameGpuTimingSample& out);

        void SetGpuAnimCopyPrevBones(bool enabled);
        void BeginGpuAnimInstanceUploads();
        void ReserveGpuAnimInstanceUploads(std::uint32_t count);
        void UploadGpuAnimInstanceUploads(
            std::span<const GpuAnimInstance> instances);
        void EndGpuAnimInstanceUploads();
        void UploadGpuAnimInstances(std::span<const GpuAnimInstance> instances);
        void CaptureGpuAnimDebugSnapshot(GpuAnimDebugSnapshot& out) const;
        [[nodiscard]] std::uint32_t FindGpuAnimClipSlot(
            std::uint64_t key) const;
        [[nodiscard]] std::uint32_t EnsureGpuAnimClipResident(
            std::uint64_t key, const BakedClip& clip);
        [[nodiscard]] std::uint32_t GetGpuAnimResidentClipCount() const;
        [[nodiscard]] std::uint32_t GetGpuAnimJointsPerClipSlot() const;
        [[nodiscard]] std::uint32_t GetGpuAnimClipCapacity() const;
        [[nodiscard]] std::uint32_t GetGpuAnimSkeletonCapacity() const;
        [[nodiscard]] std::uint32_t GetGpuAnimBakeSampleCapacity() const;
        void RetireGpuAnimFrameSlot(std::uint32_t frameIndex) const;

        [[nodiscard]] std::uint32_t FindGpuAnimSkeletonSlot(
            std::uint64_t key) const;
        [[nodiscard]] std::uint32_t EnsureGpuAnimSkeletonResident(
            std::uint64_t key, const GpuSkeletonPack& skeleton,
            std::uint32_t rootJoint = 0xffffffffu);
        [[nodiscard]] std::uint32_t GetGpuAnimResidentSkeletonCount() const;
        void PinGpuAnimSkeletonSlot(std::uint32_t slot, bool pinned);

        void UploadGpuAnimSkeleton(const GpuSkeletonPack& skeleton);
        void ResetGpuAnimClipCache();
        bool UploadGpuAnimClipSlot(std::uint32_t slot, std::uint64_t key,
                                   const BakedClip& clip);
        void PinGpuAnimClipSlot(std::uint32_t slot, bool pinned);
        void UploadGpuAnimBoneMask(std::span<const float> weights);
        void UploadGpuAnimRestJoints(std::span<const GpuFloatJoint> joints);
        void UploadGpuAnimRestJoints(std::span<const GpuQuantJoint> joints);
        // clang-format off
        void UploadGpuAnimRestJoints(std::uint32_t skeletonSlot,
                                     std::span<const GpuFloatJoint> joints);
        void UploadGpuAnimRestJoints(std::uint32_t skeletonSlot,
                                     std::span<const GpuQuantJoint> joints);
        // clang-format on
        void SetGpuAnimRigIndices(
            std::uint32_t lookJoint, std::uint32_t ikRoot, std::uint32_t ikMid,
            std::uint32_t ikTip, std::uint32_t rootJoint, Vec3 lookLocalForward,
            float lookMaxYawRad, float lookMaxPitchRad);

        void UpdateModel(const Mat4& model) const;

        /// While a frame is being recorded, keeps a call that rebuilds or
        /// destroys what the command buffer uses for the next BeginFrame.
        bool deferWhileRecording(std::function<void()> call);
        /// Drops a frame that was begun and never presented.
        void abandonFrame();

        [[nodiscard]] BufferBuilder       GetBufferBuilder() const;
        [[nodiscard]] RenderTargetBuilder GetRenderTargetBuilder() const;
        void BindBuffer(const skr::Arc<Buffer>& buffer) const;

        /// Final image size: swap chain or output target.
        [[nodiscard]] vk::Extent2D getOutputExtent() const;
        /// Size the scene renders at: getOutputExtent() divided by the
        /// upscaler's render scale when the upscaler is active.
        [[nodiscard]] vk::Extent2D getRenderExtent() const;
        /// Asks the selected upscaler for its input size (output itself when
        /// no upscaler is active). Called once per scene rebuild.
        [[nodiscard]] vk::Extent2D computeRenderExtent() const;

        void rebuildSceneResources();

        void resizePickPass(vk::Extent2D extent);

        void beginComposite(std::uint32_t          frameIndex,
                            const skr::Arc<Image>& sceneImage,
                            bool                   tonemapHdr = false);

        ProjectionUniformBuffer prepareDeferredProjection(
            const ProjectionUniformBuffer& source) const;

        void commitPrevViewProjection();

        /// Jitter for the next frame: a Halton phase when the active upscaler
        /// wants jitter, zero otherwise.
        [[nodiscard]] Vec2 currentJitter() const;

        /// True when the active upscaler wants velocity with jitter (FSR).
        [[nodiscard]] bool velocityIncludesJitter() const;

        /// Texture mip LOD bias that keeps texture detail at output
        /// resolution: log2(render / output), negative when upscaling. Zero
        /// without an upscaler.
        [[nodiscard]] float upscalerMipBias() const;

        /// Between BeginFrame and Present, when the current frame slot's
        /// previous work has retired and its buffers can be written.
        [[nodiscard]] bool isRecordingFrame() const
        {
            return mRecordingId != 0;
        }

        /// Stores the camera EndScene uploads the lights for.
        void setLightView(const Vec3& position, const Vec3& target);

        /// Stores the unjittered camera and makes mCurrentProjection a
        /// jittered copy of it.
        void setUnjitteredProjection(const ProjectionUniformBuffer& camera);

        void beginUIPass();

        void registerDefaultFrameStages();

        [[nodiscard]] RenderFrameContext makeFrameContext();

        skr::Arc<Image> createSsaoFallbackImage() const;
        skr::Arc<Image> createSolidImage(const std::uint8_t (&rgba)[4]) const;

        /// The reconstructed first level, or a black 1x1 fallback when
        /// bloom is disabled or skipped in a debug view.
        [[nodiscard]] skr::Arc<Image> compositeBloomImage(
            std::uint32_t frameIndex) const;

        void prepareCullView();

        void createFrameTimestampPool();
        void destroyFrameTimestampPool();
        void writeFrameTimestamp(vk::CommandBuffer         commandBuffer,
                                 std::uint32_t             queryIndex,
                                 vk::PipelineStageFlagBits stage) const;

        [[nodiscard]] std::uint32_t frameTimestampBase(
            std::uint32_t frameIndex) const;

        static constexpr std::uint32_t kTimestampsPerStage = 2;

        skr::Arc<skr::ServiceProvider>   mServiceProvider;
        skr::Arc<Instance>               mInstance;
        skr::Arc<Surface>                mSurface;
        skr::Arc<PhysicalDevice>         mPhysicalDevice;
        skr::Arc<Device>                 mDevice;
        skr::Arc<SwapChain>              mSwapChain;
        skr::Arc<DeferredCompressedPass> mDeferredPass;
        skr::Arc<TranslucentPass>        mTranslucentPass;
        skr::Arc<AutoExposurePass>       mAutoExposurePass;
        skr::Arc<VolumetricPass>         mVolumetricPass;
        /// Created while clouds are enabled (see beginComposite).
        skr::Arc<CloudPass>          mCloudPass;
        skr::Arc<SsrPass>            mSsrPass;
        skr::Arc<BloomPass>          mBloomPass;
        skr::Arc<SsaoPass>           mSsaoPass;
        skr::Arc<CompositePass>      mCompositePass;
        skr::Arc<MotionBlurPass>     mMotionBlurPass;
        skr::Arc<IUpscaler>          mUpscaler;
        skr::Arc<SharpenPass>        mSharpen;
        skr::Arc<VelocityDilatePass> mVelocityDilate;
        skr::Arc<DebugDrawPass>      mDebugDrawPass;
        skr::Arc<BillboardPass>      mBillboardPass;
        skr::Arc<UiPass>             mUiPass;
        skr::Arc<GpuAnimPass>        mGpuAnimPass;
        GpuAnimationSystem           mGpuAnimSystem { nullptr };
        DebugDraw                    mDebugDraw;
        BillboardDraw                mBillboardDraw;
        UiDraw                       mUiDraw;
        UiContext                    mUiContext { &mUiDraw };
        float                        mUiLogicalScale   = 1.f;
        bool                         mDebugDrawEnabled = false;
        bool                         mTextInputActive  = false;
        UiMouseCursor                mSystemCursor     = UiMouseCursor::Arrow;
        skr::Arc<CommandPool>        mCommandPool;
        skr::Arc<LightService>       mLightService;
        skr::Arc<ShadowPass>         mShadowPass;
        skr::Arc<PickPass>           mPickPass;
        float                        mCameraNear = 1.0f;
        skr::Arc<EventManager>       mEventManager;
        skr::Arc<WindowOptions>      mWindowOptions;
        vk::Extent2D                 mRenderExtent {};
        SsaoQuality                  mSsaoQuality  = SsaoQuality::Medium;
        BloomQuality                 mBloomQuality = BloomQuality::Medium;
        skr::Arc<RenderTarget>       mOutputTarget;
        skr::Arc<RenderTarget>       mViewportTarget;
        bool                         mUIPassOpen = false;

        skr::Arc<MeshPool>           mMeshPool;
        skr::Arc<IndirectDrawSystem> mIndirectDraw;

        vk::PipelineLayout mDrawPipelineLayoutOverride = {};
        std::uint32_t      mCachedUsedTechniqueMask    = 0x1u;

        std::optional<WindowResizeEvent> mResizeEvent;

        /// Camera as set by the application, without sub-pixel jitter. The
        /// jittered copy in mCurrentProjection is rebuilt from it each time,
        /// so the jitter never accumulates.
        ProjectionUniformBuffer mUnjitteredProjection;
        ProjectionUniformBuffer mCurrentProjection;
        /// mCurrentProjection with what the vertex shaders read besides the
        /// camera (previous matrix, render size, wind). Filled in EndScene and
        /// read by the frame stages.
        ProjectionUniformBuffer mPreparedProjection;
        /// Camera the lights are uploaded for in EndScene, once UpdateCamera
        /// has been called.
        struct LightView
        {
            Vec3 position;
            Vec3 forward;
        };
        std::optional<LightView> mLightView;
        Mat4                     mPrevViewProjection { 1.0f };
        /// Previous frame's view-projection without jitter (XeSS motion).
        Mat4 mPrevUnjitteredViewProjection { 1.0f };
        /// Sub-pixel jitter of the frame being recorded, in render pixels.
        Vec2          mJitterPixels { 0.0f, 0.0f };
        std::uint32_t mJitterIndex = 0;

        /// Frame timing for the upscaler's temporal filter.
        std::chrono::steady_clock::time_point mLastFrameStart {};
        bool                                  mHasLastFrameStart = false;
        float                                 mFrameTimeDeltaMs  = 16.7f;

        /// Camera position of the last projection, to detect camera cuts.
        Vec3 mLastCameraPosition { 0.0f };
        bool mHasLastCameraPosition = false;
        Vec3 mLastCameraForward { 0.0f, 0.0f, -1.0f };
        /// Jitter of the projection committed as the previous one.
        Vec2 mPrevJitterPixels { 0.0f, 0.0f };
        bool mResetUpscalerHistory = false;

        void applyMeteredExposure(std::uint32_t frameIndex);
        void ResetExposure();
        /// The camera uniform's ambient term, in the window's units.
        [[nodiscard]] Vec4 ambientUniform(const Vec3& color,
                                          float       intensity) const;
        vk::Sampler        mCompositeSampler;
        /// Nearest: depth formats need not support linear filtering.
        vk::Sampler mCompositeDepthSampler;

        skr::Arc<Image> mBloomFallbackImage;
        skr::Arc<Image> mSsaoFallbackImage;

        std::vector<FrameStagePtr> mFrameStages;

        SynchronizedRegistry<UiModelPreview*> mModelPreviews;

        vk::QueryPool              mFrameTimestampPool     = nullptr;
        float                      mFrameTimestampPeriodNs = 0.f;
        FrameGpuTimingSample       mLastFrameGpuTiming {};
        std::vector<std::uint8_t>  mFrameTimingSlotPending;
        std::vector<std::uint32_t> mFrameTimingSlotStageCount;

        bool          mPickRequested        = false;
        std::uint32_t mPickX                = 0;
        std::uint32_t mPickY                = 0;
        bool          mPickAwaitingReadback = false;
        bool          mPickSubmitted        = false;
        std::uint32_t mPickFrameSlot        = 0;
        std::uint64_t mPickFrameNumber      = 0;
        std::uint64_t mFrameNumber          = 0;

        /// Debug frame capture (FREYA_CAPTURE_PATH / FREYA_CAPTURE_FRAME):
        /// copies the presented image to a binary PPM.
        void             recordFrameCapture(vk::CommandBuffer commandBuffer);
        void             writeFrameCapture();
        skr::Arc<Buffer> mCaptureBuffer;
        vk::Extent2D     mCaptureExtent {};
        bool             mCapturePending = false;

        /// Viewport capture (RequestViewportCapture): the buffer is set from
        /// the frame that records the copy until the result is consumed.
        void             recordViewportCapture(vk::CommandBuffer commandBuffer);
        skr::Arc<Buffer> mViewportCaptureBuffer;
        vk::Extent2D     mViewportCaptureExtent {};
        vk::Format       mViewportCaptureFormat      = vk::Format::eUndefined;
        bool             mViewportCaptureRequested   = false;
        std::uint32_t    mViewportCaptureSlot        = 0;
        std::uint64_t    mViewportCaptureFrameNumber = 0;

        /// Device recording token for the frame command buffer (0 = none).
        std::uint64_t mRecordingId = 0;
        /// The frame stages were recorded (EndScene).
        bool mSceneRecorded = false;
        /// The surface had no size: what is recorded is never submitted.
        bool                               mFrameDropped = false;
        std::vector<std::function<void()>> mDeferredCalls;
        /// Bone uploads BeginFrame still has to write.
        bool mBoneUploadsHeld = false;

        bool              mCullDumpRequested        = false;
        bool              mCullDumpAwaitingReadback = false;
        bool              mCullDumpReady            = false;
        std::uint32_t     mCullDumpFrameIndex       = 0;
        CullFrameSnapshot mCullDumpPending {};

        /// Created with the first pass or query.
        ShaderPassHost& passHost();
        void            updatePassFrame();

        skr::Arc<ComputeHost>                 mComputeHost;
        skr::Arc<ComputeContext>              mCompute;
        std::unique_ptr<ShaderPassHost>       mShaderPasses;
        std::chrono::steady_clock::time_point mPassClock =
            std::chrono::steady_clock::now();
        /// Atmosphere state. Offsets are integrated metres (advanceWind).
        WindSettings             mWind {};
        CloudSettings            mClouds {};
        std::vector<CloudRegion> mCloudRegions;
        Vec2                     mWindOffset { 0.0f, 0.0f };
        Vec2                     mPrevWindOffset { 0.0f, 0.0f };
        Vec2                     mCloudOffset { 0.0f, 0.0f };
        float                    mWindClock     = 0.0f;
        float                    mPrevWindClock = 0.0f;
        [[nodiscard]] Vec2       windDirection() const;
        void                     advanceWind(float seconds);

        std::optional<float> mPassTime;
        float                mPrevPassTime = 0.0f;
    };

} // namespace FREYA_NAMESPACE
