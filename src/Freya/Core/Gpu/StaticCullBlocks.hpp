#pragma once

#include "Freya/Asset/GpuScene.hpp"
#include "Freya/Asset/SceneTransform.hpp"
#include "Freya/Config.hpp"
#include "Freya/Math/Geometry.hpp"
#include "Freya/Math/Math.hpp"

#include <cstdint>
#include <span>
#include <vector>

namespace FREYA_NAMESPACE
{
    /**
     * @brief Coarse CPU frustum culling of the static instances.
     *
     * Build() orders the visible static slots along a Morton curve and cuts
     * the order into blocks of kBlockSize, each with a world AABB. Cull()
     * writes the slots of the blocks that touch the frustum; the GPU then
     * culls those one by one. The test is conservative: it never drops an
     * instance the GPU test would keep.
     */
    class StaticCullBlocks
    {
      public:
        static constexpr std::uint32_t kBlockSize = 64;

        /// @param meshBounds Local bounds by mesh ID. Instances of a mesh
        /// past the end are never culled.
        void Build(std::span<const SceneInstance>  instances,
                   std::span<const SceneTransform> transforms,
                   std::span<const Aabb>           meshBounds);

        /**
         * @param outIds Receives the slots; needs room for InstanceCount().
         * @param visibleBlocks Receives the number of blocks kept.
         * @return Number of slots written.
         */
        std::uint32_t Cull(const Mat4& viewProj, std::uint32_t* outIds,
                           std::uint32_t& visibleBlocks) const;

        /// Slots that are not hidden, as of the last Build().
        [[nodiscard]] std::uint32_t InstanceCount() const
        {
            return static_cast<std::uint32_t>(mOrder.size());
        }

        [[nodiscard]] std::uint32_t BlockCount() const { return mBlockCount; }

      private:
        /// Four block AABBs (centre and extents), one SIMD register each.
        struct alignas(16) Lanes
        {
            float cx[4] {}, cy[4] {}, cz[4] {};
            float ex[4] {}, ey[4] {}, ez[4] {};
        };

        std::vector<std::uint32_t> mOrder; ///< slots, block after block
        std::vector<Lanes>         mLanes;
        std::uint32_t              mBlockCount = 0;
    };

} // namespace FREYA_NAMESPACE
