#include "Freya/Core/Passes/AutoExposurePass.hpp"

#include "Freya/Core/Vulkan/DebugLabels.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace FREYA_NAMESPACE
{
    namespace
    {
        // Must match the push constant blocks of the two compute shaders.
        struct HistogramPush
        {
            float         minLog2Lum;
            float         maxLog2Lum;
            std::uint32_t width;
            std::uint32_t height;
            float         log2PreExposure;
            std::uint32_t skipBlack;
        };
        static_assert(sizeof(HistogramPush) == 24);

        struct ResolvePush
        {
            float         minLog2Lum;
            float         maxLog2Lum;
            float         lowPercentile;
            float         highPercentile;
            float         compensationEv;
            float         minEv;
            float         maxEv;
            float         speedUp;
            float         speedDown;
            float         deltaSeconds;
            float         preExposure;
            float         manualEv100;
            std::uint32_t snap;
        };
        static_assert(sizeof(ResolvePush) == 52);

        constexpr std::uint32_t kHistogramGroupSize = 16;

        void storageBarrier(
            const vk::CommandBuffer& cb, vk::PipelineStageFlags srcStage,
            vk::AccessFlags srcAccess, vk::PipelineStageFlags dstStage,
            vk::AccessFlags dstAccess, const vk::Buffer* buffers,
            std::uint32_t count)
        {
            std::array<vk::BufferMemoryBarrier, 4> barriers {};
            for (std::uint32_t i = 0; i < count && i < barriers.size(); ++i)
            {
                barriers[i] =
                    vk::BufferMemoryBarrier()
                        .setSrcAccessMask(srcAccess)
                        .setDstAccessMask(dstAccess)
                        .setSrcQueueFamilyIndex(VK_QUEUE_FAMILY_IGNORED)
                        .setDstQueueFamilyIndex(VK_QUEUE_FAMILY_IGNORED)
                        .setBuffer(buffers[i])
                        .setOffset(0)
                        .setSize(VK_WHOLE_SIZE);
            }
            cb.pipelineBarrier(srcStage, dstStage, {}, 0, nullptr, count,
                               barriers.data(), 0, nullptr);
        }
    } // namespace

    AutoExposurePass::AutoExposurePass(const skr::Arc<Device>& device,
                                       AutoExposureResources   resources,
                                       const std::uint32_t     frameCount) :
        mDevice(device), mFrameCount(frameCount),
        mResources(std::move(resources)),
        mBoundScene(frameCount, vk::ImageView {}),
        mBoundSampler(frameCount, vk::Sampler {}), mMetered(frameCount, false)
    {
    }

    AutoExposurePass::~AutoExposurePass()
    {
        mDevice->WaitIdle();
        auto& vkDevice = mDevice->Get();

        vkDevice.destroyPipeline(mResources.histogramPipeline);
        vkDevice.destroyPipeline(mResources.resolvePipeline);
        vkDevice.destroyPipelineLayout(mResources.histogramLayout);
        vkDevice.destroyPipelineLayout(mResources.resolveLayout);
        vkDevice.destroyDescriptorPool(mResources.descriptorPool);
        vkDevice.destroyDescriptorSetLayout(mResources.histogramSetLayout);
        vkDevice.destroyDescriptorSetLayout(mResources.resolveSetLayout);
    }

    void AutoExposurePass::bindScene(const std::uint32_t    frameIndex,
                                     const skr::Arc<Image>& sceneImage,
                                     const vk::Sampler      sampler)
    {
        const auto view = sceneImage->GetImageView();
        if (mBoundScene[frameIndex] == view &&
            mBoundSampler[frameIndex] == sampler)
            return;

        mBoundScene[frameIndex]   = view;
        mBoundSampler[frameIndex] = sampler;

        auto sceneInfo =
            vk::DescriptorImageInfo()
                .setImageLayout(vk::ImageLayout::eShaderReadOnlyOptimal)
                .setImageView(view)
                .setSampler(sampler);

        auto sceneWrite =
            vk::WriteDescriptorSet()
                .setDstSet(mResources.histogramSets[frameIndex])
                .setDstBinding(0)
                .setDescriptorType(vk::DescriptorType::eCombinedImageSampler)
                .setDescriptorCount(1)
                .setImageInfo(sceneInfo);

        mDevice->Get().updateDescriptorSets(sceneWrite, nullptr);
    }

    void AutoExposurePass::Execute(
        const skr::Arc<CommandPool>& commandPool,
        const std::uint32_t frameIndex, const skr::Arc<Image>& sceneImage,
        const vk::Sampler sampler, const vk::Extent2D extent,
        const AutoExposureParams& params, const float deltaSeconds)
    {
        if (frameIndex >= mFrameCount || extent.width == 0 ||
            extent.height == 0)
            return;

        bindScene(frameIndex, sceneImage, sampler);

        const auto cb = commandPool->GetCommandBuffer();
        mDevice->BeginDebugLabel(cb, DebugLabel::AutoExposure);

        // Clear the global histogram. The transfer write must finish before
        // the histogram shader's atomics.
        const auto histogram = mResources.histogram->Get();
        // One histogram serves every frame slot: the previous frame may still
        // be filling or reading it.
        storageBarrier(cb,
                       vk::PipelineStageFlagBits::eComputeShader |
                           vk::PipelineStageFlagBits::eTransfer,
                       vk::AccessFlagBits::eShaderWrite |
                           vk::AccessFlagBits::eTransferWrite,
                       vk::PipelineStageFlagBits::eTransfer,
                       vk::AccessFlagBits::eTransferWrite, &histogram, 1);
        cb.fillBuffer(histogram, 0, VK_WHOLE_SIZE, 0u);
        storageBarrier(
            cb, vk::PipelineStageFlagBits::eTransfer,
            vk::AccessFlagBits::eTransferWrite,
            vk::PipelineStageFlagBits::eComputeShader,
            vk::AccessFlagBits::eShaderRead | vk::AccessFlagBits::eShaderWrite,
            &histogram, 1);

        // Physical ranges are EV100: the bins cover the same luminances.
        const bool  physical   = params.preExposure > 0.0f;
        const float offset     = physical ? -AutoExposureEv100(0.0f) : 0.0f;
        const float minLog2Lum = params.minLog2Lum + offset;
        const float maxLog2Lum = params.maxLog2Lum + offset;

        const HistogramPush histogramPush {
            minLog2Lum,
            maxLog2Lum,
            extent.width,
            extent.height,
            physical ? std::log2(params.preExposure) : 0.0f,
            physical ? 1u : 0u,
        };
        cb.bindPipeline(vk::PipelineBindPoint::eCompute,
                        mResources.histogramPipeline);
        cb.bindDescriptorSets(
            vk::PipelineBindPoint::eCompute, mResources.histogramLayout, 0, 1,
            &mResources.histogramSets[frameIndex], 0, nullptr);
        cb.pushConstants(mResources.histogramLayout,
                         vk::ShaderStageFlagBits::eCompute, 0,
                         sizeof(histogramPush), &histogramPush);
        cb.dispatch(
            (extent.width + kHistogramGroupSize - 1) / kHistogramGroupSize,
            (extent.height + kHistogramGroupSize - 1) / kHistogramGroupSize, 1);

        storageBarrier(cb, vk::PipelineStageFlagBits::eComputeShader,
                       vk::AccessFlagBits::eShaderWrite,
                       vk::PipelineStageFlagBits::eComputeShader,
                       vk::AccessFlagBits::eShaderRead, &histogram, 1);

        if (physical && mEmpty)
            mSnapFrames = mFrameCount + 1;
        mEmpty          = false;
        const bool snap = mSnapFrames > 0;
        if (snap)
            --mSnapFrames;
        mMetered[frameIndex] = physical;

        const ResolvePush resolvePush {
            minLog2Lum,
            maxLog2Lum,
            params.lowPercentile,
            params.highPercentile,
            params.compensationEv,
            params.minEv,
            params.maxEv,
            params.speedUp,
            params.speedDown,
            deltaSeconds,
            params.preExposure,
            params.manualEv100,
            snap ? 1u : 0u,
        };
        cb.bindPipeline(vk::PipelineBindPoint::eCompute,
                        mResources.resolvePipeline);
        cb.bindDescriptorSets(
            vk::PipelineBindPoint::eCompute, mResources.resolveLayout, 0, 1,
            &mResources.resolveSets[frameIndex], 0, nullptr);
        cb.pushConstants(mResources.resolveLayout,
                         vk::ShaderStageFlagBits::eCompute, 0,
                         sizeof(resolvePush), &resolvePush);
        cb.dispatch(1, 1, 1);

        // The adapted state feeds the next frame's resolve. This frame's
        // multiplier feeds the composite (fragment stage) later in the same
        // command buffer.
        const std::array outputs {
            mResources.state->Get(),
            mResources.results[frameIndex]->Get(),
        };
        storageBarrier(cb, vk::PipelineStageFlagBits::eComputeShader,
                       vk::AccessFlagBits::eShaderWrite,
                       vk::PipelineStageFlagBits::eComputeShader |
                           vk::PipelineStageFlagBits::eFragmentShader,
                       vk::AccessFlagBits::eShaderRead, outputs.data(),
                       static_cast<std::uint32_t>(outputs.size()));
        if (physical)
            storageBarrier(cb, vk::PipelineStageFlagBits::eComputeShader,
                           vk::AccessFlagBits::eShaderWrite,
                           vk::PipelineStageFlagBits::eHost,
                           vk::AccessFlagBits::eHostRead, &outputs[1], 1);

        mDevice->EndDebugLabel(cb);
    }

    std::optional<float> AutoExposurePass::ReadExposure(
        const std::uint32_t frameIndex) const
    {
        if (frameIndex >= mFrameCount || !mMetered[frameIndex])
            return std::nullopt;

        const auto& result = mResources.results[frameIndex];
        result->InvalidateForHostRead();
        float exposure = 0.0f;
        std::memcpy(
            &exposure,
            static_cast<const std::byte*>(result->GetMapped()) + sizeof(float),
            sizeof(exposure));
        if (!(exposure > 0.0f) || !std::isfinite(exposure))
            return std::nullopt;
        return exposure;
    }

    void AutoExposurePass::ResetOutput(const skr::Arc<CommandPool>& commandPool,
                                       const std::uint32_t          frameIndex)
    {
        if (frameIndex >= mFrameCount)
            return;

        constexpr std::uint32_t kOneBits = 0x3f800000u; // bit pattern of 1.0f
        const auto              cb       = commandPool->GetCommandBuffer();
        mDevice->BeginDebugLabel(cb, DebugLabel::AutoExposure);

        const auto state  = mResources.state->Get();
        const auto result = mResources.results[frameIndex]->Get();
        // The state is shared by the frame slots, like the histogram.
        storageBarrier(cb,
                       vk::PipelineStageFlagBits::eComputeShader |
                           vk::PipelineStageFlagBits::eTransfer,
                       vk::AccessFlagBits::eShaderWrite |
                           vk::AccessFlagBits::eTransferWrite,
                       vk::PipelineStageFlagBits::eTransfer,
                       vk::AccessFlagBits::eTransferWrite, &state, 1);
        cb.fillBuffer(state, 0, VK_WHOLE_SIZE, 0u);
        cb.fillBuffer(result, 0, VK_WHOLE_SIZE, kOneBits);
        std::fill(mMetered.begin(), mMetered.end(), false);
        mEmpty = true;

        const std::array outputs { state, result };
        storageBarrier(cb, vk::PipelineStageFlagBits::eTransfer,
                       vk::AccessFlagBits::eTransferWrite,
                       vk::PipelineStageFlagBits::eComputeShader |
                           vk::PipelineStageFlagBits::eFragmentShader,
                       vk::AccessFlagBits::eShaderRead, outputs.data(),
                       static_cast<std::uint32_t>(outputs.size()));

        mDevice->EndDebugLabel(cb);
    }

    skr::Arc<Buffer> AutoExposurePass::GetExposureBuffer(
        const std::uint32_t frameIndex) const
    {
        if (frameIndex >= mResources.results.size())
            return {};
        return mResources.results[frameIndex];
    }
} // namespace FREYA_NAMESPACE
