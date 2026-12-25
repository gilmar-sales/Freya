#pragma once

#include "Freya/Compute/ComputeBuffer.hpp"
#include "Freya/Compute/ComputeImage.hpp"
#include "Freya/Compute/ComputeTypes.hpp"

namespace FREYA_NAMESPACE
{
    class ComputeProgram;

    /// A shared compute program with its own bindings and push constants.
    class FRA_API ComputeShader
    {
      public:
        explicit ComputeShader(const skr::Arc<ComputeProgram>& program,
                               ComputeStage                    stage);
        ~ComputeShader();

        /// Start with empty bindings while reusing the compiled pipeline.
        [[nodiscard]] skr::Arc<ComputeShader> CreateBindings() const;

        void Bind(std::uint32_t                     binding,
                  const skr::Arc<ComputeRawBuffer>& buffer);
        void Bind(std::uint32_t binding, const skr::Arc<ComputeImage>& image);

        template <ShaderData T>
        void SetConstants(const T& value)
        {
            SetConstantsBytes(std::as_bytes(std::span(&value, 1)));
        }

        void SetConstantsBytes(std::span<const std::byte> data);

        /// Enqueue workgroups at this shader's frame stage.
        void Dispatch(std::uint32_t x, std::uint32_t y = 1,
                      std::uint32_t z = 1) const;

        /// Round thread counts up to whole workgroups. Guard edge threads.
        void DispatchThreads(std::uint32_t x, std::uint32_t y = 1,
                             std::uint32_t z = 1) const;

        /// First three uint32 values give the workgroup counts.
        void DispatchIndirect(const skr::Arc<ComputeRawBuffer>& args) const;

      private:
        friend class ComputeCommandList;
        struct Impl;
        std::unique_ptr<Impl> mImpl;
    };
} // namespace FREYA_NAMESPACE
