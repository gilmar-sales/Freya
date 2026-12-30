#pragma once

#include "Freya/Asset/GpuScene.hpp"
#include "Freya/Asset/SceneInstanceUpload.hpp"
#include "Freya/Asset/SceneTransform.hpp"
#include "Freya/Config.hpp"
#include "Freya/Scene/AssetHandle.hpp"

#include <cstdint>
#include <functional>
#include <span>
#include <vector>

namespace FREYA_NAMESPACE
{
    /// Mirrored transforms flip the winding, so their front faces would be
    /// culled: they draw double-sided, like double-sided materials.
    [[nodiscard]] inline bool IsDoubleSidedInstance(
        const SceneTransform& transform, const bool materialDoubleSided)
    {
        const auto& s = transform.scale;
        return (s.x * s.y * s.z) < 0.0f || materialDoubleSided;
    }

    /// Slots [first, first + count) of the static region.
    struct StaticRange
    {
        std::uint32_t first = 0;
        std::uint32_t count = 0;
    };

    /**
     * @brief CPU side of the static batches: the region [0, Capacity()) of
     * the GPU instance arrays.
     *
     * Every slot is either a live instance or a Hidden hole. Each change is
     * recorded as a dirty range for every frame in flight, because each frame
     * has its own GPU copy.
     */
    class StaticInstanceStore
    {
      public:
        /// True when the material is double-sided.
        using SideQuery = std::function<bool(std::uint32_t materialId)>;

        /// @p isBlended routes instances of blended materials to the
        /// translucent pass; unset, only the instance's own flag does.
        StaticInstanceStore(std::uint32_t frameCount, SideQuery isDoubleSided,
                            SideQuery isBlended = {});

        [[nodiscard]] StaticInstancesHandle Create(
            std::span<const SceneInstanceUpload> instances);
        bool Update(StaticInstancesHandle                handle,
                    std::span<const SceneInstanceUpload> instances);
        bool SetVisible(StaticInstancesHandle handle, bool visible);
        bool Destroy(StaticInstancesHandle handle);

        /// Re-reads what every instance takes from its material.
        void RefreshSidedness();

        [[nodiscard]] std::uint32_t                   Capacity() const;
        [[nodiscard]] std::span<const SceneInstance>  Instances() const;
        [[nodiscard]] std::span<const SceneTransform> Transforms() const;

        /// Counts visible batches only.
        [[nodiscard]] std::uint32_t SingleSidedCount() const;
        [[nodiscard]] std::uint32_t TechniqueMask() const;

        [[nodiscard]] std::uint64_t Revision() const { return mRevision; }

        /// Sorted, merged and clipped to Capacity(); one union when there are
        /// many ranges.
        [[nodiscard]] std::vector<StaticRange> TakeDirty(std::uint32_t frame);
        void MarkAllDirty(std::uint32_t frame);

      private:
        struct Batch
        {
            std::uint32_t first = 0;
            std::uint32_t count = 0; ///< live instances at [first, first+count)
            /// Owned slots. [first + count, first + capacity) are holes.
            std::uint32_t capacity      = 0;
            std::uint32_t generation    = 0; ///< 0: unused slot
            std::uint32_t singleSided   = 0;
            std::uint32_t techniqueMask = 0;
            bool          visible       = true;
        };

        [[nodiscard]] Batch* find(StaticInstancesHandle handle);
        void setContents(Batch&                               batch,
                         std::span<const SceneInstanceUpload> instances);
        void writeBatch(Batch&                               batch,
                        std::span<const SceneInstanceUpload> instances);
        void writeHole(std::uint32_t slot);
        void grow(std::uint32_t newCapacity);
        [[nodiscard]] std::uint32_t allocate(std::uint32_t size);
        void releaseSlots(std::uint32_t first, std::uint32_t count);
        void insertFree(StaticRange range);
        void markDirty(StaticRange range);
        void shrinkIfUnused();

        SideQuery mIsDoubleSided;
        SideQuery mIsBlended;
        /// Per slot: the app asked for the translucent pass itself.
        std::vector<std::uint8_t>             mAskedTranslucent;
        std::vector<Batch>                    mBatches;
        std::vector<SceneInstance>            mInstances;
        std::vector<SceneTransform>           mTransforms;
        std::vector<SceneInstanceFlags>       mBaseFlags; ///< without Hidden
        std::vector<StaticRange>              mFree;      ///< sorted, merged
        std::vector<std::vector<StaticRange>> mDirty;     ///< per frame
        std::uint64_t                         mRevision = 0;
    };

} // namespace FREYA_NAMESPACE
