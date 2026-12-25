#include "Freya/Compute/ComputeHost.hpp"
#include "Freya/Compute/ComputeResources.hpp"

#include <stdexcept>

namespace FREYA_NAMESPACE
{
    ComputeImage::Storage::~Storage()
    {
        if (texture)
            textures->UnregisterExternal(texture);
        if (!image.image)
            return;

        // Frames in flight may still sample the image.
        device->Retire(
            [handle = device->Get(), allocator = device->GetAllocator().get(),
             image = image, view = view, sampler = sampler] {
                handle.destroySampler(sampler);
                handle.destroyImageView(view);
                allocator->DestroyImage(image.image, image.allocation);
            });
    }

    ComputeImage::ComputeImage(skr::Arc<Storage> storage) :
        mStorage(std::move(storage))
    {
    }

    TextureHandle ComputeImage::AsTexture()
    {
        auto& storage = *mStorage;
        if (storage.volume)
            throw std::logic_error("Materials require a 2D compute image");

        if (!storage.texture)
        {
            storage.textures = ComputeHost::Lock(storage.host)->Textures();
            storage.texture  = storage.textures->RegisterExternalImage(
                static_cast<VkImageView>(storage.view),
                static_cast<VkSampler>(storage.sampler), storage.extent.width,
                storage.extent.height);
        }
        return storage.texture;
    }
} // namespace FREYA_NAMESPACE
