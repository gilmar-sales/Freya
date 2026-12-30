#include "../Support/GpuTestUpscaler.hpp"

#include <Freya/Advanced.hpp>
#include <Freya/Freya.hpp>

#include "Freya/Core/Vulkan/Device.hpp"
#include "Freya/Core/Vulkan/Instance.hpp"

#include <gtest/gtest.h>

namespace
{
    struct Observed
    {
        skr::WeakArc<fra::Instance>    instance;
        skr::WeakArc<fra::Device>      device;
        skr::WeakArc<fra::Renderer>    renderer;
        skr::WeakArc<fra::Renderer>    secondRenderer;
        skr::WeakArc<fra::TexturePool> textures;
        unsigned                       frames = 0;
    };

    Observed* gObserved = nullptr;

    class TeardownApp final : public fra::AbstractApplication
    {
      public:
        explicit TeardownApp(const skr::Arc<skr::ServiceProvider>& services) :
            AbstractApplication(services)
        {
        }

        void StartUp() override
        {
            const auto main     = GetMainServiceProvider();
            gObserved->instance = main->GetService<fra::Instance>();
            gObserved->device   = main->GetService<fra::Device>();
            gObserved->textures = main->GetService<fra::TexturePool>();
            gObserved->renderer = mRenderer;
            const auto window =
                CreateWindow([](fra::WindowOptionsBuilder& options) {
                    options.SetWidth(64).SetHeight(64).SetVSync(false);
                });
            gObserved->secondRenderer = GetRenderer(*window);
        }

        void Update() override
        {
            if (++gObserved->frames > 3)
            {
                mWindow->Close();
                return;
            }
            mRenderer->BeginFrame();
            mScene.Upload(*mRenderer);
            mRenderer->EndFrame();
        }

      private:
        fra::Scene mScene;
    };
} // namespace

TEST(ApplicationTeardown, DestroyingTheApplicationReleasesTheDevice)
{
    Observed observed;
    gObserved = &observed;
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
                                options.SetTitle("Freya teardown")
                                    .SetWidth(64)
                                    .SetHeight(64)
                                    .SetVSync(false);
                            });
                    })
                .Build<TeardownApp>();
        app->Run();
        EXPECT_FALSE(observed.device.expired());
    }
    catch (const std::exception& error)
    {
        FAIL() << error.what();
    }
    gObserved = nullptr;

    EXPECT_TRUE(observed.renderer.expired());
    EXPECT_TRUE(observed.secondRenderer.expired());
    EXPECT_TRUE(observed.textures.expired());
    EXPECT_TRUE(observed.device.expired());
    EXPECT_TRUE(observed.instance.expired());
}
