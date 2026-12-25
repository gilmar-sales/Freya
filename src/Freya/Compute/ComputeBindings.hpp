#pragma once

#include "Freya/Compute/ComputeHost.hpp"
#include "Freya/Compute/ComputeResources.hpp"
#include "Freya/Compute/ComputeShader.hpp"

#include <map>
#include <span>

namespace FREYA_NAMESPACE
{
    class ComputeDescriptors;

    /**
     * @brief Resources and push constants of one ComputeShader.
     *
     * Each dispatch captures them, so later changes leave it untouched. The
     * descriptor set is immutable and reused until a binding changes.
     */
    class ComputeBindings
    {
      public:
        explicit ComputeBindings(const skr::Arc<ComputeProgram>& program) :
            mProgram(program)
        {
        }

        void Bind(std::uint32_t binding, const ComputeRawBuffer& buffer);
        void Bind(std::uint32_t binding, const ComputeImage& image);
        void SetConstants(std::span<const std::byte> data);

        [[nodiscard]] ComputeCommand Dispatch(std::uint32_t x, std::uint32_t y,
                                              std::uint32_t z);
        [[nodiscard]] ComputeCommand DispatchThreads(std::uint32_t x,
                                                     std::uint32_t y,
                                                     std::uint32_t z);
        [[nodiscard]] ComputeCommand DispatchIndirect(
            const ComputeRawBuffer& args);

        const auto& Program() const { return mProgram; }

      private:
        struct Resource
        {
            skr::Arc<ComputeRawBuffer::Storage> buffer;
            skr::Arc<ComputeImage::Storage>     image;
        };

        const ComputeSlot& slot(std::uint32_t binding) const;
        ComputeCommand     command(
            std::function<void(vk::CommandBuffer)> dispatch);
        skr::Arc<ComputeDescriptors> descriptors();

        skr::Arc<ComputeProgram>          mProgram;
        std::map<std::uint32_t, Resource> mResources;
        std::vector<std::byte>            mConstants;
        skr::Arc<ComputeDescriptors>      mDescriptors;

        friend class ComputeDescriptors;
    };

    struct ComputeShader::Impl
    {
        ComputeBindings bindings;
        ComputeStage    stage;
    };
} // namespace FREYA_NAMESPACE
