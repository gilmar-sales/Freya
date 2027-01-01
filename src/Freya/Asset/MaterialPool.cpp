#include "Freya/Asset/MaterialPool.hpp"
#include "Freya/Math/Math.hpp"

#include "Freya/Asset/GpuScene.hpp"
#include "Freya/Asset/MaterialBuilder.hpp"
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
    namespace
    {
        // Shader-only bit of MaterialGPU::flags, above the MaterialFlags ones.
        // Matches kMaterialFlagTwoChannelNormal in material_gpu.inc.
        constexpr auto kTwoChannelNormalFlag =
            static_cast<MaterialFlags>(1u << 31);
        // Matches kMaterialFlagSrgbAlbedo and kMaterialFlagSrgbEmissive.
        constexpr auto kSrgbAlbedoFlag   = static_cast<MaterialFlags>(1u << 30);
        constexpr auto kSrgbEmissiveFlag = static_cast<MaterialFlags>(1u << 29);
    } // namespace

    struct MaterialPool::Impl
    {
        // CPU-side record of one live material.
        struct Record
        {
            MaterialBuilder::Data data;
            std::string           debugName; ///< CPU-only, used in log output
        };

        skr::Arc<MaterialDescriptorResources> materialsRes;
        skr::Arc<TexturePool>                 texturePool;
        skr::Arc<Device>                      device;
        skr::Arc<skr::Logger<MaterialPool>>   logger;

        // Guards `materials` and `recycled` draining. Taken before the
        // texture pool's lock, never after it.
        mutable SpinLock lock;
        // Slot index is the GPU material index (MaterialGPU::materialId).
        SlotMap<Record, MaterialHandle> materials {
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

        void writeBindlessMaterial(std::uint32_t                index,
                                   const MaterialBuilder::Data& info);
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

        mImpl->materials.ForEach([&](MaterialHandle handle, Impl::Record&) {
            mImpl->materialsRes->WriteMaterial(handle.Index(), MaterialGPU {});
        });
    }

    MaterialHandle MaterialPool::CreateFromTextureFiles(
        std::vector<std::string> texturesPath)
    {
        auto&           i = *mImpl;
        MaterialBuilder builder { skr::Arc<MaterialPool> {} };
        auto&           data = builder.mData;
        if (!texturesPath.empty())
            data.albedo = i.texturePool->CreateTextureFromFile(
                texturesPath[0], TextureColorSpace::Srgb);
        if (texturesPath.size() > 1)
            data.normal = i.texturePool->CreateTextureFromFile(texturesPath[1]);
        if (texturesPath.size() > 2)
            data.roughness =
                i.texturePool->CreateTextureFromFile(texturesPath[2]);
        if (texturesPath.size() > 3)
            data.emissive = i.texturePool->CreateTextureFromFile(
                texturesPath[3], TextureColorSpace::Srgb);
        if (texturesPath.size() > 4)
            data.metalness =
                i.texturePool->CreateTextureFromFile(texturesPath[4]);
        if (texturesPath.size() > 5)
            data.occlusion =
                i.texturePool->CreateTextureFromFile(texturesPath[5]);
        return Create(builder);
    }

    MaterialHandle MaterialPool::Create(const MaterialBuilder& builder)
    {
        auto& i = *mImpl;

        MaterialHandle handle;
        {
            SpinLockGuard guard(i.lock);
            i.reclaimSlots();
            handle = i.materials.Insert(Impl::Record { .data = builder.mData });
            i.writeBindlessMaterial(handle.Index(), builder.mData);
        }

        i.logger->LogTrace("MaterialPool::Create id={}", handle.Index());
        return handle;
    }

    bool MaterialPool::Update(const MaterialHandle   id,
                              const MaterialBuilder& builder)
    {
        auto&         i = *mImpl;
        SpinLockGuard guard(i.lock);
        auto*         record = i.materials.Find(id);
        if (record == nullptr)
            return false;

        record->data = builder.mData;
        i.writeBindlessMaterial(id.Index(), builder.mData);
        return true;
    }

    bool MaterialPool::Read(const MaterialHandle id,
                            MaterialBuilder&     builder) const
    {
        SpinLockGuard guard(mImpl->lock);
        const auto*   record = mImpl->materials.Find(id);
        if (record == nullptr)
            return false;

        builder.mData      = record->data;
        builder.mDebugName = record->debugName;
        return true;
    }

    MaterialDrawInfo MaterialPool::GetDrawInfo(MaterialHandle id) const
    {
        SpinLockGuard    guard(mImpl->lock);
        MaterialDrawInfo draw {};
        if (const auto* record = mImpl->materials.Find(id))
        {
            draw.techniqueId = record->data.techniqueId;
            draw.alphaMode   = record->data.alphaMode;
        }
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

            i.writeBindlessMaterial(id.Index(), MaterialBuilder::Data {});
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
        if (auto* record = i.materials.Find(id))
            record->debugName.assign(name);
    }

    void MaterialPool::SetGlobalParam(const std::uint32_t index,
                                      const Vec4&         value)
    {
        SpinLockGuard guard(mImpl->lock);
        mImpl->materialsRes->WriteGlobal(index, value);
    }

    void MaterialPool::Impl::writeBindlessMaterial(
        const std::uint32_t index, const MaterialBuilder::Data& info)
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
        // A missing map samples white, so the factor alone is the value.
        gpu.emissiveIndex = resolveIndex(info.emissive, kBindlessWhiteTexture);
        gpu.metalnessIndex =
            resolveIndex(info.metalness, kBindlessWhiteTexture);
        gpu.occlusionIndex =
            resolveIndex(info.occlusion, kBindlessWhiteTexture);
        if (HasFlag(info.flags, MaterialFlags::PackedOcclusion) &&
            !info.occlusion && info.roughness)
            gpu.occlusionIndex = gpu.roughnessIndex;

        // Unset factors keep a map fully on and its absence fully off.
        const bool hasEmissiveMap = gpu.emissiveIndex != kBindlessWhiteTexture;
        const bool hasMetalnessMap =
            HasFlag(info.flags, MaterialFlags::PackedMR)
                ? gpu.roughnessIndex != kBindlessWhiteTexture
                : gpu.metalnessIndex != kBindlessWhiteTexture;

        gpu.albedoFactor   = info.albedoFactor;
        gpu.emissiveFactor = Vec4(
            info.emissiveFactor.value_or(Vec3(hasEmissiveMap ? 1.0f : 0.0f)),
            info.aoFactor);
        gpu.roughMetal = {
            info.roughnessFactor,
            info.metalnessFactor.value_or(hasMetalnessMap ? 1.0f : 0.0f)
        };
        gpu.materialId         = static_cast<float>(index);
        gpu.alphaCutoff        = info.alphaCutoff;
        gpu.optics.w           = info.bottomFade;
        gpu.alphaMode          = static_cast<std::uint32_t>(info.alphaMode);
        gpu.clearcoat          = info.clearcoat;
        gpu.clearcoatRoughness = info.clearcoatRoughness;
        gpu.transmission       = info.transmission;
        gpu.ior                = info.ior > 1e-3f ? info.ior : 1.5f;

        gpu.flags = info.flags;
        if (info.normal &&
            texturePool->GetFormat(*info.normal) == TextureFormat::Bc5Unorm)
            gpu.flags = static_cast<MaterialFlags>(
                static_cast<std::uint32_t>(gpu.flags) |
                static_cast<std::uint32_t>(kTwoChannelNormalFlag));
        const auto srgb = [&](const std::optional<TextureHandle>& texture) {
            if (!texture)
                return false;
            const auto format = texturePool->GetFormat(*texture);
            return format && IsSrgb(*format);
        };
        const auto add = [&](const MaterialFlags flag) {
            gpu.flags = static_cast<MaterialFlags>(
                static_cast<std::uint32_t>(gpu.flags) |
                static_cast<std::uint32_t>(flag));
        };
        if (srgb(info.albedo))
            add(kSrgbAlbedoFlag);
        if (srgb(info.emissive))
            add(kSrgbEmissiveFlag);
        for (std::uint32_t i = 0; i < kMaterialCustomParams; ++i)
            gpu.custom[i] = info.custom[i];

        gpu.attenuation = Vec4(
            info.attenuationColor, std::max(info.attenuationDistance, 0.f));
        // Reflectance at normal incidence from the IOR, scaled by the weight
        // (OpenPBR 's specular modulation; glTF specularFactor).
        const float root = (gpu.ior - 1.0f) / (gpu.ior + 1.0f);
        gpu.optics.x =
            std::clamp(info.specularWeight * root * root, 0.0f, 1.0f);
        gpu.optics.y = std::max(info.thickness, 0.0f);
        // A heap index is small enough to be exact in a float; 0 is white.
        gpu.optics.z = static_cast<float>(
            resolveIndex(info.transmissionMap, kBindlessWhiteTexture));

        materialsRes->WriteMaterial(index, gpu);
    }
} // namespace FREYA_NAMESPACE
