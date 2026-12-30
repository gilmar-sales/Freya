#include <Freya/Internal/IrradianceSh.hpp>
#include <Freya/Math/Math.hpp>

#include <gtest/gtest.h>

#include <cmath>
#include <functional>
#include <numbers>
#include <vector>

namespace
{
    constexpr int kW = 64;
    constexpr int kH = 32;

    // Bakes `fn(n)` into an RGBA32F map using the same texel -> normal
    // convention as the lighting shader's SampleSphericalMap.
    std::vector<float> Bake(const std::function<fra::Vec3(fra::Vec3)>& fn)
    {
        constexpr float    kPi = std::numbers::pi_v<float>;
        std::vector<float> out(static_cast<std::size_t>(kW) * kH * 4, 1.0f);
        for (int y = 0; y < kH; ++y)
            for (int x = 0; x < kW; ++x)
            {
                const float     phi = ((x + 0.5f) / kW - 0.5f) * 2.0f * kPi;
                const float     lat = ((y + 0.5f) / kH - 0.5f) * kPi;
                const fra::Vec3 n(std::cos(lat) * std::cos(phi), std::sin(lat),
                                  std::cos(lat) * std::sin(phi));
                const fra::Vec3 e = fn(n);
                const auto      i = (static_cast<std::size_t>(y) * kW + x) * 4;
                out[i]            = e.x;
                out[i + 1]        = e.y;
                out[i + 2]        = e.z;
            }
        return out;
    }
} // namespace

TEST(IrradianceSh, ConstantMapReconstructsConstant)
{
    const auto map =
        Bake([](fra::Vec3) { return fra::Vec3(2.0f, 1.0f, 0.5f); });
    const auto sh = fra::ProjectIrradianceSh(map, kW, kH);

    for (const auto& n :
         { fra::Vec3(1, 0, 0), fra::Vec3(0, 1, 0), fra::Vec3(0, 0, -1),
           fra::Normalize(fra::Vec3(1, 2, -3)) })
    {
        const auto e = fra::EvaluateIrradianceSh(sh, n);
        EXPECT_NEAR(e.x, 2.0f, 0.02f);
        EXPECT_NEAR(e.y, 1.0f, 0.02f);
        EXPECT_NEAR(e.z, 0.5f, 0.02f);
    }
}

TEST(IrradianceSh, UpDownGradientKeepsOrientation)
{
    // Sky-like: bright for +Y normals, dark for -Y. A flipped or rotated
    // convention would invert this.
    const auto map = Bake([](fra::Vec3 n) {
        const float s = 1.0f + 0.5f * n.y;
        return fra::Vec3(s);
    });
    const auto sh  = fra::ProjectIrradianceSh(map, kW, kH);

    EXPECT_NEAR(fra::EvaluateIrradianceSh(sh, { 0, 1, 0 }).x, 1.5f, 0.03f);
    EXPECT_NEAR(fra::EvaluateIrradianceSh(sh, { 0, -1, 0 }).x, 0.5f, 0.03f);
    EXPECT_NEAR(fra::EvaluateIrradianceSh(sh, { 1, 0, 0 }).x, 1.0f, 0.03f);
}

TEST(IrradianceSh, HorizontalDirectionIsNotMirrored)
{
    const auto map = Bake([](fra::Vec3 n) {
        const float s = 1.0f + 0.5f * n.x;
        return fra::Vec3(s);
    });
    const auto sh  = fra::ProjectIrradianceSh(map, kW, kH);

    EXPECT_NEAR(fra::EvaluateIrradianceSh(sh, { 1, 0, 0 }).x, 1.5f, 0.03f);
    EXPECT_NEAR(fra::EvaluateIrradianceSh(sh, { -1, 0, 0 }).x, 0.5f, 0.03f);
}

// The bake and the reader must agree on which direction a texel is.
TEST(IrradianceSh, BakedSkyLightsUpwardNormalsFromAbove)
{
    const auto sky = [](const fra::Vec3& dir) {
        return dir.y > 0.0f ? fra::Vec3(0, 0, 1) : fra::Vec3(1, 0, 0);
    };
    const auto sh =
        fra::ProjectIrradianceSh(fra::ConvolveIrradiance(sky, kW, kH), kW, kH);

    const auto up   = fra::EvaluateIrradianceSh(sh, { 0, 1, 0 });
    const auto down = fra::EvaluateIrradianceSh(sh, { 0, -1, 0 });
    EXPECT_GT(up.z, up.x);
    EXPECT_GT(down.x, down.z);
}

TEST(IrradianceSh, BakedSidesAreNotMirrored)
{
    const auto env = [](const fra::Vec3& dir) {
        return fra::Vec3(std::max(dir.x, 0.0f), 0.0f, std::max(dir.z, 0.0f));
    };
    const auto sh =
        fra::ProjectIrradianceSh(fra::ConvolveIrradiance(env, kW, kH), kW, kH);

    EXPECT_GT(fra::EvaluateIrradianceSh(sh, { 1, 0, 0 }).x,
              fra::EvaluateIrradianceSh(sh, { -1, 0, 0 }).x + 1.0f);
    EXPECT_GT(fra::EvaluateIrradianceSh(sh, { 0, 0, 1 }).z,
              fra::EvaluateIrradianceSh(sh, { 0, 0, -1 }).z + 1.0f);
}

TEST(IrradianceSh, BakeStoresIrradianceNotRadiance)
{
    const auto map = fra::ConvolveIrradiance(
        [](const fra::Vec3&) { return fra::Vec3(1.0f); }, kW, kH);

    EXPECT_NEAR(map[0], std::numbers::pi_v<float>, 0.01f);
}

TEST(IrradianceSh, ClampsNegativeLobesToZero)
{
    // A very sharp lobe makes the order-2 fit ring negative on the far side.
    const auto map = Bake([](fra::Vec3 n) {
        const float d = std::max(fra::Dot(n, fra::Vec3(0, 1, 0)), 0.0f);
        return fra::Vec3(std::pow(d, 64.0f) * 50.0f);
    });
    const auto sh  = fra::ProjectIrradianceSh(map, kW, kH);

    for (const auto& n : { fra::Vec3(0, -1, 0), fra::Vec3(1, -1, 0) })
    {
        const auto e = fra::EvaluateIrradianceSh(sh, fra::Normalize(n));
        EXPECT_GE(e.x, 0.0f);
    }
}
