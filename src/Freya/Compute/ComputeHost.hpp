#pragma once

#include "Freya/Compute/ComputeContext.hpp"
#include "Freya/Compute/ComputeResources.hpp"
#include "Freya/Core/Vulkan/Device.hpp"

#include <map>

namespace FREYA_NAMESPACE
{
    class ShaderLibrary;
    class TexturePool;

    /// Captures keep all referenced resources alive through the frame fence.
    struct ComputeCommand
    {
        std::function<void(vk::CommandBuffer)> record;
        std::function<void()>                  complete;
        bool                                   dispatch = false;
    };

    using ComputeCommands = std::vector<ComputeCommand>;

    /// Owns the pending work and submitted frame slots of one renderer.
    class ComputeHost : public skr::enable_arc_from_this<ComputeHost>
    {
      public:
        ComputeHost(const skr::Arc<Device>&               device,
                    const skr::Arc<skr::ServiceProvider>& services,
                    std::uint32_t                         frameCount);

        static skr::Arc<ComputeHost> Lock(
            const skr::WeakArc<ComputeHost>& host);
        skr::Arc<ComputeProgram> Program(const ComputeShaderDesc& desc);
        void                     Reload();

        /// Take a new image and clear it before the next commands run.
        skr::Arc<ComputeImage> Adopt(
            const skr::Arc<ComputeImage::Storage>& storage);

        void Enqueue(ComputeStage stage, ComputeCommand command);
        void Enqueue(ComputeStage stage, ComputeCommands commands);
        void Record(ComputeStage stage, vk::CommandBuffer cmd,
                    std::uint32_t slot);
        void Submitted(std::uint32_t slot);
        void Collect(std::uint32_t slot);
        void Flush();

        const auto&  GetDevice() const { return mDevice; }
        const auto&  Limits() const { return mLimits; }
        const auto&  Textures() const { return mTextures; }
        ComputeStats Stats() const { return mStats; }

      private:
        struct Frame
        {
            ComputeCommands commands;
            bool            submitted = false;
        };

        void record(vk::CommandBuffer cmd, const ComputeCommands& commands);
        void build(ComputeProgram& program);

        skr::Arc<Device>                                    mDevice;
        skr::Arc<ShaderLibrary>                             mLibrary;
        skr::Arc<TexturePool>                               mTextures;
        skr::Arc<skr::Logger<ComputeHost>>                  mLogger;
        vk::PhysicalDeviceLimits                            mLimits;
        std::string                                         mRoot;
        ComputeStats                                        mStats;
        std::map<std::string, skr::WeakArc<ComputeProgram>> mPrograms;
        ComputeCommands                                     mSetup;
        std::map<ComputeStage, ComputeCommands>             mPending;
        std::vector<Frame>                                  mFrames;
    };
} // namespace FREYA_NAMESPACE
