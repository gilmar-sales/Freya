// Energy and orientation checks of the deferred PBR shading. Each case renders
// one surface and reads the composited pixels back.

#include <Freya/Advanced.hpp>
#include <Freya/Freya.hpp>

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <exception>
#include <fstream>
#include <optional>
#include <string>
#include <vector>

namespace
{
    constexpr std::uint32_t kWidth  = 320;
    constexpr std::uint32_t kHeight = 200;

    struct Case
    {
        float       roughness    = 1.0f;
        float       albedo       = 1.0f;
        fra::Vec3   normal       = { 0.0f, 0.0f, 1.0f };
        fra::Vec3   tangent      = { 1.0f, 0.0f, 0.0f };
        fra::Vec3   eye          = { 0.0f, 0.0f, 3.0f };
        float       sun          = 0.0f; // shines from the camera
        float       iblIntensity = 0.0f;
        fra::Vec3   sky          = { 0.0f, 0.0f, 0.0f }; // upper hemisphere
        fra::Vec3   ground       = { 0.0f, 0.0f, 0.0f };
        const char* name         = "";

        // Material factors, left unset on the builder when empty.
        std::optional<float> metallic;
        std::optional<float> emissive;
        bool                 emissiveTexture = false; // 1x1 white

        std::string          error;
        fra::ViewportCapture image;
    };

    Case* gCase = nullptr;

    // Flat Radiance RGBE equirect, sky on the top half. Always rewritten: the
    // IBL disk cache is keyed on the mtime, so every run bakes again.
    std::string WriteEnvironment(const Case& test)
    {
        const std::string path = std::string("pbr_") + test.name + ".hdr";
        std::ofstream     out(path, std::ios::binary);
        out << "#?RADIANCE\nFORMAT=32-bit_rle_rgbe\n\n-Y 32 +X 64\n";
        for (int y = 0; y < 32; ++y)
        {
            const fra::Vec3 c     = y < 16 ? test.sky : test.ground;
            const float     peak  = std::max({ c.x, c.y, c.z, 1e-6f });
            int             e     = 0;
            const float     scale = std::frexp(peak, &e) * 256.0f / peak;
            const std::array<std::uint8_t, 4> rgbe = {
                static_cast<std::uint8_t>(c.x * scale),
                static_cast<std::uint8_t>(c.y * scale),
                static_cast<std::uint8_t>(c.z * scale),
                static_cast<std::uint8_t>(e + 128),
            };
            for (int x = 0; x < 64; ++x)
                out.write(reinterpret_cast<const char*>(rgbe.data()), 4);
        }
        return path;
    }

    /// A square of side 2 at the origin, facing Case::normal.
    class SurfaceApp final : public fra::AbstractApplication
    {
      public:
        explicit SurfaceApp(const skr::Arc<skr::ServiceProvider>& services) :
            AbstractApplication(services)
        {
        }

        void StartUp() override
        {
            const auto root      = GetRootServiceProvider();
            const auto meshes    = root->GetService<fra::MeshPool>();
            const auto materials = root->GetService<fra::MaterialPool>();

            const fra::Vec3 n          = gCase->normal;
            const fra::Vec3 t          = gCase->tangent;
            const fra::Vec3 b          = fra::Cross(n, t);
            const fra::Vec3 corners[4] = { (t + b) * -1.0f, t - b, t + b,
                                           b - t };
            std::vector<fra::Vertex> vertices(4);
            for (int i = 0; i < 4; ++i)
            {
                vertices[i].position = corners[i];
                vertices[i].color    = fra::Vec3(1.0f);
                vertices[i].normal   = n;
                vertices[i].tangent  = t;
            }
            fra::Scene::Instance quad {};
            // Counter-clockwise seen from the normal's side: front facing.
            quad.mesh    = meshes->CreateMesh(vertices, { 0, 1, 2, 0, 2, 3 });
            auto builder = fra::MaterialBuilder(materials);
            builder
                .SetAlbedoFactor(
                    { gCase->albedo, gCase->albedo, gCase->albedo, 1.f })
                .SetRoughnessFactor(gCase->roughness);
            if (gCase->metallic)
                builder.SetMetalnessFactor(*gCase->metallic);
            if (gCase->emissive)
                builder.SetEmissiveFactor(fra::Vec3(*gCase->emissive));
            if (gCase->emissiveTexture)
            {
                const std::uint8_t white[4] = { 255, 255, 255, 255 };
                builder.SetEmissive(
                    root->GetService<fra::TexturePool>()
                        ->CreateTextureFromMemory(white, 1, 1, 4, 1));
            }
            quad.material  = builder.Build();
            quad.transform = fra::SceneTransform::FromMatrix(fra::Mat4(1.0f));
            quad.entityId  = 1;
            mScene.Add(quad);

            if (gCase->sun > 0.0f)
            {
                auto sun = fra::MakeDirectionalLight(
                    fra::Normalize(gCase->eye) * -1.0f, fra::Vec3(1.0f),
                    gCase->sun);
                fra::SetFlag(sun.flags, fra::LightFlags::CastShadows, false);
                GetMainServiceProvider()
                    ->GetService<fra::LightService>()
                    ->AddLight(sun);
            }

            if (!fra::Advanced(*mRenderer).SetViewportTarget(kWidth, kHeight))
                gCase->error = "Failed to set the viewport target";
        }

        void Update() override
        {
            auto advanced = fra::Advanced(*mRenderer);
            ++mFrames;
            if (advanced.TryConsumeViewportCapture(gCase->image) ||
                !gCase->error.empty() || mFrames > 60)
            {
                mWindow->Close();
                return;
            }
            if (mFrames == 4)
                advanced.RequestViewportCapture();

            mRenderer->UpdateCamera(
                gCase->eye, fra::Vec3(0.0f), fra::Vec3(0.f, 1.f, 0.f));
            mRenderer->BeginFrame();
            mScene.Upload(*mRenderer);
            mRenderer->EndFrame([] {});
        }

      private:
        fra::Scene mScene;
        unsigned   mFrames = 0;
    };

    void Render(Case& test)
    {
        gCase                  = &test;
        const std::string path = WriteEnvironment(test);
        try
        {
            const auto app =
                skr::ApplicationBuilder()
                    .WithExtension<fra::FreyaExtension>(
                        [&](fra::FreyaExtension freya) {
                            freya.WithOptions(
                                [&](fra::EngineOptionsBuilder& options) {
                                    options.SetShaderRoot(FREYA_SHADER_ROOT);
                                    options.SetTitle("Freya PBR lighting")
                                        .SetWidth(256)
                                        .SetHeight(256)
                                        .SetVSync(false)
                                        .SetFullscreen(false)
                                        .SetExposure(1.0f)
                                        .SetEnvironmentMapPath(path)
                                        .SetIblIntensity(test.iblIntensity)
                                        .SetAmbient(fra::Vec3(0.0f), 0.0f)
                                        .SetShadowQuality(
                                            fra::ShadowQuality::Off)
                                        .SetSsaoQuality(fra::SsaoQuality::Off)
                                        .SetEnableBloom(false);
                                });
                        })
                    .Build<SurfaceApp>();
            app->Run();
        }
        catch (const std::exception& error)
        {
            test.error = error.what();
        }
        gCase = nullptr;
    }

    std::array<int, 3> CenterPixel(const fra::ViewportCapture& image)
    {
        const auto i =
            (std::size_t { image.height / 2 } * image.width + image.width / 2) *
            4;
        return { image.rgba[i], image.rgba[i + 1], image.rgba[i + 2] };
    }

    /// Display value of linear radiance x: ACES fit, then gamma 2.2.
    int Display(const float x)
    {
        const float t =
            (x * (2.51f * x + 0.03f)) / (x * (2.43f * x + 0.59f) + 0.14f);
        return static_cast<int>(
            std::lround(std::pow(std::clamp(t, 0.f, 1.f), 1.f / 2.2f) * 255.f));
    }
} // namespace

// White furnace: a white diffuse surface in a constant environment reflects
// that radiance, never more.
TEST(PbrLighting, WhiteSurfaceReflectsNoMoreThanTheEnvironment)
{
    Case test;
    test.name         = "furnace";
    test.iblIntensity = 1.0f;
    test.sky = test.ground = fra::Vec3(0.25f);
    Render(test);

    ASSERT_TRUE(test.error.empty()) << test.error;
    ASSERT_FALSE(test.image.rgba.empty());
    const auto pixel = CenterPixel(test.image);
    EXPECT_GE(pixel[0], Display(0.22f));
    EXPECT_LE(pixel[0], Display(0.26f));
}

namespace
{
    Case OrientationCase(const char* name)
    {
        Case test;
        test.name         = name;
        test.albedo       = 0.5f;
        test.normal       = { 0.0f, 1.0f, 0.0f };
        test.eye          = { 0.0f, 2.0f, 2.0f };
        test.iblIntensity = 1.0f;
        test.sky          = { 0.0f, 0.0f, 0.5f };
        test.ground       = { 0.5f, 0.0f, 0.0f };
        return test;
    }

    void ExpectSkyColor(Case& test)
    {
        Render(test);

        ASSERT_TRUE(test.error.empty()) << test.error;
        ASSERT_FALSE(test.image.rgba.empty());
        const auto pixel = CenterPixel(test.image);
        EXPECT_GT(pixel[2], pixel[0] + 40)
            << pixel[0] << "," << pixel[1] << "," << pixel[2];
    }
} // namespace

TEST(PbrLighting, UpwardSurfaceTakesDiffuseLightFromTheSky)
{
    auto test = OrientationCase("orientation");
    ExpectSkyColor(test);
}

// The texture loader's global flip flag must not turn a later environment
// upside down (second window, device recreation).
TEST(PbrLighting, EnvironmentLoadedAfterTexturesStaysUpright)
{
    auto first = OrientationCase("first_renderer");
    Render(first);
    auto second = OrientationCase("second_renderer");
    ExpectSkyColor(second);
}

// Mirror configuration (N = V = L) at roughness 0.1: D = 1 / (pi * a^2), so
// the radiance of a dielectric is about F0 / (4 pi a^2) = 31.8 per unit sun.
TEST(PbrLighting, SmoothSurfaceKeepsItsSpecularPeak)
{
    Case test;
    test.name      = "highlight";
    test.roughness = 0.1f;
    test.albedo    = 0.0f;
    test.sun       = 0.01f;
    Render(test);

    ASSERT_TRUE(test.error.empty()) << test.error;
    ASSERT_FALSE(test.image.rgba.empty());
    int peak = 0;
    for (std::size_t i = 0; i < test.image.rgba.size(); i += 4)
        peak = std::max<int>(peak, test.image.rgba[i]);
    EXPECT_GE(peak, Display(0.25f));
    EXPECT_LE(peak, Display(0.40f));
}

// Factors must work without a texture (glTF: the factor alone is the value).
TEST(PbrMaterial, EmissiveFactorWithoutATextureGlows)
{
    Case test;
    test.name     = "emissive_factor";
    test.albedo   = 0.0f;
    test.emissive = 0.25f;
    Render(test);

    ASSERT_TRUE(test.error.empty()) << test.error;
    ASSERT_FALSE(test.image.rgba.empty());
    // The G-buffer applies an emissive gain of 2.
    EXPECT_NEAR(CenterPixel(test.image)[0], Display(0.5f), 4);
}

TEST(PbrMaterial, MetalnessFactorWithoutATextureMakesAMetal)
{
    Case test;
    test.name      = "metal_factor";
    test.albedo    = 0.5f;
    test.roughness = 0.1f;
    test.metallic  = 1.0f;
    test.sun       = 0.001f;
    Render(test);

    ASSERT_TRUE(test.error.empty()) << test.error;
    ASSERT_FALSE(test.image.rgba.empty());
    // A metal reflects F0 = albedo (0.4 here), a dielectric 0.04 (0.03).
    EXPECT_GE(CenterPixel(test.image)[0], Display(0.3f));
}

// The builder's defaults stay inert: no metal, no glow.
TEST(PbrMaterial, UnsetFactorsWithoutTexturesDoNothing)
{
    Case test;
    test.name      = "unset_factors";
    test.albedo    = 0.5f;
    test.roughness = 0.1f;
    test.sun       = 0.001f;
    Render(test);

    ASSERT_TRUE(test.error.empty()) << test.error;
    ASSERT_FALSE(test.image.rgba.empty());
    EXPECT_LE(CenterPixel(test.image)[0], Display(0.08f));
}

TEST(PbrMaterial, EmissiveTextureWithoutAFactorGlows)
{
    Case test;
    test.name            = "emissive_texture";
    test.albedo          = 0.0f;
    test.emissiveTexture = true;
    Render(test);

    ASSERT_TRUE(test.error.empty()) << test.error;
    ASSERT_FALSE(test.image.rgba.empty());
    EXPECT_NEAR(CenterPixel(test.image)[0], Display(2.0f), 4);
}
