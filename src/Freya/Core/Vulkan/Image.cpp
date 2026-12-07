#include "Freya/Core/Vulkan/Image.hpp"

namespace FREYA_NAMESPACE
{
    /**
     * @brief Releases the view and VMA image once the GPU no longer uses
     * them (deferred through Device::Retire, no device idle).
     */
    Image::~Image()
    {
        MemoryAllocator* allocator  = mDevice->GetAllocator().get();
        const vk::Device device     = mDevice->Get();
        const auto       view       = mImageView;
        const auto       image      = static_cast<VkImage>(mImage);
        const auto       allocation = mAllocation;
        mDevice->Retire([allocator, device, view, image, allocation] {
            if (view)
                device.destroyImageView(view);
            allocator->DestroyImage(image, allocation);
        });
        mAllocation = {};
        mImage      = vk::Image {};
        mImageView  = vk::ImageView {};
    }
} // namespace FREYA_NAMESPACE
