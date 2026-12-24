#include <Freya/Freya.hpp>

#include <SDL3/SDL.h>
#include <gtest/gtest.h>

#include <exception>
#include <string>
#include <vector>

namespace
{
    struct PlatformState
    {
        std::string error;
        bool        ran = false;
    };

    PlatformState* gState = nullptr;

    class PlatformApp final : public fra::AbstractApplication
    {
      public:
        explicit PlatformApp(const skr::Arc<skr::ServiceProvider>& services) :
            AbstractApplication(services)
        {
        }

        void StartUp() override
        {
            GetApplicationEvents()->Subscribe<fra::WindowCloseRequestedEvent>(
                [this](const fra::WindowCloseRequestedEvent& event) {
                    if (++mRequests == 1)
                        event.Cancel();
                });
            GetApplicationEvents()->Subscribe<fra::DropFileEvent>(
                [this](const fra::DropFileEvent& event) {
                    mDropped.push_back(event.path);
                });
        }

        void Update() override
        {
            switch (mFrame++)
            {
                case 0:
                    CheckWindow();
                    PushDrop();
                    PushClose();
                    break;
                case 3:
                    EXPECT_EQ(mRequests, 1);
                    EXPECT_TRUE(mWindow->IsRunning()) << "cancel was ignored";
                    EXPECT_EQ(mDropped,
                              std::vector<std::string> { "/tmp/a.glb" });
                    gState->ran = true;
                    PushClose();
                    break;
                case 10:
                    ADD_FAILURE() << "the second close request did nothing";
                    mWindow->Close();
                    break;
            }
        }

      private:
        void CheckWindow()
        {
            EXPECT_TRUE(mWindow->IsHidden());
            EXPECT_GT(mWindow->GetPixelDensity(), 0.f);
            EXPECT_NE(mWindow->GetDisplay().id, 0u);
            EXPECT_FALSE(fra::Platform::GetDisplays().empty());
            EXPECT_FALSE(fra::Platform::VideoDriver().empty());

            mWindow->SetTitle("Renamed");
            EXPECT_STREQ(SDL_GetWindowTitle(
                             static_cast<SDL_Window*>(mWindow->NativeWindow())),
                         "Renamed");

            mWindow->SetSize({ 200, 150 });
            mWindow->Sync();
            EXPECT_EQ(mWindow->GetSize().width, 200);
            EXPECT_EQ(mWindow->GetSize().height, 150);

            mWindow->SetHitTest([](std::int32_t, std::int32_t) {
                return fra::HitTestResult::Draggable;
            });
            mWindow->SetHitTest({});
        }

        void PushDrop() const
        {
            SDL_Event event {};
            event.type          = SDL_EVENT_DROP_FILE;
            event.drop.windowID = mWindow->GetId();
            event.drop.data     = "/tmp/a.glb";
            SDL_PushEvent(&event);
        }

        void PushClose() const
        {
            SDL_Event event {};
            event.type            = SDL_EVENT_WINDOW_CLOSE_REQUESTED;
            event.window.windowID = mWindow->GetId();
            SDL_PushEvent(&event);
        }

        int                      mFrame    = 0;
        int                      mRequests = 0;
        std::vector<std::string> mDropped;
    };
} // namespace

TEST(PlatformWindow, StateEventsAndCancellableClose)
{
    PlatformState state;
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
                                options.SetTitle("Freya platform")
                                    .SetWidth(128)
                                    .SetHeight(128)
                                    .SetVSync(false)
                                    .SetHidden(true);
                            });
                    })
                .Build<PlatformApp>();
        app->Run();
    }
    catch (const std::exception& error)
    {
        state.error = error.what();
    }
    gState = nullptr;

    EXPECT_TRUE(state.error.empty()) << state.error;
    EXPECT_TRUE(state.ran);
}
