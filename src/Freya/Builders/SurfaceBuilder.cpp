#include "Freya/Builders/SurfaceBuilder.hpp"

#include "Freya/Internal/WindowNative.hpp"

namespace FREYA_NAMESPACE
{

    skr::Arc<Surface> SurfaceBuilder::Build()
    {
        mLogger->Assert(
            mInstance != nullptr,
            "Could not build 'fra::Surface' with an invalid 'fra::Instance'");

        VkSurfaceKHR cSurface;
        SDL_Vulkan_CreateSurface(
            WindowNative::Get(*mWindow), mInstance->Get(), nullptr, &cSurface);

        auto surface = vk::SurfaceKHR { cSurface };
        mLogger->Assert(surface, "Failed to create SDL3 surface.");

        mLogger->LogTrace("Building 'fra::Surface'.");

        auto fraSurface =
            skr::MakeArc<Surface>(mInstance, mPhysicalDevice, mWindow, surface);

        mWindowOptions->frameCount = std::max(mWindowOptions->frameCount, 1u);
        mWindowOptions->imageCount = fraSurface->QueryImageCountSupport(
            std::max(mWindowOptions->imageCount, mWindowOptions->frameCount));

        return fraSurface;
    }

} // namespace FREYA_NAMESPACE
