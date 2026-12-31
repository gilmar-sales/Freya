#include "Freya/Internal/RendererImpl.hpp"
#include "Freya/Math/Math.hpp"

#include "Freya/Core/Gpu/GpuAnimPass.hpp"
#include "Freya/Core/RendererAdvanced.hpp"
#include "Freya/Core/Upscale/UpscalerFactory.hpp"

#include <functional>

namespace FREYA_NAMESPACE
{
    Renderer::Renderer(std::unique_ptr<Impl> impl) : mImpl(std::move(impl))
    {
    }

    Renderer::~Renderer() = default;

    void Renderer::BeginFrame()
    {
        mImpl->BeginFrame();
    }
    void Renderer::EndScene()
    {
        mImpl->EndScene();
    }
    void Renderer::Present()
    {
        mImpl->Present();
    }
    void Renderer::EndFrame()
    {
        mImpl->EndFrame();
    }

    void Renderer::EndFrame(const std::function<void()>& uiDraw)
    {
        mImpl->EndScene();
        if (uiDraw && mImpl->BeginUI())
        {
            uiDraw();
            mImpl->EndUI();
        }
        mImpl->Present();
    }
    skr::Arc<ComputeContext> Renderer::GetCompute()
    {
        return mImpl->GetCompute();
    }

    void Renderer::RebuildSwapChain()
    {
        mImpl->RebuildSwapChain();
    }

    void Renderer::SetShadowQuality(const ShadowQuality quality)
    {
        mImpl->SetShadowQuality(quality);
    }

    ShadowQuality Renderer::GetShadowQuality() const
    {
        const auto& options = *mImpl->mWindowOptions;
        return HasFlag(options.renderFlags, RenderFlags::Shadows)
                   ? options.shadowQuality
                   : ShadowQuality::Off;
    }

    void Renderer::SetVsmSettings(VsmSettings settings)
    {
        ApplyVsmSettings(*mImpl->mWindowOptions, settings);
    }

    VsmSettings Renderer::GetVsmSettings() const
    {
        return GetShadowQuality() == ShadowQuality::Off
                   ? ShadowSettingsFor(ShadowQuality::Off)
                   : FREYA_NAMESPACE::GetVsmSettings(*mImpl->mWindowOptions);
    }

    VsmStats Renderer::GetVsmStats() const
    {
        return mImpl->mShadowPass->GetVirtualShadowMap()->Stats();
    }

    void Renderer::SetSsaoQuality(const SsaoQuality quality)
    {
        mImpl->SetSsaoQuality(quality);
    }

    SsaoQuality Renderer::GetSsaoQuality() const
    {
        return mImpl->mSsaoQuality;
    }

    void Renderer::SetDeferredDebugView(const DeferredDebugView view)
    {
        mImpl->SetDeferredDebugView(view);
    }

    DeferredDebugView Renderer::GetDeferredDebugView() const
    {
        return mImpl->mWindowOptions->deferredDebugView;
    }

    void Renderer::SetSsaoRadius(const float radius)
    {
        mImpl->SetSsaoRadius(radius);
    }

    void Renderer::SetSsaoBias(const float bias)
    {
        mImpl->SetSsaoBias(bias);
    }

    void Renderer::SetSsaoPower(const float power)
    {
        mImpl->SetSsaoPower(power);
    }

    void Renderer::SetSsaoIntensity(const float intensity)
    {
        mImpl->SetSsaoIntensity(intensity);
    }

    float Renderer::GetSsaoRadius() const
    {
        return mImpl->mWindowOptions->ssaoRadius;
    }

    float Renderer::GetSsaoBias() const
    {
        return mImpl->mWindowOptions->ssaoBias;
    }

    float Renderer::GetSsaoPower() const
    {
        return mImpl->mWindowOptions->ssaoPower;
    }

    float Renderer::GetSsaoIntensity() const
    {
        return mImpl->mWindowOptions->ssaoIntensity;
    }

    void Renderer::SetBloomQuality(const BloomQuality quality)
    {
        mImpl->SetBloomQuality(quality);
    }

    BloomQuality Renderer::GetBloomQuality() const
    {
        return mImpl->mBloomQuality;
    }

    void Renderer::SetFxaaEnabled(const bool enabled)
    {
        SetFlag(mImpl->mWindowOptions->renderFlags, RenderFlags::Fxaa, enabled);
    }

    bool Renderer::IsFxaaEnabled() const
    {
        return HasFlag(mImpl->mWindowOptions->renderFlags, RenderFlags::Fxaa);
    }

    void Renderer::SetAutoExposure(const bool enabled)
    {
        SetFlag(mImpl->mWindowOptions->renderFlags, RenderFlags::AutoExposure,
                enabled);
    }

    bool Renderer::IsAutoExposureEnabled() const
    {
        return HasFlag(mImpl->mWindowOptions->renderFlags,
                       RenderFlags::AutoExposure);
    }

    void Renderer::ResetExposure()
    {
        mImpl->ResetExposure();
    }

    void Renderer::SetFog(const bool enabled)
    {
        SetFlag(mImpl->mWindowOptions->renderFlags, RenderFlags::Fog, enabled);
        if (mImpl->mLightService)
            mImpl->mLightService->SetRenderFlags(
                LightServiceRenderFlags(*mImpl->mWindowOptions));
    }

    bool Renderer::IsFogEnabled() const
    {
        return HasFlag(mImpl->mWindowOptions->renderFlags, RenderFlags::Fog);
    }

    void Renderer::SetVolumetricFog(const bool enabled)
    {
        SetFlag(mImpl->mWindowOptions->renderFlags, RenderFlags::VolumetricFog,
                enabled);
        if (mImpl->mLightService)
            mImpl->mLightService->SetRenderFlags(
                LightServiceRenderFlags(*mImpl->mWindowOptions));
    }

    bool Renderer::IsVolumetricFogEnabled() const
    {
        return HasFlag(mImpl->mWindowOptions->renderFlags,
                       RenderFlags::VolumetricFog);
    }

    void Renderer::SetSsr(const bool enabled)
    {
        SetFlag(mImpl->mWindowOptions->renderFlags, RenderFlags::Ssr, enabled);
    }

    bool Renderer::IsSsrEnabled() const
    {
        return HasFlag(mImpl->mWindowOptions->renderFlags, RenderFlags::Ssr);
    }

    void Renderer::SetUpscaler(const UpscalerKind kind)
    {
        mImpl->SetUpscaler(kind);
    }

    UpscalerKind Renderer::GetUpscaler() const
    {
        return mImpl->mWindowOptions->upscaler;
    }

    bool Renderer::IsUpscalerAvailable(const UpscalerKind kind) const
    {
        return UpscalerAvailable(kind);
    }

    void Renderer::SetUpscalerQuality(const UpscalerQuality quality)
    {
        mImpl->SetUpscalerQuality(quality);
    }

    UpscalerQuality Renderer::GetUpscalerQuality() const
    {
        return mImpl->mWindowOptions->upscalerQuality;
    }

    void Renderer::SetSharpness(const float sharpness)
    {
        mImpl->SetSharpness(sharpness);
    }

    float Renderer::GetSharpness() const
    {
        return mImpl->mWindowOptions->sharpness;
    }

    bool Renderer::GetVSync() const
    {
        return HasFlag(mImpl->mWindowOptions->windowFlags, WindowFlags::VSync);
    }

    WindowFlags Renderer::GetVSyncFlags() const
    {
        return mImpl->mWindowOptions->windowFlags;
    }

    void Renderer::SetVSync(const bool vSync)
    {
        mImpl->SetVSync(vSync);
    }

    void Renderer::SetWindowFlags(WindowFlags flags)
    {
        mImpl->SetWindowFlags(flags);
    }

    float Renderer::GetDrawDistance() const
    {
        return mImpl->mWindowOptions->drawDistance;
    }

    void Renderer::SetDrawDistance(const float drawDistance)
    {
        mImpl->SetDrawDistance(drawDistance);
    }

    void Renderer::BeginSceneInstances()
    {
        mImpl->BeginSceneInstances();
    }

    void Renderer::ReserveSceneInstances(const std::uint32_t count)
    {
        mImpl->ReserveSceneInstances(count);
    }

    void Renderer::UploadSceneInstances(
        const std::span<const SceneInstanceUpload> uploads)
    {
        mImpl->UploadSceneInstances(uploads);
    }

    void Renderer::EndSceneInstances()
    {
        mImpl->EndSceneInstances();
    }

    void Renderer::CommitSceneFrame()
    {
        mImpl->CommitSceneFrame();
    }

    StaticInstancesHandle Renderer::CreateStaticInstances(
        const std::span<const SceneInstanceUpload> instances)
    {
        return mImpl->CreateStaticInstances(instances);
    }

    bool Renderer::UpdateStaticInstances(
        const StaticInstancesHandle                handle,
        const std::span<const SceneInstanceUpload> instances)
    {
        return mImpl->UpdateStaticInstances(handle, instances);
    }

    bool Renderer::SetStaticInstancesVisible(const StaticInstancesHandle handle,
                                             const bool visible)
    {
        return mImpl->SetStaticInstancesVisible(handle, visible);
    }

    bool Renderer::DestroyStaticInstances(const StaticInstancesHandle handle)
    {
        return mImpl->DestroyStaticInstances(handle);
    }

    void Renderer::UploadBoneMatrices(const std::span<const Mat4> bones)
    {
        mImpl->UploadBoneMatrices(bones);
    }

    // clang-format off
    void Renderer::UploadBoneMatrices(const std::uint32_t boneOffset,
                                      const std::span<const Mat4> bones)
    // clang-format on
    {
        mImpl->UploadBoneMatrices(boneOffset, bones);
    }

    void Renderer::BeginBoneMatrixUploads()
    {
        mImpl->BeginBoneMatrixUploads();
    }

    void Renderer::ReserveBoneMatrixUploads(const std::uint32_t uploadCount,
                                            const std::uint32_t totalMatrices)
    {
        mImpl->ReserveBoneMatrixUploads(uploadCount, totalMatrices);
    }

    void Renderer::UploadBoneMatrixUploads(const std::uint32_t boneOffset,
                                           const std::span<const Mat4> bones)
    {
        mImpl->UploadBoneMatrixUploads(boneOffset, bones);
    }

    void Renderer::EndBoneMatrixUploads()
    {
        mImpl->EndBoneMatrixUploads();
    }

    void Renderer::RequestPick(const std::uint32_t x, const std::uint32_t y)
    {
        mImpl->RequestPick(x, y);
    }

    bool Renderer::TryConsumePickResult(std::uint32_t& outEntityId)
    {
        return mImpl->TryConsumePickResult(outEntityId);
    }

    Mat4 Renderer::MakeProjection(const float fovRadians, const float aspect,
                                  const float near, const float far) const
    {
        return mImpl->MakeProjection(fovRadians, aspect, near, far);
    }

    void Renderer::ClearProjections()
    {
        mImpl->ClearProjections();
    }

    Mat4 Renderer::CalculateProjectionMatrix(const float near,
                                             const float far) const
    {
        return mImpl->CalculateProjectionMatrix(near, far);
    }

    void Renderer::UpdateCamera(const Vec3& position, const Vec3& target,
                                const Vec3& up)
    {
        mImpl->UpdateCamera(position, target, up);
    }

    void Renderer::UpdateCamera(const Vec3& position, const Vec3& target,
                                const Vec3& up, const float fovRadians,
                                const float nearPlane, const float farPlane)
    {
        mImpl->UpdateCamera(position, target, up, fovRadians, nearPlane,
                            farPlane);
    }

    void Renderer::SetAmbient(const Vec3& color, const float intensity)
    {
        mImpl->SetAmbient(color, intensity);
    }

    void Renderer::SetTonemapper(const Tonemapper tonemapper)
    {
        mImpl->mWindowOptions->tonemapper = tonemapper;
    }

    Tonemapper Renderer::GetTonemapper() const
    {
        return mImpl->mWindowOptions->tonemapper;
    }

    bool Renderer::SetReflectionProbe(const std::uint32_t    slot,
                                      const ReflectionProbe& probe)
    {
        return mImpl->SetReflectionProbe(slot, probe);
    }

    void Renderer::ClearReflectionProbe(const std::uint32_t slot)
    {
        mImpl->ClearReflectionProbe(slot);
    }

    void Renderer::SetDebugDrawEnabled(const bool enabled)
    {
        mImpl->mDebugDrawEnabled = enabled;
    }

    bool Renderer::IsDebugDrawEnabled() const
    {
        return mImpl->mDebugDrawEnabled;
    }

    DebugDraw& Renderer::GetDebugDraw()
    {
        return mImpl->mDebugDraw;
    }

    BillboardDraw& Renderer::GetBillboardDraw()
    {
        return mImpl->mBillboardDraw;
    }

    UiDraw& Renderer::GetUiDraw()
    {
        return mImpl->mUiDraw;
    }

    UiContext& Renderer::GetUiContext()
    {
        return mImpl->mUiContext;
    }

    void Renderer::AddModelPreview(UiModelPreview* preview)
    {
        mImpl->AddModelPreview(preview);
    }

    void Renderer::RemoveModelPreview(UiModelPreview* preview)
    {
        mImpl->RemoveModelPreview(preview);
    }

    void Renderer::SetCpuCulling(const bool enabled)
    {
        mImpl->SetCpuCulling(enabled);
    }

    bool Renderer::IsCpuCullingEnabled() const
    {
        return mImpl->IsCpuCullingEnabled();
    }

    CpuCullStats Renderer::GetCpuCullStats() const
    {
        return mImpl->GetCpuCullStats();
    }

    bool Renderer::PollFrameGpuTiming(FrameGpuTimingSample& out)
    {
        return mImpl->PollFrameGpuTiming(out);
    }

    bool Renderer::AddPass(const skr::Arc<ShaderPassBase>& pass)
    {
        return mImpl->AddPass(pass);
    }

    void Renderer::RemovePass(const skr::Arc<ShaderPassBase>& pass)
    {
        mImpl->RemovePass(pass);
    }

    bool Renderer::AddQuery(const skr::Arc<ComputeQueryBase>& query)
    {
        return mImpl->AddQuery(query);
    }

    void Renderer::RemoveQuery(const skr::Arc<ComputeQueryBase>& query)
    {
        mImpl->RemoveQuery(query);
    }

    void Renderer::SetWind(const WindSettings& wind)
    {
        mImpl->mWind = wind;
    }

    const WindSettings& Renderer::GetWind() const
    {
        return mImpl->mWind;
    }

    void Renderer::SetClouds(const CloudSettings& clouds)
    {
        mImpl->mClouds = clouds;
    }

    const CloudSettings& Renderer::GetClouds() const
    {
        return mImpl->mClouds;
    }

    void Renderer::SetCloudRegions(const std::span<const CloudRegion> regions)
    {
        const auto count =
            std::min<std::size_t>(regions.size(), kMaxCloudRegions);
        mImpl->mCloudRegions.assign(regions.begin(), regions.begin() + count);
    }

    void Renderer::SetPassTime(const float seconds)
    {
        mImpl->SetPassTime(seconds);
    }

    float Renderer::GetPassTime() const
    {
        return mImpl->GetPassTime();
    }

    std::uint32_t Renderer::GetCurrentFrameIndex() const
    {
        return mImpl->mSwapChain->GetCurrentFrameIndex();
    }

    std::uint32_t Renderer::GetFrameCount() const
    {
        return mImpl->mSwapChain->GetFlightSlotCount();
    }

    // --- RendererAdvanced ---

    void RendererAdvanced::BeginSceneInstances()
    {
        mRenderer.BeginSceneInstances();
    }

    void RendererAdvanced::ReserveSceneInstances(const std::uint32_t count)
    {
        mRenderer.ReserveSceneInstances(count);
    }

    void RendererAdvanced::UploadSceneInstances(
        const std::span<const SceneInstanceUpload> uploads)
    {
        mRenderer.UploadSceneInstances(uploads);
    }

    void RendererAdvanced::EndSceneInstances()
    {
        mRenderer.EndSceneInstances();
    }

    void RendererAdvanced::RequestCullFrameDump()
    {
        mRenderer.ImplPtr()->RequestCullFrameDump();
    }

    bool RendererAdvanced::TryConsumeCullFrameDump(CullFrameSnapshot& out)
    {
        return mRenderer.ImplPtr()->TryConsumeCullFrameDump(out);
    }

    bool RendererAdvanced::InsertFrameStage(const char*   beforeName,
                                            FrameStagePtr stage)
    {
        return mRenderer.ImplPtr()->InsertFrameStage(
            beforeName, std::move(stage));
    }

    bool RendererAdvanced::ReplaceFrameStage(const char*   name,
                                             FrameStagePtr stage)
    {
        return mRenderer.ImplPtr()->ReplaceFrameStage(name, std::move(stage));
    }

    void* RendererAdvanced::NativeCommandBuffer()
    {
        return mRenderer.ImplPtr()->NativeCommandBuffer();
    }

    void* RendererAdvanced::NativeDevice()
    {
        return mRenderer.ImplPtr()->NativeDevice();
    }

    bool RendererAdvanced::BeginUI()
    {
        return mRenderer.ImplPtr()->BeginUI();
    }

    void RendererAdvanced::EndUI()
    {
        mRenderer.ImplPtr()->EndUI();
    }

    ImGuiNativeHandles RendererAdvanced::GetImGuiNativeHandles()
    {
        return mRenderer.ImplPtr()->GetImGuiNativeHandles();
    }

    ImGuiViewportImage RendererAdvanced::GetViewportImage()
    {
        return mRenderer.ImplPtr()->GetViewportImage();
    }

    bool RendererAdvanced::SetViewportTarget(const std::uint32_t width,
                                             const std::uint32_t height)
    {
        return mRenderer.ImplPtr()->SetViewportTarget(width, height);
    }

    bool RendererAdvanced::PresentViewportOf(Renderer& source)
    {
        return mRenderer.ImplPtr()->PresentViewportOf(*source.ImplPtr());
    }

    void RendererAdvanced::ClearOutputTarget()
    {
        mRenderer.ImplPtr()->ClearOutputTarget();
    }

    bool RendererAdvanced::RequestViewportCapture()
    {
        return mRenderer.ImplPtr()->RequestViewportCapture();
    }

    bool RendererAdvanced::TryConsumeViewportCapture(ViewportCapture& out)
    {
        return mRenderer.ImplPtr()->TryConsumeViewportCapture(out);
    }

    GpuAnimationSystem& RendererAdvanced::GpuAnimation()
    {
        return mRenderer.ImplPtr()->mGpuAnimSystem;
    }

    const GpuAnimationSystem& RendererAdvanced::GpuAnimation() const
    {
        return mRenderer.ImplPtr()->mGpuAnimSystem;
    }

    // --- GpuAnimationSystem (forwards into Renderer::Impl) ---

    void GpuAnimationSystem::SetEnabled(const bool enabled)
    {
        auto* impl = static_cast<Renderer::Impl*>(mImpl);
        if (impl->mGpuAnimPass)
            impl->mGpuAnimPass->SetEnabled(enabled);
    }

    bool GpuAnimationSystem::IsEnabled() const
    {
        auto* impl = static_cast<Renderer::Impl*>(mImpl);
        return impl->mGpuAnimPass && impl->mGpuAnimPass->IsEnabled();
    }

    void GpuAnimationSystem::RebuildPass()
    {
        static_cast<Renderer::Impl*>(mImpl)->RebuildGpuAnimPass();
    }

    void GpuAnimationSystem::SetCopyPrevBones(const bool enabled)
    {
        static_cast<Renderer::Impl*>(mImpl)->SetGpuAnimCopyPrevBones(enabled);
    }

    void GpuAnimationSystem::BeginGpuAnimInstanceUploads()
    {
        static_cast<Renderer::Impl*>(mImpl)->BeginGpuAnimInstanceUploads();
    }

    void GpuAnimationSystem::ReserveGpuAnimInstanceUploads(
        const std::uint32_t count)
    {
        static_cast<Renderer::Impl*>(mImpl)->ReserveGpuAnimInstanceUploads(
            count);
    }

    void GpuAnimationSystem::UploadGpuAnimInstanceUploads(
        const std::span<const GpuAnimInstance> instances)
    {
        static_cast<Renderer::Impl*>(mImpl)->UploadGpuAnimInstanceUploads(
            instances);
    }

    void GpuAnimationSystem::EndGpuAnimInstanceUploads()
    {
        static_cast<Renderer::Impl*>(mImpl)->EndGpuAnimInstanceUploads();
    }

    void GpuAnimationSystem::UploadInstances(
        const std::span<const GpuAnimInstance> instances)
    {
        static_cast<Renderer::Impl*>(mImpl)->UploadGpuAnimInstances(instances);
    }

    void GpuAnimationSystem::CaptureDebugSnapshot(
        GpuAnimDebugSnapshot& out) const
    {
        static_cast<Renderer::Impl*>(mImpl)->CaptureGpuAnimDebugSnapshot(out);
    }

    std::uint32_t GpuAnimationSystem::FindClipSlot(
        const std::uint64_t key) const
    {
        return static_cast<Renderer::Impl*>(mImpl)->FindGpuAnimClipSlot(key);
    }

    std::uint32_t GpuAnimationSystem::EnsureClipResident(
        const std::uint64_t key, const BakedClip& clip)
    {
        return static_cast<Renderer::Impl*>(mImpl)->EnsureGpuAnimClipResident(
            key, clip);
    }

    std::uint32_t GpuAnimationSystem::GetResidentClipCount() const
    {
        return static_cast<Renderer::Impl*>(mImpl)
            ->GetGpuAnimResidentClipCount();
    }

    std::uint32_t GpuAnimationSystem::GetJointsPerClipSlot() const
    {
        return static_cast<Renderer::Impl*>(mImpl)
            ->GetGpuAnimJointsPerClipSlot();
    }

    std::uint32_t GpuAnimationSystem::GetClipCapacity() const
    {
        return static_cast<Renderer::Impl*>(mImpl)->GetGpuAnimClipCapacity();
    }

    std::uint32_t GpuAnimationSystem::GetSkeletonCapacity() const
    {
        return static_cast<Renderer::Impl*>(mImpl)
            ->GetGpuAnimSkeletonCapacity();
    }

    std::uint32_t GpuAnimationSystem::GetBakeSampleCapacity() const
    {
        return static_cast<Renderer::Impl*>(mImpl)
            ->GetGpuAnimBakeSampleCapacity();
    }

    std::uint32_t GpuAnimationSystem::FindSkeletonSlot(
        const std::uint64_t key) const
    {
        return static_cast<Renderer::Impl*>(mImpl)->FindGpuAnimSkeletonSlot(
            key);
    }

    std::uint32_t GpuAnimationSystem::EnsureSkeletonResident(
        const std::uint64_t key, const GpuSkeletonPack& skeleton,
        const std::uint32_t rootJoint)
    {
        return static_cast<Renderer::Impl*>(mImpl)
            ->EnsureGpuAnimSkeletonResident(key, skeleton, rootJoint);
    }

    std::uint32_t GpuAnimationSystem::GetResidentSkeletonCount() const
    {
        return static_cast<Renderer::Impl*>(mImpl)
            ->GetGpuAnimResidentSkeletonCount();
    }

    void GpuAnimationSystem::PinSkeletonSlot(const std::uint32_t slot,
                                             const bool          pinned)
    {
        static_cast<Renderer::Impl*>(mImpl)->PinGpuAnimSkeletonSlot(
            slot, pinned);
    }

    void GpuAnimationSystem::UploadSkeleton(const GpuSkeletonPack& skeleton)
    {
        static_cast<Renderer::Impl*>(mImpl)->UploadGpuAnimSkeleton(skeleton);
    }

    void GpuAnimationSystem::ResetClipCache()
    {
        static_cast<Renderer::Impl*>(mImpl)->ResetGpuAnimClipCache();
    }

    bool GpuAnimationSystem::UploadClipSlot(const std::uint32_t slot,
                                            const std::uint64_t key,
                                            const BakedClip&    clip)
    {
        return static_cast<Renderer::Impl*>(mImpl)->UploadGpuAnimClipSlot(
            slot, key, clip);
    }

    void GpuAnimationSystem::PinClipSlot(const std::uint32_t slot,
                                         const bool          pinned)
    {
        static_cast<Renderer::Impl*>(mImpl)->PinGpuAnimClipSlot(slot, pinned);
    }

    void GpuAnimationSystem::UploadBoneMask(
        const std::span<const float> weights)
    {
        static_cast<Renderer::Impl*>(mImpl)->UploadGpuAnimBoneMask(weights);
    }

    void GpuAnimationSystem::UploadRestJoints(
        const std::span<const GpuFloatJoint> joints)
    {
        static_cast<Renderer::Impl*>(mImpl)->UploadGpuAnimRestJoints(joints);
    }

    void GpuAnimationSystem::UploadRestJoints(
        const std::span<const GpuQuantJoint> joints)
    {
        static_cast<Renderer::Impl*>(mImpl)->UploadGpuAnimRestJoints(joints);
    }

    void GpuAnimationSystem::UploadRestJoints(
        const std::uint32_t                  skeletonSlot,
        const std::span<const GpuFloatJoint> joints)
    {
        static_cast<Renderer::Impl*>(mImpl)->UploadGpuAnimRestJoints(
            skeletonSlot, joints);
    }

    void GpuAnimationSystem::UploadRestJoints(
        const std::uint32_t                  skeletonSlot,
        const std::span<const GpuQuantJoint> joints)
    {
        static_cast<Renderer::Impl*>(mImpl)->UploadGpuAnimRestJoints(
            skeletonSlot, joints);
    }

    void GpuAnimationSystem::SetRigIndices(
        const std::uint32_t lookJoint, const std::uint32_t ikRoot,
        const std::uint32_t ikMid, const std::uint32_t ikTip,
        const std::uint32_t rootJoint, const Vec3 lookLocalForward,
        const float lookMaxYawRad, const float lookMaxPitchRad)
    {
        static_cast<Renderer::Impl*>(mImpl)->SetGpuAnimRigIndices(
            lookJoint, ikRoot, ikMid, ikTip, rootJoint, lookLocalForward,
            lookMaxYawRad, lookMaxPitchRad);
    }

    bool GpuAnimationSystem::ReadbackBones(const std::uint32_t frameIndex,
                                           const std::uint32_t boneOffset,
                                           std::span<Mat4>     out)
    {
        return static_cast<Renderer::Impl*>(mImpl)->ReadbackGpuAnimBones(
            frameIndex, boneOffset, out);
    }

    bool GpuAnimationSystem::DispatchImmediate(
        const std::span<const GpuAnimInstance> instances,
        const std::uint32_t                    frameIndex)
    {
        return static_cast<Renderer::Impl*>(mImpl)->DispatchGpuAnimImmediate(
            instances, frameIndex);
    }

    void GpuAnimationSystem::SetJointExtract(
        const std::span<const GpuJointExtractRequest> requests)
    {
        static_cast<Renderer::Impl*>(mImpl)->SetGpuAnimJointExtract(requests);
    }

    bool GpuAnimationSystem::PollJointExtract(
        std::span<GpuJointExtractSample> out, std::uint32_t* outCount)
    {
        return static_cast<Renderer::Impl*>(mImpl)->PollGpuAnimJointExtract(
            out, outCount);
    }

    bool GpuAnimationSystem::PollTiming(GpuAnimTimingSample& out)
    {
        return static_cast<Renderer::Impl*>(mImpl)->PollGpuAnimTiming(out);
    }

} // namespace FREYA_NAMESPACE
