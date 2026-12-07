#include "Freya/Core/Passes/ShadowPass.hpp"

#include "Freya/Internal/LightServiceGpu.hpp"

#include <glm/gtc/constants.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <limits>
#include <utility>
#include <vector>

namespace FREYA_NAMESPACE
{
    ShadowPass::ShadowPass(
        const skr::Arc<Device>&              device,
        const skr::Arc<PhysicalDevice>&      physicalDevice,
        const skr::Arc<FreyaOptions>&        freyaOptions,
        const skr::Arc<BoneMatrixResources>& boneResources,
        const vk::RenderPass                 renderPass,
        const vk::RenderPass                 pointRenderPass,
        const vk::PipelineLayout             pipelineLayout,
        const vk::Pipeline                   pipeline,
        const vk::Pipeline                   pointPipeline,
        const std::vector<vk::Framebuffer>&  spotFramebuffers,
        const vk::Image                      spotImage,
        const MemoryAllocation               spotMemory,
        const vk::ImageView                  spotArrayView,
        const std::vector<vk::ImageView>&    spotLayerViews,
        const vk::Image                      pointImage,
        const MemoryAllocation               pointMemory,
        const vk::ImageView                  pointArrayView,
        const std::vector<vk::ImageView>&    pointSlotViews,
        const std::vector<vk::Framebuffer>&  pointFramebuffers,
        const skr::Arc<Buffer>&              uniformBuffer,
        const vk::Sampler                    compareSampler,
        const vk::DescriptorSetLayout        shadowUboSetLayout,
        const vk::DescriptorPool             shadowUboPool,
        std::vector<vk::DescriptorSet>
                            shadowUboSets,
        const std::uint32_t maxSpotShadows,
        const std::uint32_t maxPointShadows) :
        mDevice(device), mPhysicalDevice(physicalDevice),
        mFreyaOptions(freyaOptions), mBoneResources(boneResources),
        mRenderPass(renderPass), mPointRenderPass(pointRenderPass),
        mPipelineLayout(pipelineLayout), mPipeline(pipeline),
        mPointPipeline(pointPipeline), mSpotImage(spotImage),
        mSpotMemory(spotMemory), mSpotArrayView(spotArrayView),
        mSpotLayerViews(spotLayerViews), mSpotFramebuffers(spotFramebuffers),
        mPointImage(pointImage), mPointMemory(pointMemory),
        mPointArrayView(pointArrayView), mPointSlotViews(pointSlotViews),
        mPointFramebuffers(pointFramebuffers), mUniformBuffer(uniformBuffer),
        mCompareSampler(compareSampler),
        mShadowUboSetLayout(shadowUboSetLayout), mShadowUboPool(shadowUboPool),
        mShadowUboSets(std::move(shadowUboSets)),
        mMaxSpotShadows(maxSpotShadows), mMaxPointShadows(maxPointShadows),
        mResolution(freyaOptions->shadowMapResolution),
        mSpotResolution(maxSpotShadows == 0
                            ? 1u
                            : ResolveShadowSideResolution(
                                  freyaOptions->shadowMapResolution,
                                  freyaOptions->shadowSpotResolution,
                                  freyaOptions->shadowSpotResolutionDivisor)),
        mPointResolution(maxPointShadows == 0
                             ? 1u
                             : ResolveShadowSideResolution(
                                   freyaOptions->shadowMapResolution,
                                   freyaOptions->shadowPointResolution,
                                   freyaOptions->shadowPointResolutionDivisor))
    {
        mPointNeedRedraw.fill(true);
        mPointNeedClear.fill(false);
        mPointHasContent.fill(false);
        mPointHasLast.fill(false);
        mPointUpdateAge.fill(0);
    }

    ShadowPass::~ShadowPass()
    {
        destroyGpuResources();
    }

    void ShadowPass::destroyGpuResources()
    {
        if (!mDevice)
            return;

        mDevice->WaitIdle();
        auto& vkDevice = mDevice->Get();

        for (auto& fb : mSpotFramebuffers)
            vkDevice.destroyFramebuffer(fb);
        for (auto& fb : mPointFramebuffers)
            vkDevice.destroyFramebuffer(fb);
        mSpotFramebuffers.clear();
        mPointFramebuffers.clear();

        for (auto& view : mSpotLayerViews)
            vkDevice.destroyImageView(view);
        for (auto& view : mPointSlotViews)
            vkDevice.destroyImageView(view);
        mSpotLayerViews.clear();
        mPointSlotViews.clear();

        if (mSpotArrayView)
            vkDevice.destroyImageView(mSpotArrayView);
        if (mPointArrayView)
            vkDevice.destroyImageView(mPointArrayView);
        mSpotArrayView  = VK_NULL_HANDLE;
        mPointArrayView = VK_NULL_HANDLE;

        if (mSpotImage)
        {
            mDevice->GetAllocator()->DestroyImage(
                static_cast<VkImage>(mSpotImage), mSpotMemory);
            mSpotMemory = {};
        }
        if (mPointImage)
        {
            mDevice->GetAllocator()->DestroyImage(
                static_cast<VkImage>(mPointImage), mPointMemory);
            mPointMemory = {};
        }
        mSpotImage  = VK_NULL_HANDLE;
        mPointImage = VK_NULL_HANDLE;

        if (mCompareSampler)
            vkDevice.destroySampler(mCompareSampler);
        mCompareSampler = VK_NULL_HANDLE;

        if (mPipeline)
            vkDevice.destroyPipeline(mPipeline);
        if (mPointPipeline)
            vkDevice.destroyPipeline(mPointPipeline);
        if (mPipelineLayout)
            vkDevice.destroyPipelineLayout(mPipelineLayout);
        if (mPointRenderPass)
            vkDevice.destroyRenderPass(mPointRenderPass);
        if (mRenderPass)
            vkDevice.destroyRenderPass(mRenderPass);
        if (mShadowUboPool)
            vkDevice.destroyDescriptorPool(mShadowUboPool);
        if (mShadowUboSetLayout)
            vkDevice.destroyDescriptorSetLayout(mShadowUboSetLayout);
        mPipeline           = VK_NULL_HANDLE;
        mPointPipeline      = VK_NULL_HANDLE;
        mPipelineLayout     = VK_NULL_HANDLE;
        mPointRenderPass    = VK_NULL_HANDLE;
        mRenderPass         = VK_NULL_HANDLE;
        mShadowUboPool      = VK_NULL_HANDLE;
        mShadowUboSetLayout = VK_NULL_HANDLE;
        mShadowUboSets.clear();

        mUniformBuffer.reset();
    }

    void ShadowPass::StealResourcesFrom(ShadowPass& other)
    {
        if (this == &other)
            return;

        destroyGpuResources();

        mVsm = std::move(other.mVsm);

        mRenderPass      = other.mRenderPass;
        mPointRenderPass = other.mPointRenderPass;
        mPipelineLayout  = other.mPipelineLayout;
        mPipeline        = other.mPipeline;
        mPointPipeline   = other.mPointPipeline;

        mSpotImage        = other.mSpotImage;
        mSpotMemory       = other.mSpotMemory;
        mSpotArrayView    = other.mSpotArrayView;
        mSpotLayerViews   = std::move(other.mSpotLayerViews);
        mSpotFramebuffers = std::move(other.mSpotFramebuffers);

        mPointImage        = other.mPointImage;
        mPointMemory       = other.mPointMemory;
        mPointArrayView    = other.mPointArrayView;
        mPointSlotViews    = std::move(other.mPointSlotViews);
        mPointFramebuffers = std::move(other.mPointFramebuffers);

        mUniformBuffer      = std::move(other.mUniformBuffer);
        mCompareSampler     = other.mCompareSampler;
        mBoneResources      = other.mBoneResources;
        mShadowUboSetLayout = other.mShadowUboSetLayout;
        mShadowUboPool      = other.mShadowUboPool;
        mShadowUboSets      = std::move(other.mShadowUboSets);

        mMaxSpotShadows  = other.mMaxSpotShadows;
        mMaxPointShadows = other.mMaxPointShadows;
        mResolution      = other.mResolution;
        mSpotResolution  = other.mSpotResolution;
        mPointResolution = other.mPointResolution;
        mFrameIndex      = other.mFrameIndex;

        mShadowData       = {};
        mActiveSpotCount  = 0;
        mActivePointCount = 0;
        mPointNeedRedraw.fill(true);
        mPointNeedClear.fill(false);
        mPointHasContent.fill(false);
        mPointHasLast.fill(false);
        mPointUpdateAge.fill(0);

        other.mRenderPass         = VK_NULL_HANDLE;
        other.mPointRenderPass    = VK_NULL_HANDLE;
        other.mPipelineLayout     = VK_NULL_HANDLE;
        other.mPipeline           = VK_NULL_HANDLE;
        other.mPointPipeline      = VK_NULL_HANDLE;
        other.mSpotImage          = VK_NULL_HANDLE;
        other.mSpotMemory         = {};
        other.mSpotArrayView      = VK_NULL_HANDLE;
        other.mPointImage         = VK_NULL_HANDLE;
        other.mPointMemory        = {};
        other.mPointArrayView     = VK_NULL_HANDLE;
        other.mCompareSampler     = VK_NULL_HANDLE;
        other.mShadowUboSetLayout = VK_NULL_HANDLE;
        other.mShadowUboPool      = VK_NULL_HANDLE;
        other.mShadowUboSets.clear();
        other.mUniformBuffer.reset();
    }

    void ShadowPass::Update(const LightService& lights,
                            const glm::mat4&    cameraView,
                            const glm::mat4&    cameraProj,
                            const glm::vec3&    cameraPos,
                            const float         nearPlane,
                            const float         drawDistance,
                            const std::uint32_t frameIndex)
    {
        // Camera inputs were only needed by the cascades; the sun's virtual
        // shadow map places its clipmaps in VirtualShadowMap::Render.
        (void) cameraView;
        (void) cameraProj;
        (void) cameraPos;
        (void) nearPlane;
        (void) drawDistance;
        mFrameIndex = frameIndex;

        mShadowData = ShadowUniformBuffer {};

        const float softScale = 1.0f;
        // params.x = depth bias in light NDC (receiver).
        // params.y = normal offset in shadow-map texels (receiver).
        mShadowData.params = glm::vec4(
            std::max(0.0005f, mFreyaOptions->shadowBias),
            std::clamp(mFreyaOptions->shadowBias * 1000.0f, 1.25f, 4.0f),
            0.0f,
            // Soft scale magnitude; sign encodes Reverse-Z for shaders.
            HasFlag(mFreyaOptions->renderFlags, RenderFlags::ReverseZ)
                ? softScale
                : -softScale);
        mShadowData.reverseZ = glm::vec4(
            HasFlag(mFreyaOptions->renderFlags, RenderFlags::ReverseZ)
                ? 1.0f
                : 0.0f,
            static_cast<float>(std::max(mResolution, 1u)), 0.0f, 0.0f);
        mShadowData.pcss = glm::vec4(
            std::max(0.0f, mFreyaOptions->shadowLightSize),
            std::max(1.0f, mFreyaOptions->shadowMaxSoftness),
            std::clamp(mFreyaOptions->shadowMinVisibility, 0.0f, 0.95f),
            static_cast<float>(
                std::clamp(mFreyaOptions->shadowSampleCount, 1u, 16u)));

        const Light*  sun   = nullptr;
        std::uint32_t sunId = 0;
        for (std::uint32_t i = 0; i < LightServiceGpu::SlotCount(lights); ++i)
        {
            const auto  handle = LightHandle { i };
            const auto* light  = lights.GetLight(handle);
            if (light != nullptr && light->type == LightType::Directional &&
                HasFlag(lights.GetLightTypeFlags(LightType::Directional),
                        LightFlags::Enabled) &&
                HasFlag(lights.GetLightFlags(handle), LightFlags::Enabled) &&
                HasFlag(light->flags, LightFlags::CastShadows) &&
                light->intensity > 0.0f)
            {
                sun   = light;
                sunId = i;
                break;
            }
        }

        // The sun is shadowed by the virtual shadow map (rendered after the
        // geometry pass, see VirtualShadowFrameStage).
        if (mVsm)
            mVsm->SetLight(sun, sunId);

        mActiveSpotCount           = 0;
        mShadowData.spotLightIndex = glm::vec4(-1.0f);

        for (std::uint32_t i = 0; i < LightServiceGpu::SlotCount(lights) &&
                                  mActiveSpotCount < mMaxSpotShadows;
             ++i)
        {
            const auto  handle = LightHandle { i };
            const auto* light  = lights.GetLight(handle);
            if (light == nullptr || light->type != LightType::Spot ||
                !HasFlag(lights.GetLightTypeFlags(LightType::Spot),
                         LightFlags::Enabled) ||
                !HasFlag(lights.GetLightFlags(handle), LightFlags::Enabled) ||
                !HasFlag(light->flags, LightFlags::CastShadows) ||
                light->intensity <= 1e-4f || light->radius <= 1e-4f)
                continue;

            const auto slot                  = mActiveSpotCount++;
            mShadowData.spotViewProj[slot]   = computeSpotViewProj(*light);
            mShadowData.spotLightIndex[slot] = static_cast<float>(i);
        }

        mActivePointCount           = 0;
        mShadowData.pointLightIndex = glm::vec4(-1.0f);

        for (std::uint32_t i = 0; i < LightServiceGpu::SlotCount(lights) &&
                                  mActivePointCount < mMaxPointShadows;
             ++i)
        {
            const auto  handle = LightHandle { i };
            const auto* light  = lights.GetLight(handle);
            if (light == nullptr || light->type != LightType::Point ||
                !HasFlag(lights.GetLightTypeFlags(LightType::Point),
                         LightFlags::Enabled) ||
                !HasFlag(lights.GetLightFlags(handle), LightFlags::Enabled) ||
                !HasFlag(light->flags, LightFlags::CastShadows) ||
                light->intensity <= 1e-4f || light->radius <= 1e-4f)
                continue;

            const auto slot = mActivePointCount++;
            mShadowData.pointLightPosFar[slot] =
                glm::vec4(light->position, light->radius);
            mShadowData.pointLightIndex[slot] = static_cast<float>(i);

            for (std::uint32_t face = 0; face < 6; ++face)
            {
                mShadowData.pointFaceViewProj[slot * 6 + face] =
                    computePointFaceViewProj(
                        light->position, light->radius, face);
            }
        }

        const auto pointPeriod =
            std::max(1u, mFreyaOptions->shadowPointUpdatePeriod);
        for (std::uint32_t slot = 0; slot < mMaxPointShadows; ++slot)
        {
            if (slot < mActivePointCount)
            {
                const auto posFar = mShadowData.pointLightPosFar[slot];
                bool       motion = !mPointHasLast[slot];
                if (!motion)
                {
                    const auto delta = posFar - mLastPointPosFar[slot];
                    motion           = glm::length(glm::vec3(delta)) > 1e-3f ||
                                       std::abs(delta.w) > 1e-3f;
                }
                mLastPointPosFar[slot] = posFar;
                mPointHasLast[slot]    = true;
                mPointNeedClear[slot]  = false;

                if (motion)
                {
                    mPointNeedRedraw[slot] = true;
                    mPointUpdateAge[slot]  = 0;
                }
                else
                {
                    ++mPointUpdateAge[slot];
                    if (mPointUpdateAge[slot] >= pointPeriod)
                    {
                        mPointNeedRedraw[slot] = true;
                        mPointUpdateAge[slot]  = 0;
                    }
                    else
                        mPointNeedRedraw[slot] = false;
                }
            }
            else
            {
                if (mPointHasContent[slot])
                    mPointNeedClear[slot] = true;
                mPointNeedRedraw[slot] = false;
                mPointHasLast[slot]    = false;
                mPointUpdateAge[slot]  = 0;
            }
        }

        mUniformBuffer->Copy(&mShadowData, sizeof(ShadowUniformBuffer),
                             GetUniformBufferOffset(frameIndex));
    }

    glm::mat4 ShadowPass::computeSpotViewProj(const Light& light) const
    {
        const auto direction = glm::normalize(light.direction);
        const auto up        = std::abs(direction.y) < 0.99f
                                   ? glm::vec3(0.0f, 1.0f, 0.0f)
                                   : glm::vec3(1.0f, 0.0f, 0.0f);

        const auto view =
            glm::lookAt(light.position, light.position + direction, up);

        const auto halfAngle =
            std::acos(std::clamp(light.outerCutoff, -1.0f, 1.0f));
        const auto fov =
            std::clamp(halfAngle * 2.0f, 0.01f, glm::pi<float>() - 0.01f);

        constexpr auto near = 0.01f;
        const auto     far  = std::max(light.radius, near + 0.01f);

        auto proj = HasFlag(mFreyaOptions->renderFlags, RenderFlags::ReverseZ)
                        ? glm::perspective(fov, 1.0f, far, near)
                        : glm::perspective(fov, 1.0f, near, far);
        proj[1][1] *= -1.0f;

        return proj * view;
    }

    glm::mat4 ShadowPass::computePointFaceViewProj(
        const glm::vec3& position, const float far,
        const std::uint32_t face) const
    {
        static constexpr std::array<glm::vec3, 6> directions = {
            glm::vec3(1.0f, 0.0f, 0.0f), glm::vec3(-1.0f, 0.0f, 0.0f),
            glm::vec3(0.0f, 1.0f, 0.0f), glm::vec3(0.0f, -1.0f, 0.0f),
            glm::vec3(0.0f, 0.0f, 1.0f), glm::vec3(0.0f, 0.0f, -1.0f),
        };
        static constexpr std::array<glm::vec3, 6> ups = {
            glm::vec3(0.0f, -1.0f, 0.0f), glm::vec3(0.0f, -1.0f, 0.0f),
            glm::vec3(0.0f, 0.0f, 1.0f),  glm::vec3(0.0f, 0.0f, -1.0f),
            glm::vec3(0.0f, -1.0f, 0.0f), glm::vec3(0.0f, -1.0f, 0.0f),
        };

        const auto view =
            glm::lookAt(position, position + directions[face], ups[face]);

        constexpr auto near       = 0.05f;
        const auto     farClamped = std::max(far, near + 0.01f);

        auto proj = HasFlag(mFreyaOptions->renderFlags, RenderFlags::ReverseZ)
                        ? glm::perspective(glm::half_pi<float>(), 1.0f,
                                           farClamped, near)
                        : glm::perspective(glm::half_pi<float>(), 1.0f, near,
                                           farClamped);

        return proj * view;
    }

    glm::mat4 ShadowPass::computePointCullViewProj(const glm::vec3& position,
                                                   const float      far) const
    {
        // Axis-aligned cube around the light range — over-includes corners
        // of the sphere but keeps a single DispatchCull per point slot.
        const float r    = std::max(far, 0.05f);
        const auto  view = glm::translate(glm::mat4(1.0f), -position);
        const bool  reverseZ =
            HasFlag(mFreyaOptions->renderFlags, RenderFlags::ReverseZ);
        const auto proj = reverseZ ? glm::ortho(-r, r, -r, r, r, -r)
                                   : glm::ortho(-r, r, -r, r, -r, r);
        return proj * view;
    }

    void ShadowPass::Render(const skr::Arc<CommandPool>& commandPool,
                            const CullViewsFn&           cullViews,
                            const DrawListFn&            drawScene) const
    {
        auto commandBuffer = commandPool->GetCommandBuffer();
        mDevice->BeginDebugLabel(commandBuffer, DebugLabel::Shadow);

        // Gather every view that draws this frame and cull them together,
        // before any shadow render pass begins.
        std::array<CullView, kMaxSpotShadows + kMaxPointShadows> views {};
        std::uint32_t                                            viewCount = 0;

        const auto spots = std::min<std::uint32_t>(
            { mActiveSpotCount,
              static_cast<std::uint32_t>(mSpotFramebuffers.size()),
              kMaxSpotShadows });
        for (std::uint32_t i = 0; i < spots; ++i)
            views[viewCount++] = { mShadowData.spotViewProj[i],
                                   ShadowListForSpot(i) };

        if (mPointRenderPass)
        {
            const auto points = std::min<std::uint32_t>(
                static_cast<std::uint32_t>(mPointFramebuffers.size()),
                kMaxPointShadows);
            for (std::uint32_t p = 0; p < points; ++p)
            {
                if (p >= mActivePointCount || !mPointNeedRedraw[p])
                    continue;
                const auto posFar  = mShadowData.pointLightPosFar[p];
                views[viewCount++] = {
                    computePointCullViewProj(glm::vec3(posFar), posFar.w),
                    ShadowListForPoint(p)
                };
            }
        }

        if (viewCount > 0 && cullViews)
            cullViews(std::span(views.data(), viewCount));

        renderSpots(commandPool, drawScene);
        renderPoints(commandPool, drawScene);

        mDevice->EndDebugLabel(commandBuffer);
    }

    void ShadowPass::bindBoneDescriptorSet(
        const vk::CommandBuffer commandBuffer) const
    {
        if (!mBoneResources)
            return;

        auto boneSet = mBoneResources->GetSet(mFrameIndex);
        commandBuffer.bindDescriptorSets(
            vk::PipelineBindPoint::eGraphics,
            mPipelineLayout,
            0,
            1,
            &boneSet,
            0,
            nullptr);
    }

    void ShadowPass::bindShadowUboSet(
        const vk::CommandBuffer commandBuffer) const
    {
        if (mShadowUboSets.empty() || mFrameIndex >= mShadowUboSets.size())
            return;
        const auto set = mShadowUboSets[mFrameIndex];
        commandBuffer.bindDescriptorSets(
            vk::PipelineBindPoint::eGraphics, mPipelineLayout, 2, 1, &set, 0,
            nullptr);
    }

    void ShadowPass::renderSpots(const skr::Arc<CommandPool>& commandPool,
                                 const DrawListFn&            drawScene) const
    {
        // Clear every allocated layer every frame so unused slots leave
        // SHADER_READ_ONLY_OPTIMAL (descriptor samples the full array).
        if (mSpotFramebuffers.empty())
            return;

        auto commandBuffer = commandPool->GetCommandBuffer();
        mDevice->BeginDebugLabel(commandBuffer, DebugLabel::ShadowSpots);

        const auto viewport =
            vk::Viewport()
                .setX(0.0f)
                .setY(0.0f)
                .setWidth(static_cast<float>(mSpotResolution))
                .setHeight(static_cast<float>(mSpotResolution))
                .setMinDepth(0.0f)
                .setMaxDepth(1.0f);

        const auto scissor = vk::Rect2D().setOffset({ 0, 0 }).setExtent(
            { mSpotResolution, mSpotResolution });

        const auto clearValue = vk::ClearValue().setDepthStencil(
            vk::ClearDepthStencilValue().setDepth(
                HasFlag(mFreyaOptions->renderFlags, RenderFlags::ReverseZ)
                    ? 0.0f
                    : 1.0f));

        for (std::uint32_t i = 0; i < mSpotFramebuffers.size(); ++i)
        {
            char label[64];
            std::snprintf(label, sizeof(label), "Spot Shadow %u%s", i,
                          (i < mActiveSpotCount) ? "" : " (clear)");
            mDevice->BeginDebugLabel(
                commandBuffer, label, DebugLabel::ShadowColor);

            commandBuffer.beginRenderPass(
                vk::RenderPassBeginInfo()
                    .setRenderPass(mRenderPass)
                    .setFramebuffer(mSpotFramebuffers[i])
                    .setRenderArea(scissor)
                    .setClearValues(clearValue),
                vk::SubpassContents::eInline);

            if (i < mActiveSpotCount)
            {
                commandBuffer.bindPipeline(vk::PipelineBindPoint::eGraphics,
                                           mPipeline);
                bindBoneDescriptorSet(commandBuffer);
                bindShadowUboSet(commandBuffer);
                commandBuffer.setViewport(0, 1, &viewport);
                commandBuffer.setScissor(0, 1, &scissor);

                const auto         lightVP = mShadowData.spotViewProj[i];
                ShadowPushConstant pc {};
                pc.lightVP     = lightVP;
                pc.lightPosFar = glm::vec4(0.0f);
                pc.reverseZAndPad =
                    glm::vec4(mShadowData.reverseZ.x, 0.0f, 0.0f, 0.0f);
                commandBuffer.pushConstants(
                    mPipelineLayout,
                    vk::ShaderStageFlagBits::eVertex |
                        vk::ShaderStageFlagBits::eFragment,
                    0,
                    sizeof(ShadowPushConstant),
                    &pc);

                drawScene(ShadowListForSpot(i));
            }

            commandBuffer.endRenderPass();
            mDevice->EndDebugLabel(commandBuffer);
        }

        mDevice->EndDebugLabel(commandBuffer);
    }

    void ShadowPass::renderPoints(const skr::Arc<CommandPool>& commandPool,
                                  const DrawListFn&            drawScene) const
    {
        if (mPointFramebuffers.empty() || !mPointRenderPass)
            return;

        auto commandBuffer = commandPool->GetCommandBuffer();
        mDevice->BeginDebugLabel(commandBuffer, DebugLabel::ShadowPoints);

        const auto viewport =
            vk::Viewport()
                .setX(0.0f)
                .setY(0.0f)
                .setWidth(static_cast<float>(mPointResolution))
                .setHeight(static_cast<float>(mPointResolution))
                .setMinDepth(0.0f)
                .setMaxDepth(1.0f);

        const auto scissor = vk::Rect2D().setOffset({ 0, 0 }).setExtent(
            { mPointResolution, mPointResolution });

        const auto clearValue = vk::ClearValue().setDepthStencil(
            vk::ClearDepthStencilValue().setDepth(
                HasFlag(mFreyaOptions->renderFlags, RenderFlags::ReverseZ)
                    ? 0.0f
                    : 1.0f));

        const auto pointSlotCount =
            static_cast<std::uint32_t>(mPointFramebuffers.size());

        for (std::uint32_t p = 0; p < pointSlotCount; ++p)
        {
            const bool active    = p < mActivePointCount;
            const bool redraw    = active && mPointNeedRedraw[p];
            const bool clearOnly = mPointNeedClear[p];

            if (!redraw && !clearOnly)
                continue;

            const auto      posFar = mShadowData.pointLightPosFar[p];
            const glm::vec3 position(posFar);
            const auto      far = posFar.w;

            char label[64];
            std::snprintf(label, sizeof(label), "Point Shadow %u%s", p,
                          redraw ? "" : " (clear)");
            mDevice->BeginDebugLabel(
                commandBuffer, label, DebugLabel::ShadowColor);

            commandBuffer.beginRenderPass(
                vk::RenderPassBeginInfo()
                    .setRenderPass(mPointRenderPass)
                    .setFramebuffer(mPointFramebuffers[p])
                    .setRenderArea(scissor)
                    .setClearValues(clearValue),
                vk::SubpassContents::eInline);

            if (redraw)
            {
                commandBuffer.bindPipeline(vk::PipelineBindPoint::eGraphics,
                                           mPointPipeline);
                bindBoneDescriptorSet(commandBuffer);
                bindShadowUboSet(commandBuffer);
                commandBuffer.setViewport(0, 1, &viewport);
                commandBuffer.setScissor(0, 1, &scissor);

                ShadowPushConstant pc {};
                pc.lightVP        = computePointCullViewProj(position, far);
                pc.lightPosFar    = posFar;
                pc.reverseZAndPad = glm::vec4(
                    mShadowData.reverseZ.x, static_cast<float>(p), 0.0f, 0.0f);
                commandBuffer.pushConstants(
                    mPipelineLayout,
                    vk::ShaderStageFlagBits::eVertex |
                        vk::ShaderStageFlagBits::eFragment,
                    0,
                    sizeof(ShadowPushConstant),
                    &pc);

                drawScene(ShadowListForPoint(p));
                mPointHasContent[p] = true;
            }
            else
            {
                mPointHasContent[p] = false;
            }

            mPointNeedClear[p] = false;

            commandBuffer.endRenderPass();
            mDevice->EndDebugLabel(commandBuffer);
        }

        mDevice->EndDebugLabel(commandBuffer);
    }
} // namespace FREYA_NAMESPACE
