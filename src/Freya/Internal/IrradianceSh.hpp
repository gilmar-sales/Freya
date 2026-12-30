#pragma once

#include "Freya/Config.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <numbers>
#include <vector>

#include "Freya/Math/Math.hpp"
namespace FREYA_NAMESPACE
{
    /**
     * @brief Order-2 (9 coefficient) spherical-harmonic fit of the baked
     * irradiance map, evaluated in the lighting shader instead of sampling
     * the equirect map (no texture fetch, no atan/asin).
     *
     * Coefficients are stored directly as irradiance (already
     * cosine-convolved), so the shader just evaluates
     * `sum(c[i] * basis_i(n))`. The basis order matches
     * `EvalIrradianceSh` in Shaders/Include/pbr_ibl.inc.
     */
    struct IrradianceSh
    {
        std::array<Vec4, 9> c {}; ///< rgb per basis function, w unused
    };

    namespace IrradianceShDetail
    {
        inline std::array<float, 9> Basis(const Vec3& n)
        {
            return {
                0.282095f,
                0.488603f * n.y,
                0.488603f * n.z,
                0.488603f * n.x,
                1.092548f * n.x * n.y,
                1.092548f * n.y * n.z,
                0.315392f * (3.0f * n.z * n.z - 1.0f),
                1.092548f * n.x * n.z,
                0.546274f * (n.x * n.x - n.y * n.y),
            };
        }
    } // namespace IrradianceShDetail

    /**
     * @brief Direction of the irradiance map texel at (u, v), the inverse of
     * the lighting shader's `SampleSphericalMap` (v = 0 looks down).
     *
     * The bake and every reader must use it: the map is not laid out like the
     * source environment (v = 0 up).
     */
    inline Vec3 IrradianceTexelDirection(const float u, const float v)
    {
        constexpr float kPi = std::numbers::pi_v<float>;

        const float lat = (v - 0.5f) * kPi;
        const float phi = (u - 0.5f) * 2.0f * kPi;
        return Vec3(std::cos(lat) * std::cos(phi), std::sin(lat),
                    std::cos(lat) * std::sin(phi));
    }

    /**
     * @brief Bakes an RGBA32F equirect irradiance map (width x height).
     *
     * @p radiance maps a unit direction to the environment's RGB radiance.
     * Texels store the irradiance E (pi for a constant radiance of 1).
     */
    template <typename Radiance>
    std::vector<float> ConvolveIrradiance(Radiance&& radiance, const int width,
                                          const int height)
    {
        constexpr float kPi           = std::numbers::pi_v<float>;
        constexpr int   kPhiSamples   = 48;
        constexpr int   kThetaSamples = 16;

        std::vector<float> dst(
            static_cast<std::size_t>(width) * height * 4, 0.0f);

        for (int y = 0; y < height; ++y)
        {
            for (int x = 0; x < width; ++x)
            {
                const Vec3 N = IrradianceTexelDirection(
                    (x + 0.5f) / width, (y + 0.5f) / height);

                const Vec3 up =
                    std::abs(N.z) < 0.999f ? Vec3(0, 0, 1) : Vec3(1, 0, 0);
                const Vec3 tangent   = Normalize(Cross(up, N));
                const Vec3 bitangent = Cross(N, tangent);

                Vec3  irradiance(0.0f);
                float weightSum = 0.0f;

                for (int phiI = 0; phiI < kPhiSamples; ++phiI)
                {
                    const float phi = (phiI + 0.5f) / kPhiSamples * 2.0f * kPi;
                    for (int thetaI = 0; thetaI < kThetaSamples; ++thetaI)
                    {
                        // Elevation above the tangent plane.
                        const float theta =
                            (thetaI + 0.5f) / kThetaSamples * 0.5f * kPi;
                        const float sinT = std::sin(theta);
                        const float cosT = std::cos(theta);

                        const Vec3 sampleDir = Normalize(
                            tangent * (std::sin(phi) * cosT) +
                            bitangent * (std::cos(phi) * cosT) + N * sinT);

                        // Cosine to the normal (sinT) times solid angle.
                        const float w = cosT * sinT;
                        irradiance += radiance(sampleDir) * w;
                        weightSum += w;
                    }
                }

                irradiance = kPi * irradiance / std::max(weightSum, 1e-4f);

                const std::size_t i =
                    (static_cast<std::size_t>(y) * width + x) * 4;
                dst[i]     = irradiance.x;
                dst[i + 1] = irradiance.y;
                dst[i + 2] = irradiance.z;
                dst[i + 3] = 1.0f;
            }
        }
        return dst;
    }

    /**
     * @brief Projects an RGBA32F irradiance map onto SH9.
     *
     * Texel (u, v) is mapped to the normal that the lighting shader's
     * `SampleSphericalMap` would send to that texel (u = atan(z,x)/2pi + .5,
     * v = asin(y)/pi + .5), so the fit reproduces what the shader used to
     * read from the texture. Weights are the texel solid angles.
     */
    inline IrradianceSh ProjectIrradianceSh(const std::vector<float>& rgba,
                                            const int width, const int height)
    {
        constexpr float kPi = std::numbers::pi_v<float>;

        IrradianceSh sh {};
        for (int y = 0; y < height; ++y)
        {
            const float v   = (static_cast<float>(y) + 0.5f) / height;
            const float lat = (v - 0.5f) * kPi;
            const float dOmega =
                (2.0f * kPi / width) * (kPi / height) * std::cos(lat);

            for (int x = 0; x < width; ++x)
            {
                const float u = (static_cast<float>(x) + 0.5f) / width;
                const Vec3  n = IrradianceTexelDirection(u, v);

                const auto basis = IrradianceShDetail::Basis(n);

                const std::size_t i =
                    (static_cast<std::size_t>(y) * width + x) * 4;
                const Vec3 e(rgba[i], rgba[i + 1], rgba[i + 2]);
                for (std::size_t k = 0; k < sh.c.size(); ++k)
                    sh.c[k] += Vec4(e * (basis[k] * dOmega), 0.0f);
            }
        }
        return sh;
    }

    /// CPU mirror of the shader evaluation (used by tests).
    inline Vec3 EvaluateIrradianceSh(const IrradianceSh& sh, const Vec3& n)
    {
        const auto basis = IrradianceShDetail::Basis(n);
        Vec3       e(0.0f);
        for (std::size_t k = 0; k < sh.c.size(); ++k)
            e += Vec3(sh.c[k]) * basis[k];
        return Max(e, Vec3(0.0f));
    }
} // namespace FREYA_NAMESPACE
