#pragma once

#include "Freya/Core/Vulkan/Device.hpp"
#include "Freya/Core/Vulkan/Instance.hpp"
#include "Freya/Core/Vulkan/Surface.hpp"
#include "Freya/Core/Vulkan/SwapChainSync.hpp"

namespace FREYA_NAMESPACE
{
    /**
     * @brief Frame data structure containing swap chain image resources.
     */
    struct SwapChainFrame
    {
        vk::Image     image;     ///< Swap chain image
        vk::ImageView imageView; ///< Image view for rendering

        explicit operator bool() const { return image && imageView; }
        static SwapChainFrame Null;
    };

    /**
     * @brief Manages Vulkan swapchain, frames, and frame synchronization.
     */
    class SwapChain
    {
      public:
        SwapChain(const skr::Arc<Device>&            device,
                  const skr::Arc<Instance>&          instance,
                  const skr::Arc<Surface>&           surface,
                  const vk::SwapchainKHR             swapChain,
                  const std::vector<SwapChainFrame>& frames,
                  const std::vector<vk::Semaphore>&  imageAvailableSemaphores,
                  const std::vector<vk::Semaphore>&  renderFinishedSemaphores,
                  const std::vector<vk::Fence>&      inFlightFences) :
            mDevice(device), mInstance(instance), mSurface(surface),
            mSwapChain(swapChain), mFrames(frames), mCurrentFrameIndex(0),
            mCurrentImageIndex(0),
            mImageAvailableSemaphores(imageAvailableSemaphores),
            mRenderFinishedSemaphores(renderFinishedSemaphores),
            mInFlightFences(inFlightFences),
            mImageSubmissions(frames.size(), inFlightFences.size())
        {
            mExtent = surface->QueryExtent();
        }

        ~SwapChain();

        [[nodiscard]] const vk::SwapchainKHR& Get() const { return mSwapChain; }

        skr::Arc<Surface> GetSurface() { return mSurface; }

        const std::vector<SwapChainFrame>& GetFrames() { return mFrames; }

        const size_t GetFrameCount() { return mFrames.size(); }

        void WaitNextFrame();

        /**
         * @brief Non-blocking: true once the GPU finished the work last
         * submitted from flight slot `slot` (its fence is signaled).
         */
        [[nodiscard]] bool IsFrameSlotComplete(std::uint32_t slot) const;

        [[nodiscard]] std::uint32_t GetFlightSlotCount() const
        {
            return static_cast<std::uint32_t>(mInFlightFences.size());
        }

        /// Carries the flight slot over to the chain that replaces another:
        /// per-slot state outlives a rebuild.
        void SetCurrentFrameIndex(const std::uint32_t index)
        {
            mCurrentFrameIndex = index % GetFlightSlotCount();
        }

        const SwapChainFrame& GetNextFrame();

        void WaitCommandBuffersSubmission(
            std::vector<vk::CommandBuffer> commandBuffers);

        vk::Result Present(std::vector<vk::CommandBuffer> commandBuffers);

        [[nodiscard]] std::uint32_t GetCurrentFrameIndex() const
        {
            return mCurrentFrameIndex;
        }

        [[nodiscard]] std::uint32_t GetCurrentImageIndex() const
        {
            return mCurrentImageIndex;
        }

        [[nodiscard]] vk::Extent2D GetExtent() const { return mExtent; }

        /**
         * @brief The swapchain passed as oldSwapchain when this one was
         * created (retired by that call), or null for a first chain.
         */
        [[nodiscard]] vk::SwapchainKHR GetRetiredPredecessor() const
        {
            return mRetiredPredecessor;
        }

        void SetRetiredPredecessor(const vk::SwapchainKHR previous)
        {
            mRetiredPredecessor = previous;
        }

      private:
        skr::Arc<Device>   mDevice;
        skr::Arc<Instance> mInstance;
        skr::Arc<Surface>  mSurface;

        vk::SwapchainKHR mSwapChain;
        vk::SwapchainKHR mRetiredPredecessor {};
        /// Acquired and not presented yet.
        bool                        mImageAcquired = false;
        vk::Extent2D                mExtent;
        std::vector<SwapChainFrame> mFrames;

        std::vector<vk::Semaphore> mImageAvailableSemaphores;
        std::vector<vk::Semaphore> mRenderFinishedSemaphores;
        std::vector<vk::Fence>     mInFlightFences;
        // Guards image reuse when the image count differs from the
        // flight-slot count.
        ImageSubmissionTracker mImageSubmissions;

        std::uint32_t mCurrentFrameIndex;
        std::uint32_t mCurrentImageIndex;
    };

} // namespace FREYA_NAMESPACE
