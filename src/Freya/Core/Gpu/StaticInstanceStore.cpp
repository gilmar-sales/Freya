#include "Freya/Core/Gpu/StaticInstanceStore.hpp"

#include "Freya/Core/Limits.hpp"

#include <algorithm>
#include <atomic>

namespace FREYA_NAMESPACE
{
    namespace
    {
        /// Capacity grows in whole granules, so small edits keep the region
        /// (and the frame buffers that hold it) the same size.
        constexpr std::uint32_t kGranule = 1024;

        /// Past this many ranges a frame's dirty list collapses to one union;
        /// it bounds the list of a frame that is not synced for a while.
        constexpr std::size_t kMaxDirtyRanges = 16;

        /// Process-wide, so handles from another store (or from before a
        /// device recreation) never match. 0 is reserved for unused slots.
        std::uint32_t NextGeneration()
        {
            static std::atomic<std::uint32_t> counter { 0 };
            std::uint32_t                     generation = 0;
            do
            {
                generation =
                    counter.fetch_add(1, std::memory_order_relaxed) + 1u;
            } while (generation == 0);
            return generation;
        }

        void CollapseToUnion(std::vector<StaticRange>& ranges)
        {
            if (ranges.size() <= 1)
                return;
            std::uint32_t lo  = ranges.front().first;
            std::uint32_t end = 0;
            for (const auto& r : ranges)
            {
                lo  = std::min(lo, r.first);
                end = std::max(end, r.first + r.count);
            }
            ranges.assign(1, StaticRange { lo, end - lo });
        }

        SceneInstanceFlags Compose(const SceneInstanceFlags base,
                                   const bool               visible)
        {
            if (visible)
                return base;
            return (base & ~SceneInstanceFlags::CastShadows) |
                   SceneInstanceFlags::Hidden;
        }
    } // namespace

    StaticInstanceStore::StaticInstanceStore(const std::uint32_t frameCount,
                                             SideQuery           isDoubleSided,
                                             SideQuery           isBlended) :
        mIsDoubleSided(std::move(isDoubleSided)),
        mIsBlended(std::move(isBlended)), mDirty(std::max(1u, frameCount))
    {
    }

    std::uint32_t StaticInstanceStore::Capacity() const
    {
        return static_cast<std::uint32_t>(mInstances.size());
    }

    std::span<const SceneInstance> StaticInstanceStore::Instances() const
    {
        return mInstances;
    }

    std::span<const SceneTransform> StaticInstanceStore::Transforms() const
    {
        return mTransforms;
    }

    std::uint32_t StaticInstanceStore::SingleSidedCount() const
    {
        std::uint32_t total = 0;
        for (const auto& batch : mBatches)
        {
            if (batch.generation != 0 && batch.visible)
                total += batch.singleSided;
        }
        return total;
    }

    std::uint32_t StaticInstanceStore::TechniqueMask() const
    {
        std::uint32_t mask = 0;
        for (const auto& batch : mBatches)
        {
            if (batch.generation != 0 && batch.visible)
                mask |= batch.techniqueMask;
        }
        return mask;
    }

    StaticInstancesHandle StaticInstanceStore::Create(
        const std::span<const SceneInstanceUpload> instances)
    {
        std::uint32_t index = 0;
        while (index < mBatches.size() && mBatches[index].generation != 0)
            ++index;
        if (index == mBatches.size())
            mBatches.emplace_back();

        auto& batch      = mBatches[index];
        batch            = Batch {};
        batch.generation = NextGeneration();
        setContents(batch, instances);
        ++mRevision;
        return StaticInstancesHandle(index, batch.generation);
    }

    bool StaticInstanceStore::Update(
        const StaticInstancesHandle                handle,
        const std::span<const SceneInstanceUpload> instances)
    {
        auto* batch = find(handle);
        if (!batch)
            return false;
        setContents(*batch, instances);
        ++mRevision;
        return true;
    }

    bool StaticInstanceStore::SetVisible(const StaticInstancesHandle handle,
                                         const bool                  visible)
    {
        auto* batch = find(handle);
        if (!batch)
            return false;
        if (batch->visible == visible)
            return true;

        batch->visible = visible;
        for (std::uint32_t i = 0; i < batch->count; ++i)
        {
            const auto slot        = batch->first + i;
            mInstances[slot].flags = Compose(mBaseFlags[slot], visible);
        }
        if (batch->count > 0)
            markDirty({ batch->first, batch->count });
        ++mRevision;
        return true;
    }

    bool StaticInstanceStore::Destroy(const StaticInstancesHandle handle)
    {
        auto* batch = find(handle);
        if (!batch)
            return false;
        if (batch->capacity > 0)
            releaseSlots(batch->first, batch->capacity);
        *batch = Batch {};
        shrinkIfUnused();
        ++mRevision;
        return true;
    }

    void StaticInstanceStore::RefreshSidedness()
    {
        bool changed = false;
        for (auto& batch : mBatches)
        {
            if (batch.generation == 0)
                continue;

            std::uint32_t singleSided = 0;
            for (std::uint32_t i = 0; i < batch.count; ++i)
            {
                const auto slot       = batch.first + i;
                const bool doubleSide = IsDoubleSidedInstance(
                    mTransforms[slot],
                    mIsDoubleSided(mInstances[slot].materialId));
                singleSided += doubleSide ? 0u : 1u;

                auto flags = mBaseFlags[slot];
                SetFlag(flags, SceneInstanceFlags::DoubleSided, doubleSide);
                SetFlag(flags, SceneInstanceFlags::Translucent,
                        mAskedTranslucent[slot] != 0 ||
                            (mIsBlended &&
                             mIsBlended(mInstances[slot].materialId)));
                if (flags == mBaseFlags[slot])
                    continue;
                mBaseFlags[slot]       = flags;
                mInstances[slot].flags = Compose(flags, batch.visible);
                markDirty({ slot, 1 });
                changed = true;
            }
            batch.singleSided = singleSided;
        }
        if (changed)
            ++mRevision;
    }

    std::vector<StaticRange> StaticInstanceStore::TakeDirty(
        const std::uint32_t frame)
    {
        std::vector<StaticRange> out;
        if (frame >= mDirty.size())
            return out;

        out.swap(mDirty[frame]);
        const auto capacity = Capacity();
        std::erase_if(out, [&](StaticRange& r) {
            if (r.first >= capacity)
                return true;
            r.count = std::min(r.count, capacity - r.first);
            return r.count == 0;
        });
        std::ranges::sort(out, {}, &StaticRange::first);

        std::vector<StaticRange> merged;
        for (const auto& r : out)
        {
            if (!merged.empty() &&
                r.first <= merged.back().first + merged.back().count)
            {
                auto& last = merged.back();
                last.count =
                    std::max(last.first + last.count, r.first + r.count) -
                    last.first;
                continue;
            }
            merged.push_back(r);
        }
        if (merged.size() > kMaxDirtyRanges)
            CollapseToUnion(merged);
        return merged;
    }

    void StaticInstanceStore::MarkAllDirty(const std::uint32_t frame)
    {
        if (frame >= mDirty.size())
            return;
        auto& list = mDirty[frame];
        list.clear();
        if (Capacity() > 0)
            list.push_back({ 0, Capacity() });
    }

    StaticInstanceStore::Batch* StaticInstanceStore::find(
        const StaticInstancesHandle handle)
    {
        if (!handle.IsValid() || handle.Index() >= mBatches.size())
            return nullptr;
        auto& batch = mBatches[handle.Index()];
        return batch.generation == handle.Generation() ? &batch : nullptr;
    }

    void StaticInstanceStore::setContents(
        Batch& batch, const std::span<const SceneInstanceUpload> instances)
    {
        const auto n = static_cast<std::uint32_t>(instances.size());
        if (n == 0)
        {
            if (batch.capacity > 0)
                releaseSlots(batch.first, batch.capacity);
            batch = Batch { .generation = batch.generation,
                            .visible    = batch.visible };
            shrinkIfUnused();
            return;
        }

        // Fits in the batch's own range: reuse it and turn the rest into
        // holes. Otherwise take a new range with 25% slack and free the old.
        if (n > batch.capacity)
        {
            const auto capacity = n + n / 4;
            const auto first    = allocate(capacity);
            if (batch.capacity > 0)
                releaseSlots(batch.first, batch.capacity);
            batch.first    = first;
            batch.capacity = capacity;
        }
        writeBatch(batch, instances);
    }

    void StaticInstanceStore::writeBatch(
        Batch& batch, const std::span<const SceneInstanceUpload> instances)
    {
        batch.count         = static_cast<std::uint32_t>(instances.size());
        batch.singleSided   = 0;
        batch.techniqueMask = 0;

        for (std::uint32_t i = 0; i < batch.count; ++i)
        {
            const auto& up   = instances[i];
            const auto  slot = batch.first + i;

            // Static batches have no bone palette: rigid, never Skinned.
            auto flags = up.flags & ~kSceneInstanceInternalFlags;
            flags &= ~SceneInstanceFlags::Skinned;
            mAskedTranslucent[slot] =
                HasFlag(flags, SceneInstanceFlags::Translucent) ? 1u : 0u;
            if (mIsBlended && mIsBlended(up.material.Index()))
                flags |= SceneInstanceFlags::Translucent;
            const bool doubleSided = IsDoubleSidedInstance(
                up.transform, mIsDoubleSided(up.material.Index()));
            SetFlag(flags, SceneInstanceFlags::DoubleSided, doubleSided);
            flags |= SceneInstanceFlags::Static;
            batch.singleSided += doubleSided ? 0u : 1u;

            std::uint32_t techniqueId = up.techniqueId;
            if (techniqueId >= kMaxMaterialTechniques)
                techniqueId = 0;
            batch.techniqueMask |= 1u << techniqueId;

            mBaseFlags[slot]  = flags;
            mTransforms[slot] = up.transform;
            mInstances[slot]  = SceneInstance {
                .meshId      = up.mesh.Index(),
                .materialId  = up.material.Index(),
                .entityId    = up.entityId,
                .flags       = Compose(flags, batch.visible),
                .techniqueId = techniqueId,
                .boneOffset  = kNoSkin,
            };
        }
        for (auto slot = batch.first + batch.count;
             slot < batch.first + batch.capacity; ++slot)
        {
            writeHole(slot);
        }
        markDirty({ batch.first, batch.capacity });
    }

    void StaticInstanceStore::writeHole(const std::uint32_t slot)
    {
        mInstances[slot] =
            SceneInstance { .flags = SceneInstanceFlags::Hidden };
        mTransforms[slot] = SceneTransform {};
        mBaseFlags[slot]  = SceneInstanceFlags::None;
    }

    void StaticInstanceStore::grow(const std::uint32_t newCapacity)
    {
        const auto oldCapacity = Capacity();
        mInstances.resize(newCapacity);
        mTransforms.resize(newCapacity);
        mBaseFlags.resize(newCapacity, SceneInstanceFlags::None);
        mAskedTranslucent.resize(newCapacity, 0u);
        for (auto slot = oldCapacity; slot < newCapacity; ++slot)
            writeHole(slot);
        // The new slots hold stale GPU data in every frame until copied.
        markDirty({ oldCapacity, newCapacity - oldCapacity });
        insertFree({ oldCapacity, newCapacity - oldCapacity });
    }

    std::uint32_t StaticInstanceStore::allocate(const std::uint32_t size)
    {
        for (auto it = mFree.begin(); it != mFree.end(); ++it)
        {
            if (it->count < size)
                continue;
            const auto first = it->first;
            it->first += size;
            it->count -= size;
            if (it->count == 0)
                mFree.erase(it);
            return first;
        }

        // Growth: a free range at the end of the region is part of the new
        // space, so it counts towards the requirement.
        const auto    capacity = Capacity();
        std::uint32_t tail     = 0;
        if (!mFree.empty() &&
            mFree.back().first + mFree.back().count == capacity)
        {
            tail = mFree.back().count;
        }
        const auto needed = capacity - tail + size;
        const auto grown  = std::max<std::uint64_t>(
            needed, static_cast<std::uint64_t>(capacity) * 3u / 2u);
        const auto rounded = static_cast<std::uint32_t>(
            (grown + kGranule - 1) / kGranule * kGranule);
        grow(rounded);
        return allocate(size);
    }

    void StaticInstanceStore::releaseSlots(const std::uint32_t first,
                                           const std::uint32_t count)
    {
        for (auto slot = first; slot < first + count; ++slot)
            writeHole(slot);
        markDirty({ first, count });
        insertFree({ first, count });
    }

    void StaticInstanceStore::insertFree(const StaticRange range)
    {
        if (range.count == 0)
            return;
        const auto pos = static_cast<std::size_t>(
            std::ranges::lower_bound(
                mFree, range.first, {}, &StaticRange::first) -
            mFree.begin());
        mFree.insert(mFree.begin() + static_cast<std::ptrdiff_t>(pos), range);

        // Merge with the following range, then with the preceding one.
        if (pos + 1 < mFree.size() &&
            mFree[pos].first + mFree[pos].count == mFree[pos + 1].first)
        {
            mFree[pos].count += mFree[pos + 1].count;
            mFree.erase(mFree.begin() + static_cast<std::ptrdiff_t>(pos + 1));
        }
        if (pos > 0 &&
            mFree[pos - 1].first + mFree[pos - 1].count == mFree[pos].first)
        {
            mFree[pos - 1].count += mFree[pos].count;
            mFree.erase(mFree.begin() + static_cast<std::ptrdiff_t>(pos));
        }
    }

    void StaticInstanceStore::markDirty(const StaticRange range)
    {
        if (range.count == 0)
            return;
        for (auto& list : mDirty)
        {
            list.push_back(range);
            if (list.size() > kMaxDirtyRanges)
                CollapseToUnion(list);
        }
    }

    void StaticInstanceStore::shrinkIfUnused()
    {
        const bool inUse = std::ranges::any_of(mBatches, [](const Batch& b) {
            return b.capacity > 0;
        });
        if (inUse)
            return;
        mInstances.clear();
        mTransforms.clear();
        mBaseFlags.clear();
        mAskedTranslucent.clear();
        mFree.clear();
    }

} // namespace FREYA_NAMESPACE
