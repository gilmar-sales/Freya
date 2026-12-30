#pragma once

#include "Freya/Asset/GpuScene.hpp"
#include "Freya/Core/Vulkan/Buffer.hpp"
#include "Freya/Core/Vulkan/Device.hpp"
#include "Freya/Core/Vulkan/MemoryAllocator.hpp"
#include "Freya/Core/Vulkan/UniformBuffer.hpp"

#include <atomic>
#include <mutex>

namespace FREYA_NAMESPACE
{
    /**
     * Bindless material heap: textures[] + MaterialGPU SSBO (set 1).
     */
    class MaterialDescriptorResources
    {
      public:
        MaterialDescriptorResources(
            const skr::Arc<Device>& device,
            vk::DescriptorSetLayout bindlessLayout,
            vk::DescriptorPool bindlessPool, vk::DescriptorSet bindlessSet,
            const skr::Arc<Buffer>& materialsBuffer, vk::Image fallbackImage,
            MemoryAllocation fallbackImageMemory,
            vk::ImageView fallbackImageView, vk::Sampler fallbackSampler,
            vk::Image        emissiveFallbackImage,
            MemoryAllocation emissiveFallbackMemory,
            vk::ImageView    emissiveFallbackImageView,
            vk::Sampler      emissiveFallbackSampler);

        ~MaterialDescriptorResources();

        vk::DescriptorSetLayout& GetBindlessLayout() { return mBindlessLayout; }

        vk::DescriptorSet& GetBindlessSet() { return mBindlessSet; }

        skr::Arc<Buffer>& GetMaterialsBuffer() { return mMaterialsBuffer; }

        /// Binds the terrain table (set 1, binding 2). The device must not be
        /// executing the previous buffer.
        void SetTerrainBuffer(const skr::Arc<Buffer>& buffer);

        /// Binds the global parameter table (set 1, binding 3). Call once,
        /// before the set is used.
        void SetGlobalsBuffer(const skr::Arc<Buffer>& buffer);

        /// Writes one global parameter. Out-of-range indices are ignored.
        void WriteGlobal(std::uint32_t index, const Vec4& value);

        /**
         * @brief Map a TexturePool id onto the bindless heap (id + 2).
         */
        static std::uint32_t TextureHeapIndex(std::uint32_t textureId)
        {
            return textureId + 2;
        }

        /**
         * @brief Thread-safe. Writes one bindless texture slot. Callers must
         * not overwrite a slot that in-flight frames may still sample; defer
         * the write with Device::Retire when releasing a texture.
         */
        void WriteBindlessTexture(std::uint32_t heapIndex,
                                  vk::ImageView imageView, vk::Sampler sampler);

        void WriteMaterial(std::uint32_t materialId, const MaterialGPU& gpu);

        /**
         * @brief CPU mirror of MaterialFlags::DoubleSided, for ordering scene
         * instances (single-sided first). Unknown materials count as
         * double-sided, which only costs the back-face cull.
         */
        [[nodiscard]] bool IsDoubleSided(std::uint32_t materialId) const
        {
            return materialId >= mDoubleSided.size() ||
                   mDoubleSided[materialId] != 0;
        }

        /// CPU mirror of AlphaMode::Blend: its instances are drawn by the
        /// translucent pass, the opaque one would discard them.
        [[nodiscard]] bool IsBlended(std::uint32_t materialId) const
        {
            return materialId < mBlended.size() && mBlended[materialId] != 0;
        }

        /// Bumped whenever a material's IsDoubleSided or IsBlended value
        /// changes, so the static batches know to re-read them.
        [[nodiscard]] std::uint64_t SidednessRevision() const
        {
            return mSidednessRevision.load(std::memory_order_acquire);
        }

        [[nodiscard]] vk::ImageView GetFallbackImageView() const
        {
            return mFallbackImageView;
        }

        [[nodiscard]] vk::Sampler GetFallbackSampler() const
        {
            return mFallbackSampler;
        }

        [[nodiscard]] std::uint32_t GetMaterialCapacity() const
        {
            return mMaterialCapacity;
        }

      private:
        skr::Arc<Device> mDevice;

        // Serializes descriptor writes to the bindless set (dstSet is
        // externally synchronized for vkUpdateDescriptorSets).
        std::mutex mBindlessWriteMutex;

        vk::DescriptorSetLayout    mBindlessLayout;
        vk::DescriptorPool         mBindlessPool;
        vk::DescriptorSet          mBindlessSet;
        skr::Arc<Buffer>           mMaterialsBuffer;
        std::uint32_t              mMaterialCapacity = MAX_MATERIAL_SETS;
        std::vector<std::uint8_t>  mDoubleSided; ///< per material, see above
        std::vector<std::uint8_t>  mBlended;     ///< per material
        std::atomic<std::uint64_t> mSidednessRevision { 0 };

        vk::Image        mFallbackImage;
        MemoryAllocation mFallbackImageMemory = {};
        vk::ImageView    mFallbackImageView;
        vk::Sampler      mFallbackSampler;

        vk::Image        mEmissiveFallbackImage;
        MemoryAllocation mEmissiveFallbackMemory = {};
        vk::ImageView    mEmissiveFallbackImageView;
        vk::Sampler      mEmissiveFallbackSampler;
        skr::Arc<Buffer> mTerrainBuffer;
        skr::Arc<Buffer> mGlobalsBuffer;
    };
} // namespace FREYA_NAMESPACE
