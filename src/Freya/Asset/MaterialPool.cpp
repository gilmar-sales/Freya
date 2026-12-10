#include "Freya/Asset/MaterialPool.hpp"

#include "Freya/Asset/GpuScene.hpp"
#include "Freya/Asset/MaterialDescriptorResources.hpp"
#include "Freya/Asset/TexturePool.hpp"
#include "Freya/Containers/SlotMap.hpp" // src/Freya/Containers (internal)
#include "Freya/Containers/SlotRecycleQueue.hpp" // src/Freya/Containers
#include "Freya/Core/Limits.hpp"
#include "Freya/Core/SpinLock.hpp"
#include "Freya/Core/Vulkan/Device.hpp"
#include "Freya/Internal/DeviceEpoch.hpp"

namespace FREYA_NAMESPACE
{
    struct MaterialPool::Impl
    {
        skr::Arc<MaterialDescriptorResources> materialsRes;
        skr::Arc<TexturePool>                 texturePool;
        skr::Arc<Device>                      device;
        skr::Arc<skr::Logger<MaterialPool>>   logger;

        // Guards `materials` and `recycled` draining. Taken before the
        // texture pool's lock, never after it.
        mutable SpinLock lock;
        // Slot index is the GPU material index (MaterialGPU::materialId).
        SlotMap<Material, MaterialHandle> materials {
            "MaterialPool: material slots exhausted", kMaxMaterialSets
        };
        // Released slots wait here until the device retires draws that may
        // still read the material data.
        skr::Arc<SlotRecycleQueue> recycled;

        /// Caller holds `lock`.
        void reclaimSlots()
        {
            recycled->Drain([this](const std::uint32_t index) {
                materials.Recycle(index);
            });
        }

        void writeBindlessMaterial(std::uint32_t             index,
                                   const MaterialCreateInfo& info);
    };

    MaterialPool::MaterialPool(
        const skr::Arc<skr::ServiceProvider>& serviceProvider) :
        mImpl(std::make_unique<Impl>())
    {
        mImpl->materials.SetGenerationBase(
            serviceProvider->GetService<DeviceEpoch>()->GenerationBase());
        mImpl->materialsRes =
            serviceProvider->GetService<MaterialDescriptorResources>();
        mImpl->texturePool = serviceProvider->GetService<TexturePool>();
        mImpl->device      = serviceProvider->GetService<Device>();
        mImpl->logger =
            serviceProvider->GetService<skr::Logger<MaterialPool>>();
        mImpl->recycled = skr::MakeArc<SlotRecycleQueue>();
    }

    MaterialPool::~MaterialPool()
    {
        if (!mImpl || !mImpl->materialsRes)
            return;

        mImpl->materials.ForEach([&](MaterialHandle handle, Material&) {
            mImpl->materialsRes->WriteMaterial(handle.Index(), MaterialGPU {});
        });
    }

    MaterialHandle MaterialPool::CreateFromTextureFiles(
        std::vector<std::string> texturesPath)
    {
        auto&              i = *mImpl;
        MaterialCreateInfo info {};
        if (!texturesPath.empty())
            info.albedo = i.texturePool->CreateTextureFromFile(texturesPath[0]);
        if (texturesPath.size() > 1)
            info.normal = i.texturePool->CreateTextureFromFile(texturesPath[1]);
        if (texturesPath.size() > 2)
            info.roughness =
                i.texturePool->CreateTextureFromFile(texturesPath[2]);
        if (texturesPath.size() > 3)
            info.emissive =
                i.texturePool->CreateTextureFromFile(texturesPath[3]);
        if (texturesPath.size() > 4)
            info.metalness =
                i.texturePool->CreateTextureFromFile(texturesPath[4]);
        if (texturesPath.size() > 5)
            info.occlusion =
                i.texturePool->CreateTextureFromFile(texturesPath[5]);
        return Create(info);
    }

    MaterialHandle MaterialPool::Create(const MaterialCreateInfo& createInfo)
    {
        auto& i = *mImpl;

        MaterialHandle handle;
        {
            SpinLockGuard guard(i.lock);
            i.reclaimSlots();
            handle = i.materials.Insert(Material { .createInfo = createInfo });
            i.writeBindlessMaterial(handle.Index(), createInfo);
        }

        i.logger->LogTrace("MaterialPool::Create id={}", handle.Index());
        return handle;
    }

    void MaterialPool::Update(MaterialHandle            id,
                              const MaterialCreateInfo& createInfo)
    {
        auto&         i = *mImpl;
        SpinLockGuard guard(i.lock);
        auto*         material = i.materials.Find(id);
        if (material == nullptr)
            return;

        material->createInfo = createInfo;
        i.writeBindlessMaterial(id.Index(), createInfo);
    }

    const MaterialCreateInfo& MaterialPool::GetCreateInfo(
        MaterialHandle id) const
    {
        static const MaterialCreateInfo kEmpty {};
        SpinLockGuard                   guard(mImpl->lock);
        const auto*                     material = mImpl->materials.Find(id);
        // The reference stays valid only until the next pool mutation.
        return material != nullptr ? material->createInfo : kEmpty;
    }

    MaterialDrawInfo MaterialPool::GetDrawInfo(MaterialHandle id) const
    {
        const auto&      info = GetCreateInfo(id);
        MaterialDrawInfo draw {};
        draw.techniqueId = info.techniqueId;
        draw.alphaMode   = info.alphaMode;
        return draw;
    }

    bool MaterialPool::Contains(const MaterialHandle id) const
    {
        SpinLockGuard guard(mImpl->lock);
        return mImpl->materials.Contains(id);
    }

    PoolStats MaterialPool::GetStats() const
    {
        SpinLockGuard guard(mImpl->lock);
        return PoolStats { .live = mImpl->materials.Size(),
                           .capacity =
                               static_cast<std::uint32_t>(kMaxMaterialSets),
                           .gpuBytes = 0 };
    }

    void MaterialPool::Destroy(const MaterialHandle id)
    {
        auto& i = *mImpl;
        {
            SpinLockGuard guard(i.lock);
            if (!i.materials.Contains(id))
                return;

            i.writeBindlessMaterial(id.Index(), MaterialCreateInfo {});
            i.materials.Release(id);
        }

        // Recycle the index only after the device retires draws that may
        // still read it; a new material can then not inherit those draws.
        const auto queue = i.recycled;
        const auto index = id.Index();
        i.device->Retire([queue, index] { queue->Push(index); });

        i.logger->LogTrace("MaterialPool::Destroy id={}", id.Index());
    }

    void MaterialPool::SetDebugName(const MaterialHandle   id,
                                    const std::string_view name)
    {
        auto&         i = *mImpl;
        SpinLockGuard guard(i.lock);
        if (auto* material = i.materials.Find(id))
            material->debugName.assign(name);
    }

    void MaterialPool::Impl::writeBindlessMaterial(
        const std::uint32_t index, const MaterialCreateInfo& info)
    {
        auto resolveIndex = [&](const std::optional<TextureHandle>& textureId,
                                const std::uint32_t fallback) -> std::uint32_t {
            if (!textureId || !texturePool->Contains(*textureId))
                return fallback;
            return MaterialDescriptorResources::TextureHeapIndex(
                textureId->Index());
        };

        MaterialGPU gpu {};
        gpu.albedoIndex = resolveIndex(info.albedo, kBindlessWhiteTexture);
        gpu.normalIndex = resolveIndex(info.normal, kBindlessWhiteTexture);
        gpu.roughnessIndex =
            resolveIndex(info.roughness, kBindlessWhiteTexture);
        gpu.emissiveIndex = resolveIndex(info.emissive, kBindlessBlackTexture);
        gpu.metalnessIndex =
            resolveIndex(info.metalness, kBindlessBlackTexture);
        gpu.occlusionIndex =
            resolveIndex(info.occlusion, kBindlessWhiteTexture);
        if (HasFlag(info.flags, MaterialFlags::PackedMR) && !info.occlusion &&
            info.roughness)
            gpu.occlusionIndex = gpu.roughnessIndex;

        gpu.albedoFactor       = info.albedoFactor;
        gpu.emissiveFactor     = glm::vec4(info.emissiveFactor, info.aoFactor);
        gpu.roughMetal         = { info.roughnessFactor, info.metalnessFactor };
        gpu.materialId         = static_cast<float>(index);
        gpu.alphaCutoff        = info.alphaCutoff;
        gpu.alphaMode          = static_cast<std::uint32_t>(info.alphaMode);
        gpu.clearcoat          = info.clearcoat;
        gpu.clearcoatRoughness = info.clearcoatRoughness;
        gpu.transmission       = info.transmission;
        gpu.ior                = info.ior > 1e-3f ? info.ior : 1.5f;

        gpu.flags = info.flags;

        materialsRes->WriteMaterial(index, gpu);
    }
} // namespace FREYA_NAMESPACE
