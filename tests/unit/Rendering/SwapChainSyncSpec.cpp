#include <Freya/Core/Vulkan/SwapChainSync.hpp>

#include <gtest/gtest.h>

TEST(SwapChainSync, PresentationSemaphoresAreAllocatedPerSwapchainImage)
{
    // The implementation may provide more images than the requested number
    // of frames in flight.
    EXPECT_EQ(fra::SwapChainSync::PresentationSemaphoreCount(4u), 4u);
    EXPECT_EQ(fra::SwapChainSync::PresentationSemaphoreCount(3u), 3u);
}

TEST(SwapChainSync, PresentationSemaphoreFollowsAcquiredImageNotFrameSlot)
{
    constexpr std::size_t frameSlot     = 1u;
    constexpr std::size_t acquiredImage = 2u;

    EXPECT_EQ(fra::SwapChainSync::PresentationSemaphoreIndex(acquiredImage),
              acquiredImage);
    EXPECT_NE(fra::SwapChainSync::PresentationSemaphoreIndex(acquiredImage),
              frameSlot);
}

TEST(ImageSubmissionTracker, UntouchedImageNeedsNoWait)
{
    const fra::ImageSubmissionTracker tracker(4u, 3u);

    EXPECT_FALSE(tracker.SlotToWait(0u));
}

TEST(ImageSubmissionTracker, WaitsForTheSlotThatStillHoldsTheImage)
{
    fra::ImageSubmissionTracker tracker(4u, 3u);
    tracker.Submitted(2u, 1u);

    EXPECT_EQ(tracker.SlotToWait(2u), 1u);
}

TEST(ImageSubmissionTracker, MoreImagesThanSlotsDoesNotWaitForNewerFrames)
{
    // Four images and three slots: each acquired image was last drawn by the
    // slot of the previous frame, whose fence now stands for that frame.
    constexpr std::size_t       images = 4u;
    constexpr std::size_t       slots  = 3u;
    fra::ImageSubmissionTracker tracker(images, slots);

    for (std::size_t frame = 0; frame < 24u; ++frame)
    {
        EXPECT_FALSE(tracker.SlotToWait(frame % images)) << "frame " << frame;
        tracker.Submitted(frame % images, frame % slots);
    }
}
