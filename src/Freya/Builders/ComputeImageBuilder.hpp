#pragma once

#include "Freya/Compute/ComputeResources.hpp"
#include "Freya/Compute/ComputeTypes.hpp"

namespace FREYA_NAMESPACE
{
    /// Allocates a storage image. Its layout is still eUndefined.
    class ComputeImageBuilder
    {
      public:
        ComputeImageBuilder(const skr::Arc<Device>&         device,
                            const vk::PhysicalDeviceLimits& limits) :
            mDevice(device), mLimits(limits)
        {
        }

        ComputeImageBuilder& SetDesc(const ComputeImageDesc& desc)
        {
            mDesc = desc;
            return *this;
        }

        /// Build a 3D image with @p depth slices.
        ComputeImageBuilder& SetDepth(const std::uint32_t depth)
        {
            mDepth  = depth;
            mVolume = true;
            return *this;
        }

        [[nodiscard]] skr::Arc<ComputeImage::Storage> Build() const;

      private:
        skr::Arc<Device>         mDevice;
        vk::PhysicalDeviceLimits mLimits;
        ComputeImageDesc         mDesc;
        std::uint32_t            mDepth  = 1;
        bool                     mVolume = false;
    };
} // namespace FREYA_NAMESPACE
