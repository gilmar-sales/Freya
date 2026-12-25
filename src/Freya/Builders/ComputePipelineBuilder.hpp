#pragma once

#include "Freya/Core/Vulkan/Device.hpp"

#include <array>
#include <string>
#include <vector>

namespace FREYA_NAMESPACE
{
    /// One descriptor of set 0, as declared by the shader.
    struct ComputeSlot
    {
        std::uint32_t      binding = 0;
        vk::DescriptorType type {};
        vk::Format         imageFormat = vk::Format::eUndefined;
        bool               volume      = false;

        bool operator==(const ComputeSlot&) const = default;
    };

    /// Interface of a shader. Hot reload may not change it.
    struct ComputeLayout
    {
        std::vector<ComputeSlot> slots;
        std::uint32_t            constantsSize = 0;

        bool operator==(const ComputeLayout&) const = default;
    };

    struct ComputePipeline
    {
        skr::Arc<Device> device; // Declared first: destroyed last
        ComputeLayout    layout;

        std::array<std::uint32_t, 3> localSize {};
        std::vector<std::uint32_t>   code;

        vk::UniqueDescriptorSetLayout setLayout;
        vk::UniquePipelineLayout      pipelineLayout;
        vk::UniquePipeline            pipeline;
    };

    /// Builds a compute pipeline whose layout is reflected from the SPIR-V.
    class ComputePipelineBuilder
    {
      public:
        ComputePipelineBuilder(const skr::Arc<Device>&         device,
                               const vk::PhysicalDeviceLimits& limits) :
            mDevice(device), mLimits(limits)
        {
        }

        /// @throws std::invalid_argument for an unsupported shader interface.
        skr::Arc<ComputePipeline> Build(const std::string&         name,
                                        std::vector<std::uint32_t> code) const;

      private:
        void reflect(ComputePipeline& pipeline) const;
        void createLayouts(ComputePipeline& pipeline) const;

        skr::Arc<Device>         mDevice;
        vk::PhysicalDeviceLimits mLimits;
    };
} // namespace FREYA_NAMESPACE
