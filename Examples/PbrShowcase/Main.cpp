// PBR reference scenes, one per situation, for before / after comparisons.
//
//   ./PbrShowcase <scene>              interactive (RMB look, WASD move)
//   ./PbrShowcase <scene> <out.ppm>    hidden window, one capture, exit
//   ./PbrShowcase <scene> <out.ppm> <pixels>  camera shifted by that much
//   ./PbrShowcase --list
//
// Captures are deterministic: fixed camera, no auto exposure, no SSAO, bloom
// or shadows. capture.sh renders every scene.

#include <Freya/Advanced.hpp>
#include <Freya/Freya.hpp>

#include <FreyaExamples/ExampleLogging.hpp>
#include <FreyaExamples/FlyCam.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <numbers>
#include <string>
#include <string_view>
#include <vector>

namespace
{
    constexpr std::uint32_t kWidth  = 1280;
    constexpr std::uint32_t kHeight = 720;

    // Radiance of the constant environment of the white furnace test, and
    // the clear color that displays it (ACES fit, then gamma 2.2).
    constexpr float kFurnaceRadiance = 0.25f;
    constexpr float kFurnaceDisplay  = 0.640f;

    const std::string kStudio =
        "./Resources/Environments/studio_small_09_4k.hdr";
    const std::string kOutdoor =
        "./Resources/Environments/horn-koppe_spring_4k.hdr";
    const std::string kFurnace = "./Resources/Environments/furnace.hdr";
    const std::string kSplit   = "./Resources/Environments/split.hdr";

    enum class Content
    {
        FurnaceGrid,
        OrientationSpheres,
        HighlightSpheres,
        AreaLightFloor,
        FactorSpheres,
        SparkleSpheres,
        DaylightSpheres,
        LampSpheres,
        Models
    };

    struct SceneDesc
    {
        std::string_view         name;
        Content                  content;
        std::string              environment;
        float                    iblIntensity;
        float                    sunIntensity;
        std::vector<std::string> models;
        std::string_view         what;
        // Above 0 the scene is in physical units, exposed at this EV100:
        // sunIntensity is then in lux and iblIntensity is ignored.
        float ev100 = 0.0f;
    };

    // A clear sky in nits, and the lux a dim room's environment gives.
    constexpr float kSkyNits = 8000.0f;
    constexpr float kRoomLux = 20.0f;
    // A 60 W incandescent equivalent, in a bulb of this radius (metres).
    constexpr float kBulbLumens = 800.0f;
    constexpr float kBulbRadius = 0.06f;

    const std::vector<SceneDesc>& Scenes()
    {
        static const std::vector<SceneDesc> scenes = {
            { "furnace",
              Content::FurnaceGrid,
              kFurnace,
              1.0f,
              0.0f,
              {},
              "energy: white spheres must not outshine the background" },
            { "orientation",
              Content::OrientationSpheres,
              kSplit,
              1.0f,
              0.0f,
              {},
              "diffuse IBL direction: blue above, orange below" },
            { "highlights",
              Content::HighlightSpheres,
              kStudio,
              0.05f,
              3.0f,
              {},
              "GGX peak: roughness 0.05 to 0.5 under one sun" },
            { "metalrough",
              Content::Models,
              kStudio,
              1.0f,
              1.0f,
              { "MetalRoughSpheres.glb" },
              "textured metal / roughness chart" },
            { "factors",
              Content::FactorSpheres,
              kStudio,
              1.0f,
              1.0f,
              {},
              "factor-only materials: gold metals above, emissive below" },
            { "specaa",
              Content::SparkleSpheres,
              kStudio,
              0.05f,
              2.0f,
              {},
              "specular aliasing: many small smooth spheres" },
            { "bottle",
              Content::Models,
              kOutdoor,
              1.0f,
              2.0f,
              { "WaterBottle.glb" },
              "real asset under an outdoor HDR" },
            { "clearcoat",
              Content::Models,
              kStudio,
              0.7f,
              2.0f,
              { "ClearCoatTest.glb" },
              "clearcoat layer" },
            { "normals",
              Content::Models,
              kStudio,
              0.7f,
              2.0f,
              { "NormalTangentTest.glb", "NormalTangentMirrorTest.glb" },
              "normal maps, plain and mirrored UVs" },
            { "emissive",
              Content::Models,
              kStudio,
              0.1f,
              0.0f,
              { "EmissiveStrengthTest.glb" },
              "emissive strength" },
            { "transmission",
              Content::Models,
              kStudio,
              0.8f,
              1.0f,
              { "TransmissionTest.glb" },
              "glass / transmission" },
            { "arealight",
              Content::AreaLightFloor,
              kStudio,
              0.02f,
              0.0f,
              {},
              "LTC area light over floors of varying roughness" },
            { "daylight",
              Content::DaylightSpheres,
              kStudio,
              1.0f,
              100000.0f,
              {},
              "physical units: 100 000 lux sun and a sky in nits, EV100 15",
              15.0f },
            { "lamp",
              Content::LampSpheres,
              kStudio,
              1.0f,
              0.0f,
              {},
              "physical units: an 800 lm bulb in a dim room, EV100 6",
              6.0f },
        };
        return scenes;
    }

    const SceneDesc* gScene = nullptr;
    std::string      gCapturePath;
    bool             gCaptured   = false;
    float            gPixelShift = 0.0f;

    // Flat (uncompressed) Radiance RGBE equirect; `color(v)` with v = 0 at
    // the top row. Written once: the IBL disk cache is keyed on the mtime.
    template <typename Fn>
    void WriteHdr(const std::string& path, Fn color)
    {
        if (std::filesystem::exists(path))
            return;
        constexpr int w = 64;
        constexpr int h = 32;
        std::filesystem::create_directories(
            std::filesystem::path(path).parent_path());
        std::ofstream out(path, std::ios::binary);
        out << "#?RADIANCE\nFORMAT=32-bit_rle_rgbe\n\n-Y " << h << " +X " << w
            << "\n";
        for (int y = 0; y < h; ++y)
        {
            const fra::Vec3 c     = color((y + 0.5f) / h);
            const float     peak  = std::max({ c.x, c.y, c.z, 1e-6f });
            int             e     = 0;
            const float     scale = std::frexp(peak, &e) * 256.0f / peak;
            const std::array<std::uint8_t, 4> rgbe = {
                static_cast<std::uint8_t>(c.x * scale),
                static_cast<std::uint8_t>(c.y * scale),
                static_cast<std::uint8_t>(c.z * scale),
                static_cast<std::uint8_t>(e + 128),
            };
            for (int x = 0; x < w; ++x)
                out.write(reinterpret_cast<const char*>(rgbe.data()), 4);
        }
    }

    void WritePpm(const std::string& path, const fra::ViewportCapture& image)
    {
        std::ofstream out(path, std::ios::binary);
        out << "P6\n" << image.width << " " << image.height << "\n255\n";
        for (std::size_t i = 0; i < image.rgba.size(); i += 4)
            out.write(reinterpret_cast<const char*>(&image.rgba[i]), 3);
        gCaptured = static_cast<bool>(out);
    }

    class PbrShowcaseApp final : public fra::AbstractApplication
    {
      public:
        explicit PbrShowcaseApp(const skr::Arc<skr::ServiceProvider>& root) :
            AbstractApplication(root)
        {
            mMeshes    = root->GetService<fra::MeshPool>();
            mMaterials = root->GetService<fra::MaterialPool>();
            mLights = GetMainServiceProvider()->GetService<fra::LightService>();
        }

        void StartUp() override
        {
            buildSphere();

            switch (gScene->content)
            {
                case Content::FurnaceGrid:
                    buildFurnaceGrid();
                    break;
                case Content::OrientationSpheres:
                    buildOrientationSpheres();
                    break;
                case Content::HighlightSpheres:
                    buildHighlightSpheres();
                    break;
                case Content::AreaLightFloor:
                    buildAreaLightFloor();
                    break;
                case Content::FactorSpheres:
                    buildFactorSpheres();
                    break;
                case Content::SparkleSpheres:
                    buildSparkleSpheres();
                    break;
                case Content::DaylightSpheres:
                    buildDaylightSpheres();
                    break;
                case Content::LampSpheres:
                    buildLampSpheres();
                    break;
                case Content::Models:
                    buildModels();
                    break;
            }

            if (gScene->sunIntensity > 0.0f)
            {
                auto sun = fra::MakeDirectionalLight(
                    fra::Normalize(fra::Vec3(-0.45f, -0.55f, -0.7f)),
                    fra::Vec3(1.0f), gScene->sunIntensity);
                fra::SetFlag(sun.flags, fra::LightFlags::CastShadows, false);
                mLights->AddLight(sun);
            }

            if (capturing())
            {
                auto advanced = fra::Advanced(*mRenderer);
                if (!advanced.SetViewportTarget(kWidth, kHeight))
                {
                    std::cerr << "Failed to set the viewport target\n";
                    mWindow->Close();
                }
                return;
            }

            mCam.window    = mWindow;
            mCam.moveSpeed = 4.0f;
            mCam.cameraPos = mEye;
            mCam.yaw       = -90.0f;
            mCam.pitch     = 0.0f;
            mCam.BindInput(*mEventManager);
        }

        void Update() override
        {
            fra::Vec3 eye    = mEye;
            fra::Vec3 target = mTarget;

            if (capturing())
            {
                auto advanced = fra::Advanced(*mRenderer);
                if (advanced.TryConsumeViewportCapture(mImage))
                {
                    WritePpm(gCapturePath, mImage);
                    mWindow->Close();
                    return;
                }
                ++mFrame;
                if (mFrame == 16)
                    advanced.RequestViewportCapture();
                if (mFrame > 240)
                {
                    std::cerr << "Capture timed out\n";
                    mWindow->Close();
                    return;
                }
            }
            else
            {
                mCam.Update(mWindow->GetDeltaTime());
                eye    = mCam.cameraPos;
                target = eye + mCam.Forward();
            }

            // World size of one pixel at the target (45 degree vertical fov).
            const float     pixel = 2.0f * fra::Length(eye - target) *
                                    std::tan(fra::Radians(22.5f)) / kHeight;
            const fra::Vec3 shift =
                fra::Vec3(1.0f, 1.0f, 0.0f) * (pixel * gPixelShift);

            mRenderer->UpdateCamera(
                eye + shift, target + shift, fra::Vec3(0.f, 1.f, 0.f));
            mRenderer->BeginFrame();
            mScene.Upload(*mRenderer);
            mRenderer->EndFrame([] {});
        }

      private:
        static bool capturing() { return !gCapturePath.empty(); }

        void add(const fra::MeshHandle mesh, const fra::MaterialHandle material,
                 const fra::Mat4& model)
        {
            fra::Scene::Instance instance {};
            instance.mesh      = mesh;
            instance.material  = material;
            instance.transform = fra::SceneTransform::FromMatrix(model);
            instance.entityId  = mNextEntity++;
            mScene.Add(instance);
        }

        fra::MaterialHandle material(const fra::Vec3& albedo,
                                     const float      roughness,
                                     const float      metalness)
        {
            return fra::MaterialBuilder(mMaterials)
                .SetAlbedoFactor({ albedo.x, albedo.y, albedo.z, 1.0f })
                .SetRoughnessFactor(roughness)
                .SetMetalnessFactor(metalness)
                .Build();
        }

        void buildSphere()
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
                    v.normal = fra::Vec3(
                        std::sin(theta) * std::cos(phi), std::cos(theta),
                        std::sin(theta) * std::sin(phi));
                    v.position = v.normal * 0.5f;
                    v.tangent  = fra::Vec3(-std::sin(phi), 0.0f, std::cos(phi));
                    v.color    = fra::Vec3(1.0f);
                    v.texCoord = fra::Vec2(static_cast<float>(s) / kSectors,
                                           static_cast<float>(r) / kRings);
                    vertices.push_back(v);
                }
            }
            for (int r = 0; r < kRings; ++r)
                for (int s = 0; s < kSectors; ++s)
                {
                    const std::uint32_t a = r * (kSectors + 1) + s;
                    const std::uint32_t b = a + kSectors + 1;
                    indices.insert(indices.end(),
                                   { a, a + 1, b, b, a + 1, b + 1 });
                }
            mSphere = mMeshes->CreateMesh(vertices, indices);
        }

        void sphere(const float x, const float y,
                    const fra::MaterialHandle handle)
        {
            add(mSphere, handle,
                fra::Translate(fra::Mat4(1.0f), fra::Vec3(x, y, 0.0f)));
        }

        // Rows: white dielectric, white metal. Columns: roughness 0..1.
        void buildFurnaceGrid()
        {
            constexpr int kColumns = 6;
            for (int row = 0; row < 2; ++row)
                for (int col = 0; col < kColumns; ++col)
                    sphere((col - 2.5f) * 1.15f, (0.5f - row) * 1.25f,
                           material(fra::Vec3(1.0f),
                                    static_cast<float>(col) / (kColumns - 1),
                                    static_cast<float>(row)));
            mEye = { 0.0f, 0.0f, 7.0f };
        }

        void buildOrientationSpheres()
        {
            sphere(-1.4f, 0.0f, material(fra::Vec3(0.8f), 1.0f, 0.0f));
            sphere(0.0f, 0.0f, material(fra::Vec3(0.8f), 0.5f, 0.0f));
            sphere(1.4f, 0.0f, material(fra::Vec3(0.8f), 0.3f, 1.0f));
            mEye = { 0.0f, 0.0f, 4.0f };
        }

        void buildHighlightSpheres()
        {
            constexpr std::array roughness = { 0.05f, 0.1f, 0.15f,
                                               0.2f,  0.3f, 0.5f };
            for (std::size_t col = 0; col < roughness.size(); ++col)
            {
                const float x = (static_cast<float>(col) - 2.5f) * 1.15f;
                sphere(x, 0.62f,
                       material(fra::Vec3(0.03f), roughness[col], 0.0f));
                sphere(x, -0.62f,
                       material(fra::Vec3(0.95f, 0.64f, 0.54f), roughness[col],
                                1.0f));
            }
            mEye = { 0.0f, 0.0f, 7.0f };
        }

        // No textures at all, as a glTF with only factors imports: the top
        // row must look metallic, the bottom row must glow.
        void buildFactorSpheres()
        {
            for (int col = 0; col < 5; ++col)
            {
                const float x = (static_cast<float>(col) - 2.0f) * 1.15f;
                sphere(x, 0.62f,
                       fra::MaterialBuilder(mMaterials)
                           .SetAlbedoFactor({ 1.0f, 0.77f, 0.34f, 1.0f })
                           .SetRoughnessFactor(0.1f + 0.2f * col)
                           .SetMetalnessFactor(1.0f)
                           .Build());
                sphere(x, -0.62f,
                       fra::MaterialBuilder(mMaterials)
                           .SetAlbedoFactor({ 0.0f, 0.0f, 0.0f, 1.0f })
                           .SetRoughnessFactor(0.8f)
                           .SetEmissiveFactor(
                               fra::Vec3(0.1f, 0.5f, 0.9f) * (0.5f * (col + 1)))
                           .Build());
            }
            mEye = { 0.0f, 0.0f, 6.0f };
        }

        // Each sphere is about 20 pixels wide, so its highlight is far
        // smaller than a pixel. Rows: dielectric, metal.
        void buildSparkleSpheres()
        {
            const auto dark  = material(fra::Vec3(0.03f), 0.05f, 0.0f);
            const auto metal = material(fra::Vec3(0.95f), 0.1f, 1.0f);
            for (int row = 0; row < 8; ++row)
                for (int col = 0; col < 16; ++col)
                    add(mSphere, row % 2 == 0 ? dark : metal,
                        fra::Scale(fra::Translate(
                                       fra::Mat4(1.0f),
                                       fra::Vec3((col - 7.5f) * 0.55f,
                                                 (3.5f - row) * 0.55f, 0.0f)),
                                   fra::Vec3(0.3f)));
            mEye = { 0.0f, 0.0f, 9.0f };
        }

        void buildAreaLightFloor()
        {
            constexpr std::array           roughness = { 0.1f, 0.3f, 0.6f };
            std::vector<fra::Vertex>       vertices(4);
            const std::array<fra::Vec3, 4> corners = {
                fra::Vec3(-0.9f, 0.0f, -3.0f), fra::Vec3(-0.9f, 0.0f, 3.0f),
                fra::Vec3(0.9f, 0.0f, 3.0f), fra::Vec3(0.9f, 0.0f, -3.0f)
            };
            for (std::size_t i = 0; i < corners.size(); ++i)
            {
                vertices[i].position = corners[i];
                vertices[i].normal   = fra::Vec3(0.0f, 1.0f, 0.0f);
                vertices[i].tangent  = fra::Vec3(1.0f, 0.0f, 0.0f);
                vertices[i].color    = fra::Vec3(1.0f);
            }
            const auto quad =
                mMeshes->CreateMesh(vertices, { 0, 1, 2, 0, 2, 3 });
            for (std::size_t i = 0; i < roughness.size(); ++i)
                add(quad, material(fra::Vec3(0.2f), roughness[i], 0.0f),
                    fra::Translate(
                        fra::Mat4(1.0f),
                        fra::Vec3((static_cast<float>(i) - 1.f) * 2.0f, 0.0f,
                                  0.0f)));
            mLights->AddLight(fra::MakeAreaLight(
                fra::Vec3(0.0f, 1.2f, -2.0f), fra::Vec3(0.0f, 0.0f, 1.0f),
                fra::Vec3(1.0f, 0.0f, 0.0f), 2.5f, 0.6f, fra::Vec3(1.0f),
                4.0f));
            mEye    = { 0.0f, 2.6f, 5.5f };
            mTarget = { 0.0f, 0.0f, -0.5f };
        }

        void floor(const float y, const fra::MaterialHandle handle)
        {
            std::vector<fra::Vertex>       vertices(4);
            const std::array<fra::Vec3, 4> corners = {
                fra::Vec3(-6.0f, y, -5.0f), fra::Vec3(-6.0f, y, 5.0f),
                fra::Vec3(6.0f, y, 5.0f), fra::Vec3(6.0f, y, -5.0f)
            };
            for (std::size_t i = 0; i < corners.size(); ++i)
            {
                vertices[i].position = corners[i];
                vertices[i].normal   = fra::Vec3(0.0f, 1.0f, 0.0f);
                vertices[i].tangent  = fra::Vec3(1.0f, 0.0f, 0.0f);
                vertices[i].color    = fra::Vec3(1.0f);
            }
            add(mMeshes->CreateMesh(vertices, { 0, 1, 2, 0, 2, 3 }), handle,
                fra::Mat4(1.0f));
        }

        // White, gold and dark spheres on a mid gray ground.
        void materialRow()
        {
            floor(-0.5f, material(fra::Vec3(0.18f), 0.8f, 0.0f));
            sphere(-1.4f, 0.0f, material(fra::Vec3(0.8f), 0.6f, 0.0f));
            sphere(0.0f, 0.0f,
                   material(fra::Vec3(1.0f, 0.77f, 0.34f), 0.3f, 1.0f));
            sphere(1.4f, 0.0f, material(fra::Vec3(0.04f), 0.2f, 0.0f));
        }

        void buildDaylightSpheres()
        {
            materialRow();
            mEye    = { 0.0f, 1.2f, 5.0f };
            mTarget = { 0.0f, 0.0f, 0.0f };
        }

        void buildLampSpheres()
        {
            materialRow();
            const fra::Vec3 bulb(0.7f, 0.9f, 0.6f);
            mLights->AddLight(
                fra::MakePointLight(bulb, fra::Vec3(1.0f, 0.82f, 0.62f), 1.0f,
                                    fra::LumensToCandela(kBulbLumens)));
            // The bulb itself: the same lumens over its surface, in nits.
            const float area =
                4.0f * std::numbers::pi_v<float> * kBulbRadius * kBulbRadius;
            const float nits = kBulbLumens / (area * std::numbers::pi_v<float>);
            add(mSphere,
                fra::MaterialBuilder(mMaterials)
                    .SetAlbedoFactor({ 0.0f, 0.0f, 0.0f, 1.0f })
                    .SetEmissiveFactor(fra::Vec3(1.0f, 0.82f, 0.62f) * nits)
                    .Build(),
                fra::Scale(fra::Translate(fra::Mat4(1.0f), bulb),
                           fra::Vec3(2.0f * kBulbRadius)));
            mEye    = { 0.0f, 1.2f, 5.0f };
            mTarget = { 0.0f, 0.0f, 0.0f };
        }

        // Every model is scaled to the same box and placed side by side.
        void buildModels()
        {
            constexpr float kSize = 3.0f;
            const auto      count = static_cast<float>(gScene->models.size());
            for (std::size_t m = 0; m < gScene->models.size(); ++m)
            {
                const auto parts = mMeshes->CreateModelFromFile(
                    "./Resources/Models/" + gScene->models[m]);
                if (parts.empty())
                {
                    std::cerr << "Failed to load " << gScene->models[m] << "\n";
                    continue;
                }
                fra::Vec3 lo(1e30f);
                fra::Vec3 hi(-1e30f);
                for (const auto& part : parts)
                {
                    const auto& mesh = mMeshes->GetMesh(part.mesh);
                    lo               = fra::Min(lo, mesh.aabbMin);
                    hi               = fra::Max(hi, mesh.aabbMax);
                }
                const fra::Vec3 size  = hi - lo;
                const float     scale = kSize / std::max(size.x, size.y);
                const float     x =
                    (static_cast<float>(m) - (count - 1.0f) * 0.5f) *
                    (kSize + 0.3f);
                const fra::Mat4 model = fra::Translate(
                    fra::Scale(fra::Translate(fra::Mat4(1.0f),
                                              fra::Vec3(x, 0.0f, 0.0f)),
                               fra::Vec3(scale)),
                    (lo + hi) * -0.5f);
                for (const auto& part : parts)
                    add(part.mesh, part.material, model);
            }
            mEye = { 0.0f, 0.0f, count > 1.0f ? 7.0f : 4.6f };
            // Framed as the model's reference screenshot: the backdrop fills
            // the view and the floor runs out of it.
            if (gScene->name == "transmission")
            {
                mEye    = { 0.0f, -0.2f, 2.5f };
                mTarget = { 0.0f, -0.2f, 0.0f };
            }
        }

        skr::Arc<fra::MeshPool>     mMeshes;
        skr::Arc<fra::MaterialPool> mMaterials;
        skr::Arc<fra::LightService> mLights;

        fra::MeshHandle       mSphere {};
        fra::Scene            mScene;
        fra::Vec3             mEye { 0.0f, 0.0f, 6.0f };
        fra::Vec3             mTarget { 0.0f };
        fra::ViewportCapture  mImage;
        FreyaExamples::FlyCam mCam;
        std::uint32_t         mNextEntity = 1;
        unsigned              mFrame      = 0;
    };
} // namespace

int main(const int argc, const char** argv)
{
    const std::string_view name = argc > 1 ? argv[1] : "--list";
    for (const auto& scene : Scenes())
        if (scene.name == name)
            gScene = &scene;

    if (gScene == nullptr)
    {
        for (const auto& scene : Scenes())
            std::printf("%-13.*s %.*s\n", static_cast<int>(scene.name.size()),
                        scene.name.data(), static_cast<int>(scene.what.size()),
                        scene.what.data());
        return name == "--list" ? 0 : 1;
    }
    if (argc > 2)
        gCapturePath = argv[2];
    if (argc > 3)
        gPixelShift = std::strtof(argv[3], nullptr);

    WriteHdr(kFurnace, [](float) { return fra::Vec3(kFurnaceRadiance); });
    WriteHdr(kSplit, [](const float v) {
        return v < 0.5f ? fra::Vec3(0.05f, 0.2f, 0.8f)
                        : fra::Vec3(0.8f, 0.3f, 0.03f);
    });

    const int result = fra::RunApp<PbrShowcaseApp>(
        [](fra::WindowOptionsBuilder& o) {
            o.SetTitle("PBR Showcase: " + std::string(gScene->name))
                .SetWidth(kWidth)
                .SetHeight(kHeight)
                .SetHidden(!gCapturePath.empty())
                .SetVSync(true)
                .WithReverseZ()
                .SetEnvironmentMapPath(gScene->environment)
                .SetIblIntensity(gScene->iblIntensity)
                .SetExposure(1.0f)
                .SetAmbient(fra::Vec3(0.0f), 0.0f)
                .SetShadowQuality(fra::ShadowQuality::Off)
                .SetSsaoQuality(fra::SsaoQuality::Off)
                .SetEnableBloom(false)
                .SetEnableFxaa(true);
            if (gScene->ev100 > 0.0f)
                o.SetLightUnits(fra::LightUnits::Physical)
                    .SetEv100(gScene->ev100);
            if (gScene->content == Content::DaylightSpheres)
                o.SetSkyMode(fra::SkyMode::Procedural)
                    .SetSkyIntensity(kSkyNits);
            if (gScene->content == Content::LampSpheres)
                o.SetEnvironmentIlluminance(kRoomLux);
            // What the glass model's reference screenshot is graded with.
            if (gScene->name == "transmission")
                o.SetTonemapper(fra::Tonemapper::KhronosNeutral);
            if (gScene->content == Content::FurnaceGrid)
                o.SetClearColor(fra::Vec4(
                    kFurnaceDisplay, kFurnaceDisplay, kFurnaceDisplay, 1.0f));
            else
                o.SetClearColor(fra::Vec4(0.12f, 0.12f, 0.12f, 1.0f));
        },
        [](skr::LoggingExtension& l) {
            FreyaExamples::ConfigureLogging(l, "PbrShowcase.log");
        });

    if (result != 0)
        return result;
    return gCapturePath.empty() || gCaptured ? 0 : 1;
}
