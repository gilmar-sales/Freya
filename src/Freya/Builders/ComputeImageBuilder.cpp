#include "Freya/Builders/ComputeImageBuilder.hpp"

#include <algorithm>
#include <stdexcept>

namespace FREYA_NAMESPACE
{
    namespace
    {
        vk::Format ToVulkan(const ComputeFormat format)
        {
            switch (format)
            {
                case ComputeFormat::R32Float:
                    return vk::Format::eR32Sfloat;
                case ComputeFormat::RGBA16Float:
                    return vk::Format::eR16G16B16A16Sfloat;
                case ComputeFormat::RGBA32Float:
                    return vk::Format::eR32G32B32A32Sfloat;
                case ComputeFormat::RGBA8:
                    return vk::Format::eR8G8B8A8Unorm;
            }
            throw std::invalid_argument("Invalid compute image format");
        }
    } // namespace

    skr::Arc<ComputeImage::Storage> ComputeImageBuilder::Build() const
    {
        const auto limit = mVolume ? mLimits.maxImageDimension3D
                                   : mLimits.maxImageDimension2D;
        if (mDesc.width == 0 || mDesc.height == 0 || mDepth == 0 ||
            std::max({ mDesc.width, mDesc.height, mDepth }) > limit)
            throw std::invalid_argument("Invalid compute image size");

        auto result    = skr::MakeArc<ComputeImage::Storage>();
        result->device = mDevice;
        result->format = ToVulkan(mDesc.format);
        result->extent = vk::Extent3D(mDesc.width, mDesc.height, mDepth);
        result->volume = mVolume;

        const auto features = mDevice->GetPhysicalDevice()
                                  ->Get()
                                  .getFormatProperties(result->format)
                                  .optimalTilingFeatures;
        using Feature = vk::FormatFeatureFlagBits;
        if (!(features & Feature::eStorageImage))
            throw std::runtime_error("Unsupported compute image format");

        using Usage = vk::ImageUsageFlagBits;
        const vk::ImageCreateInfo info(
            {}, mVolume ? vk::ImageType::e3D : vk::ImageType::e2D,
            result->format, result->extent, 1, 1, vk::SampleCountFlagBits::e1,
            vk::ImageTiling::eOptimal,
            Usage::eStorage | Usage::eSampled | Usage::eTransferDst);
        result->image = mDevice->GetAllocator()->CreateImage(
            static_cast<VkImageCreateInfo>(info), 1.0f);

        const auto device = mDevice->Get();
        result->view      = device.createImageView(
            { {},
              result->image.image,
              mVolume ? vk::ImageViewType::e3D : vk::ImageViewType::e2D,
              result->format,
              {},
              { vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1 } });

        // Some float formats cannot be filtered linearly.
        const auto filter = features & Feature::eSampledImageFilterLinear
                                ? vk::Filter::eLinear
                                : vk::Filter::eNearest;
        result->sampler = device.createSampler(vk::SamplerCreateInfo()
                                                   .setMagFilter(filter)
                                                   .setMinFilter(filter));
        return result;
    }
} // namespace FREYA_NAMESPACE
