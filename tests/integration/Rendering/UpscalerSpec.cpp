#include <Freya/Advanced.hpp>
#include <Freya/Freya.hpp>

#include "Freya/Core/Frame/RenderFrameContext.hpp"
#include "Freya/Core/Upscale/Fsr3Upscaler.hpp"

#include <SDL3/SDL.h>
#include <gtest/gtest.h>

#include <array>
#include <cstdlib>
#include <string>

namespace
{
    struct UpscalerState
    {
        std::string error;
        /// Frames the probe saw with an FSR backend in place.
        unsigned framesProbed = 0;
        /// Frames whose backend had no SDK context (create failed).
        unsigned framesWithoutContext = 0;
        /// Frames whose output image for this frame index was missing.
        unsigned framesWithoutOutput = 0;
        /// Frames whose output image had a format other than RGBA16F.
        unsigned wrongOutputFormat = 0;
        /// Frames whose backend was not Fsr3 (should never happen).
        unsigned wrongKind = 0;
        /// Frames whose ffxDispatch returned something other than OK.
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
            auto* fsr = dynamic_cast<fra::Fsr3Upscaler*>(&**frame.upscaler);
            if (!fsr)
                return;
            ++mState.framesProbed;
            if (fsr->Kind() != fra::UpscalerKind::Fsr3)
                ++mState.wrongKind;
            if (!fsr->IsAvailable())
            {
                ++mState.framesWithoutContext;
                return;
            }
            auto output = fsr->GetOutputImage(frame.frameIndex);
            if (!output)
            {
                ++mState.framesWithoutOutput;
                return;
            }
            if (output->GetFormat() != vk::Format::eR16G16B16A16Sfloat)
                ++mState.wrongOutputFormat;
            if (fsr->LastDispatchResult() != 0)
                ++mState.dispatchFailures;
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
} // namespace

// Covers the FSR start-up path end to end: the runtime DLL loads, the SDK
// context is created on every size, every frame gets an output image of the
// expected format, and the backend survives three resizes.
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
    gUpscalerState = &state;
    try
    {
        const auto app =
            skr::ApplicationBuilder()
                .WithExtension<fra::FreyaExtension>(
                    [](fra::FreyaExtension freya) {
                        freya.WithOptions(
                            [](fra::FreyaOptionsBuilder& options) {
                                options.SetTitle("Freya FSR 3 smoke")
                                    .SetWidth(256)
                                    .SetHeight(256)
                                    .SetVSync(false)
                                    .SetShaderRoot(FREYA_SHADER_ROOT)
                                    .SetUpscaler(fra::UpscalerKind::Fsr3);
                            });
                    })
                .Build<UpscalerApp>();
        app->Run();
    }
    catch (const std::exception& error)
    {
        FAIL() << error.what();
    }
    EXPECT_TRUE(state.error.empty()) << state.error;
    EXPECT_GT(state.framesProbed, 0u);
    EXPECT_EQ(state.wrongKind, 0u);
    EXPECT_EQ(state.framesWithoutContext, 0u);
    EXPECT_EQ(state.framesWithoutOutput, 0u);
    EXPECT_EQ(state.wrongOutputFormat, 0u);
    EXPECT_EQ(state.dispatchFailures, 0u);
    EXPECT_EQ(state.resizes, 3u);
    gUpscalerState = nullptr;
}
