#pragma once

#include "Freya/Core/Passes/VolumetricPass.hpp"
#include "Freya/Core/Vulkan/Device.hpp"
#include "Freya/FreyaOptions.hpp"

namespace FREYA_NAMESPACE
{
    /// Builds the froxel volumetric pass: one compute pipeline, its per-frame
    /// output sets and a linear sampler for the lighting pass.
    class VolumetricPassBuilder
    {
      public:
        VolumetricPassBuilder(
            const skr::Arc<Device>&               device,
            const skr::Arc<FreyaOptions>&         freyaOptions,
            const skr::Arc<skr::ServiceProvider>& serviceProvider);

        /**
         * @param lightingSetLayout Set layout of the deferred lighting set
         *        (set 0), which the compute pipeline binds as is.
         */
        skr::Arc<VolumetricPass> Build(
            vk::DescriptorSetLayout lightingSetLayout);

      private:
        skr::Arc<Device>               mDevice;
        skr::Arc<FreyaOptions>         mFreyaOptions;
        skr::Arc<skr::ServiceProvider> mServiceProvider;
    };
} // namespace FREYA_NAMESPACE
