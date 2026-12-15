#pragma once

#include "Freya/Export.hpp"

#include "Freya/Config.hpp"

#include <cstddef>
#include <memory>

namespace FREYA_NAMESPACE
{
    /**
     * @brief CPU-side result of a model import, ready to be committed.
     *
     * Produced by MeshPool::PrepareModelFromFile / PrepareModelFromMemory,
     * which may run on any thread: they read the file and build vertex and
     * LOD index data but create no GPU objects. MeshPool::CommitModel turns
     * it into materials, textures and meshes and must run on the GPU thread.
     *
     * Move-only. Committing consumes it.
     */
    class FRA_API PreparedModel
    {
      public:
        /// Opaque import state; defined in MeshPool.cpp.
        struct Impl;

        PreparedModel();
        ~PreparedModel();
        PreparedModel(PreparedModel&& other) noexcept;
        PreparedModel& operator=(PreparedModel&& other) noexcept;
        PreparedModel(const PreparedModel&)            = delete;
        PreparedModel& operator=(const PreparedModel&) = delete;

        /// False for a failed import or a model already committed.
        [[nodiscard]] bool IsValid() const;

        /// Number of submeshes that CommitModel will create.
        [[nodiscard]] std::size_t SubmeshCount() const;

      private:
        friend class MeshPool;

        std::unique_ptr<Impl> mImpl;
    };
} // namespace FREYA_NAMESPACE
