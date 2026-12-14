#include "../Support/GpuTestUpscaler.hpp"

#include <Freya/Advanced.hpp>
#include <Freya/Freya.hpp>

#include "Freya/Core/Frame/RenderFrameContext.hpp"
#include "Freya/Core/Vulkan/Device.hpp"
#include "Freya/Core/Vulkan/SwapChain.hpp"

#include <SDL3/SDL.h>
#include <gtest/gtest.h>

#include <array>
#include <string>
#include <vector>

namespace
{
    struct ResizeState
    {
        // Model previews can keep these alive after Renderer replaces them.
        std::vector<skr::Arc<fra::SwapChain>> retained;
        std::string                           error;
        unsigned                              replacements = 0;
    };

    class RetainSwapChainStage final : public fra::IFrameStage
    {
      public:
        explicit RetainSwapChainStage(ResizeState& state) : mState(state) {}
        const char* Name() const override { return "RetainSwapChain"; }
        void        Execute(fra::StageContext& ctx) override
        {
            auto& frame = static_cast<fra::RenderFrameContext&>(ctx);
            if (mState.retained.empty() ||
                mState.retained.back() != frame.swapChain)
                mState.retained.push_back(frame.swapChain);
        }

      private:
        ResizeState& mState;
    };

    ResizeState* gResizeState = nullptr;

    class ResizeApp final : public fra::AbstractApplication
    {
      public:
        explicit ResizeApp(const skr::Arc<skr::ServiceProvider>& services) :
            AbstractApplication(services)
        {
        }

        void StartUp() override
        {
            if (!fra::RendererAdvanced(*mRenderer)
                     .InsertFrameStage(
                         "GpuAnim",
                         skr::MakeArc<RetainSwapChainStage>(*gResizeState)))
                gResizeState->error = "Failed to insert retention stage";
        }

        void Update() override
        {
            auto& state = *gResizeState;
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
            }

            const auto previous =
                state.retained.empty() ? nullptr : state.retained.back();

            mRenderer->BeginFrame();
            mScene.Upload(*mRenderer);
            mRenderer->EndFrame();

            // A replacement must retire the previous native swapchain even
            // while its Arc is retained, i.e. be created with it as
            // oldSwapchain. (Acquiring from the retired chain to probe this
            // is invalid usage — VUID-vkAcquireNextImageKHR-swapchain-01285
            // — and drivers may return VK_SUCCESS.)
            if (mFrame > 0)
            {
                const auto current = state.retained.back();
                if (!previous || current == previous)
                    state.error = "Swapchain was not replaced on resize";
                else if (current->GetRetiredPredecessor() != previous->Get())
                    state.error = "Previous swapchain was not retired";
                else
                    ++state.replacements;
            }
            ++mFrame;
        }

      private:
        static constexpr std::array<std::array<int, 2>, 5> kSizes {
            { { 64, 64 }, { 128, 96 }, { 80, 60 }, { 160, 100 }, { 96, 72 } }
        };
        fra::Scene mScene;
        unsigned   mFrame = 0;
    };
} // namespace

TEST(SwapChainResize, RetiresPreviousChainWhileReferencesRemainAlive)
{
    ResizeState state;
    gResizeState = &state;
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
                                options.SetTitle("Freya resize regression")
                                    .SetWidth(64)
                                    .SetHeight(64)
                                    .SetVSync(false);
                            });
                    })
                .Build<ResizeApp>();
        app->Run();
    }
    catch (const std::exception& error)
    {
        FAIL() << error.what();
    }
    EXPECT_TRUE(state.error.empty()) << state.error;
    EXPECT_EQ(state.replacements, 4u);
    EXPECT_GE(state.retained.size(), 5u);
    // Destroy retained resources while the test's state is still valid.
    state.retained.clear();
    gResizeState = nullptr;
}
