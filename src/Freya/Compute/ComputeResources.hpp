#pragma once

#include "Freya/Asset/TexturePool.hpp"
#include "Freya/Builders/ComputePipelineBuilder.hpp"
#include "Freya/Compute/ComputeBuffer.hpp"
#include "Freya/Compute/ComputeImage.hpp"
#include "Freya/Core/Vulkan/Buffer.hpp"

#include <string>

namespace FREYA_NAMESPACE
{
    class ComputeHost;

    /// A shader file, shared by every ComputeShader created from it.
    class ComputeProgram
    {
      public:
        skr::WeakArc<ComputeHost> host;
        std::string               path;
        std::string               name;
        skr::Arc<ComputePipeline> pipeline; ///< Replaced by hot reload
    };

    struct ComputeRawBuffer::Storage
    {
        skr::WeakArc<ComputeHost> host;
        skr::Arc<Buffer>          buffer;
    };

    /// Kept in eShaderReadOnlyOptimal between commands.
    struct ComputeImage::Storage
    {
        Storage() = default;
        ~Storage();

        Storage(const Storage&)            = delete;
        Storage& operator=(const Storage&) = delete;

        skr::WeakArc<ComputeHost> host;
        skr::Arc<Device>          device;
        skr::Arc<TexturePool>     textures;

        ImageAllocation image {};
        vk::ImageView   view {};
        vk::Sampler     sampler {};
        vk::Format      format = vk::Format::eUndefined;
        vk::Extent3D    extent {};
        bool            volume = false;
        TextureHandle   texture {}; ///< Set by AsTexture
    };
} // namespace FREYA_NAMESPACE
