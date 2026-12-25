#pragma once

#include "Freya/Compute/ComputeShader.hpp"

namespace FREYA_NAMESPACE
{
    /// Each dispatch captures bindings and constants at record time.
    class FRA_API ComputeCommandList
    {
      public:
        explicit ComputeCommandList(const skr::Arc<ComputeHost>& host);
        ~ComputeCommandList();
        ComputeCommandList(ComputeCommandList&&) noexcept;

        void Dispatch(const skr::Arc<ComputeShader>& shader, std::uint32_t x,
                      std::uint32_t y = 1, std::uint32_t z = 1);
        void DispatchThreads(const skr::Arc<ComputeShader>& shader,
                             std::uint32_t x, std::uint32_t y = 1,
                             std::uint32_t z = 1);
        void DispatchIndirect(const skr::Arc<ComputeShader>&    shader,
                              const skr::Arc<ComputeRawBuffer>& args);

        /// Enqueue this list as a unit. The list stage overrides shader stages.
        void Submit(ComputeStage stage = ComputeStage::BeforeRendering);

      private:
        friend class ComputeShader;
        struct Impl;
        std::unique_ptr<Impl> mImpl;
    };
} // namespace FREYA_NAMESPACE
