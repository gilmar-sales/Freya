#pragma once

#include "Freya/Math/Math.hpp"

namespace FREYA_NAMESPACE
{
    /**
     * @brief The OpenPBR Surface parameters Freya renders, with their names
     * and defaults from the specification (snake_case there).
     *
     * Apply with MaterialBuilder::SetOpenPbr; textures are set with the
     * builder's own setters and multiply these values.
     *
     * Not supported: specular_color, coat_color and coat_ior (the coat is IOR
     * 1.5), anisotropy, fuzz, subsurface, thin film, transmission_scatter,
     * dispersion and base_diffuse_roughness.
     */
    struct OpenPbrSurface
    {
        float baseWeight = 1.0f;
        Vec3  baseColor { 0.8f, 0.8f, 0.8f };
        float baseMetalness = 0.0f;

        /// Dielectric reflection only; metals take base_color.
        float specularWeight    = 1.0f;
        float specularRoughness = 0.3f;
        float specularIor       = 1.5f;

        float transmissionWeight = 0.0f;
        Vec3  transmissionColor { 1.0f, 1.0f, 1.0f };
        /// World units at which white light turns into transmissionColor;
        /// 0 tints at the surface.
        float transmissionDepth = 0.0f;

        float coatWeight    = 0.0f;
        float coatRoughness = 0.0f;

        /// Same scale as MaterialBuilder::SetEmissiveFactor, not nits: Freya
        /// has no physical light units.
        float emissionLuminance = 0.0f;
        Vec3  emissionColor { 1.0f, 1.0f, 1.0f };

        float geometryOpacity = 1.0f;
        /// Depth of the volume in mesh units, standing in for
        /// geometry_thin_walled: 0 is a thin wall.
        float geometryThickness = 0.0f;
    };
} // namespace FREYA_NAMESPACE
