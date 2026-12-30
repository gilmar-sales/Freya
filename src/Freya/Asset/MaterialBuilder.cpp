#include "Freya/Asset/MaterialBuilder.hpp"
#include <algorithm>

namespace FREYA_NAMESPACE
{
    MaterialBuilder::MaterialBuilder(skr::Arc<MaterialPool> pool) :
        mPool(std::move(pool))
    {
    }

    MaterialBuilder MaterialBuilder::Edit(skr::Arc<MaterialPool> pool,
                                          const MaterialHandle   material)
    {
        MaterialBuilder builder(std::move(pool));
        if (builder.mPool->Read(material, builder))
            builder.mTarget = material;
        return builder;
    }

    MaterialHandle MaterialBuilder::Build()
    {
        const MaterialHandle handle = mPool->Create(*this);
        if (!mDebugName.empty())
            mPool->SetDebugName(handle, mDebugName);
        return handle;
    }

    bool MaterialBuilder::Apply()
    {
        if (!mTarget || !mPool->Update(*mTarget, *this))
            return false;
        if (!mDebugName.empty())
            mPool->SetDebugName(*mTarget, mDebugName);
        return true;
    }

    MaterialBuilder& MaterialBuilder::SetOpenPbr(const OpenPbrSurface& surface)
    {
        const float metalness = std::clamp(surface.baseMetalness, 0.f, 1.f);
        const float transmission =
            std::clamp(surface.transmissionWeight, 0.f, 1.f);
        // The albedo tints what is transmitted, which base_color does not in
        // OpenPBR: it fades out as the base turns into glass.
        const float glass  = transmission * (1.f - metalness);
        const Vec3  base   = surface.baseColor * surface.baseWeight;
        const Vec3  albedo = base * (1.f - glass) + Vec3(1.f, 1.f, 1.f) * glass;

        mData.albedoFactor        = Vec4(albedo, surface.geometryOpacity);
        mData.metalnessFactor     = metalness;
        mData.roughnessFactor     = surface.specularRoughness;
        mData.specularWeight      = surface.specularWeight;
        mData.ior                 = surface.specularIor;
        mData.transmission        = transmission;
        mData.thickness           = surface.geometryThickness;
        mData.attenuationColor    = surface.transmissionColor;
        mData.attenuationDistance = surface.transmissionDepth;
        mData.clearcoat           = surface.coatWeight;
        mData.clearcoatRoughness  = surface.coatRoughness;
        mData.emissiveFactor =
            surface.emissionColor * surface.emissionLuminance;
        mData.alphaMode = transmission > 0.f || surface.geometryOpacity < 1.f
                              ? AlphaMode::Blend
                              : AlphaMode::Opaque;
        return *this;
    }
} // namespace FREYA_NAMESPACE
