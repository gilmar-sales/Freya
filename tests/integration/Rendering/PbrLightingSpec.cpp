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
#include <numbers>
#include <optional>
#include <string>
#include <vector>

namespace
{
    constexpr std::uint32_t kWidth  = 320;
    constexpr std::uint32_t kHeight = 200;

    /// Rectangle facing the origin.
    struct Rect
    {
        fra::Vec3 center;
        float     halfWidth;
        float     halfHeight;
        float     radiance;
    };

    fra::Vec3 RectNormal(const Rect& rect)
    {
        return fra::Normalize(rect.center) * -1.0f;
    }

    struct Case
    {
        float     roughness = 1.0f;
        float     albedo    = 1.0f;
        fra::Vec3 normal    = { 0.0f, 0.0f, 1.0f };
        fra::Vec3 tangent   = { 1.0f, 0.0f, 0.0f };
        fra::Vec3 eye       = { 0.0f, 0.0f, 3.0f };
        float     sun       = 0.0f; // shines from sunFrom, or the camera
        float     ambient   = 0.0f; // white constant ambient
        std::optional<fra::Vec3> sunFrom;
        // A small square between the sun and the surface, shadows on.
        bool sunBlocker = false;
        bool mirrored   = false; // instance scaled by -1 in x
        // Normal map with columns tilted +-37 degrees, one texel each.
        bool ridges = false;

        std::optional<float>           occlusion; // material AO factor
        std::optional<fra::Tonemapper> tonemapper;
        // Albedo map of black and white texels, stored as sRGB.
        bool srgbChecker = false;
        // Box probe in slot 0: gray above its horizon, black below.
        std::optional<fra::ReflectionProbe> probe;
        // Gray level of the procedural sky's zenith; the rest of it is black.
        std::optional<float> skyZenith;
        // The whole sky takes the zenith's gray.
        bool  uniformSky = false;
        float exposure   = 1.0f;
        // Physical units, exposed at this EV100.
        std::optional<float> ev100;
        // Meter instead: ev100 is then only the starting point.
        bool autoExposure = false;
        // Lux the .hdr environment is calibrated to.
        std::optional<float> environmentLux;
        // The pre-exposure of the last frame.
        float preExposure = 0.0f;
        // Radiance of one environment texel, about 20 degrees above +Z.
        std::optional<float> sunTexel;
        // Show the ambient occlusion buffer instead of the lit frame.
        bool viewAo = false;
        // A wall 0.15 to the right of the origin, standing on the square.
        bool        wall         = false;
        float       iblIntensity = 0.0f;
        fra::Vec3   sky          = { 0.0f, 0.0f, 0.0f }; // upper hemisphere
        fra::Vec3   ground       = { 0.0f, 0.0f, 0.0f };
        const char* name         = "";

        // Material factors, left unset on the builder when empty.
        std::optional<float> metallic;
        std::optional<float> emissive;
        std::optional<float> coatRoughness; // full clearcoat when set
        bool                 blend = false; // drawn by the translucent pass
        std::optional<Rect>  area;
        // A punctual light of this many candela, toward sunFrom or the camera.
        std::optional<float> candela;
        float                distance = 2.0f;
        bool                 spot     = false;
        // Tangent-space normal stored as (x, y) in a BC5 normal map.
        std::optional<std::array<std::uint8_t, 2>> bc5Normal;
        float                                      tangentSign = 1.0f;
        bool emissiveTexture = false; // 1x1 white

        std::optional<float>               ior;
        std::optional<float>               specularWeight;
        std::optional<fra::OpenPbrSurface> openPbr;
        // A glTF file drawn instead of the square.
        std::string model;

        // A sphere of radius 0.5 instead of the square.
        bool sphere = false;
        // Captures to take, the camera moving 1/count of a pixel each time.
        unsigned offsets = 1;
        // The camera is set once, while the output still has the window's
        // proportions, instead of every frame.
        bool cameraOnce = false;

        std::string                       error;
        fra::ViewportCapture              image; // last capture
        std::vector<fra::ViewportCapture> frames;
    };

    Case* gCase = nullptr;

    fra::MeshHandle CreateSphere(fra::MeshPool& meshes)
    {
        constexpr int   kRings   = 64;
        constexpr int   kSectors = 128;
        constexpr float kPi      = std::numbers::pi_v<float>;

        std::vector<fra::Vertex>   vertices;
        std::vector<std::uint32_t> indices;
        for (int r = 0; r <= kRings; ++r)
        {
            const float theta = kPi * r / kRings;
            for (int s = 0; s <= kSectors; ++s)
            {
                const float phi = 2.0f * kPi * s / kSectors;
                fra::Vertex v {};
                v.normal =
                    fra::Vec3(std::sin(theta) * std::cos(phi), std::cos(theta),
                              std::sin(theta) * std::sin(phi));
                v.position = v.normal * 0.5f;
                v.tangent  = fra::Vec3(-std::sin(phi), 0.0f, std::cos(phi));
                v.color    = fra::Vec3(1.0f);
                vertices.push_back(v);
            }
        }
        for (int r = 0; r < kRings; ++r)
            for (int s = 0; s < kSectors; ++s)
            {
                const std::uint32_t a = r * (kSectors + 1) + s;
                const std::uint32_t b = a + kSectors + 1;
                indices.insert(indices.end(), { a, a + 1, b, b, a + 1, b + 1 });
            }
        return meshes.CreateMesh(vertices, indices);
    }

    constexpr int kSunColumn = 192; // of 256, facing +Z
    constexpr int kSunRow    = 50;  // of 128, about 19 degrees up

    // Flat Radiance RGBE equirect, sky on the top half. Always rewritten: the
    // IBL disk cache is keyed on the mtime, so every run bakes again.
    std::string WriteEnvironment(const Case& test)
    {
        const std::string path = std::string("pbr_") + test.name + ".hdr";
        std::ofstream     out(path, std::ios::binary);
        // A small sun needs small texels.
        const int height = test.sunTexel ? 128 : 32;
        out << "#?RADIANCE\nFORMAT=32-bit_rle_rgbe\n\n-Y " << height << " +X "
            << 2 * height << "\n";
        for (int y = 0; y < height; ++y)
        {
            const fra::Vec3 c     = y < height / 2 ? test.sky : test.ground;
            const float     peak  = std::max({ c.x, c.y, c.z, 1e-6f });
            int             e     = 0;
            const float     scale = std::frexp(peak, &e) * 256.0f / peak;
            const std::array<std::uint8_t, 4> rgbe = {
                static_cast<std::uint8_t>(c.x * scale),
                static_cast<std::uint8_t>(c.y * scale),
                static_cast<std::uint8_t>(c.z * scale),
                static_cast<std::uint8_t>(e + 128),
            };
            for (int x = 0; x < 2 * height; ++x)
            {
                auto texel = rgbe;
                if (test.sunTexel && x == kSunColumn && y == kSunRow)
                {
                    int        se   = 0;
                    const auto mant = std::frexp(*test.sunTexel, &se) * 256.0f;
                    texel.fill(static_cast<std::uint8_t>(mant));
                    texel[3] = static_cast<std::uint8_t>(se + 128);
                }
                out.write(reinterpret_cast<const char*>(texel.data()), 4);
            }
        }
        return path;
    }

    /// 4x4 BC5 texture of one value: two BC4 blocks, all indices 0.
    std::optional<fra::TextureHandle> CreateBc5(
        fra::TexturePool& textures, const std::array<std::uint8_t, 2> rg)
    {
        const std::uint8_t block[16] = { rg[0], rg[0], 0, 0, 0, 0, 0, 0,
                                         rg[1], rg[1], 0, 0, 0, 0, 0, 0 };
        auto id = textures.CreateTexture(fra::TextureFormat::Bc5Unorm, 4, 4, 1);
        if (id && !textures.UploadMip(*id, 0, block, sizeof(block)))
            id.reset();
        return id;
    }

    fra::TextureHandle CreateRidges(fra::TexturePool& textures)
    {
        constexpr std::uint32_t   kSize = 1024;
        std::vector<std::uint8_t> texels(kSize * kSize * 4, 255);
        for (std::uint32_t y = 0; y < kSize; ++y)
            for (std::uint32_t x = 0; x < kSize; ++x)
            {
                std::uint8_t* texel = &texels[(y * kSize + x) * 4];
                texel[0]            = x % 2 == 0 ? 204 : 51; // x = +-0.6
                texel[1]            = 128;
                texel[2]            = 230; // z = 0.8
            }
        return textures.CreateTextureFromMemory(
            texels.data(), kSize, kSize, 4, 0);
    }

    fra::TextureHandle CreateSrgbChecker(fra::TexturePool& textures)
    {
        constexpr std::uint32_t   kSize = 1024;
        std::vector<std::uint8_t> texels(kSize * kSize * 4, 255);
        for (std::uint32_t y = 0; y < kSize; ++y)
            for (std::uint32_t x = 0; x < kSize; ++x)
                for (int c = 0; c < 3; ++c)
                    texels[(y * kSize + x) * 4 + c] = (x + y) % 2 ? 255 : 0;
        return textures.CreateTextureFromMemory(
            texels.data(), kSize, kSize, 4, 0, fra::TextureColorSpace::Srgb);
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
                vertices[i].position    = corners[i];
                vertices[i].color       = fra::Vec3(1.0f);
                vertices[i].normal      = n;
                vertices[i].tangent     = t;
                vertices[i].tangentSign = gCase->tangentSign;
                vertices[i].texCoord    = { i == 1 || i == 2 ? 1.0f : 0.0f,
                                            i >= 2 ? 1.0f : 0.0f };
            }
            fra::Scene::Instance quad {};
            // Counter-clockwise seen from the normal's side: front facing.
            quad.mesh =
                gCase->sphere
                    ? CreateSphere(*meshes)
                    : meshes->CreateMesh(vertices, { 0, 1, 2, 0, 2, 3 });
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
            if (gCase->coatRoughness)
                builder.SetClearcoat(1.0f).SetClearcoatRoughness(
                    *gCase->coatRoughness);
            if (gCase->ior)
                builder.SetIor(*gCase->ior);
            if (gCase->specularWeight)
                builder.SetSpecularWeight(*gCase->specularWeight);
            if (gCase->openPbr)
                builder.SetOpenPbr(*gCase->openPbr);
            if (gCase->blend)
                builder.SetAlphaMode(fra::AlphaMode::Blend);
            if (gCase->bc5Normal)
            {
                const auto map = CreateBc5(
                    *root->GetService<fra::TexturePool>(), *gCase->bc5Normal);
                if (!map)
                    gCase->error = "Failed to create the BC5 normal map";
                builder.SetNormal(map);
            }
            if (gCase->occlusion)
                builder.SetAoFactor(*gCase->occlusion);
            if (gCase->ridges)
                builder.SetNormal(
                    CreateRidges(*root->GetService<fra::TexturePool>()));
            if (gCase->srgbChecker)
                builder.SetAlbedo(
                    CreateSrgbChecker(*root->GetService<fra::TexturePool>()));
            quad.material = builder.Build();
            if (!gCase->model.empty())
            {
                const auto parts = meshes->CreateModelFromFile(gCase->model);
                if (parts.size() == 1)
                {
                    quad.mesh     = parts[0].mesh;
                    quad.material = parts[0].material;
                }
                else
                    gCase->error = "Failed to load the model";
            }
            fra::Mat4 model(1.0f);
            if (gCase->mirrored)
                model[0][0] = -1.0f;
            quad.transform = fra::SceneTransform::FromMatrix(model);
            quad.entityId  = 1;
            if (gCase->blend)
                quad.flags |= fra::SceneInstanceFlags::Translucent;
            mScene.Add(quad);

            if (gCase->sunBlocker)
                AddBlocker(*meshes, materials,
                           fra::Normalize(*gCase->sunFrom) * 2.0f);

            if (gCase->wall)
                AddWall(*meshes, materials, 0.15f);

            if (gCase->sun > 0.0f)
            {
                auto sun = fra::MakeDirectionalLight(
                    fra::Normalize(gCase->sunFrom.value_or(gCase->eye)) * -1.0f,
                    fra::Vec3(1.0f), gCase->sun);
                fra::SetFlag(sun.flags, fra::LightFlags::CastShadows,
                             gCase->sunBlocker);
                GetMainServiceProvider()
                    ->GetService<fra::LightService>()
                    ->AddLight(sun);
            }

            if (gCase->candela)
            {
                const auto from =
                    fra::Normalize(gCase->sunFrom.value_or(gCase->eye));
                auto light =
                    gCase->spot
                        ? fra::MakeSpotLight(from * gCase->distance,
                                             from * -1.0f, fra::Vec3(1.0f),
                                             1.0f, 0.3f, 0.6f, *gCase->candela)
                        : fra::MakePointLight(from * gCase->distance,
                                              fra::Vec3(1.0f), 1.0f,
                                              *gCase->candela);
                fra::SetFlag(light.flags, fra::LightFlags::CastShadows, false);
                GetMainServiceProvider()
                    ->GetService<fra::LightService>()
                    ->AddLight(light);
            }

            if (gCase->area)
            {
                const Rect& rect = *gCase->area;
                GetMainServiceProvider()
                    ->GetService<fra::LightService>()
                    ->AddLight(fra::MakeAreaLight(
                        rect.center, RectNormal(rect),
                        fra::Vec3(0.0f, 1.0f, 0.0f), rect.halfWidth,
                        rect.halfHeight, fra::Vec3(1.0f), rect.radiance));
            }

            if (gCase->probe &&
                !mRenderer->SetReflectionProbe(0, *gCase->probe))
                gCase->error = "Failed to set the reflection probe";

            if (gCase->cameraOnce)
                mRenderer->UpdateCamera(
                    gCase->eye, fra::Vec3(0.0f), fra::Vec3(0.f, 1.f, 0.f));

            if (!fra::Advanced(*mRenderer).SetViewportTarget(kWidth, kHeight))
                gCase->error = "Failed to set the viewport target";
        }

        void Update() override
        {
            auto advanced = fra::Advanced(*mRenderer);
            ++mFrames;
            if (advanced.TryConsumeViewportCapture(gCase->image))
            {
                gCase->preExposure = GetMainServiceProvider()
                                         ->GetService<fra::LightService>()
                                         ->GetExposure();
                gCase->frames.push_back(gCase->image);
                mPending = false;
            }
            if (gCase->frames.size() == gCase->offsets ||
                !gCase->error.empty() || mFrames > 200)
            {
                mWindow->Close();
                return;
            }
            // Virtual shadow map pages take a few frames to fill.
            const unsigned settle =
                gCase->sunBlocker || gCase->autoExposure ? 30 : 4;
            if (mFrames >= settle && !mPending)
                mPending = advanced.RequestViewportCapture();

            // World size of one pixel at the target (45 degree vertical fov).
            const float pixel = 2.0f * fra::Length(gCase->eye) *
                                std::tan(fra::Radians(22.5f)) / kHeight;
            const float shift =
                pixel * static_cast<float>(gCase->frames.size()) /
                static_cast<float>(gCase->offsets);
            const fra::Vec3 offset(shift, shift, 0.0f);

            if (!gCase->cameraOnce)
                mRenderer->UpdateCamera(
                    gCase->eye + offset, offset, fra::Vec3(0.f, 1.f, 0.f));
            mRenderer->BeginFrame();
            mScene.Upload(*mRenderer);
            mRenderer->EndFrame([] {});
        }

      private:
        /// The rectangle y in [-1, 1], z in [0, 1] at @p x, facing -x.
        void AddWall(fra::MeshPool&                     meshes,
                     const skr::Arc<fra::MaterialPool>& materials,
                     const float                        x)
        {
            const fra::Vec3 corners[4] = {
                { x, -1.f, 0.f },
                { x, 1.f, 0.f },
                { x, 1.f, 1.f },
                { x, -1.f, 1.f },
            };
            std::vector<fra::Vertex> vertices(4);
            for (int i = 0; i < 4; ++i)
            {
                vertices[i].position = corners[i];
                vertices[i].color    = fra::Vec3(1.0f);
                vertices[i].normal   = { -1.0f, 0.0f, 0.0f };
                vertices[i].tangent  = { 0.0f, 1.0f, 0.0f };
            }
            fra::Scene::Instance wall {};
            // Both windings: either side occludes.
            wall.mesh = meshes.CreateMesh(
                vertices, { 0, 1, 2, 0, 2, 3, 0, 2, 1, 0, 3, 2 });
            wall.material  = fra::MaterialBuilder(materials).Build();
            wall.transform = fra::SceneTransform::FromMatrix(fra::Mat4(1.0f));
            wall.entityId  = 3;
            mScene.Add(wall);
        }

        /// A square of side 0.8 at @p center, facing the origin.
        void AddBlocker(fra::MeshPool&                     meshes,
                        const skr::Arc<fra::MaterialPool>& materials,
                        const fra::Vec3&                   center)
        {
            const fra::Vec3 n          = fra::Normalize(center) * -1.0f;
            const fra::Vec3 t          = { 1.0f, 0.0f, 0.0f };
            const fra::Vec3 b          = fra::Cross(n, t);
            const fra::Vec3 corners[4] = { (t + b) * -1.0f, t - b, t + b,
                                           b - t };
            std::vector<fra::Vertex> vertices(4);
            for (int i = 0; i < 4; ++i)
            {
                vertices[i].position = center + corners[i] * 0.4f;
                vertices[i].color    = fra::Vec3(1.0f);
                vertices[i].normal   = n;
                vertices[i].tangent  = t;
            }
            fra::Scene::Instance blocker {};
            blocker.mesh = meshes.CreateMesh(vertices, { 0, 1, 2, 0, 2, 3 });
            blocker.material = fra::MaterialBuilder(materials).Build();
            blocker.transform =
                fra::SceneTransform::FromMatrix(fra::Mat4(1.0f));
            blocker.entityId = 2;
            mScene.Add(blocker);
        }

        fra::Scene mScene;
        unsigned   mFrames  = 0;
        bool       mPending = false;
    };

    void Render(Case& test)
    {
        // A copied or reused Case must not pass on an earlier capture.
        test.frames.clear();
        test.image = {};
        test.error.clear();
        gCase                  = &test;
        const std::string path = WriteEnvironment(test);
        try
        {
            const auto app =
                skr::ApplicationBuilder()
                    .WithExtension<fra::FreyaExtension>([&](fra::FreyaExtension
                                                                freya) {
                        freya.WithOptions([&](fra::EngineOptionsBuilder&
                                                  options) {
                            options.SetShaderRoot(FREYA_SHADER_ROOT);
                            if (test.skyZenith)
                                options.SetSkyMode(fra::SkyMode::Procedural)
                                    .SetSkyColors(
                                        fra::Vec3(*test.skyZenith),
                                        fra::Vec3(test.uniformSky
                                                      ? *test.skyZenith
                                                      : 0.0f),
                                        fra::Vec3(test.uniformSky
                                                      ? *test.skyZenith
                                                      : 0.0f))
                                    .SetSkyIntensity(1.0f);
                            if (test.ev100)
                                options.SetLightUnits(fra::LightUnits::Physical)
                                    .SetEv100(*test.ev100);
                            if (test.environmentLux)
                                options.SetEnvironmentIlluminance(
                                    *test.environmentLux);
                            if (test.autoExposure)
                                options.SetAutoExposure(true);
                            if (test.tonemapper)
                                options.SetTonemapper(*test.tonemapper);
                            options.SetTitle("Freya PBR lighting")
                                .SetWidth(256)
                                .SetHeight(256)
                                .SetVSync(false)
                                .SetFullscreen(false)
                                .SetExposure(test.exposure)
                                .SetEnvironmentMapPath(path)
                                .SetIblIntensity(test.iblIntensity)
                                .SetAmbient(fra::Vec3(1.0f), test.ambient)
                                .SetShadowQuality(
                                    test.sunBlocker ? fra::ShadowQuality::Medium
                                                    : fra::ShadowQuality::Off)
                                .SetSsaoQuality(test.viewAo
                                                    ? fra::SsaoQuality::High
                                                    : fra::SsaoQuality::Off)
                                .SetSsaoRadius(1.5f)
                                .SetDeferredDebugView(
                                    test.viewAo
                                        ? fra::DeferredDebugView::SsaoBlurred
                                        : fra::DeferredDebugView::None)
                                .SetEnableBloom(false)
                                .SetEnableFxaa(false);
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

    /// Encoded output of linear radiance x, in 8-bit levels before rounding:
    /// ACES fit, then the sRGB curve.
    float Encoded(const float x)
    {
        const float t = std::clamp(
            (x * (2.51f * x + 0.03f)) / (x * (2.43f * x + 0.59f) + 0.14f), 0.f,
            1.f);
        return 255.f *
               (t <= 0.0031308f ? t * 12.92f
                                : 1.055f * std::pow(t, 1.f / 2.4f) - 0.055f);
    }

    int Display(const float x)
    {
        return static_cast<int>(std::lround(Encoded(x)));
    }

    /// GGX distribution times height-correlated Smith visibility, that is
    /// the specular BRDF without Fresnel.
    float ReferenceLobe(const float roughness, const float nv, const float nl,
                        const float nh)
    {
        const float a      = roughness * roughness;
        const float a2     = a * a;
        const float d      = nh * nh * (a2 - 1.0f) + 1.0f;
        const float ndf    = a2 / (std::numbers::pi_v<float> * d * d);
        const float lambda = nl * std::sqrt(nv * nv * (1.0f - a2) + a2) +
                             nv * std::sqrt(nl * nl * (1.0f - a2) + a2);
        return ndf * 0.5f / lambda;
    }

    /// Share of a uniform environment that one bounce off the lobe reflects,
    /// as F0 * [0] + [1]. Quadrature over the hemisphere of light directions.
    std::array<float, 2> DirectionalAlbedo(const float roughness,
                                           const float nv)
    {
        constexpr int   kSteps = 1024;
        constexpr float kPi    = std::numbers::pi_v<float>;

        const fra::Vec3 v(std::sqrt(1.0f - nv * nv), 0.0f, nv);
        double          a = 0.0;
        double          b = 0.0;
        for (int i = 0; i < kSteps; ++i)
        {
            const float theta = (i + 0.5f) / kSteps * kPi / 2.0f;
            for (int j = 0; j < kSteps; ++j)
            {
                const float     phi = (j + 0.5f) / kSteps * 2.0f * kPi;
                const fra::Vec3 l(std::sin(theta) * std::cos(phi),
                                  std::sin(theta) * std::sin(phi),
                                  std::cos(theta));
                const fra::Vec3 h  = fra::Normalize(l + v);
                const float     fc = std::pow(1.0f - fra::Dot(v, h), 5.0f);
                const float weight = ReferenceLobe(roughness, nv, l.z, h.z) *
                                     l.z * std::sin(theta);
                a += weight * (1.0f - fc);
                b += weight * fc;
            }
        }
        const float solid = (kPi / 2.0f / kSteps) * (2.0f * kPi / kSteps);
        return { static_cast<float>(a) * solid, static_cast<float>(b) * solid };
    }

    /// Gain that returns the energy lost between the microfacets
    /// (Filament 4.7.2).
    float EnergyCompensation(const float f0, const float roughness,
                             const float nv)
    {
        const auto ab = DirectionalAlbedo(roughness, nv);
        return 1.0f + f0 * (1.0f / (ab[0] + ab[1]) - 1.0f);
    }

    /// Radiance a metal at the origin (normal +Z) reflects from the rectangle
    /// toward the eye: GGX with height-correlated Smith, the BRDF the LTC
    /// tables were fitted to, integrated numerically over its area.
    float ReferenceMetal(const Case& test)
    {
        constexpr int kSteps = 512;

        const Rect&     rect = *test.area;
        const fra::Vec3 n    = { 0.0f, 0.0f, 1.0f };
        const fra::Vec3 v    = fra::Normalize(test.eye);
        const fra::Vec3 ln   = RectNormal(rect);
        const fra::Vec3 up   = { 0.0f, 1.0f, 0.0f };
        const fra::Vec3 side = fra::Normalize(fra::Cross(ln, up));
        const float     nv   = fra::Dot(n, v);

        const float cell =
            4.0f * rect.halfWidth * rect.halfHeight / (kSteps * kSteps);
        double sum = 0.0;
        for (int y = 0; y < kSteps; ++y)
        {
            for (int x = 0; x < kSteps; ++x)
            {
                const float     s = (x + 0.5f) / kSteps * 2.0f - 1.0f;
                const float     t = (y + 0.5f) / kSteps * 2.0f - 1.0f;
                const fra::Vec3 point =
                    rect.center + side * (s * rect.halfWidth) +
                    up * (t * rect.halfHeight);
                const float     r2 = fra::Dot(point, point);
                const fra::Vec3 l  = point * (1.0f / std::sqrt(r2));
                const float     nl = fra::Dot(n, l);
                if (nl <= 0.0f)
                    continue;
                const fra::Vec3 h     = fra::Normalize(l + v);
                const float     fc    = std::pow(1.0f - fra::Dot(v, h), 5.0f);
                const float     f     = test.albedo + (1.0f - test.albedo) * fc;
                const float     solid = fra::Dot(ln, l * -1.0f) * cell / r2;
                sum += ReferenceLobe(test.roughness, nv, nl, fra::Dot(n, h)) *
                       f * nl * solid;
            }
        }
        return static_cast<float>(sum) * rect.radiance *
               EnergyCompensation(test.albedo, test.roughness, nv);
    }

    Case MirrorAreaCase(const char* name, const float roughness)
    {
        Case test;
        test.name      = name;
        test.roughness = roughness;
        test.albedo    = 0.8f;
        test.metallic  = 1.0f;
        test.eye       = { -2.0f, 0.0f, 2.0f }; // 45 degrees
        test.area      = Rect { { 2.0f, 0.0f, 2.0f }, 0.5f, 0.5f, 1.0f };
        return test;
    }

    void ExpectReference(Case& test)
    {
        Render(test);

        ASSERT_TRUE(test.error.empty()) << test.error;
        ASSERT_FALSE(test.image.rgba.empty());
        const float expected = ReferenceMetal(test);
        EXPECT_NEAR(CenterPixel(test.image)[0], Display(expected), 10)
            << "reference radiance " << expected;
    }
} // namespace

// A surface that sees nothing but the light reflects albedo times its
// radiance, like the white furnace.
TEST(PbrAreaLight, LightFillingTheHemisphereActsLikeAnEnvironment)
{
    Case test;
    test.name   = "area_furnace";
    test.albedo = 0.5f;
    test.area   = Rect { { 0.0f, 0.0f, 5.0f }, 200.0f, 200.0f, 0.5f };
    Render(test);

    ASSERT_TRUE(test.error.empty()) << test.error;
    ASSERT_FALSE(test.image.rgba.empty());
    const auto pixel = CenterPixel(test.image);
    EXPECT_GE(pixel[0], Display(0.23f));
    EXPECT_LE(pixel[0], Display(0.28f));
}

TEST(PbrAreaLight, GlossyReflectionMatchesTheIntegratedBrdf)
{
    auto test = MirrorAreaCase("area_glossy", 0.25f);
    ExpectReference(test);
}

TEST(PbrAreaLight, RoughReflectionMatchesTheIntegratedBrdf)
{
    auto test = MirrorAreaCase("area_rough", 0.6f);
    ExpectReference(test);
}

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
    // As authored: emissive has no gain.
    EXPECT_NEAR(CenterPixel(test.image)[0], Display(0.25f), 4);
}

// The exposure scales every radiance of the scene alike, whichever pass
// wrote it.
TEST(PbrExposure, EmissiveLitAndSkyShareOneExposure)
{
    Case lit;
    lit.name     = "exposure_lit";
    lit.ambient  = 0.5f;
    lit.exposure = 0.5f;

    Case glow     = lit;
    glow.name     = "exposure_emissive";
    glow.albedo   = 0.0f;
    glow.ambient  = 0.0f;
    glow.emissive = 0.5f;

    Case blend  = glow;
    blend.name  = "exposure_blend";
    blend.blend = true;

    Case sky       = lit;
    sky.name       = "exposure_sky";
    sky.skyZenith  = 0.5f;
    sky.uniformSky = true;

    Render(lit);
    Render(glow);
    Render(blend);
    Render(sky);

    for (const auto* test : { &lit, &glow, &blend, &sky })
    {
        ASSERT_TRUE(test->error.empty()) << test->error;
        ASSERT_FALSE(test->image.rgba.empty());
    }
    const int expected = Display(0.25f);
    EXPECT_NEAR(CenterPixel(lit.image)[0], expected, 4);
    EXPECT_NEAR(CenterPixel(glow.image)[0], expected, 4);
    EXPECT_NEAR(CenterPixel(blend.image)[0], expected, 4);
    EXPECT_NEAR(sky.image.rgba[(4 * sky.image.width + 4) * 4], expected, 4);
}

// A white Lambertian surface under E lux shows E / pi nits (with the 4% of a
// rough dielectric taken by its specular lobe), exposed by EV100.
TEST(PbrPhysical, SunnySixteen)
{
    Case test;
    test.name  = "sunny16";
    test.ev100 = 15.0f;
    test.sun   = 100000.0f; // lux
    Render(test);

    ASSERT_TRUE(test.error.empty()) << test.error;
    const float nits = test.sun * (0.96f / std::numbers::pi_v<float> +
                                   0.04f * ReferenceLobe(1.0f, 1, 1, 1));
    EXPECT_NEAR(CenterPixel(test.image)[0],
                Display(nits * fra::ExposureFromEv100(15.0f)), 4);
}

// An average of L nits meters EV100 = log2(L) + 3, which shows it as 1 / 9.6
// wherever the metering started: a room at 300 lux and a sunny day alike.
TEST(PbrPhysical, AutoExposureSettlesAtTheMeteredEv100)
{
    for (const auto& [lux, start] :
         { std::pair { 300.0f, 15.0f }, std::pair { 100000.0f, -4.0f } })
    {
        Case test;
        test.name         = "physical_auto";
        test.ev100        = start;
        test.autoExposure = true;
        test.sun          = lux;
        Render(test);

        ASSERT_TRUE(test.error.empty()) << test.error;
        EXPECT_NEAR(CenterPixel(test.image)[0], Display(1.0f / 9.6f), 4)
            << lux << " lux";
        // The metered exposure came back to pre-expose the frame.
        const float nits = lux * (0.96f / std::numbers::pi_v<float> +
                                  0.04f * ReferenceLobe(1.0f, 1, 1, 1));
        EXPECT_NEAR(std::log2(test.preExposure * nits * 9.6f), 0.0f, 0.15f)
            << lux << " lux";
    }
}

// I candela at d metres light a surface as I / d^2 lux do.
TEST(PbrPhysical, PointAndSpotFallWithTheSquareOfTheDistance)
{
    Case sun;
    sun.name  = "physical_sun";
    sun.ev100 = 12.0f;
    sun.sun   = 5000.0f;
    Render(sun);
    ASSERT_TRUE(sun.error.empty()) << sun.error;

    for (const bool spot : { false, true })
    {
        for (const float distance : { 2.0f, 4.0f })
        {
            Case test;
            test.name     = "physical_punctual";
            test.ev100    = 12.0f;
            test.candela  = 5000.0f * distance * distance;
            test.distance = distance;
            test.spot     = spot;
            Render(test);
            ASSERT_TRUE(test.error.empty()) << test.error;
            EXPECT_NEAR(CenterPixel(test.image)[0], CenterPixel(sun.image)[0],
                        3)
                << (spot ? "spot at " : "point at ") << distance << " m";
        }
    }
}

// A panel of L nits that covers almost the hemisphere lights with pi L lux.
TEST(PbrPhysical, AreaLightIsInNits)
{
    Case test;
    test.name   = "physical_area";
    test.albedo = 0.5f;
    test.ev100  = 12.0f;
    test.area   = Rect { { 0.0f, 0.0f, 5.0f }, 200.0f, 200.0f, 3000.0f };
    Render(test);

    ASSERT_TRUE(test.error.empty()) << test.error;
    const float exposure = fra::ExposureFromEv100(12.0f);
    EXPECT_GE(CenterPixel(test.image)[0], Display(0.46f * 3000.0f * exposure));
    EXPECT_LE(CenterPixel(test.image)[0], Display(0.52f * 3000.0f * exposure));
}

TEST(PbrPhysical, AmbientIsInLux)
{
    Case test;
    test.name    = "physical_ambient";
    test.albedo  = 0.5f;
    test.ambient = 10000.0f; // lux
    test.ev100   = 11.0f;
    Render(test);

    ASSERT_TRUE(test.error.empty()) << test.error;
    const float nits = 0.5f * 10000.0f / std::numbers::pi_v<float>;
    EXPECT_NEAR(CenterPixel(test.image)[0],
                Display(nits * fra::ExposureFromEv100(11.0f)), 4);
}

// A uniform .hdr of any radiance, calibrated to E lux, lights a surface with
// E lux: about rho E / pi nits, the rough specular adding a few percent.
TEST(PbrPhysical, EnvironmentIsCalibratedByIlluminance)
{
    for (const float radiance : { 0.25f, 2.0f })
    {
        Case test;
        test.name           = "physical_environment";
        test.albedo         = 0.5f;
        test.sky            = fra::Vec3(radiance);
        test.ground         = fra::Vec3(radiance);
        test.environmentLux = 10000.0f;
        test.ev100          = 11.0f;
        Render(test);

        ASSERT_TRUE(test.error.empty()) << test.error;
        const float lambert = 10000.0f / std::numbers::pi_v<float> *
                              fra::ExposureFromEv100(11.0f);
        EXPECT_GE(CenterPixel(test.image)[0], Display(0.47f * lambert))
            << radiance;
        EXPECT_LE(CenterPixel(test.image)[0], Display(0.56f * lambert))
            << radiance;
    }
}

// The procedural sky is in nits, drawn and lighting alike.
TEST(PbrPhysical, ProceduralSkyIsInNits)
{
    Case test;
    test.name         = "physical_sky";
    test.albedo       = 0.5f;
    test.skyZenith    = 2000.0f;
    test.uniformSky   = true;
    test.iblIntensity = 0.0f; // ignored in a Physical window
    test.ev100        = 11.0f;
    Render(test);

    ASSERT_TRUE(test.error.empty()) << test.error;
    const float exposure = fra::ExposureFromEv100(11.0f);
    EXPECT_NEAR(test.image.rgba[(4 * test.image.width + 4) * 4],
                Display(2000.0f * exposure), 4);
    EXPECT_GE(CenterPixel(test.image)[0], Display(0.47f * 2000.0f * exposure));
    EXPECT_LE(CenterPixel(test.image)[0], Display(0.56f * 2000.0f * exposure));
}

TEST(PbrPhysical, OneStopOfEvHalvesTheExposure)
{
    for (const float ev : { 13.0f, 14.0f })
    {
        Case test;
        test.name     = "physical_emissive";
        test.albedo   = 0.0f;
        test.emissive = 3000.0f; // nits
        test.ev100    = ev;
        Render(test);

        ASSERT_TRUE(test.error.empty()) << test.error;
        EXPECT_NEAR(CenterPixel(test.image)[0],
                    Display(3000.0f * fra::ExposureFromEv100(ev)), 4)
            << "EV " << ev;

        test.name  = "physical_blend";
        test.blend = true;
        Render(test);
        EXPECT_NEAR(CenterPixel(test.image)[0],
                    Display(3000.0f * fra::ExposureFromEv100(ev)), 4)
            << "translucent, EV " << ev;
    }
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
    EXPECT_NEAR(CenterPixel(test.image)[0], Display(1.0f), 4);
}

// A smooth sphere under the sun has a highlight far smaller than a pixel:
// without filtering it flashes on and off as the camera moves.
TEST(PbrSpecularAa, SubPixelHighlightStaysAsTheCameraMoves)
{
    Case test;
    test.name      = "specular_aa";
    test.sphere    = true;
    test.roughness = 0.05f;
    test.albedo    = 0.0f;
    test.eye       = { 0.0f, 0.0f, 10.0f }; // sphere about 24 pixels wide
    test.sun       = 0.3f;
    test.offsets   = 8;
    Render(test);

    ASSERT_TRUE(test.error.empty()) << test.error;
    ASSERT_EQ(test.frames.size(), test.offsets);
    int         lowest  = 255;
    int         highest = 0;
    std::string peaks;
    for (const auto& frame : test.frames)
    {
        int peak = 0;
        for (std::size_t i = 0; i < frame.rgba.size(); i += 4)
            peak = std::max<int>(peak, frame.rgba[i]);
        lowest  = std::min(lowest, peak);
        highest = std::max(highest, peak);
        peaks += std::to_string(peak) + " ";
    }
    EXPECT_GE(lowest, Display(0.05f)) << peaks;
    EXPECT_LE(highest - lowest, 80) << peaks;
}

// BC5 keeps only x and y; the shader has to rebuild z.
TEST(PbrMaterial, Bc5NormalMapRebuildsZ)
{
    Case test;
    test.name      = "bc5_flat";
    test.albedo    = 0.5f;
    test.sun       = 2.0f;
    test.bc5Normal = { { 128, 128 } };
    Render(test);

    ASSERT_TRUE(test.error.empty()) << test.error;
    ASSERT_FALSE(test.image.rgba.empty());
    // A flat map leaves the normal facing the sun.
    Case plain = test;
    plain.name = "bc5_none";
    plain.bc5Normal.reset();
    plain.frames.clear();
    Render(plain);
    ASSERT_TRUE(plain.error.empty()) << plain.error;
    EXPECT_NEAR(CenterPixel(test.image)[0], CenterPixel(plain.image)[0], 3);
}

TEST(PbrMaterial, Bc5NormalMapTiltsTheSurface)
{
    Case test;
    test.name      = "bc5_tilted";
    test.albedo    = 0.5f;
    test.sun       = 2.0f;
    test.bc5Normal = { { 242, 128 } }; // x = 0.9, so z = 0.44
    Render(test);

    ASSERT_TRUE(test.error.empty()) << test.error;
    ASSERT_FALSE(test.image.rgba.empty());
    // Diffuse falls with N.L: about 0.44 of albedo / pi times the sun.
    EXPECT_NEAR(CenterPixel(test.image)[0],
                Display(0.5f / std::numbers::pi_v<float> * 2.0f * 0.44f), 10);
}

// The map tilts toward +y of the texture; on a mirrored mapping that is the
// other side of the surface, away from the light here.
TEST(PbrMaterial, MirroredMappingFlipsTheBitangent)
{
    Case test;
    test.name            = "tangent_plain";
    test.albedo          = 0.5f;
    test.eye             = { 0.0f, 2.0f, 2.0f };
    test.sun             = 2.0f;
    test.bc5Normal       = { { 128, 242 } };
    Case mirrored        = test;
    mirrored.name        = "tangent_mirrored";
    mirrored.tangentSign = -1.0f;
    Render(test);
    Render(mirrored);

    ASSERT_TRUE(test.error.empty()) << test.error;
    ASSERT_TRUE(mirrored.error.empty()) << mirrored.error;
    ASSERT_FALSE(test.image.rgba.empty());
    ASSERT_FALSE(mirrored.image.rgba.empty());
    EXPECT_GE(CenterPixel(test.image)[0], Display(0.25f));
    EXPECT_LE(CenterPixel(mirrored.image)[0], Display(0.05f));
}

namespace
{
    /// A black surface under a coat, mirroring the light to the eye: only the
    /// coat (a dielectric, F0 = 0.04) shows.
    Case CoatAreaCase(const char* name)
    {
        auto test           = MirrorAreaCase(name, 1.0f);
        test.albedo         = 0.0f;
        test.metallic       = 0.0f;
        test.coatRoughness  = 0.4f; // 6/15: exact in the G-buffer
        test.area->radiance = 10.0f;
        return test;
    }

    float ReferenceCoat(Case test)
    {
        test.roughness = *test.coatRoughness;
        test.albedo    = 0.04f;
        return ReferenceMetal(test);
    }

    /// The translucent pass boosts reflections by 1 + 1.5 * Fresnel.
    float TranslucentBoost(const float f0)
    {
        const float nv = std::numbers::sqrt2_v<float> / 2.0f;
        return 1.0f + 1.5f * (f0 + (1.0f - f0) * std::pow(1.0f - nv, 5.0f));
    }

    void ExpectRadiance(Case& test, const float expected)
    {
        Render(test);

        ASSERT_TRUE(test.error.empty()) << test.error;
        ASSERT_FALSE(test.image.rgba.empty());
        EXPECT_NEAR(CenterPixel(test.image)[0], Display(expected), 12)
            << "reference radiance " << expected;
    }
} // namespace

TEST(PbrAreaLight, ClearcoatReflectsTheRectangle)
{
    auto test = CoatAreaCase("area_coat");
    ExpectRadiance(test, ReferenceCoat(test));
}

TEST(PbrAreaLight, TranslucentSurfaceReflectsTheRectangle)
{
    auto test           = MirrorAreaCase("area_blend", 0.6f);
    test.blend          = true;
    test.area->radiance = 3.0f;
    const float lit     = ReferenceMetal(test);
    ExpectRadiance(test, lit * TranslucentBoost(test.albedo));
}

TEST(PbrAreaLight, TranslucentClearcoatReflectsTheRectangle)
{
    auto test  = CoatAreaCase("area_blend_coat");
    test.blend = true;
    ExpectRadiance(test, ReferenceCoat(test) * TranslucentBoost(0.04f));
}

namespace
{
    Case MetalFurnaceCase(const char* name, const float f0)
    {
        Case test;
        test.name         = name;
        test.albedo       = f0;
        test.metallic     = 1.0f;
        test.iblIntensity = 1.0f;
        test.sky = test.ground = fra::Vec3(0.5f);
        return test;
    }
} // namespace

// A white metal loses nothing: it reflects the whole furnace.
TEST(PbrEnergy, RoughWhiteMetalReflectsTheWholeEnvironment)
{
    auto test = MetalFurnaceCase("white_metal", 1.0f);
    ExpectRadiance(test, 0.5f);
}

// Colored metals: single scattering F0 a + b, plus the further bounces
// (Fdez-Aguera 2019).
TEST(PbrEnergy, RoughColoredMetalAddsTheFurtherBounces)
{
    auto test          = MetalFurnaceCase("colored_metal", 0.5f);
    test.roughness     = 0.8f;
    const auto  ab     = DirectionalAlbedo(test.roughness, 1.0f);
    const float ess    = ab[0] + ab[1];
    const float single = test.albedo * ab[0] + ab[1];
    const float fAvg   = test.albedo + (1.0f - test.albedo) / 21.0f;
    const float ems    = 1.0f - ess;
    const float multi  = ems * single * fAvg / (1.0f - fAvg * ems);
    ExpectRadiance(test, 0.5f * (single + multi));
}

// Sun behind the camera, 60 degrees off the normal, where the separable and
// the height-correlated masking terms differ.
TEST(PbrEnergy, SunOnARoughMetalMatchesTheBrdf)
{
    Case test;
    test.name      = "sun_metal";
    test.albedo    = 0.9f;
    test.metallic  = 1.0f;
    test.roughness = 0.8f;
    test.eye       = { 0.0f, std::sqrt(3.0f), 1.0f };
    test.sun       = 3.0f;
    const float nv = 0.5f;
    // L = V, so H = V and the Fresnel term is F0.
    const float expected =
        ReferenceLobe(test.roughness, nv, nv, nv) * test.albedo * nv *
        test.sun * EnergyCompensation(test.albedo, test.roughness, nv);
    ExpectRadiance(test, expected);
}

namespace
{
    float CoatFresnel(const float nv)
    {
        return 0.04f + 0.96f * std::pow(1.0f - nv, 5.0f);
    }

    /// Share of a furnace that a coat of roughness 0.4 reflects.
    float CoatAlbedo(const float nv)
    {
        const auto ab = DirectionalAlbedo(0.4f, nv);
        return 0.04f * ab[0] + ab[1];
    }
} // namespace

// The coat takes its share of the light before the base does.
TEST(PbrClearcoat, CoatedWhiteSurfaceReflectsNoMoreThanTheEnvironment)
{
    const float nv = 0.17f; // grazing, where the coat reflects the most
    Case        test;
    test.name          = "coat_furnace";
    test.coatRoughness = 0.4f;
    test.eye           = fra::Vec3(std::sqrt(1.0f - nv * nv), 0.0f, nv) * 3.0f;
    test.iblIntensity  = 1.0f;
    test.sky = test.ground = fra::Vec3(0.25f);
    ExpectRadiance(test, 0.25f * (1.0f - CoatFresnel(nv) + CoatAlbedo(nv)));
}

// Under the coat the base meets an IOR 1.5 medium instead of air, which
// lowers its F0 (Filament 4.9.6): 0.5 becomes 0.35.
TEST(PbrClearcoat, BaseReflectsLessUnderTheCoat)
{
    auto test          = MetalFurnaceCase("coat_base", 0.5f);
    test.roughness     = 0.8f;
    test.coatRoughness = 0.4f;

    const float root  = std::sqrt(test.albedo);
    const float ratio = (1.0f - 5.0f * root) / (5.0f - root);
    const float f0    = ratio * ratio;

    const auto  ab     = DirectionalAlbedo(test.roughness, 1.0f);
    const float ess    = ab[0] + ab[1];
    const float single = f0 * ab[0] + ab[1];
    const float fAvg   = f0 + (1.0f - f0) / 21.0f;
    const float multi =
        (1.0f - ess) * single * fAvg / (1.0f - fAvg * (1.0f - ess));
    ExpectRadiance(test, 0.5f * ((single + multi) * (1.0f - CoatFresnel(1.0f)) +
                                 CoatAlbedo(1.0f)));
}

// Analytical lights use Kelemen visibility on the coat. Mirror reflection at
// 60 degrees off the normal, over a black base.
TEST(PbrClearcoat, SunHighlightUsesKelemenVisibility)
{
    constexpr float kCoat = 0.8f; // 12/15: exact in the G-buffer

    Case test;
    test.name          = "coat_sun";
    test.albedo        = 0.0f;
    test.coatRoughness = kCoat;
    test.eye           = { 0.0f, std::sqrt(3.0f), 1.0f };
    test.sunFrom       = fra::Vec3(0.0f, -std::sqrt(3.0f), 1.0f);
    test.sun           = 10.0f;

    const float nv = 0.5f;
    const float a2 = kCoat * kCoat * kCoat * kCoat;
    // H = N, so D = 1 / (pi a^2), and L.H = N.V.
    const float fresnel = CoatFresnel(nv);
    const float coat =
        1.0f / (std::numbers::pi_v<float> * a2) * 0.25f / (nv * nv) * fresnel;
    // The black base keeps the grazing part of its own reflection (F0 = 0).
    const float base = ReferenceLobe(1.0f, nv, nv, 1.0f) *
                       std::pow(1.0f - nv, 5.0f) * (1.0f - fresnel);
    ExpectRadiance(test, (coat + base) * nv * test.sun);
}

TEST(PbrClearcoat, SunHighlightStaysOutOfTheShadow)
{
    Case test;
    test.name          = "coat_shadow";
    test.albedo        = 0.0f;
    test.coatRoughness = 0.8f;
    test.eye           = { 0.0f, std::sqrt(3.0f), 1.0f };
    test.sunFrom       = fra::Vec3(0.0f, -std::sqrt(3.0f), 1.0f);
    test.sun           = 10.0f;
    test.sunBlocker    = true;
    Render(test);

    ASSERT_TRUE(test.error.empty()) << test.error;
    ASSERT_FALSE(test.image.rgba.empty());
    EXPECT_LE(CenterPixel(test.image)[0], Display(0.02f));
}

// A mirrored instance shows its front with the winding reversed. The map
// tilts toward the texture's +x, which the mirroring turns away from the sun.
TEST(PbrMaterial, MirroredInstanceKeepsItsNormal)
{
    Case plain;
    plain.name        = "instance_plain";
    plain.albedo      = 0.5f;
    plain.sun         = 2.0f;
    Case mirrored     = plain;
    mirrored.name     = "instance_mirrored";
    mirrored.mirrored = true;
    Render(plain);
    Render(mirrored);
    ASSERT_TRUE(plain.error.empty()) << plain.error;
    ASSERT_TRUE(mirrored.error.empty()) << mirrored.error;
    EXPECT_NEAR(CenterPixel(mirrored.image)[0], CenterPixel(plain.image)[0], 3);

    Case tilted      = mirrored;
    tilted.name      = "instance_tilted";
    tilted.eye       = { 2.0f, 0.0f, 2.0f };
    tilted.bc5Normal = { { 242, 128 } };
    tilted.frames.clear();
    Render(tilted);
    ASSERT_TRUE(tilted.error.empty()) << tilted.error;
    EXPECT_LE(CenterPixel(tilted.image)[0], Display(0.05f));
}

// White furnace sweep: no white surface returns more than the environment,
// and pure dielectrics and metals return all of it. In between, the mixed F0
// of the metallic-roughness model loses some, more the rougher the surface
// (0.76 down to 0.66 at metallic 0.5), as in Filament.
TEST(PbrEnergy, WhiteFurnaceHoldsForEveryRoughnessAndMetalness)
{
    for (const float metallic : { 0.0f, 0.5f, 1.0f })
    {
        for (const float roughness : { 0.1f, 0.4f, 0.7f, 1.0f })
        {
            SCOPED_TRACE("metallic " + std::to_string(metallic) +
                         ", roughness " + std::to_string(roughness));
            Case test;
            test.name         = "sweep";
            test.metallic     = metallic;
            test.roughness    = roughness;
            test.iblIntensity = 1.0f;
            test.sky = test.ground = fra::Vec3(0.5f);
            Render(test);

            ASSERT_TRUE(test.error.empty()) << test.error;
            ASSERT_FALSE(test.image.rgba.empty());
            const int pixel = CenterPixel(test.image)[0];
            EXPECT_LE(pixel, Display(0.5f) + 4);
            EXPECT_GE(pixel,
                      metallic == 0.5f ? Display(0.31f) : Display(0.5f) - 6);
        }
    }
}

// Far away, the mips average the ridges into a flat normal of length 0.8. The
// lost length widens the lobe (Toksvig 2005) instead of leaving a mirror.
TEST(PbrSpecularAa, NormalVarianceInTheMipsRoughensTheSurface)
{
    Case test;
    test.name      = "ridges";
    test.albedo    = 0.9f;
    test.metallic  = 1.0f;
    test.roughness = 0.2f;
    test.sun       = 1.5f;
    test.ridges    = true;

    // alpha^2 gains 2 / kappa of a von Mises-Fisher lobe (Han et al. 2007),
    // less the floor left for 8-bit and compression error.
    const float length = 0.8f;
    const float kappa =
        length * (3.0f - length * length) / (1.0f - length * length);
    const float roughness = std::sqrt(
        std::sqrt(std::pow(test.roughness, 4.0f) + 2.0f / kappa - 0.012f));
    const float expected =
        ReferenceLobe(roughness, 1.0f, 1.0f, 1.0f) * test.albedo * test.sun *
        EnergyCompensation(test.albedo, roughness, 1.0f);
    ExpectRadiance(test, expected);
}

// A smooth surface reflects one direction, so half the hemisphere being
// occluded blocks it less than it blocks diffuse light (Lagarde 2014).
TEST(PbrOcclusion, SmoothReflectionIsOccludedLessThanDiffuse)
{
    auto test         = MetalFurnaceCase("occlusion", 1.0f);
    test.roughness    = 0.1f;
    test.occlusion    = 0.5f;
    const float alpha = test.roughness * test.roughness;
    const float seen =
        std::pow(1.0f + *test.occlusion, std::exp2(-16.0f * alpha - 1.0f)) -
        1.0f + *test.occlusion;
    ExpectRadiance(test, 0.5f * seen);
}

// Ambient occlusion is the cosine-weighted share of the hemisphere that is
// open (Jimenez 2016): all of it on a lone plane, about half beside a wall.
TEST(PbrOcclusion, LonePlaneIsUnoccluded)
{
    Case test;
    test.name   = "gtao_plane";
    test.eye    = { -1.5f, 0.0f, 2.5f };
    test.viewAo = true;
    Render(test);
    ASSERT_TRUE(test.error.empty()) << test.error;
    EXPECT_GE(CenterPixel(test.image)[0], 250);
}

TEST(PbrOcclusion, FloorBesideAWallIsAboutHalfOpen)
{
    Case test;
    test.name   = "gtao_wall";
    test.eye    = { -1.5f, 0.0f, 2.5f };
    test.viewAo = true;
    test.wall   = true;
    Render(test);
    ASSERT_TRUE(test.error.empty()) << test.error;
    // Wall 0.15 away, search radius 1.5 fading out past 0.75: the directions
    // meeting it within reach hold about 0.4 of the cosine-weighted
    // hemisphere.
    EXPECT_GE(CenterPixel(test.image)[0], 125);
    EXPECT_LE(CenterPixel(test.image)[0], 170);
}

// Light bouncing inside the creases brightens occlusion, more so the brighter
// the surface (Jimenez 2016).
TEST(PbrOcclusion, BrightSurfacesRecoverLightBouncingInCreases)
{
    Case test;
    test.name      = "ao_bounce";
    test.albedo    = 0.8f;
    test.occlusion = 0.5f;
    test.ambient   = 1.0f;

    const float rho = test.albedo;
    const float x   = *test.occlusion;
    const float a   = 2.0404f * rho - 0.3324f;
    const float b   = -4.7951f * rho + 0.6417f;
    const float c   = 2.7552f * rho + 0.6903f;
    ExpectRadiance(test, rho * std::max(x, ((a * x + b) * x + c) * x));
}

// A small bright source must reach the rough reflection with the weight the
// lobe gives it, not the luck of a few samples.
TEST(PbrEnergy, RoughMetalGathersASmallBrightSource)
{
    constexpr float kPi  = std::numbers::pi_v<float>;
    auto            test = MetalFurnaceCase("sun_texel", 1.0f);
    test.sky = test.ground = fra::Vec3(0.0f);
    test.roughness         = 0.5f;
    test.sunTexel          = 1300.0f;

    // Split sum around R = N = V: the environment weighted by D / 4 and NdotL.
    const float a2  = std::pow(test.roughness, 4.0f);
    const auto  pdf = [&](const float cosTheta) {
        const float cosHalf = std::sqrt((1.0f + cosTheta) / 2.0f);
        const float d       = cosHalf * cosHalf * (a2 - 1.0f) + 1.0f;
        return a2 / (kPi * d * d) / 4.0f;
    };
    float norm = 0.0f;
    for (int i = 0; i < 4096; ++i)
    {
        const float theta = (i + 0.5f) / 4096.0f * kPi / 2.0f;
        norm += pdf(std::cos(theta)) * std::cos(theta) * std::sin(theta) *
                2.0f * kPi * (kPi / 2.0f / 4096.0f);
    }
    // The texel, seen from +Z: elevation e and azimuth offset f.
    float weighted = 0.0f;
    float solid    = 0.0f;
    float cosine   = 0.0f;
    for (int i = 0; i < 64; ++i)
        for (int j = 0; j < 64; ++j)
        {
            const float theta  = (kSunRow + (i + 0.5f) / 64.0f) / 128.0f * kPi;
            const float f      = (j + 0.5f) / 64.0f * 2.0f * kPi / 256.0f;
            const float dOmega = std::sin(theta) * (kPi / 128.0f / 64.0f) *
                                 (2.0f * kPi / 256.0f / 64.0f);
            const float cosTheta = std::sin(theta) * std::cos(f);
            weighted += pdf(cosTheta) * cosTheta * dOmega;
            cosine += cosTheta * dOmega;
            solid += dOmega;
        }
    const float reflected  = *test.sunTexel * weighted / norm;
    const float irradiance = *test.sunTexel * cosine / kPi;
    const auto  ab         = DirectionalAlbedo(test.roughness, 1.0f);
    const float once       = ab[0] + ab[1];
    ASSERT_GT(solid, 0.0f);
    std::cout << "reference " << reflected << " + " << irradiance << "\n";
    ExpectRadiance(test, reflected * once + irradiance * (1.0f - once));
    std::cout << CenterPixel(test.image)[0] << "\n";
}

// The sky that is drawn is the sky that lights: a mirror facing up shows the
// zenith of the procedural sky, not the environment file.
TEST(PbrEnergy, ProceduralSkyLightsTheSurfaces)
{
    auto test = MetalFurnaceCase("sky_ibl", 1.0f);
    test.sky = test.ground = fra::Vec3(0.0f);
    test.skyZenith         = 0.5f;
    test.roughness         = 0.05f;
    test.normal            = fra::Normalize(fra::Vec3(0.0f, 1.0f, 1.0f));
    ExpectRadiance(test, 0.5f);
}

// A probe replaces the global environment inside its box, and the box keeps
// what it reflects in place (parallax correction).
namespace
{
    /// Mirror at the origin facing +Z, probe 0.8 below or above it, in a box
    /// of side 2. The probe's environment is 0.5 above its horizon.
    Case ProbeCase(const char* name, const float probeHeight)
    {
        Case sky;
        sky.name = "probe_env";
        sky.sky  = fra::Vec3(0.5f);

        auto test = MetalFurnaceCase(name, 1.0f);
        test.sky = test.ground = fra::Vec3(0.0f);
        test.roughness         = 0.05f;

        fra::ReflectionProbe probe;
        probe.position           = { 0.0f, probeHeight, 0.0f };
        probe.environmentMapPath = WriteEnvironment(sky);
        test.probe               = probe;
        return test;
    }
} // namespace

// The ray leaves the box at (0, 0, 1): above a probe set low, so it sees the
// probe's sky.
TEST(PbrProbe, LowProbeSeesTheWallAboveIt)
{
    auto test = ProbeCase("probe_low", -0.8f);
    ExpectRadiance(test, 0.5f);
}

TEST(PbrProbe, HighProbeSeesTheWallBelowIt)
{
    auto test = ProbeCase("probe_high", 0.8f);
    ExpectRadiance(test, 0.0f);
}

TEST(PbrProbe, SurfaceOutsideTheBoxKeepsTheGlobalEnvironment)
{
    auto test          = ProbeCase("probe_outside", -0.8f);
    test.probe->boxMin = { 2.0f, 2.0f, 2.0f };
    test.probe->boxMax = { 3.0f, 3.0f, 3.0f };
    test.sky = test.ground = fra::Vec3(0.2f);
    ExpectRadiance(test, 0.2f);
}

// Half black, half white seen from afar is half the light, not the dimmer mean
// of the encoded values: color textures are filtered in linear light.
TEST(PbrMaterial, SrgbAlbedoIsFilteredInLinearLight)
{
    Case test;
    test.name        = "srgb_checker";
    test.ambient     = 1.0f;
    test.srgbChecker = true;
    ExpectRadiance(test, 0.5f);
}

TEST(PbrOutput, DarkTonesFollowTheSrgbCurve)
{
    Case test;
    test.name    = "srgb_curve";
    test.ambient = 0.01f;
    Render(test);
    ASSERT_TRUE(test.error.empty()) << test.error;
    EXPECT_NEAR(CenterPixel(test.image)[0], Display(test.ambient), 1);
}

// A value between two 8-bit codes shows as a fine mix of both instead of
// rounding to one, which is what bands smooth gradients.
TEST(PbrOutput, ValuesBetweenCodesAreDithered)
{
    constexpr float kTarget = 100.5f;
    float           low = 0.0f, high = 1.0f;
    for (int i = 0; i < 40; ++i)
    {
        const float mid                       = (low + high) / 2.0f;
        (Encoded(mid) < kTarget ? low : high) = mid;
    }

    Case test;
    test.name    = "dither";
    test.ambient = low;
    Render(test);
    ASSERT_TRUE(test.error.empty()) << test.error;

    float sum   = 0.0f;
    int   lower = 0, upper = 0;
    for (std::size_t y = 0; y < 16; ++y)
        for (std::size_t x = 0; x < 16; ++x)
        {
            const auto i = ((test.image.height / 2 - 8 + y) * test.image.width +
                            test.image.width / 2 - 8 + x) *
                           4;
            const int  value = test.image.rgba[i];
            sum += static_cast<float>(value);
            lower += value == 100;
            upper += value == 101;
        }
    EXPECT_GT(lower, 64);
    EXPECT_GT(upper, 64);
    EXPECT_NEAR(sum / 256.0f, kTarget, 0.15f);
}

namespace
{
    /// A white surface under white ambient 1, so the linear radiance is 1.
    void ExpectWhiteMapsTo(const fra::Tonemapper tonemapper, const char* name,
                           const float display)
    {
        Case test;
        test.name       = name;
        test.ambient    = 1.0f;
        test.tonemapper = tonemapper;
        Render(test);
        ASSERT_TRUE(test.error.empty()) << test.error;

        const float encoded = 1.055f * std::pow(display, 1.f / 2.4f) - 0.055f;
        EXPECT_NEAR(CenterPixel(test.image)[0], std::lround(255.f * encoded),
                    2);
    }
} // namespace

// Khronos PBR Neutral: below the compression start colors pass through less a
// small toe; 1.0 gives 0.96, compressed to 1 - 0.24^2 / 0.44.
TEST(PbrOutput, KhronosNeutralCompressesOnlyTheHighlights)
{
    ExpectWhiteMapsTo(fra::Tonemapper::KhronosNeutral, "tonemap_neutral",
                      1.0f - 0.24f * 0.24f / 0.44f);
}

// AgX: the log2 range of -12.47 to 4.03, the fitted sigmoid, then its 2.2
// linearization. Gray stays gray through its matrices.
TEST(PbrOutput, AgxRollsOffTheHighlights)
{
    const float x  = 12.47393f / (12.47393f + 4.026069f);
    const float x2 = x * x;
    const float x4 = x2 * x2;
    const float y  = 15.5f * x4 * x2 - 40.14f * x4 * x + 31.96f * x4 -
                     6.868f * x2 * x + 0.4298f * x2 + 0.1191f * x - 0.00232f;
    ExpectWhiteMapsTo(fra::Tonemapper::AgX, "tonemap_agx", std::pow(y, 2.2f));
}

// The 2x2 square seen head on must cover as many pixels across as down on the
// 320x200 viewport, though the window is square.
namespace
{
    void ExpectSquarePixels(const bool cameraOnce)
    {
        Case test;
        test.eye        = { 0.0f, 0.0f, 8.0f };
        test.emissive   = 4.0f;
        test.cameraOnce = cameraOnce;
        test.name       = cameraOnce ? "aspect_once" : "aspect_every_frame";
        Render(test);
        ASSERT_TRUE(test.error.empty()) << test.error;
        ASSERT_FALSE(test.image.rgba.empty());

        int width = 0, height = 0;
        for (std::uint32_t x = 0; x < test.image.width; ++x)
            width +=
                test.image
                    .rgba[(test.image.height / 2 * test.image.width + x) * 4] >
                Display(0.5f);
        for (std::uint32_t y = 0; y < test.image.height; ++y)
            height +=
                test.image
                    .rgba[(y * test.image.width + test.image.width / 2) * 4] >
                Display(0.5f);
        // 45 degrees of vertical field at 8 m: 100 pixels span 3.31 m.
        EXPECT_NEAR(height, 60, 2);
        EXPECT_NEAR(width, height, 2);
    }
} // namespace

TEST(PbrCamera, ViewportProportionDoesNotStretchTheImage)
{
    ExpectSquarePixels(false);
}

TEST(PbrCamera, ResizingTheViewportRefitsTheProjection)
{
    ExpectSquarePixels(true);
}

namespace
{
    /// What a white dielectric with no diffuse part returns of a uniform
    /// environment of radiance 4: reflectance f0, rim f90.
    void ExpectDielectric(Case& test, const float f0)
    {
        test.albedo       = 0.0f;
        test.roughness    = 0.1f;
        test.iblIntensity = 1.0f;
        test.sky = test.ground = fra::Vec3(4.0f);
        Render(test);
        ASSERT_TRUE(test.error.empty()) << test.error;
        ASSERT_FALSE(test.image.rgba.empty());

        const auto  ab     = DirectionalAlbedo(test.roughness, 1.0f);
        const float f90    = std::min(1.0f, f0 * 3.0f * 16.5f);
        const float single = f0 * ab[0] + f90 * ab[1];
        EXPECT_NEAR(CenterPixel(test.image)[0], Display(4.0f * single), 5)
            << "f0 " << f0;
    }

    /// A 2x2 glTF quad facing +Z, black and rough 0.1, with the given
    /// material extensions.
    std::string WriteModel(const std::string& name,
                           const std::string& extensions)
    {
        const float         data[] = { -1, -1, 0, 1, -1, 0, 1, 1, 0, -1, 1, 0,
                                       0,  0,  1, 0, 0,  1, 0, 0, 1, 0,  0, 1 };
        const std::uint16_t indices[] = { 0, 1, 2, 0, 2, 3 };
        {
            std::ofstream bin(name + ".bin", std::ios::binary);
            bin.write(reinterpret_cast<const char*>(data), sizeof(data));
            bin.write(reinterpret_cast<const char*>(indices), sizeof(indices));
        }
        std::ofstream gltf(name + ".gltf");
        gltf << R"({"asset":{"version":"2.0"},"scene":0,
"extensionsUsed":["KHR_materials_ior","KHR_materials_specular"],
"scenes":[{"nodes":[0]}],"nodes":[{"mesh":0}],
"meshes":[{"primitives":[{"attributes":{"POSITION":0,"NORMAL":1},
"indices":2,"material":0}]}],
"materials":[{"pbrMetallicRoughness":{"baseColorFactor":[0,0,0,1],
"metallicFactor":0,"roughnessFactor":0.1},"extensions":{)"
             << extensions << R"(}}],
"accessors":[
{"bufferView":0,"componentType":5126,"count":4,"type":"VEC3",
"min":[-1,-1,0],"max":[1,1,0]},
{"bufferView":1,"componentType":5126,"count":4,"type":"VEC3"},
{"bufferView":2,"componentType":5123,"count":6,"type":"SCALAR"}],
"bufferViews":[
{"buffer":0,"byteOffset":0,"byteLength":48},
{"buffer":0,"byteOffset":48,"byteLength":48},
{"buffer":0,"byteOffset":96,"byteLength":12}],
"buffers":[{"byteLength":108,"uri":")"
             << name << R"(.bin"}]})";
        return name + ".gltf";
    }
} // namespace

// F0 = specular_weight ((ior - 1) / (ior + 1))^2.
TEST(PbrOpenPbr, SpecularIorAndWeightSetTheDielectricReflectance)
{
    Case plain;
    plain.name = "f0_default";
    ExpectDielectric(plain, 0.04f);

    Case dense;
    dense.name = "f0_ior";
    dense.ior  = 2.5f;
    ExpectDielectric(dense, (1.5f / 3.5f) * (1.5f / 3.5f));

    Case weak;
    weak.name           = "f0_weak";
    weak.specularWeight = 0.25f;
    ExpectDielectric(weak, 0.01f);

    Case none;
    none.name           = "f0_none";
    none.specularWeight = 0.0f;
    ExpectDielectric(none, 0.0f);
}

TEST(PbrOpenPbr, TheImporterReadsIorAndSpecularFromGltf)
{
    Case dense;
    dense.name  = "gltf_ior";
    dense.model = WriteModel("pbr_ior", R"("KHR_materials_ior":{"ior":2.5})");
    ExpectDielectric(dense, (1.5f / 3.5f) * (1.5f / 3.5f));

    Case weak;
    weak.name  = "gltf_specular";
    weak.model = WriteModel(
        "pbr_specular", R"("KHR_materials_specular":{"specularFactor":0.25})");
    ExpectDielectric(weak, 0.01f);
}

// base_color 0.8 by default, lit by a constant ambient of 1.
TEST(PbrOpenPbr, TheDefaultSurfaceTakesOpenPbrValues)
{
    Case test;
    test.name    = "openpbr_default";
    test.openPbr = fra::OpenPbrSurface {};
    test.ambient = 1.0f;
    Render(test);
    ASSERT_TRUE(test.error.empty()) << test.error;
    EXPECT_NEAR(CenterPixel(test.image)[0], Display(0.8f), 4);
}
