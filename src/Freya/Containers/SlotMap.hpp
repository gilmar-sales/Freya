#pragma once

#include "Freya/Config.hpp"

#include <cstdint>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace FREYA_NAMESPACE
{
    /**
     * @brief Generational slot storage for asset pools (internal).
     *
     * Handles carry (index, generation). `Release` retires a live handle:
     * its generation advances, so every copy of the old handle stops
     * resolving. The index is not reusable until `Recycle`, which lets a
     * pool wait until the GPU no longer references the slot before handing
     * it out again. `Remove` is `Release` followed by `Recycle`.
     *
     * Not thread-safe: the owning pool serializes access.
     *
     * @tparam T       Stored value.
     * @tparam Handle  Handle type constructible from (index, generation) with
     *                 Index() and Generation() accessors.
     */
    template <typename T, typename Handle>
    class SlotMap
    {
      public:
        /**
         * @param name     Used in the error message when the map is full.
         * @param capacity Maximum number of slots, or 0 for unbounded.
         */
        SlotMap(std::string name, std::uint32_t capacity = 0) :
            mName(std::move(name)), mCapacity(capacity)
        {
        }

        /// Generation of slots created from now on (default 1). Pools set it
        /// from the device epoch so handles from an earlier device never match.
        /// Call before the first Insert.
        void SetGenerationBase(const std::uint32_t base)
        {
            mGenerationBase = base;
        }

        /// Stores @p value in a free or new slot.
        /// @throws std::runtime_error when no slot is available.
        Handle Insert(T value)
        {
            std::uint32_t index = 0;
            if (!mFree.empty())
            {
                index = mFree.back();
                mFree.pop_back();
            }
            else
            {
                if (mCapacity != 0 && mSlots.size() >= mCapacity)
                {
                    throw std::runtime_error(mName + " (capacity " +
                                             std::to_string(mCapacity) + ")");
                }
                index = static_cast<std::uint32_t>(mSlots.size());
                mSlots.emplace_back().generation = mGenerationBase;
            }

            auto& slot = mSlots[index];
            slot.value = std::move(value);
            slot.alive = true;
            ++mLive;
            return Handle(index, slot.generation);
        }

        /// Pointer to the value for a live handle, or nullptr when the handle
        /// is null, stale or out of range.
        [[nodiscard]] T* Find(const Handle handle)
        {
            Slot* slot = SlotFor(handle);
            return slot != nullptr ? &slot->value : nullptr;
        }

        [[nodiscard]] const T* Find(const Handle handle) const
        {
            const Slot* slot = SlotFor(handle);
            return slot != nullptr ? &slot->value : nullptr;
        }

        [[nodiscard]] bool Contains(const Handle handle) const
        {
            return SlotFor(handle) != nullptr;
        }

        /// Invalidates @p handle. The index stays unavailable until Recycle.
        /// @return false when the handle is not live.
        bool Release(const Handle handle)
        {
            Slot* slot = SlotFor(handle);
            if (slot == nullptr)
                return false;

            slot->value      = T {};
            slot->alive      = false;
            slot->generation = slot->generation == UINT32_MAX
                                   ? mGenerationBase
                                   : slot->generation + 1u;
            --mLive;
            return true;
        }

        /// Makes a released index available to Insert again. The caller must
        /// have made sure nothing still references the slot.
        void Recycle(const std::uint32_t index)
        {
            if (index < mSlots.size() && !mSlots[index].alive)
                mFree.push_back(index);
        }

        /// Release + Recycle.
        bool Remove(const Handle handle)
        {
            if (!Release(handle))
                return false;
            Recycle(handle.Index());
            return true;
        }

        /// Calls fn(Handle, T&) for every live element.
        template <typename Fn>
        void ForEach(Fn&& fn)
        {
            for (std::uint32_t index = 0;
                 index < static_cast<std::uint32_t>(mSlots.size());
                 ++index)
            {
                auto& slot = mSlots[index];
                if (slot.alive)
                    fn(Handle(index, slot.generation), slot.value);
            }
        }

        template <typename Fn>
        void ForEach(Fn&& fn) const
        {
            for (std::uint32_t index = 0;
                 index < static_cast<std::uint32_t>(mSlots.size());
                 ++index)
            {
                const auto& slot = mSlots[index];
                if (slot.alive)
                    fn(Handle(index, slot.generation), slot.value);
            }
        }

        /// Number of live elements.
        [[nodiscard]] std::uint32_t Size() const { return mLive; }

        /// Slots ever allocated (live, released or free).
        [[nodiscard]] std::uint32_t SlotCount() const
        {
            return static_cast<std::uint32_t>(mSlots.size());
        }

      private:
        struct Slot
        {
            T             value {};
            std::uint32_t generation = 1; ///< 0 is reserved for null
            bool          alive      = false;
        };

        Slot* SlotFor(const Handle handle)
        {
            if (!handle.IsValid() || handle.Index() >= mSlots.size())
                return nullptr;
            auto& slot = mSlots[handle.Index()];
            return slot.alive && slot.generation == handle.Generation()
                       ? &slot
                       : nullptr;
        }

        const Slot* SlotFor(const Handle handle) const
        {
            if (!handle.IsValid() || handle.Index() >= mSlots.size())
                return nullptr;
            const auto& slot = mSlots[handle.Index()];
            return slot.alive && slot.generation == handle.Generation()
                       ? &slot
                       : nullptr;
        }

        std::string                mName;
        std::uint32_t              mCapacity = 0;
        std::vector<Slot>          mSlots;
        std::vector<std::uint32_t> mFree;
        std::uint32_t              mLive           = 0;
        std::uint32_t              mGenerationBase = 1;
    };
} // namespace FREYA_NAMESPACE
