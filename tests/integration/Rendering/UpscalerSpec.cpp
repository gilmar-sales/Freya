#include <Freya/Advanced.hpp>
#include <Freya/Freya.hpp>

#include "Freya/Core/Frame/RenderFrameContext.hpp"
#if defined(_WIN32)
    #include "Freya/Core/Upscale/Fsr3Upscaler.hpp"
#endif
#include "Freya/Core/Upscale/UpscalerFactory.hpp"

#include <SDL3/SDL.h>
#include <gtest/gtest.h>

#include <array>
#include <cstdlib>
#include <exception>
#include <string>

namespace
{
    struct UpscalerState
    {
        std::string error;
        /// Backend the probe expects in the frame context.
        fra::UpscalerKind expected = fra::UpscalerKind::Fsr3;
        /// Frames the probe saw with a backend in place.
        unsigned framesProbed = 0;
        /// Frames whose backend had no SDK context (create failed). FSR only.
        unsigned framesWithoutContext = 0;
        /// Frames whose output image for this frame index was missing.
        unsigned framesWithoutOutput = 0;
        /// Frames whose output image had a format other than RGBA16F.
        unsigned wrongOutputFormat = 0;
        /// Frames whose backend was not the expected kind (should never
        /// happen).
        unsigned wrongKind = 0;
        /// Frames whose ffxDispatch returned something other than OK. FSR only.
        unsigned dispatchFailures = 0;
        unsigned resizes          = 0;
    };

    /// Reads the renderer's upscaler after the Upscale stage of each frame.
    class UpscalerProbeStage final : public fra::IFrameStage
    {
      public:
        explicit UpscalerProbeStage(UpscalerState& state) : mState(state) {}

        const char* Name() const override { return "UpscalerProbe"; }

        void Execute(fra::StageContext& ctx) override
        {
            auto& frame = static_cast<fra::RenderFrameContext&>(ctx);
            if (!frame.upscaler || !*frame.upscaler)
                return;
            auto& upscaler = **frame.upscaler;
            ++mState.framesProbed;
            if (upscaler.Kind() != mState.expected)
                ++mState.wrongKind;

            // Backend-specific health checks, where the backend has them.
#if defined(_WIN32)
            if (auto* fsr = dynamic_cast<fra::Fsr3Upscaler*>(&upscaler))
            {
                if (!fsr->IsAvailable())
                {
                    ++mState.framesWithoutContext;
                    return;
                }
                if (fsr->LastDispatchResult() != 0)
                    ++mState.dispatchFailures;
            }
#endif

            // A backend whose context failed to create has no output images.
            auto output = upscaler.GetOutputImage(frame.frameIndex);
            if (!output)
            {
                ++mState.framesWithoutOutput;
                return;
            }
            if (output->GetFormat() != vk::Format::eR16G16B16A16Sfloat)
                ++mState.wrongOutputFormat;
        }

      private:
        UpscalerState& mState;
    };

    UpscalerState* gUpscalerState = nullptr;

    class UpscalerApp final : public fra::AbstractApplication
    {
      public:
        explicit UpscalerApp(const skr::Arc<skr::ServiceProvider>& services) :
            AbstractApplication(services)
        {
        }

        void StartUp() override
        {
            if (!fra::RendererAdvanced(*mRenderer)
                     .InsertFrameStage(
                         "Upscale",
                         skr::MakeArc<UpscalerProbeStage>(*gUpscalerState)))
                gUpscalerState->error = "Failed to insert probe stage";
        }

        void Update() override
        {
            auto& state = *gUpscalerState;
            if (!state.error.empty() || mFrame == kSizes.size())
            {
                mWindow->Close();
                return;
            }

            if (mFrame > 0)
            {
                const auto [width, height] = kSizes[mFrame];
                if (!SDL_SetWindowSize(
                        static_cast<SDL_Window*>(mWindow->NativeWindow()),
                        width, height))
                {
                    state.error = SDL_GetError();
                    mWindow->Close();
                    return;
                }
                mWindow->Resize(width, height);
                mRenderer->RebuildSwapChain();
                ++state.resizes;
            }

            mRenderer->BeginFrame();
            mScene.Upload(*mRenderer);
            mRenderer->EndFrame();
            ++mFrame;
        }

      private:
        static constexpr std::array<std::array<int, 2>, 4> kSizes {
            { { 256, 256 }, { 320, 200 }, { 240, 240 }, { 288, 216 } }
        };
        fra::Scene mScene;
        unsigned   mFrame = 0;
    };

    /// Runs the renderer through the resize sequence with the given backend.
    /// Errors are stored in state.error for the caller to assert on.
    void RunUpscalerSmoke(UpscalerState& state, const fra::UpscalerKind kind,
                          const char* title)
    {
        state.expected = kind;
        gUpscalerState = &state;
        try
        {
            const auto app =
                skr::ApplicationBuilder()
                    .WithExtension<fra::FreyaExtension>(
                        [kind, title](fra::FreyaExtension freya) {
                            freya.WithOptions(
                                [kind,
                                 title](fra::EngineOptionsBuilder& options) {
                                    options.SetShaderRoot(FREYA_SHADER_ROOT);
                                    options.SetTitle(title)
                                        .SetWidth(256)
                                        .SetHeight(256)
                                        .SetVSync(false)
                                        .SetUpscaler(kind);
                                });
                        })
                    .Build<UpscalerApp>();
            app->Run();
        }
        catch (const std::exception& error)
        {
            state.error = error.what();
        }
        gUpscalerState = nullptr;
    }

    class DegenerateViewportApp final : public fra::AbstractApplication
    {
      public:
        explicit DegenerateViewportApp(
            const skr::Arc<skr::ServiceProvider>& services) :
            AbstractApplication(services)
        {
        }

        void Update() override
        {
            // Sizes an editor viewport can pass through while docking.
            constexpr std::array<std::array<std::uint32_t, 2>, 4> sizes {
                { { 32, 1 }, { 1, 32 }, { 1, 1 }, { 320, 200 } }
            };
            if (mFrame == sizes.size())
            {
                mWindow->Close();
                return;
            }
            const auto [width, height] = sizes[mFrame++];
            mRenderer->BeginFrame();
            EXPECT_TRUE(fra::RendererAdvanced(*mRenderer)
                            .SetViewportTarget(width, height));
            mScene.Upload(*mRenderer);
            mRenderer->EndFrame();
        }

      private:
        fra::Scene mScene;
        unsigned   mFrame = 0;
    };
} // namespace

// Covers the FSR start-up path end to end: the runtime DLL loads, the SDK
// context is created on every size, every frame gets an output image of the
// expected format, and the backend survives three resizes.
#if defined(_WIN32)
TEST(Upscaler, Fsr3InitializesContextAndOutputs)
{
    // Experimental: ffxCreateContext crashes inside amd_fidelityfx_vk.dll on
    // the current device setup (see docs/upscaling notes). Opt in explicitly.
    if (!std::getenv("FREYA_FSR3_SMOKE"))
        GTEST_SKIP() << "set FREYA_FSR3_SMOKE=1 to run the experimental FSR 3 "
                        "smoke test";
    if (!fra::Fsr3Upscaler::IsRuntimeAvailable())
        GTEST_SKIP() << "amd_fidelityfx_vk.dll not found next to the test";

    UpscalerState state;
    RunUpscalerSmoke(state, fra::UpscalerKind::Fsr3, "Freya FSR 3 smoke");
    EXPECT_TRUE(state.error.empty()) << state.error;
    EXPECT_GT(state.framesProbed, 0u);
    EXPECT_EQ(state.wrongKind, 0u);
    EXPECT_EQ(state.framesWithoutContext, 0u);
    EXPECT_EQ(state.framesWithoutOutput, 0u);
    EXPECT_EQ(state.wrongOutputFormat, 0u);
    EXPECT_EQ(state.dispatchFailures, 0u);
    EXPECT_EQ(state.resizes, 3u);
}

// Same start-up check for XeSS. Needs libxess.dll next to the test executable
// and Freya configured with FREYA_XESS_SDK_DIR (the SDK stays outside the
// repo).
TEST(Upscaler, XessInitializesContextAndOutputs)
{
    if (!std::getenv("FREYA_XESS_SMOKE"))
        GTEST_SKIP() << "set FREYA_XESS_SMOKE=1 to run the XeSS smoke test";
    if (!fra::UpscalerAvailable(fra::UpscalerKind::Xess))
        GTEST_SKIP() << "libxess.dll not found next to the test, or Freya was "
                        "built without FREYA_XESS_SDK_DIR";

    UpscalerState state;
    RunUpscalerSmoke(state, fra::UpscalerKind::Xess, "Freya XeSS smoke");
    EXPECT_TRUE(state.error.empty()) << state.error;
    EXPECT_GT(state.framesProbed, 0u);
    EXPECT_EQ(state.wrongKind, 0u);
    EXPECT_EQ(state.framesWithoutOutput, 0u);
    EXPECT_EQ(state.wrongOutputFormat, 0u);
    EXPECT_EQ(state.resizes, 3u);
}
#endif // _WIN32

#if defined(_WIN32)
TEST(Upscaler, Fsr3SurvivesDegenerateViewportSizes)
{
    if (!std::getenv("FREYA_FSR3_SMOKE"))
        GTEST_SKIP() << "set FREYA_FSR3_SMOKE=1 to run the experimental FSR 3 "
                        "smoke test";
    if (!fra::Fsr3Upscaler::IsRuntimeAvailable())
        GTEST_SKIP() << "amd_fidelityfx_vk.dll not found next to the test";

    const auto app =
        skr::ApplicationBuilder()
            .WithExtension<fra::FreyaExtension>(
                [](fra::FreyaExtension freya) {
                    freya.WithOptions([](fra::EngineOptionsBuilder& options) {
                        options.SetShaderRoot(FREYA_SHADER_ROOT);
                        options.SetTitle("Freya degenerate viewport")
                            .SetWidth(256)
                            .SetHeight(256)
                            .SetVSync(false)
                            .SetUpscaler(fra::UpscalerKind::Fsr3);
                    });
                })
            .Build<DegenerateViewportApp>();
    app->Run();
}
#endif
