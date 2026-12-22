#pragma once

#include "Freya/Core/Passes/VolumetricPass.hpp"
#include "Freya/Core/Vulkan/Device.hpp"
#include "Freya/EngineOptions.hpp"
#include "Freya/WindowOptions.hpp"

namespace FREYA_NAMESPACE
{
    /// Builds the froxel volumetric pass: one compute pipeline, its per-frame
    /// output sets and a linear sampler for the lighting pass.
    class VolumetricPassBuilder
    {
      public:
        VolumetricPassBuilder(
            const skr::Arc<Device>&               device,
            const skr::Arc<WindowOptions>&        freyaOptions,
            const skr::Arc<EngineOptions>&        engineOptions,
            const skr::Arc<skr::ServiceProvider>& serviceProvider);

        /**
         * @param lightingSetLayout Set layout of the deferred lighting set
         *        (set 0), which the compute pipeline binds as is.
         */
        skr::Arc<VolumetricPass> Build(
            vk::DescriptorSetLayout lightingSetLayout);

      private:
        skr::Arc<Device>               mDevice;
        skr::Arc<WindowOptions>        mWindowOptions;
        skr::Arc<EngineOptions>        mEngineOptions;
        skr::Arc<skr::ServiceProvider> mServiceProvider;
    };
} // namespace FREYA_NAMESPACE
