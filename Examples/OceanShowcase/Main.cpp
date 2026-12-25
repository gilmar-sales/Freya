#include "Freya/Math/Math.hpp"
#include <Freya/Freya.hpp>

#include <FreyaExamples/ExampleLogging.hpp>
#include <FreyaExamples/FlyCam.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <stdexcept>
#include <vector>

// ── Ocean Showcase ──────────────────────────────────────────────────────────
//
// An endless sea built only with the application's own shaders: a ShaderPass
// for the surface, another for the underwater view and a ComputeQuery that
// gives the CPU the wave heights the boats float on. Freya itself knows
// nothing about water.
//
// Controls: RMB + mouse to look, WASD to fly, Space/Q up, Ctrl/E down.
//           Hold Shift to fly 8x faster; the mouse wheel sets the speed.
//           R returns to the boats. Arrows drive the first one.
//           C toggles the round horizon. H toggles the hull exclusion.
//           1/2 calm sea / rough sea.
//
// FREYA_OCEAN_CAMERA="x y z yaw pitch" sets the initial camera.

namespace
{
    constexpr std::uint32_t kBoats      = 3;
    constexpr std::uint32_t kHullPoints = 6;

    // Hull shape in boat space, also used by insideHull() in ocean.inc.
    constexpr float kHalfWidth  = 1.3f;
    constexpr float kHalfLength = 3.0f;
    constexpr float kBottom     = -0.45f;
    constexpr float kFloor      = -0.33f;
    constexpr float kRim        = 0.55f;

    /// Mirror of struct Ocean in Resources/Shaders/Ocean/ocean.inc.
    struct OceanParams
    {
        float         seaLevel   = 0.0f;
        float         amplitude  = 0.65f;
        float         wavelength = 30.0f;
        float         speed      = 1.0f;
        fra::Vec3     sunDirection { 0.0f, 1.0f, 0.0f };
        float         sunIntensity = 2.2f;
        fra::Vec3     waterColor { 0.002f, 0.018f, 0.048f };
        fra::Vec3     scatterColor { 0.008f, 0.075f, 0.115f };
        fra::Vec3     zenithColor { 0.22f, 0.5f, 1.6f };
        fra::Vec3     horizonColor { 0.58f, 1.05f, 2.1f };
        fra::Vec3     absorption { 0.2f, 0.05f, 0.035f };
        float         roundness      = 0.14f;
        std::uint32_t hullCount      = 0;
        float         hullHalfWidth  = kHalfWidth;
        float         hullHalfLength = kHalfLength;
        float         hullFloor      = kFloor - 0.06f;
        float         hullRim        = kRim + 0.1f;
        fra::Mat4     worldToHull[4] {};
    };

    struct Boat
    {
        fra::Vec3              position;
        float                  yaw           = 0.0f;
        float                  pitch         = 0.0f;
        float                  roll          = 0.0f;
        float                  verticalSpeed = 0.0f;
        float                  pitchSpeed    = 0.0f;
        float                  rollSpeed     = 0.0f;
        fra::Scene::InstanceId instance {};

        [[nodiscard]] fra::Mat4 Model() const
        {
            const auto rotation =
                fra::AngleAxis(yaw, fra::Vec3(0.f, 1.f, 0.f)) *
                fra::AngleAxis(pitch, fra::Vec3(1.f, 0.f, 0.f)) *
                fra::AngleAxis(roll, fra::Vec3(0.f, 0.f, 1.f));
            return fra::Translate(fra::Mat4(1.0f), position) *
                   fra::ToMat4(rotation);
        }
    };

    /// Where the water pushes, in boat space.
    constexpr std::array<std::array<float, 2>, kHullPoints> kPoints { {
        { -1.1f, -2.6f },
        { 1.1f, -2.6f },
        { -1.1f, 0.0f },
        { 1.1f, 0.0f },
        { -0.5f, 2.2f },
        { 0.5f, 2.2f },
    } };

    /// Half width of the outline at @p z: straight, then a pointed bow.
    float HalfWidth(const float z, const float width, const float length)
    {
        return width * std::clamp((length - z) / (length * 0.6f), 0.0f, 1.0f);
    }

    void Quad(std::vector<fra::Vertex>&       vertices,
              std::vector<std::uint32_t>&     indices,
              const std::array<fra::Vec3, 4>& corners)
    {
        // Both faces: the walls are seen from inside and outside.
        const auto normal = fra::Normalize(
            fra::Cross(corners[1] - corners[0], corners[3] - corners[0]));
        for (const float side : { 1.0f, -1.0f })
        {
            const auto base = static_cast<std::uint32_t>(vertices.size());
            for (const auto& corner : corners)
            {
                fra::Vertex v {};
                v.position = corner;
                v.color    = fra::Vec3(1.0f);
                v.normal   = normal * side;
                v.tangent  = fra::Normalize(corners[1] - corners[0]);
                vertices.push_back(v);
            }
            if (side > 0.0f)
                for (const auto i : { 0u, 1u, 2u, 0u, 2u, 3u })
                    indices.push_back(base + i);
            else
                for (const auto i : { 0u, 2u, 1u, 0u, 3u, 2u })
                    indices.push_back(base + i);
        }
    }

    /// An open boat: deck floor below the waterline, walls up to the rim.
    fra::MeshHandle CreateHull(fra::MeshPool& meshes)
    {
        std::vector<fra::Vertex>   vertices;
        std::vector<std::uint32_t> indices;

        constexpr std::array<float, 4> stations {
            -kHalfLength, 0.0f, kHalfLength * 0.4f, kHalfLength
        };
        for (std::size_t i = 0; i + 1 < stations.size(); ++i)
        {
            const float z0 = stations[i];
            const float z1 = stations[i + 1];
            const float w0 = HalfWidth(z0, kHalfWidth, kHalfLength);
            const float w1 = HalfWidth(z1, kHalfWidth, kHalfLength);
            for (const float y : { kBottom, kFloor })
                Quad(vertices, indices,
                     { fra::Vec3(-w0, y, z0), fra::Vec3(-w1, y, z1),
                       fra::Vec3(w1, y, z1), fra::Vec3(w0, y, z0) });
            for (const float side : { -1.0f, 1.0f })
                Quad(vertices, indices,
                     { fra::Vec3(side * w0, kBottom, z0),
                       fra::Vec3(side * w1, kBottom, z1),
                       fra::Vec3(side * w1, kRim, z1),
                       fra::Vec3(side * w0, kRim, z0) });
        }
        // Stern.
        Quad(vertices, indices,
             { fra::Vec3(-kHalfWidth, kBottom, -kHalfLength),
               fra::Vec3(kHalfWidth, kBottom, -kHalfLength),
               fra::Vec3(kHalfWidth, kRim, -kHalfLength),
               fra::Vec3(-kHalfWidth, kRim, -kHalfLength) });
        return meshes.CreateMesh(vertices, indices);
    }

    using Query = fra::ComputeQuery<fra::Vec2, float, OceanParams>;
} // namespace

class MainApp final : public fra::AbstractApplication
{
  public:
    explicit MainApp(const fra::Ref<fra::ServiceProvider>& sp) :
        AbstractApplication(sp)
    {
        auto window   = GetMainServiceProvider();
        mMeshPool     = sp->GetService<fra::MeshPool>();
        mLightService = window->GetService<fra::LightService>();
        mOptions      = window->GetService<fra::WindowOptions>();
    }

    void StartUp() override
    {
        mCam.window = mWindow;
        resetCamera();
        if (const char* camera = std::getenv("FREYA_OCEAN_CAMERA"))
            std::sscanf(camera, "%f %f %f %f %f", &mCam.cameraPos.x,
                        &mCam.cameraPos.y, &mCam.cameraPos.z, &mCam.yaw,
                        &mCam.pitch);
        mCam.BindInput(*mEventManager);
        mEventManager->Subscribe<fra::KeyPressedEvent>(
            [this](const fra::KeyPressedEvent& event) { onKey(event.key); });
        mEventManager->Subscribe<fra::MouseWheelEvent>(
            [this](const fra::MouseWheelEvent& event) {
                mSpeed =
                    std::clamp(mSpeed * std::pow(1.25f, event.y), 2.0f, 300.0f);
            });

        mParams.sunDirection = fra::Normalize(fra::Vec3(-0.45f, 0.36f, -0.74f));
        mOptions->skySunDirection = mParams.sunDirection;

        mLightService->AddLight(fra::MakeDirectionalLight(
            -mParams.sunDirection, fra::Vec3(1.f, 0.95f, 0.85f), 2.0f));

        createScene();

        const fra::CameraGrid grid { .spacing = 0.35f,
                                     .extent  = 3000.0f,
                                     .cells   = 384 };
        mSea = mRenderer->CreatePass<OceanParams>({
            .name           = "Sea",
            .vertex         = "Ocean/sea.vert",
            .fragment       = "Ocean/sea.frag",
            .geometry       = grid,
            .stage          = fra::PassStage::AfterLighting,
            .depth          = fra::PassDepth::TestWrite,
            .writesVelocity = true,
        });
        // TestWrite: it marks open water as not being sky.
        mUnderwater = mRenderer->CreatePass<OceanParams>({
            .name       = "Underwater",
            .fragment   = "Ocean/underwater.frag",
            .stage      = fra::PassStage::AfterTransparency,
            .depth      = fra::PassDepth::TestWrite,
            .readsScene = true,
        });
        mQuery      = mRenderer->CreateQuery<fra::Vec2, float, OceanParams>(
            { .shader   = "Ocean/buoyancy.comp",
              .capacity = kBoats * kHullPoints });
        if (!mSea || !mUnderwater || !mQuery)
            throw std::runtime_error("OceanShowcase: invalid pass or query");

        std::cout << "OceanShowcase ready\n"
                     "  RMB + WASD to fly, Space/Ctrl up/down\n"
                     "  Shift: 8x faster, wheel: speed, R: back to the boats\n"
                     "  C: round horizon\n"
                     "  Arrows drive the first boat\n"
                     "  H: hull exclusion, 1/2: calm/rough sea\n";
    }

    void Update() override
    {
        const float dt = std::min(mWindow->GetDeltaTime(), 1.0f / 20.0f);
        mTime += dt;
        const bool boost = mCam.IsHeld(fra::KeyCode::LShift) ||
                           mCam.IsHeld(fra::KeyCode::RShift);
        mCam.moveSpeed   = mSpeed * (boost ? 8.0f : 1.0f);
        mCam.Update(dt);

        mRenderer->BeginFrame(); // delivers the query result
        mRenderer->SetPassTime(mTime);
        // A wider lens than the default, and a far plane past the sea grid.
        mRenderer->UpdateCamera(
            mCam.cameraPos, mCam.cameraPos + mCam.Forward(),
            fra::Vec3(0.f, 1.f, 0.f), fra::Radians(60.f), 0.1f, 6000.f);

        simulate(dt);

        mSea->params        = mParams;
        mUnderwater->params = mParams;
        requestHeights();

        mScene.Upload(*mRenderer);
        mRenderer->EndFrame();
    }

  private:
    void createScene()
    {
        const auto hull = CreateHull(*mMeshPool);
        const auto box  = mMeshPool->CreateMesh(cubeVertices(), cubeIndices());

        const auto material = [this](const fra::Vec4& color) {
            return GetMainServiceProvider()
                ->GetService<fra::MaterialBuilder>()
                ->SetAlbedoFactor(color)
                .SetRoughnessFactor(0.7f)
                .Build();
        };
        const auto wood  = material({ 0.45f, 0.24f, 0.11f, 1.f });
        const auto sand  = material({ 0.55f, 0.45f, 0.28f, 1.f });
        const auto stone = material({ 0.25f, 0.24f, 0.23f, 1.f });

        std::uint32_t entity = 1;

        const std::array<fra::Vec3, kBoats> starts { {
            { 0.f, 0.f, 0.f },
            { -11.f, 0.f, -9.f },
            { 8.f, 0.f, -22.f },
        } };
        for (std::uint32_t i = 0; i < kBoats; ++i)
        {
            auto& boat    = mBoats[i];
            boat.position = starts[i];
            boat.yaw      = static_cast<float>(i) * 1.9f;

            fra::Scene::Instance instance {};
            instance.mesh      = hull;
            instance.material  = wood;
            instance.entityId  = entity++;
            instance.mobility  = fra::Mobility::Dynamic;
            instance.transform = fra::SceneTransform::FromMatrix(boat.Model());
            boat.instance      = mScene.Add(instance);
        }

        // A sea bed and some rocks: something to see when diving, and solid
        // things for the surface to hide behind.
        const auto place = [&](const fra::Vec3& position, const fra::Vec3& size,
                               const fra::MaterialHandle& mat) {
            fra::Scene::Instance instance {};
            instance.mesh      = box;
            instance.material  = mat;
            instance.entityId  = entity++;
            instance.transform = fra::SceneTransform::FromMatrix(
                fra::Scale(fra::Translate(fra::Mat4(1.0f), position), size));
            mScene.Add(instance);
        };
        place({ 0.f, -12.f, 0.f }, { 160.f, 1.f, 160.f }, sand);
        place({ -24.f, -9.f, -26.f }, { 7.f, 11.f, 6.f }, stone);
        place({ 22.f, -9.f, -8.f }, { 5.f, 10.f, 9.f }, stone);
        place({ 6.f, -9.f, -6.f }, { 3.f, 5.f, 3.f }, stone);
        place({ -7.f, -10.f, 4.f }, { 4.f, 3.f, 5.f }, stone);
    }

    static std::vector<fra::Vertex> cubeVertices()
    {
        std::vector<fra::Vertex>   vertices;
        std::vector<std::uint32_t> indices;
        cube(vertices, indices);
        return vertices;
    }

    static std::vector<std::uint32_t> cubeIndices()
    {
        std::vector<fra::Vertex>   vertices;
        std::vector<std::uint32_t> indices;
        cube(vertices, indices);
        return indices;
    }

    static void cube(std::vector<fra::Vertex>&   vertices,
                     std::vector<std::uint32_t>& indices)
    {
        const auto at = [](const int i) {
            return fra::Vec3((i & 1) ? 0.5f : -0.5f, (i & 2) ? 0.5f : -0.5f,
                             (i & 4) ? 0.5f : -0.5f);
        };
        constexpr std::array<std::array<int, 4>, 6> faces { {
            { 1, 3, 7, 5 }, // +X
            { 0, 4, 6, 2 }, // -X
            { 2, 6, 7, 3 }, // +Y
            { 0, 1, 5, 4 }, // -Y
            { 4, 5, 7, 6 }, // +Z
            { 0, 2, 3, 1 }, // -Z
        } };
        for (const auto& f : faces)
        {
            const auto base   = static_cast<std::uint32_t>(vertices.size());
            const auto normal = fra::Normalize(
                fra::Cross(at(f[1]) - at(f[0]), at(f[3]) - at(f[0])));
            for (const int corner : f)
            {
                fra::Vertex v {};
                v.position = at(corner);
                v.color    = fra::Vec3(1.0f);
                v.normal   = normal;
                v.tangent  = fra::Normalize(at(f[1]) - at(f[0]));
                vertices.push_back(v);
            }
            for (const auto i : { 0u, 1u, 2u, 0u, 2u, 3u })
                indices.push_back(base + i);
        }
    }

    void resetCamera()
    {
        mCam.cameraPos = { 10.f, 8.f, 17.f };
        mCam.yaw       = -112.f;
        mCam.pitch     = -16.f;
    }

    void onKey(const fra::KeyCode key)
    {
        if (key == fra::KeyCode::R)
            resetCamera();
        if (key == fra::KeyCode::C)
            mParams.roundness = mParams.roundness > 0.f ? 0.f : 0.14f;
        if (key == fra::KeyCode::H)
            mExclude = !mExclude;
        if (key == fra::KeyCode::Num1)
        {
            mParams.amplitude  = 0.65f;
            mParams.wavelength = 30.0f;
        }
        if (key == fra::KeyCode::Num2)
        {
            mParams.amplitude  = 1.4f;
            mParams.wavelength = 50.0f;
        }
    }

    /// Spring buoyancy at the hull points, from the last heights read back.
    void simulate(const float dt)
    {
        auto&      player = mBoats[0];
        const auto turn = static_cast<float>(mCam.IsHeld(fra::KeyCode::Left)) -
                          static_cast<float>(mCam.IsHeld(fra::KeyCode::Right));
        const auto thrust = static_cast<float>(mCam.IsHeld(fra::KeyCode::Up)) -
                            static_cast<float>(mCam.IsHeld(fra::KeyCode::Down));
        player.yaw += turn * dt;
        player.position.x += std::sin(player.yaw) * thrust * 6.0f * dt;
        player.position.z += std::cos(player.yaw) * thrust * 6.0f * dt;

        const auto* result = mQuery->Latest();
        if (!result || result->outputs.size() != kBoats * kHullPoints)
            return;

        constexpr float kGravity   = 9.81f;
        constexpr float kStiffness = 35.0f;
        constexpr int   kSteps     = 4;
        const float     step       = dt / kSteps;

        mParams.hullCount = mExclude ? kBoats : 0u;
        for (std::uint32_t b = 0; b < kBoats; ++b)
        {
            auto& boat = mBoats[b];
            for (int s = 0; s < kSteps; ++s)
            {
                const auto model       = boat.Model();
                float      lift        = 0.0f;
                float      pitchTorque = 0.0f;
                float      rollTorque  = 0.0f;
                for (std::uint32_t i = 0; i < kHullPoints; ++i)
                {
                    const auto [x, z] = kPoints[i];
                    const auto  world = model * fra::Vec4(x, kBottom, z, 1.0f);
                    const float depth = std::clamp(
                        result->outputs[b * kHullPoints + i] - world.y, 0.0f,
                        1.0f);
                    const float force = kStiffness * depth / kHullPoints;
                    lift += force;
                    pitchTorque -= z * force;
                    rollTorque += x * force;
                }
                // Mean squared distance of the points from each axis.
                boat.verticalSpeed +=
                    (lift - kGravity - 2.5f * boat.verticalSpeed) * step;
                boat.pitchSpeed +=
                    (pitchTorque / 3.8f - 2.0f * boat.pitchSpeed) * step;
                boat.rollSpeed +=
                    (rollTorque / 0.9f - 2.0f * boat.rollSpeed) * step;
                boat.position.y += boat.verticalSpeed * step;
                boat.pitch += boat.pitchSpeed * step;
                boat.roll += boat.rollSpeed * step;
            }
            const auto model = boat.Model();
            mScene.SetTransform(boat.instance, model);
            mParams.worldToHull[b] = fra::Inverse(model);
        }
    }

    /// Ask for the heights where the hull points are now, at the time the
    /// answer will arrive.
    void requestHeights()
    {
        std::array<fra::Vec2, kBoats * kHullPoints> points;
        for (std::uint32_t b = 0; b < kBoats; ++b)
        {
            const auto model = mBoats[b].Model();
            for (std::uint32_t i = 0; i < kHullPoints; ++i)
            {
                const auto [x, z] = kPoints[i];
                const auto world  = model * fra::Vec4(x, kBottom, z, 1.0f);
                points[b * kHullPoints + i] = fra::Vec2(world.x, world.z);
            }
        }
        mQuery->params = mParams;
        (void) mQuery->Request(points, mTime + mQuery->Latency());
    }

    FreyaExamples::FlyCam mCam;
    fra::Scene            mScene;

    skr::Arc<fra::MeshPool>      mMeshPool;
    skr::Arc<fra::LightService>  mLightService;
    skr::Arc<fra::WindowOptions> mOptions;

    skr::Arc<fra::ShaderPass<OceanParams>> mSea;
    skr::Arc<fra::ShaderPass<OceanParams>> mUnderwater;
    skr::Arc<Query>                        mQuery;

    OceanParams              mParams;
    std::array<Boat, kBoats> mBoats;
    float                    mTime    = 0.0f;
    float                    mSpeed   = 20.0f;
    bool                     mExclude = true;
};

int main(int, const char**)
{
    return fra::RunApp<MainApp>(
        [](fra::WindowOptionsBuilder& o) {
            const OceanParams colors;
            o.SetTitle("OceanShowcase")
                .SetWidth(1600)
                .SetHeight(900)
                .SetVSync(true)
                .WithReverseZ()
                .SetDrawDistance(6000.f)
                .SetIblIntensity(0.f)
                // Crisp glints, without halos around them.
                .SetEnableBloom(false)
                .SetEnvironmentMapPath("")
                .SetAmbient(fra::Vec3(0.55f, 0.68f, 0.82f), 0.6f)
                .SetSkyMode(fra::SkyMode::Procedural)
                // The ground colour shows under the rounded horizon.
                .SetSkyColors(colors.zenithColor, colors.horizonColor,
                              colors.horizonColor);
        },
        [](skr::LoggingExtension& l) {
            FreyaExamples::ConfigureLogging(l, "OceanShowcase.log");
        });
}
