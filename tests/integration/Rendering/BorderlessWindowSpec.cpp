#include <Freya/Freya.hpp>

#include <SDL3/SDL.h>
#include <gtest/gtest.h>

#include <exception>
#include <string>

namespace
{
    struct BorderlessState
    {
        std::string error;
        bool        createdBorderless  = false;
        bool        sdlBorderlessStart = false;
        bool        toggledOff         = false;
        bool        sdlBorderedAfter   = false;
    };

    BorderlessState* gState = nullptr;

    bool SdlBorderless(const fra::Window& window)
    {
        return (SDL_GetWindowFlags(
                    static_cast<SDL_Window*>(window.NativeWindow())) &
                SDL_WINDOW_BORDERLESS) != 0;
    }

    class BorderlessApp final : public fra::AbstractApplication
    {
      public:
        explicit BorderlessApp(const skr::Arc<skr::ServiceProvider>& services) :
            AbstractApplication(services)
        {
        }

        void StartUp() override
        {
            auto& state              = *gState;
            state.createdBorderless  = mWindow->IsBorderless();
            state.sdlBorderlessStart = SdlBorderless(*mWindow);
            // Runtime toggle used when a splash screen hands over to the main
            // window.
            mWindow->SetBorderless(false);
            state.toggledOff       = !mWindow->IsBorderless();
            state.sdlBorderedAfter = !SdlBorderless(*mWindow);
        }

        void Update() override { mWindow->Close(); }
    };
} // namespace

TEST(BorderlessWindow, OpensBorderlessAndTogglesAtRuntime)
{
    BorderlessState state;
    gState = &state;
    try
    {
        const auto app =
            skr::ApplicationBuilder()
                .WithExtension<fra::FreyaExtension>(
                    [](fra::FreyaExtension freya) {
                        freya.WithOptions(
                            [](fra::EngineOptionsBuilder& options) {
                                options.SetShaderRoot(FREYA_SHADER_ROOT);
                                options.SetTitle("Freya borderless")
                                    .SetWidth(128)
                                    .SetHeight(128)
                                    .SetVSync(false)
                                    .SetBorderless(true);
                            });
                    })
                .Build<BorderlessApp>();
        app->Run();
    }
    catch (const std::exception& error)
    {
        state.error = error.what();
    }
    gState = nullptr;

    EXPECT_TRUE(state.error.empty()) << state.error;
    EXPECT_TRUE(state.createdBorderless);
    EXPECT_TRUE(state.sdlBorderlessStart);
    EXPECT_TRUE(state.toggledOff);
    EXPECT_TRUE(state.sdlBorderedAfter);
}
