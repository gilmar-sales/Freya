#include "Freya/Asset/MaterialDescriptorResources.hpp"

#include "Freya/Asset/Material.hpp"

namespace FREYA_NAMESPACE
{
    MaterialDescriptorResources::MaterialDescriptorResources(
        const skr::Arc<Device>&       device,
        const vk::DescriptorSetLayout bindlessLayout,
        const vk::DescriptorPool      bindlessPool,
        const vk::DescriptorSet       bindlessSet,
        const skr::Arc<Buffer>& materialsBuffer, const vk::Image fallbackImage,
        const MemoryAllocation fallbackImageMemory,
        const vk::ImageView    fallbackImageView,
        const vk::Sampler      fallbackSampler,
        const vk::Image        emissiveFallbackImage,
        const MemoryAllocation emissiveFallbackMemory,
        const vk::ImageView    emissiveFallbackImageView,
        const vk::Sampler      emissiveFallbackSampler) :
        mDevice(device), mBindlessLayout(bindlessLayout),
        mBindlessPool(bindlessPool), mBindlessSet(bindlessSet),
        mMaterialsBuffer(materialsBuffer), mFallbackImage(fallbackImage),
        mFallbackImageMemory(fallbackImageMemory),
        mFallbackImageView(fallbackImageView),
        mFallbackSampler(fallbackSampler),
        mEmissiveFallbackImage(emissiveFallbackImage),
        mEmissiveFallbackMemory(emissiveFallbackMemory),
        mEmissiveFallbackImageView(emissiveFallbackImageView),
        mEmissiveFallbackSampler(emissiveFallbackSampler)
    {
    }

    MaterialDescriptorResources::~MaterialDescriptorResources()
    {
        mDevice->WaitIdle();
        auto& vkDevice = mDevice->Get();

        vkDevice.destroySampler(mFallbackSampler);
        vkDevice.destroyImageView(mFallbackImageView);
        mDevice->GetAllocator()->DestroyImage(
            static_cast<VkImage>(mFallbackImage), mFallbackImageMemory);
        mFallbackImageMemory = {};

        vkDevice.destroySampler(mEmissiveFallbackSampler);
        vkDevice.destroyImageView(mEmissiveFallbackImageView);
        mDevice->GetAllocator()->DestroyImage(
            static_cast<VkImage>(mEmissiveFallbackImage),
            mEmissiveFallbackMemory);
        mEmissiveFallbackMemory = {};

        mMaterialsBuffer.reset();
        mTerrainBuffer.reset();
        mGlobalsBuffer.reset();

        vkDevice.destroyDescriptorPool(mBindlessPool);
        vkDevice.destroyDescriptorSetLayout(mBindlessLayout);
    }

    void MaterialDescriptorResources::WriteBindlessTexture(
        const std::uint32_t heapIndex, const vk::ImageView imageView,
        const vk::Sampler sampler)
    {
        if (heapIndex >= kMaxBindlessTextures)
            return;

        const auto imageInfo =
            vk::DescriptorImageInfo()
                .setImageLayout(vk::ImageLayout::eShaderReadOnlyOptimal)
                .setImageView(imageView)
                .setSampler(sampler);

        const auto writer =
            vk::WriteDescriptorSet()
                .setDstSet(mBindlessSet)
                .setDstBinding(0)
                .setDstArrayElement(heapIndex)
                .setDescriptorType(vk::DescriptorType::eCombinedImageSampler)
                .setDescriptorCount(1)
                .setImageInfo(imageInfo);

        std::lock_guard lock(mBindlessWriteMutex);
        mDevice->Get().updateDescriptorSets(1, &writer, 0, nullptr);
    }

    void MaterialDescriptorResources::SetTerrainBuffer(
        const skr::Arc<Buffer>& buffer)
    {
        const auto info =
            vk::DescriptorBufferInfo()
                .setBuffer(buffer->Get())
                .setOffset(0)
                .setRange(vk::WholeSize);
        const auto writer =
            vk::WriteDescriptorSet()
                .setDstSet(mBindlessSet)
                .setDstBinding(2)
                .setDescriptorType(vk::DescriptorType::eStorageBuffer)
                .setDescriptorCount(1)
                .setBufferInfo(info);

        std::lock_guard lock(mBindlessWriteMutex);
        mDevice->Get().updateDescriptorSets(1, &writer, 0, nullptr);
        mTerrainBuffer = buffer;
    }

    void MaterialDescriptorResources::SetGlobalsBuffer(
        const skr::Arc<Buffer>& buffer)
    {
        const auto info =
            vk::DescriptorBufferInfo()
                .setBuffer(buffer->Get())
                .setOffset(0)
                .setRange(vk::WholeSize);
        const auto writer =
            vk::WriteDescriptorSet()
                .setDstSet(mBindlessSet)
                .setDstBinding(3)
                .setDescriptorType(vk::DescriptorType::eStorageBuffer)
                .setDescriptorCount(1)
                .setBufferInfo(info);

        std::lock_guard lock(mBindlessWriteMutex);
        mDevice->Get().updateDescriptorSets(1, &writer, 0, nullptr);
        mGlobalsBuffer = buffer;
    }

    void MaterialDescriptorResources::WriteGlobal(const std::uint32_t index,
                                                  const Vec4&         value)
    {
        if (index >= kMaterialGlobalParams || !mGlobalsBuffer)
            return;

        mDevice->Write(*mGlobalsBuffer, &value, sizeof(Vec4),
                       index * sizeof(Vec4));
    }

    void MaterialDescriptorResources::WriteMaterial(
        const std::uint32_t materialId, const MaterialGPU& gpu)
    {
        if (materialId >= mMaterialCapacity || !mMaterialsBuffer)
            return;

        mDevice->Write(*mMaterialsBuffer, &gpu, sizeof(MaterialGPU),
                       materialId * sizeof(MaterialGPU));

        // Unregistered materials read as double-sided (IsDoubleSided).
        const bool doubleSided = HasFlag(gpu.flags, MaterialFlags::DoubleSided);
        const bool blended =
            gpu.alphaMode == static_cast<std::uint32_t>(AlphaMode::Blend);
        if (IsDoubleSided(materialId) != doubleSided ||
            IsBlended(materialId) != blended)
            mSidednessRevision.fetch_add(1, std::memory_order_release);

        if (mDoubleSided.size() <= materialId)
            mDoubleSided.resize(materialId + 1u, 1u);
        mDoubleSided[materialId] = doubleSided ? 1u : 0u;
        if (mBlended.size() <= materialId)
            mBlended.resize(materialId + 1u, 0u);
        mBlended[materialId] = blended ? 1u : 0u;
    }
} // namespace FREYA_NAMESPACE
