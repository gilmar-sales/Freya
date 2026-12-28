#pragma once

#include "Freya/Core/Passes/CloudPass.hpp"
#include "Freya/Core/Vulkan/CommandPool.hpp"
#include "Freya/Core/Vulkan/Device.hpp"
#include "Freya/EngineOptions.hpp"
#include "Freya/WindowOptions.hpp"

namespace FREYA_NAMESPACE
{
    /// Builds the volumetric cloud pass: bakes the noise volumes once
    /// (blocking, on the graphics queue), then creates the march pipeline and
    /// the per-frame sets. Called only while clouds are enabled.
    class CloudPassBuilder
    {
      public:
        CloudPassBuilder(const skr::Arc<Device>&               device,
                         const skr::Arc<WindowOptions>&        freyaOptions,
                         const skr::Arc<EngineOptions>&        engineOptions,
                         const skr::Arc<skr::ServiceProvider>& serviceProvider);

        /// @param commandPool Used for the one-time noise bake only.
        skr::Arc<CloudPass> Build(const skr::Arc<CommandPool>& commandPool);

      private:
        skr::Arc<Device>               mDevice;
        skr::Arc<WindowOptions>        mWindowOptions;
        skr::Arc<EngineOptions>        mEngineOptions;
        skr::Arc<skr::ServiceProvider> mServiceProvider;
    };
} // namespace FREYA_NAMESPACE
