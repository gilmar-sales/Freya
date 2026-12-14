#include <Freya/Advanced.hpp>
#include <Freya/Freya.hpp>

#include "Freya/Core/Frame/RenderFrameContext.hpp"
#include "Freya/Core/Passes/AutoExposurePass.hpp"

#include <gtest/gtest.h>

#include <chrono>
#include <cmath>
#include <exception>
#include <string>

namespace
{
    using Clock = std::chrono::steady_clock;

    struct AutoExposureState
    {
        std::string error;
        /// Frames the probe ran for.
        unsigned framesProbed = 0;
        /// Frames where the auto exposure pass or its buffer was missing.
        unsigned framesWithoutPass = 0;
        /// Frames whose multiplier was NaN or infinite.
        unsigned nonFiniteFrames = 0;
        /// Latest multiplier the composite will read (lags a few frames).
        float lastFactor = 1.0f;
        /// Multipliers sampled by the runtime-toggle script.
        float offFactor   = -1.0f;
        float onFactor    = -1.0f;
        float finalFactor = -1.0f;
    };

    /// Reads the multiplier the composite will use, after AutoExposure.
    class AutoExposureProbeStage final : public fra::IFrameStage
    {
      public:
        explicit AutoExposureProbeStage(AutoExposureState& state) :
            mState(state)
        {
        }

        const char* Name() const override { return "AutoExposureProbe"; }

        void Execute(fra::StageContext& ctx) override
        {
            auto& frame = static_cast<fra::RenderFrameContext&>(ctx);
            ++mState.framesProbed;
            if (!frame.autoExposure || !*frame.autoExposure)
            {
                ++mState.framesWithoutPass;
                return;
            }

            // The buffer of this frame slot was last written by a frame the
            // CPU has already waited for, so it is safe to read here.
            auto buffer =
                (*frame.autoExposure)->GetExposureBuffer(frame.frameIndex);
            if (!buffer || !buffer->GetMapped())
            {
                ++mState.framesWithoutPass;
                return;
            }
            buffer->InvalidateForHostRead();
            const float factor =
                *static_cast<const float*>(buffer->GetMapped());
            if (!std::isfinite(factor))
                ++mState.nonFiniteFrames;
            else
                mState.lastFactor = factor;
        }

      private:
        AutoExposureState& mState;
    };

    /// Which script the app runs against the renderer.
    enum class Script
    {
        /// Starts on; stops once the multiplier reaches the clamp.
        StartOn,
        /// Starts off, turns on, converges, turns off again.
        RuntimeToggle
    };

    AutoExposureState* gAutoExposureState = nullptr;
    Script             gScript            = Script::StartOn;

    class AutoExposureApp final : public fra::AbstractApplication
    {
      public:
        explicit AutoExposureApp(
            const skr::Arc<skr::ServiceProvider>& services) :
            AbstractApplication(services)
        {
        }

        void StartUp() override
        {
            if (!fra::RendererAdvanced(*mRenderer)
                     .InsertFrameStage("AutoExposure",
                                       skr::MakeArc<AutoExposureProbeStage>(
                                           *gAutoExposureState)))
                gAutoExposureState->error = "Failed to insert probe stage";
            mStart = Clock::now();
        }

        void Update() override
        {
            auto&      state = *gAutoExposureState;
            const auto elapsed =
                std::chrono::duration<double>(Clock::now() - mStart).count();
            if (!state.error.empty() || state.framesProbed >= kMaxFrames ||
                elapsed > kMaxSeconds || Finished(state))
            {
                mWindow->Close();
                return;
            }

            mRenderer->BeginFrame();
            mScene.Upload(*mRenderer);
            mRenderer->EndFrame();
        }

      private:
        /// The probe reads results a few frames behind the GPU, so every
        /// phase waits well past frameCount frames before it reads.
        bool Finished(AutoExposureState& state)
        {
            if (gScript == Script::StartOn)
                return state.framesProbed >= 240 && state.lastFactor >= 15.9f;

            switch (mPhase)
            {
                case 0: // off: the multiplier must stay neutral
                    if (state.framesProbed >= 30)
                    {
                        state.offFactor = state.lastFactor;
                        mRenderer->SetAutoExposure(true);
                        mPhaseStart = state.framesProbed;
                        mPhase      = 1;
                    }
                    return false;
                case 1: // on: converge to the clamp
                    if (state.framesProbed >= mPhaseStart + 60 &&
                        state.lastFactor >= 15.9f)
                    {
                        state.onFactor = state.lastFactor;
                        mRenderer->SetAutoExposure(false);
                        mPhaseStart = state.framesProbed;
                        mPhase      = 2;
                    }
                    return false;
                case 2: // off again: neutral once the slots are rewritten
                    if (state.framesProbed >= mPhaseStart + 60)
                    {
                        state.finalFactor = state.lastFactor;
                        return true;
                    }
                    return false;
                default:
                    return true;
            }
        }

        static constexpr unsigned kMaxFrames  = 100000;
        static constexpr double   kMaxSeconds = 20.0;

        fra::Scene        mScene;
        Clock::time_point mStart {};
        unsigned          mPhase      = 0;
        unsigned          mPhaseStart = 0;
    };

    void RunAutoExposure(AutoExposureState& state, const bool startOn,
                         const Script script)
    {
        gAutoExposureState = &state;
        gScript            = script;
        try
        {
            const auto app =
                skr::ApplicationBuilder()
                    .WithExtension<fra::FreyaExtension>(
                        [startOn](fra::FreyaExtension freya) {
                            freya.WithOptions(
                                [startOn](fra::EngineOptionsBuilder& options) {
                                    options.SetShaderRoot(FREYA_SHADER_ROOT);
                                    options.SetTitle("Freya auto exposure")
                                        .SetWidth(256)
                                        .SetHeight(256)
                                        .SetVSync(false)
                                        .SetAutoExposure(startOn)
                                        .SetAutoExposureRange(-8.0f, 4.0f)
                                        .SetAutoExposureSpeeds(4.0f, 2.0f)
                                        .SetAutoExposureCompensation(0.0f);
                                });
                        })
                    .Build<AutoExposureApp>();
            app->Run();
        }
        catch (const std::exception& error)
        {
            state.error = error.what();
        }
        gAutoExposureState = nullptr;
    }
} // namespace

// The renderer's scene has no lit geometry: its luminance falls in the
// darkest histogram bin. The metered average is then far below middle grey,
// so the target asks for more than the +4 EV clamp (range -8..4). The
// multiplier must climb to exactly 2^4 = 16 and stay finite on the way.
TEST(AutoExposure, DarkSceneAdaptsToTheUpperEvClamp)
{
    AutoExposureState state;
    RunAutoExposure(state, true, Script::StartOn);
    EXPECT_TRUE(state.error.empty()) << state.error;
    EXPECT_GT(state.framesProbed, 0u);
    EXPECT_EQ(state.framesWithoutPass, 0u);
    EXPECT_EQ(state.nonFiniteFrames, 0u);
    EXPECT_NEAR(state.lastFactor, std::exp2(4.0f), 0.2f);
}

// Renderer::SetAutoExposure switches the feature at runtime. Off keeps the
// composite multiplier at exactly 1.0; on adapts to the clamp; off again
// returns to exactly 1.0 (the state is reset, so re-enabling starts neutral).
TEST(AutoExposure, RuntimeToggleAdaptsAndReturnsToNeutral)
{
    AutoExposureState state;
    RunAutoExposure(state, false, Script::RuntimeToggle);
    EXPECT_TRUE(state.error.empty()) << state.error;
    EXPECT_EQ(state.framesWithoutPass, 0u);
    EXPECT_EQ(state.nonFiniteFrames, 0u);
    EXPECT_FLOAT_EQ(state.offFactor, 1.0f);
    EXPECT_NEAR(state.onFactor, std::exp2(4.0f), 0.2f);
    EXPECT_FLOAT_EQ(state.finalFactor, 1.0f);
}
