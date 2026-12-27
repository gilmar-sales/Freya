#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

namespace FREYA_NAMESPACE
{
    /**
     * Presentation wait semaphores must follow swapchain-image lifetime,
     * unlike acquisition semaphores and fences which follow flight slots.
     */
    struct SwapChainSync
    {
        [[nodiscard]] static constexpr std::size_t PresentationSemaphoreCount(
            std::size_t imageCount)
        {
            return imageCount;
        }

        [[nodiscard]] static constexpr std::size_t PresentationSemaphoreIndex(
            std::size_t imageIndex)
        {
            return imageIndex;
        }
    };

    /**
     * Remembers which submission last drew into each swapchain image, to tell
     * whether a flight-slot fence still stands for it. A slot is only reused
     * after its fence was waited, so once it has been submitted again the older
     * work is done, and waiting that fence would wait for the newer frame.
     */
    class ImageSubmissionTracker
    {
      public:
        ImageSubmissionTracker(const std::size_t imageCount,
                               const std::size_t slotCount) :
            mImages(imageCount), mSlotSerials(slotCount, 0)
        {
        }

        /** Work drawing into `image` was submitted with `slot`'s fence. */
        void Submitted(const std::size_t image, const std::size_t slot)
        {
            mImages[image] = { .slot = slot, .serial = ++mSlotSerials[slot] };
        }

        /** Slot whose fence must be waited before reusing `image`, if any. */
        [[nodiscard]] std::optional<std::size_t> SlotToWait(
            const std::size_t image) const
        {
            const auto& [slot, serial] = mImages[image];
            if (serial == 0 || mSlotSerials[slot] != serial)
                return std::nullopt;
            return slot;
        }

      private:
        struct Submission
        {
            std::size_t   slot   = 0;
            std::uint64_t serial = 0; ///< 0: the image was never drawn into.
        };

        std::vector<Submission>    mImages;
        std::vector<std::uint64_t> mSlotSerials;
    };
} // namespace FREYA_NAMESPACE
