#include "../Support/GpuTestUpscaler.hpp"

#include <Freya/Advanced.hpp>
#include <Freya/Freya.hpp>

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <numbers>
#include <optional>
#include <vector>

// Glass in front of a backdrop that is black on the left and glows on the
// right, the edge at x = `edge`, one metre behind the pane.
namespace
{
    constexpr std::uint32_t kSize = 256;

    struct Shot
    {
        fra::Vec3 eye          = { 0.0f, 0.0f, 3.0f };
        float     edge         = 0.0f; // the backdrop glows right of it
        float     glow         = 1.0f;
        bool      glass        = true;
        float     roughness    = 0.0f;
        float     thickness    = 0.0f;
        float     scale        = 1.0f; // of the pane
        fra::Vec3 color        = { 1.0f, 1.0f, 1.0f };
        float     distance     = 0.0f; // attenuation distance
        float     transmission = 1.0f;
        float     emissive     = 0.0f; // of the pane
        float     opacity      = 1.0f;
        // A small, tightly curved sphere instead of the pane.
        bool  sphere   = false;
        float exposure = 1.0f;
        // Display-referred color behind everything.
        fra::Vec3 clear = { 0.0f, 0.0f, 0.0f };
        // A grey depth-tested billboard where the pane is, in this layer.
        std::optional<fra::BillboardLayer> billboard;
        // A gale along +X on the pane, pivoting 1 m below its center.
        bool windy = false;
        // A black post in front of the middle of the pane.
        bool post = false;
        // Physical units at this EV100, the billboard then in nits.
        std::optional<float> ev100;
        float                billboardNits = 0.0f;
        // When set, the camera stays at `from` until this frame and is at
        // `eye` in it, which is the frame captured.
        unsigned  jump = 0;
        fra::Vec3 from = { 0.0f, 0.0f, 3.0f };

        std::string          error;
        fra::ViewportCapture image;
    };

    Shot* gShot = nullptr;

    fra::MeshHandle Sphere(fra::MeshPool& meshes, const float radius)
    {
        constexpr int              kRings = 32, kSegments = 64;
        std::vector<fra::Vertex>   vertices;
        std::vector<std::uint32_t> indices;
        for (int r = 0; r <= kRings; ++r)
        {
            const float theta = std::numbers::pi_v<float> * r / kRings;
            for (int s = 0; s <= kSegments; ++s)
            {
                const float phi =
                    2.0f * std::numbers::pi_v<float> * s / kSegments;
                fra::Vertex vertex {};
                vertex.normal   = { std::sin(theta) * std::cos(phi),
                                    std::cos(theta),
                                    std::sin(theta) * std::sin(phi) };
                vertex.position = vertex.normal * radius;
                vertex.color    = fra::Vec3(1.0f);
                vertex.tangent  = { 1.0f, 0.0f, 0.0f };
                vertices.push_back(vertex);
            }
        }
        for (int r = 0; r < kRings; ++r)
            for (int s = 0; s < kSegments; ++s)
            {
                const auto a =
                    static_cast<std::uint32_t>(r * (kSegments + 1) + s);
                const auto b = a + kSegments + 1;
                for (const auto i : { a, a + 1, b, a + 1, b + 1, b })
                    indices.push_back(i);
            }
        return meshes.CreateMesh(vertices, indices);
    }

    class GlassApp final : public fra::AbstractApplication
    {
      public:
        explicit GlassApp(const skr::Arc<skr::ServiceProvider>& services) :
            AbstractApplication(services)
        {
        }

        void StartUp() override
        {
            const auto root      = GetRootServiceProvider();
            const auto meshes    = root->GetService<fra::MeshPool>();
            const auto materials = root->GetService<fra::MaterialPool>();

            const auto rectangle = [&](const float left, const float right,
                                       const float half, const float z) {
                std::vector<fra::Vertex> vertices(4);
                const fra::Vec3          corners[4] = { { left, -half, z },
                                                        { right, -half, z },
                                                        { right, half, z },
                                                        { left, half, z } };
                for (int i = 0; i < 4; ++i)
                {
                    vertices[i].position = corners[i];
                    vertices[i].color    = fra::Vec3(1.0f);
                    vertices[i].normal   = { 0.0f, 0.0f, 1.0f };
                    vertices[i].tangent  = { 1.0f, 0.0f, 0.0f };
                }
                return meshes->CreateMesh(vertices, { 0, 1, 2, 0, 2, 3 });
            };

            fra::Scene::Instance backdrop {};
            backdrop.mesh = rectangle(gShot->edge, 4.0f, 4.0f, -1.0f);
            backdrop.material =
                fra::MaterialBuilder(materials)
                    .SetAlbedoFactor({ 0.f, 0.f, 0.f, 1.f })
                    .SetEmissiveFactor(fra::Vec3(gShot->glow))
                    .Build();
            backdrop.transform =
                fra::SceneTransform::FromMatrix(fra::Mat4(1.0f));
            backdrop.entityId = 1;
            mScene.Add(backdrop);

            if (gShot->post)
            {
                fra::Scene::Instance post {};
                post.mesh     = rectangle(-0.15f, 0.15f, 2.0f, 0.5f);
                post.material = fra::MaterialBuilder(materials)
                                    .SetAlbedoFactor({ 0.f, 0.f, 0.f, 1.f })
                                    .Build();
                post.transform =
                    fra::SceneTransform::FromMatrix(fra::Mat4(1.0f));
                post.entityId = 3;
                mScene.Add(post);
            }

            if (gShot->glass)
            {
                fra::Scene::Instance pane {};
                pane.mesh =
                    gShot->sphere
                        ? Sphere(*meshes, 0.1f)
                        : rectangle(-0.8f / gShot->scale, 0.8f / gShot->scale,
                                    0.8f / gShot->scale, 0.0f);
                auto builder = fra::MaterialBuilder(materials);
                builder.SetAlbedoFactor({ 1.f, 1.f, 1.f, gShot->opacity })
                    .SetRoughnessFactor(gShot->roughness)
                    .SetTransmission(gShot->transmission)
                    .SetThickness(gShot->thickness)
                    .SetAttenuation(gShot->color, gShot->distance)
                    .SetAlphaMode(fra::AlphaMode::Blend);
                if (gShot->emissive > 0.0f)
                    builder.SetEmissiveFactor(fra::Vec3(gShot->emissive));
                pane.material = builder.Build();
                fra::Mat4 model(1.0f);
                model[0][0] = model[1][1] = model[2][2] = gShot->scale;
                pane.transform = fra::SceneTransform::FromMatrix(model);
                pane.entityId  = 2;
                if (gShot->windy)
                    pane.flags = fra::PackWind(pane.flags, 1.0f, 1.0f);
                mScene.Add(pane);
            }

            if (gShot->windy)
                mRenderer->SetWind({ .strength = 2.0f });

            if (!fra::Advanced(*mRenderer).SetViewportTarget(kSize, kSize))
                gShot->error = "Failed to set the viewport target";
        }

        void Update() override
        {
            auto advanced = fra::Advanced(*mRenderer);
            ++mFrames;
            if (advanced.TryConsumeViewportCapture(gShot->image) ||
                !gShot->error.empty() || mFrames > 100)
            {
                mWindow->Close();
                return;
            }
            const auto captureFrom = gShot->jump > 0 ? gShot->jump : 4u;
            if (mFrames >= captureFrom && !mPending)
                mPending = advanced.RequestViewportCapture();
            const auto eye = mFrames < gShot->jump ? gShot->from : gShot->eye;
            mRenderer->UpdateCamera(
                eye, fra::Vec3(0.0f), fra::Vec3(0.f, 1.f, 0.f));
            mRenderer->BeginFrame();
            mScene.Upload(*mRenderer);
            if (gShot->billboard)
            {
                fra::Billboard quad { .size  = fra::Vec2(1.6f),
                                      .color = { 0.5f, 0.5f, 0.5f, 1.0f },
                                      .layer = *gShot->billboard };
                if (gShot->billboardNits > 0.0f)
                {
                    const float nits = gShot->billboardNits;
                    quad.color       = { nits, nits, nits, 1.0f };
                    fra::SetFlag(quad.flags, fra::BillboardFlags::Nits, true);
                }
                mRenderer->GetBillboardDraw().Quad(quad);
            }
            mRenderer->EndFrame([] {});
        }

      private:
        fra::Scene mScene;
        unsigned   mFrames  = 0;
        bool       mPending = false;
    };

    void Render(Shot& shot)
    {
        shot.image = {};
        shot.error.clear();
        gShot = &shot;
        try
        {
            const auto app =
                skr::ApplicationBuilder()
                    .WithExtension<fra::FreyaExtension>(
                        [](fra::FreyaExtension freya) {
                            freya.WithOptions(
                                [](fra::EngineOptionsBuilder& options) {
                                    options.SetShaderRoot(FREYA_SHADER_ROOT);
                                    FreyaGpuTests::ApplyTestUpscaler(options);
                                    options.SetTitle("Freya transmission")
                                        .SetWidth(kSize)
                                        .SetHeight(kSize)
                                        .SetVSync(false)
                                        .SetClearColor(fra::Vec4(
                                            gShot->clear.x, gShot->clear.y,
                                            gShot->clear.z, 1.0f))
                                        .SetExposure(gShot->exposure)
                                        .SetIblIntensity(0.0f)
                                        .SetAmbient(fra::Vec3(1.0f), 0.0f)
                                        .SetSsaoQuality(fra::SsaoQuality::Off)
                                        .SetEnableBloom(false)
                                        .SetEnableFxaa(false);
                                    if (gShot->ev100)
                                        options
                                            .SetLightUnits(
                                                fra::LightUnits::Physical)
                                            .SetEv100(*gShot->ev100);
                                });
                        })
                    .Build<GlassApp>();
            app->Run();
        }
        catch (const std::exception& error)
        {
            shot.error = error.what();
        }
        gShot = nullptr;
        ASSERT_TRUE(shot.error.empty()) << shot.error;
        ASSERT_FALSE(shot.image.rgba.empty());
    }

    /// Channel of the pixel `dx` columns right of the center.
    int At(const Shot& shot, const int dx = 0, const int channel = 0)
    {
        const auto& image = shot.image;
        const auto  i     = (std::size_t { image.height / 2 } * image.width +
                             image.width / 2 + dx) *
                            4;
        return image.rgba[i + channel];
    }

    /// Linear radiance to 8-bit output: ACES fit, then the sRGB curve.
    int Display(const float x)
    {
        const float t = std::clamp(
            (x * (2.51f * x + 0.03f)) / (x * (2.43f * x + 0.59f) + 0.14f), 0.f,
            1.f);
        return static_cast<int>(std::lround(
            255.f *
            (t <= 0.0031308f ? t * 12.92f
                             : 1.055f * std::pow(t, 1.f / 2.4f) - 0.055f)));
    }
    /// Output of a share of what a glow of 1 emits.
    int Behind(const float share)
    {
        return Display(share);
    }
} // namespace

// The pane covers columns within about 82 of the center; the edge is at it.
TEST(Transmission, RoughGlassBlursWhatIsBehindIt)
{
    Shot smooth;
    smooth.glow = 0.25f;
    Render(smooth);
    Shot rough      = smooth;
    rough.roughness = 0.6f;
    Render(rough);

    EXPECT_LE(At(smooth, -12), 5);
    EXPECT_NEAR(At(smooth, 12), Behind(0.25f * 0.96f), 4);
    // The lower mips carry light across the edge and take it from beyond.
    EXPECT_GE(At(rough, -12), 40);
    EXPECT_LE(At(rough, 12), At(smooth, 12) - 8);
    // Far from the edge nothing changes what arrives.
    EXPECT_NEAR(At(rough, 70), At(smooth, 70), 8);
}

TEST(Transmission, AttenuationFollowsThePathThroughTheVolume)
{
    Shot shot;
    shot.edge      = -4.0f; // all glow
    shot.color     = { 0.25f, 0.5f, 1.0f };
    shot.distance  = 0.2f;
    shot.thickness = 0.4f; // head on, two attenuation distances
    Render(shot);
    EXPECT_NEAR(At(shot, 0, 0), Behind(0.96f * 0.0625f), 4);
    EXPECT_NEAR(At(shot, 0, 1), Behind(0.96f * 0.25f), 4);
    EXPECT_NEAR(At(shot, 0, 2), Behind(0.96f), 4);

    // The thickness is in mesh units: half of it on a pane twice as large.
    Shot scaled      = shot;
    scaled.scale     = 2.0f;
    scaled.thickness = 0.2f;
    Render(scaled);
    EXPECT_NEAR(At(scaled, 0, 0), Behind(0.96f * 0.0625f), 4);
}

TEST(Transmission, WithoutADistanceTheColorTintsTheSurface)
{
    Shot shot;
    shot.edge  = -4.0f;
    shot.color = { 0.25f, 0.5f, 1.0f };
    Render(shot);
    EXPECT_NEAR(At(shot, 0, 0), Behind(0.96f * 0.25f), 4);
    EXPECT_NEAR(At(shot, 0, 2), Behind(0.96f), 4);
}

// Seen at 30 degrees, a thin wall leaves the ray straight: it meets the
// backdrop 0.58 left of the pane's center. A volume bends it toward the normal.
TEST(Transmission, ThicknessBendsWhatIsSeenThrough)
{
    Shot thin;
    thin.eye  = { 1.5f, 0.0f, 2.598f };
    thin.edge = -0.47f;
    Render(thin);
    Shot thick      = thin;
    thick.thickness = 1.0f;
    Render(thick);

    EXPECT_LE(At(thin), 5);
    EXPECT_GE(At(thick), Behind(0.4f));
}

TEST(Transmission, OpacityIsWhatUncoversTheBackground)
{
    // Opaque-free glass: none of the sharp background is mixed back over the
    // tinted light.
    Shot shot;
    shot.edge  = -4.0f;
    shot.color = { 0.0f, 0.0f, 0.0f };
    Render(shot);
    EXPECT_LE(At(shot), 5);

    Shot half    = shot;
    half.opacity = 0.5f;
    Render(half);
    EXPECT_NEAR(At(half), Behind(0.5f), 4);
}

TEST(Transmission, GlassGlowsAsAnOpaqueSurfaceDoes)
{
    Shot opaque;
    opaque.glass = false;
    opaque.edge  = -4.0f;
    opaque.glow  = 0.2f;
    Render(opaque);

    Shot glass     = opaque;
    glass.glass    = true;
    glass.glow     = 0.0f;
    glass.emissive = 0.2f;
    Render(glass);
    EXPECT_NEAR(At(glass), At(opaque), 3);
}

// Curvature raises the specular anti-aliasing's roughness: it must not blur
// what a clear sphere shows. Head on at its center the edge stays sharp.
TEST(Transmission, CurvedClearGlassStaysSharp)
{
    Shot shot;
    shot.sphere = true;
    Render(shot);
    EXPECT_LE(At(shot, -2), 8);
    EXPECT_GE(At(shot, 2), Behind(0.85f));
}

// Where nothing was drawn behind, the clear color is what is behind: it takes
// the tint of the glass like anything else.
TEST(Transmission, TheClearColorBehindIsTintedToo)
{
    Shot shot;
    shot.edge  = 0.0f; // nothing left of the center, a glow right of it
    shot.glass = false;
    shot.clear = { 0.8f, 0.8f, 0.8f };
    Render(shot);
    ASSERT_NEAR(At(shot, -40), 204, 2);

    // The clear color is display referred: a linear share s scales it by
    // s^(1/2.2). The glass keeps 96% after its reflection.
    const auto through = [](const float share) {
        return static_cast<int>(
            std::lround(204.0f * std::pow(share, 1.0f / 2.2f)));
    };
    shot.glass = true;
    shot.color = { 1.0f, 0.25f, 0.0625f };
    Render(shot);
    EXPECT_NEAR(At(shot, -40, 0), through(0.96f), 4);
    EXPECT_NEAR(At(shot, -40, 1), through(0.96f * 0.25f), 4);
    EXPECT_NEAR(At(shot, -40, 2), through(0.96f * 0.0625f), 4);

    // Half covered: half of it arrives untouched.
    shot.opacity = 0.5f;
    Render(shot);
    EXPECT_NEAR(At(shot, -40, 1), through(0.5f + 0.5f * 0.96f * 0.25f), 4);

    // A closed shape tints once: its front face wins over its back.
    shot.opacity = 1.0f;
    shot.sphere  = true;
    Render(shot);
    EXPECT_NEAR(At(shot, -5, 1), through(0.96f * 0.25f), 6);
    EXPECT_NEAR(At(shot, -60, 1), 204, 2);
}

// Every frame in flight has its own depth: a frame drawn right after the
// camera moved must be occluded where the post is now, not where it was.
TEST(Transmission, AMovingCameraKeepsTheOcclusionOfItsOwnFrame)
{
    Shot still;
    still.glow     = 0.0f;
    still.emissive = 0.5f;
    still.post     = true;
    Render(still);
    ASSERT_LE(At(still, 0), 5);
    ASSERT_GE(At(still, 40), Behind(0.4f));

    // Three consecutive frames, so every slot is captured once.
    for (const unsigned jump : { 8u, 9u, 10u })
    {
        Shot moved = still;
        moved.from = { 1.2f, 0.0f, 3.0f };
        moved.jump = jump;
        Render(moved);
        for (int dx = -60; dx <= 60; dx += 5)
            EXPECT_NEAR(At(moved, dx), At(still, dx), 4)
                << "frame " << jump << ", column " << dx;
    }
}

// The HDR and the LDR billboard passes test against the frame's depth too.
TEST(Transmission, AMovingCameraKeepsTheOcclusionOfBillboards)
{
    for (const auto layer :
         { fra::BillboardLayer::Vfx, fra::BillboardLayer::Ui })
    {
        Shot still;
        still.glow      = 0.0f;
        still.glass     = false;
        still.post      = true;
        still.billboard = layer;
        Render(still);
        ASSERT_LE(At(still, 0), 5);
        ASSERT_GE(At(still, 30), 60);

        for (const unsigned jump : { 8u, 9u, 10u })
        {
            Shot moved = still;
            moved.from = { 1.2f, 0.0f, 3.0f };
            moved.jump = jump;
            Render(moved);
            for (int dx = -40; dx <= 40; dx += 5)
                EXPECT_NEAR(At(moved, dx), At(still, dx), 4)
                    << "layer " << static_cast<int>(layer) << ", frame " << jump
                    << ", column " << dx;
        }
    }
}

// The pane takes the wind from the same camera uniforms as opaque geometry:
// bent half a metre along +X, it leaves its left side uncovered.
TEST(Transmission, WindBendsTranslucentSurfaces)
{
    Shot shot;
    shot.glow     = 0.0f;
    shot.emissive = 0.5f;
    Render(shot);
    ASSERT_GE(At(shot, -60), Behind(0.4f));

    shot.windy = true;
    Render(shot);
    EXPECT_LE(At(shot, -60), 5);
    EXPECT_GE(At(shot, 20), Behind(0.4f));
}

// What is seen through was exposed with the opaque pass: not a second time.
TEST(Transmission, TheExposureAppliesOnce)
{
    Shot shot;
    shot.edge     = -4.0f; // all glow
    shot.exposure = 0.5f;
    Render(shot);
    EXPECT_NEAR(At(shot), Behind(0.96f * 0.5f), 4);

    shot.glow     = 0.0f;
    shot.emissive = 0.5f; // of the glass itself
    Render(shot);
    EXPECT_NEAR(At(shot), Behind(0.25f), 6);
}

// A billboard is relative to the exposure unless it says it is in nits.
TEST(Transmission, BillboardsInNitsAreExposed)
{
    for (const float ev : { 13.0f, 14.0f })
    {
        Shot shot;
        shot.glass         = false;
        shot.glow          = 0.0f;
        shot.billboard     = fra::BillboardLayer::Vfx;
        shot.ev100         = ev;
        shot.billboardNits = 3000.0f;
        Render(shot);
        EXPECT_NEAR(At(shot), Behind(3000.0f * fra::ExposureFromEv100(ev)), 4)
            << "EV " << ev;
    }
}
