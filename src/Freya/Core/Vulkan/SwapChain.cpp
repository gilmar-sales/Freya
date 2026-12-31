#include "Freya/Core/Vulkan/SwapChain.hpp"

namespace FREYA_NAMESPACE
{
    SwapChainFrame SwapChainFrame::Null = SwapChainFrame {};

    SwapChain::~SwapChain()
    {
        mDevice->WaitIdle();
        for (const auto& frame : mFrames)
        {
            mDevice->Get().destroyImageView(frame.imageView);
        }

        mDevice->Get().destroySwapchainKHR(mSwapChain);

        for (const auto& semaphore : mRenderFinishedSemaphores)
        {
            mDevice->Get().destroySemaphore(semaphore);
        }

        for (const auto& semaphore : mImageAvailableSemaphores)
        {
            mDevice->Get().destroySemaphore(semaphore);
        }

        for (const auto& fence : mInFlightFences)
        {
            mDevice->Get().destroyFence(fence);
        }
    }

    void SwapChain::WaitNextFrame()
    {
        if (mDevice->Get().waitForFences(
                1, &mInFlightFences[mCurrentFrameIndex], true, UINT64_MAX) !=
            vk::Result::eSuccess)
            throw std::runtime_error("failed to wait for fences!");
    }

    bool SwapChain::IsFrameSlotComplete(const std::uint32_t slot) const
    {
        if (slot >= mInFlightFences.size())
            return true;
        return mDevice->Get().getFenceStatus(mInFlightFences[slot]) ==
               vk::Result::eSuccess;
    }

    const SwapChainFrame& SwapChain::GetNextFrame()
    {
        // A frame that was abandoned still holds its image, and its acquire
        // semaphore is still to be waited on: acquiring again would reuse it.
        if (mImageAcquired)
            return mFrames[mCurrentImageIndex];

        const auto nextImageInfo =
            vk::AcquireNextImageInfoKHR()
                .setSwapchain(mSwapChain)
                .setTimeout(UINT64_MAX)
                .setSemaphore(mImageAvailableSemaphores[mCurrentFrameIndex])
                .setDeviceMask(1);

        vk::Result    result     = vk::Result::eSuccess;
        std::uint32_t imageIndex = 0;
        try
        {
            const auto acquired =
                mDevice->Get().acquireNextImage2KHR(nextImageInfo);
            result     = acquired.result;
            imageIndex = acquired.value;
        }
        catch (const vk::OutOfDateKHRError&)
        {
            return SwapChainFrame::Null;
        }

        if (result == vk::Result::eErrorOutOfDateKHR ||
            result == vk::Result::eTimeout || result == vk::Result::eNotReady)
        {
            return SwapChainFrame::Null;
        }

        if (result != vk::Result::eSuccess &&
            result != vk::Result::eSuboptimalKHR)
        {
            throw std::runtime_error("Failed to acquire next image!");
        }

        mCurrentImageIndex = imageIndex;

        if (const auto slot = mImageSubmissions.SlotToWait(mCurrentImageIndex))
        {
            if (mDevice->Get().waitForFences(
                    1, &mInFlightFences[*slot], true, UINT64_MAX) !=
                vk::Result::eSuccess)
                throw std::runtime_error("failed to wait for image fence!");
        }
        mImageAcquired = true;
        return mFrames[mCurrentImageIndex];
    }

    void SwapChain::WaitCommandBuffersSubmission(
        std::vector<vk::CommandBuffer> commandBuffers)
    {
    }

    vk::Result SwapChain::Present(std::vector<vk::CommandBuffer> commandBuffers)
    {
        std::vector<vk::PipelineStageFlags> waitStages = {
            vk::PipelineStageFlagBits::eColorAttachmentOutput
        };

        std::vector<vk::Semaphore> waitSemaphores = {
            mImageAvailableSemaphores[mCurrentFrameIndex]
        };

        std::vector<vk::Semaphore> signalSemaphores = {
            mRenderFinishedSemaphores[SwapChainSync::PresentationSemaphoreIndex(
                mCurrentImageIndex)]
        };

        vk::SubmitInfo submitInfo = {};
        submitInfo.setCommandBuffers(commandBuffers)
            .setWaitSemaphores(waitSemaphores)
            .setWaitDstStageMask(waitStages)
            .setSignalSemaphores(signalSemaphores);

        // Reset only now: a fence reset for a frame that is never submitted
        // would block the next wait on this slot forever.
        if (mDevice->Get().resetFences(
                1, &mInFlightFences[mCurrentFrameIndex]) !=
            vk::Result::eSuccess)
            throw std::runtime_error("failed to reset fences!");

        const auto submitResult =
            mDevice->Submit(mDevice->GetGraphicsQueue(), submitInfo,
                            mInFlightFences[mCurrentFrameIndex]);

        if (submitResult != vk::Result::eSuccess)
            throw std::runtime_error("failed to submit draw command buffer!");

        std::vector<vk::SwapchainKHR> swapChains = { mSwapChain };

        std::vector<uint32_t> imageIndices = { mCurrentImageIndex };

        vk::PresentInfoKHR presentInfo = {};
        presentInfo.setWaitSemaphores(signalSemaphores)
            .setSwapchains(swapChains)
            .setImageIndices(imageIndices);

        const auto result = mDevice->Present(presentInfo);
        mImageAcquired    = false;

        // A later frame acquiring this image waits for this submission,
        // unless the slot's fence already stands for a newer one.
        mImageSubmissions.Submitted(mCurrentImageIndex, mCurrentFrameIndex);

        mCurrentFrameIndex = (mCurrentFrameIndex + 1) % mInFlightFences.size();

        return result;
    }

} // namespace FREYA_NAMESPACE
