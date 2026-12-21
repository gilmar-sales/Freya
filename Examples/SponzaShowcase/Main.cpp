#include "Freya/Math/Math.hpp"
#include <Freya/Freya.hpp>

#include <FreyaExamples/AutoExposure.hpp>
#include <FreyaExamples/DebugOverlay.hpp>
#include <FreyaExamples/ExampleLogging.hpp>
#include <FreyaExamples/FlyCam.hpp>
#include <FreyaExamples/Fog.hpp>
#include <FreyaExamples/GpuTimingCapture.hpp>

#include <filesystem>
#include <iostream>

// ── Sponza Showcase ──────────────────────────────────────────────────────────
//
// Crytek Sponza atrium (glTF, Khronos sample copy) lit by a single shadowed
// sun entering through the open roof, plus the studio IBL.
//
// The model is NOT shipped with the repository: its license (CRYENGINE
// Limited License Agreement) does not allow redistribution. See
// Resources/Models/README.md for how to obtain it.
//
// The importer already brings this file to real scale (the atrium is about
// 30 m wide), so the model is placed with an identity transform.
//
// Controls: RMB + WASD fly

namespace
{

    constexpr char  kModelPath[] = "./Resources/Models/Sponza/Sponza.gltf";
    constexpr float kModelScale  = 1.f;
    constexpr char  kEnvironment[] =
        "./Resources/Environments/studio_small_09_4k.hdr";

} // namespace

class MainApp final : public fra::AbstractApplication
{
  public:
    explicit MainApp(const fra::Ref<fra::ServiceProvider>& sp) :
        AbstractApplication(sp)
    {
        auto ws        = GetMainServiceProvider();
        mMeshPool      = sp->GetService<fra::MeshPool>();
        mLightService  = ws->GetService<fra::LightService>();
        mWindowOptions = ws->GetService<fra::WindowOptions>();
    }

    void StartUp() override
    {
        mCam.window     = mWindow;
        mCam.cameraPos  = { 0.f, 1.7f, -8.f };
        mCam.yaw        = 90.f;
        mCam.pitch      = -5.f;
        mCam.moveSpeed  = 5.f;
        mCam.blockMouse = [this] { return mOverlay.WantsCaptureMouse(); };
        mCam.BindInput(*mEventManager);

        if (mPlatform)
            mOverlay.Init(*mRenderer, *mWindow, GetMainServiceProvider());
        mOverlay.SetCullDumpExampleName("SponzaShowcase");

        mRenderer->ClearProjections();
        buildLights();
        buildModel();
    }

    void Update() override
    {
        if (mCapture.Tick(*mRenderer))
        {
            mWindow->Close();
            return;
        }
        mOverlay.MarkUpdateStart();
        mOverlay.BeginFrame();

        const float dt = mWindow->GetDeltaTime();
        mCam.Update(dt);

        mRenderer->BeginFrame();
        mCam.Apply(*mRenderer);
        mScene.Upload(*mRenderer);

        const float cpuMs = dt * 1000.f;
        mOverlay.Draw(*mRenderer, *mWindowOptions, cpuMs,
                      mOverlay.ElapsedUpdateMs(), mLightService.get());
        mOverlay.EndFrame(*mRenderer);
    }

  private:
    void buildModel()
    {
        const auto      parts = mMeshPool->CreateModelFromFile(kModelPath);
        const fra::Mat4 xf = fra::Scale(fra::Mat4(1.f), fra::Vec3(kModelScale));

        for (const auto& part : parts)
        {
            fra::Scene::Instance inst {};
            inst.transform = fra::SceneTransform::FromMatrix(xf);
            inst.mesh      = part.mesh;
            inst.material  = part.material;
            inst.flags     = fra::SceneInstanceFlags::CastShadows;
            inst.mobility  = fra::Mobility::Static;
            mScene.Add(inst);
        }

        std::cout << "Sponza: " << parts.size() << " submeshes\n";
    }

    void buildLights()
    {
        // Sun — steep angle through the atrium's open roof.
        auto sun = fra::MakeDirectionalLight(
            fra::Normalize(fra::Vec3(-0.35f, -1.f, 0.2f)),
            fra::Vec3(1.f, 0.95f, 0.85f),
            3.f);
        fra::SetFlag(sun.flags, fra::LightFlags::CastShadows, true);
        mLightService->AddLight(sun);
    }

    fra::Ref<fra::MeshPool>      mMeshPool;
    fra::Ref<fra::LightService>  mLightService;
    fra::Ref<fra::WindowOptions> mWindowOptions;

    fra::Scene                      mScene;
    FreyaExamples::FlyCam           mCam;
    FreyaExamples::DebugOverlay     mOverlay;
    FreyaExamples::GpuTimingCapture mCapture;
};

// ── Entry point ──────────────────────────────────────────────────────────────

int main(int, const char**)
{
    if (!std::filesystem::exists(kModelPath))
    {
        std::cerr << "Sponza model not found: " << kModelPath << "\n"
                  << "Run this example from its binary directory and see "
                     "Resources/Models/README.md to obtain the model.\n";
        return 1;
    }

    return fra::RunApp<MainApp>(
        [](fra::EngineOptionsBuilder& builder) {
            FreyaExamples::ConfigureFog(builder);
            FreyaExamples::ConfigureAutoExposure(builder);
            builder.SetTitle("Sponza Showcase | sun shadows | RMB+WASD")
                .SetWidth(1920)
                .SetHeight(1080)
                .SetVSync(false)
                .WithReverseZ()
                .SetIblIntensity(0.1f)
                .SetEnvironmentMapPath(kEnvironment)
                .SetShadowQuality(fra::ShadowQuality::High)
                .SetShadowMinVisibility(0.f)
                .SetUpscaler(fra::UpscalerKind::Fsr3)
                .SetFullscreen(false);
        },
        [](skr::LoggingExtension& l) {
            FreyaExamples::ConfigureLogging(l, "SponzaShowcase.log");
        });
}
