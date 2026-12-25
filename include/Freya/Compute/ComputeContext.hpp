#pragma once

#include "Freya/Compute/ComputeCommandList.hpp"

namespace FREYA_NAMESPACE
{
    /// Per-window compute queue. Use on the main thread via
    /// Renderer::GetCompute.
    class FRA_API ComputeContext
    {
      public:
        explicit ComputeContext(const skr::Arc<ComputeHost>& host);

        [[nodiscard]] skr::Arc<ComputeShader> CreateShader(std::string path);
        [[nodiscard]] skr::Arc<ComputeShader> CreateShader(
            ComputeShaderDesc desc);

        template <ShaderData T>
        [[nodiscard]] skr::Arc<ComputeBuffer<T>> CreateBuffer(std::size_t count)
        {
            if (!count || count > SIZE_MAX / sizeof(T))
                throw std::invalid_argument("Invalid compute element count");

            return skr::MakeArc<ComputeBuffer<T>>(allocate(count * sizeof(T)));
        }

        [[nodiscard]] skr::Arc<ComputeRawBuffer> CreateRawBuffer(
            std::size_t bytes);
        [[nodiscard]] skr::Arc<ComputeImage> CreateImage2D(
            ComputeImageDesc desc);
        [[nodiscard]] skr::Arc<ComputeImage> CreateImage3D(
            ComputeImageDesc desc, std::uint32_t depth);
        [[nodiscard]] ComputeCommandList Begin();
        [[nodiscard]] ComputeStats       Stats() const;

        /// Run all queued stages without drawing and wait for completion.
        void Flush();

      private:
        skr::Arc<ComputeRawBuffer::Storage> allocate(std::size_t bytes);
        skr::WeakArc<ComputeHost>           mHost;
    };
} // namespace FREYA_NAMESPACE
