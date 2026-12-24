#include "../Support/GpuTestUpscaler.hpp"

#include <Freya/Advanced.hpp>
#include <Freya/Freya.hpp>

#include <SDL3/SDL.h>

#include <gtest/gtest.h>

#include <cstdint>
#include <exception>
#include <functional>
#include <string>
#include <vector>

// Secondary windows: the GPU anim cache they share with the main window, the
// events they publish, and their lifetime inside the frame loop.

namespace
{
    constexpr std::uint32_t kNone        = 0xffffffffu;
    constexpr std::uint32_t kClipHeaders = 4;

    fra::BakedClip MakeClip(const float x)
    {
        fra::BakedClip clip;
        clip.duration   = 1.f;
        clip.frameDt    = 0.5f;
        clip.jointCount = 1;
        clip.frameCount = 2;
        clip.joints.assign(2, fra::JointTRS {});
        for (auto& joint : clip.joints)
            joint.translation = { x, 0.f, 0.f };
        return clip;
    }

    std::uint64_t Key(const std::uint32_t n)
    {
        return fra::GpuClipKey("clip" + std::to_string(n));
    }

    fra::GpuSkeletonPack OneJointSkeleton()
    {
        fra::GpuSkeletonPack sk;
        sk.jointCount  = 1;
        sk.parents     = { -1 };
        sk.inverseBind = { fra::Mat4(1.f) };
        return sk;
    }

    std::vector<fra::GpuAnimInstance> InstancesFor(fra::GpuAnimationSystem& gpu,
                                                   const std::uint32_t clips)
    {
        std::vector<fra::GpuAnimInstance> out;
        for (std::uint32_t k = 1; k <= clips; ++k)
        {
            fra::GpuAnimInstance inst;
            inst.boneOffset = k - 1;
            inst.jointCount = 1;
            inst.clipA      = gpu.FindClipSlot(Key(k));
            inst.wA         = 1.f;
            out.push_back(inst);
        }
        return out;
    }

    fra::GpuAnimDebugSnapshot Snapshot(fra::GpuAnimationSystem& gpu)
    {
        fra::GpuAnimDebugSnapshot snap;
        gpu.CaptureDebugSnapshot(snap);
        return snap;
    }

    /// Runs one scripted step per frame of the main window.
    class ScriptedApp final : public fra::AbstractApplication
    {
      public:
        using Script = std::function<bool(ScriptedApp&, int frame)>;

        inline static Script script;
        inline static int    secondaryUpdates = 0;
        inline static std::function<void(ScriptedApp&, const fra::Window&)>
            onSecondary;

        explicit ScriptedApp(const skr::Arc<skr::ServiceProvider>& services) :
            AbstractApplication(services)
        {
        }

        void Update() override
        {
            if (!script(*this, mFrame++))
                mWindow->Close();
        }

        // Deliberately draws nothing: it must not stall the main window.
        void UpdateSecondaryWindow(const skr::Arc<fra::Window>& window) override
        {
            ++secondaryUpdates;
            if (onSecondary)
                onSecondary(*this, *window);
        }

        fra::Renderer& RendererOf(const fra::Window& window)
        {
            return *GetRenderer(window);
        }

        fra::Window& Main() { return *mWindow; }

        skr::Arc<fra::Window> OpenSecondary(const std::uint32_t clips = 0)
        {
            return CreateWindow([clips](fra::WindowOptionsBuilder& o) {
                o.SetTitle("Secondary").SetWidth(64).SetHeight(64);
                if (clips != 0)
                    o.SetGpuAnimClipCapacity(clips);
            });
        }

        fra::GpuAnimationSystem& Anim(const fra::Window& window)
        {
            return fra::Advanced(*GetRenderer(window)).GpuAnimation();
        }

        skr::Arc<fra::EventManager> Events(const fra::Window& window)
        {
            return GetWindowServices(window)->GetService<fra::EventManager>();
        }

        void Draw(const fra::Window& window)
        {
            const auto renderer = GetRenderer(window);
            renderer->BeginFrame();
            renderer->EndFrame();
        }

      private:
        int mFrame = 0;
    };

    /// @return false when Vulkan is unavailable.
    bool RunScript(ScriptedApp::Script script, std::string& error)
    {
        ScriptedApp::script           = std::move(script);
        ScriptedApp::secondaryUpdates = 0;
        try
        {
            skr::ApplicationBuilder()
                .WithExtension<fra::FreyaExtension>(
                    [](fra::FreyaExtension freya) {
                        freya.WithOptions([](fra::EngineOptionsBuilder& o) {
                            o.SetShaderRoot(FREYA_SHADER_ROOT);
                            FreyaGpuTests::ApplyTestUpscaler(o);
                            o.SetTitle("SharedWindows")
                                .SetWidth(64)
                                .SetHeight(64)
                                .SetVSync(false)
                                .SetGpuAnimClipCapacity(kClipHeaders);
                        });
                    })
                .Build<ScriptedApp>()
                ->Run();
        }
        catch (const std::exception& e)
        {
            error = e.what();
            return false;
        }
        ScriptedApp::script      = {};
        ScriptedApp::onSecondary = {};
        return true;
    }

#define RUN_APP(script)                                                        \
    do                                                                         \
    {                                                                          \
        std::string error;                                                     \
        if (!RunScript(script, error))                                         \
            GTEST_SKIP() << "Vulkan/Freya init failed: " << error;             \
    } while (false)

    void PushKey(const fra::Window& window)
    {
        SDL_Event event {};
        event.type         = SDL_EVENT_KEY_DOWN;
        event.key.windowID = window.GetId();
        event.key.scancode = SDL_SCANCODE_A;
        SDL_PushEvent(&event);
    }
} // namespace

TEST(SharedWindows, OneClipUploadIsResidentInBothRenderers)
{
    bool ran = false;
    RUN_APP([&](ScriptedApp& app, int) {
        const auto second = app.OpenSecondary();
        auto&      a      = app.Anim(app.Main());
        auto&      b      = app.Anim(*second);
        a.SetEnabled(true);
        b.SetEnabled(true);

        a.UploadSkeleton(OneJointSkeleton());
        const auto slot = a.EnsureClipResident(Key(1), MakeClip(7.f));
        EXPECT_NE(slot, kNone);
        EXPECT_EQ(b.FindClipSlot(Key(1)), slot);
        EXPECT_EQ(b.EnsureClipResident(Key(1), MakeClip(7.f)), slot);
        EXPECT_EQ(a.GetResidentClipCount(), 1u);
        EXPECT_EQ(b.GetResidentClipCount(), 1u);
        EXPECT_EQ(b.GetResidentSkeletonCount(), 1u);

        const auto snap = Snapshot(b);
        EXPECT_EQ(snap.cache.misses, 1u) << "exactly one upload";
        EXPECT_GE(snap.cache.hits, 1u);

        // The second window's own compute pass reads the shared samples.
        fra::GpuAnimInstance inst;
        inst.jointCount = 1;
        inst.clipA      = slot;
        inst.wA         = 1.f;
        std::vector<fra::Mat4> pose(1);
        EXPECT_TRUE(b.DispatchImmediate(std::span(&inst, 1), 0));
        EXPECT_TRUE(b.ReadbackBones(0, 0, std::span<fra::Mat4>(pose)));
        EXPECT_NEAR(pose[0][3].x, 7.f, 1e-3f);
        ran = true;
        return false;
    });
    EXPECT_TRUE(ran);
}

TEST(SharedWindows, DifferentAnimSettingsGetTheirOwnCache)
{
    bool ran = false;
    RUN_APP([&](ScriptedApp& app, int) {
        const auto second = app.OpenSecondary(8);
        auto&      a      = app.Anim(app.Main());
        auto&      b      = app.Anim(*second);
        EXPECT_NE(a.EnsureClipResident(Key(1), MakeClip(1.f)), kNone);
        EXPECT_EQ(b.FindClipSlot(Key(1)), kNone);
        EXPECT_EQ(b.GetClipCapacity(), 8u);
        EXPECT_EQ(a.GetClipCapacity(), kClipHeaders);
        ran = true;
        return false;
    });
    EXPECT_TRUE(ran);
}

TEST(SharedWindows, ClosingAWindowReleasesItsClipLeases)
{
    skr::Arc<fra::Window>       second;
    skr::WeakArc<fra::Renderer> renderer;
    bool                        ran = false;
    RUN_APP([&](ScriptedApp& app, const int frame) {
        auto& a = app.Anim(app.Main());
        if (frame == 0)
        {
            second   = app.OpenSecondary();
            renderer = app.GetRenderer(*second);
            auto& b  = app.Anim(*second);
            for (std::uint32_t k = 1; k <= kClipHeaders; ++k)
                EXPECT_NE(a.EnsureClipResident(Key(k), MakeClip(float(k))),
                          kNone);
            b.UploadInstances(InstancesFor(b, kClipHeaders));
            EXPECT_EQ(a.EnsureClipResident(Key(5), MakeClip(5.f)), kNone)
                << "the other window's instances lease every clip";
            second->Close();
            return true;
        }
        if (frame == 1)
            return true; // the closed window is released after this Update

        EXPECT_TRUE(app.SecondaryWindows().empty());
        EXPECT_TRUE(renderer.expired()) << "the closed window leaked";
        EXPECT_NE(a.EnsureClipResident(Key(5), MakeClip(5.f)), kNone);
        app.Draw(app.Main());
        ran = true;
        return false;
    });
    EXPECT_TRUE(ran);
}

TEST(SharedWindows, HeldRendererOutlivesItsClosedWindow)
{
    skr::Arc<fra::Renderer>     held;
    skr::WeakArc<fra::Renderer> watch;
    bool                        ran = false;
    RUN_APP([&](ScriptedApp& app, const int frame) {
        if (frame == 0)
        {
            const auto second = app.OpenSecondary();
            held              = app.GetRenderer(*second);
            watch             = held;
            second->Close();
            return true;
        }
        if (frame == 2)
        {
            EXPECT_TRUE(app.SecondaryWindows().empty());
            // Still usable for resource calls while the app holds it.
            fra::Advanced(*held).GpuAnimation().RebuildPass();
            held = nullptr;
            return true;
        }
        if (frame == 4)
        {
            EXPECT_TRUE(watch.expired());
            app.Draw(app.Main());
            ran = true;
            return false;
        }
        return true;
    });
    EXPECT_TRUE(ran);
}

TEST(SharedWindows, ResetByOneWindowDoesNotStealAnotherWindowsLeases)
{
    bool ran = false;
    RUN_APP([&](ScriptedApp& app, int) {
        const auto second = app.OpenSecondary();
        auto&      a      = app.Anim(app.Main());
        auto&      b      = app.Anim(*second);

        EXPECT_NE(a.EnsureClipResident(Key(1), MakeClip(1.f)), kNone);
        b.UploadInstances(InstancesFor(b, 1));

        a.ResetClipCache();
        for (std::uint32_t k = 1; k <= kClipHeaders; ++k)
            EXPECT_NE(a.EnsureClipResident(Key(k), MakeClip(float(k))), kNone);
        a.UploadInstances(InstancesFor(a, kClipHeaders));

        // b drops the lease it took before the reset.
        b.UploadInstances({});
        EXPECT_EQ(b.EnsureClipResident(Key(5), MakeClip(5.f)), kNone)
            << "a's leases must survive";
        ran = true;
        return false;
    });
    EXPECT_TRUE(ran);
}

TEST(SharedWindows, SecondaryWindowEventsReachGlobalSubscribers)
{
    skr::Arc<fra::Window>      second;
    std::vector<fra::WindowId> global, mainOnly, secondaryOnly, scopedMain,
        scopedSecond, pads;
    bool ran = false;
    RUN_APP([&](ScriptedApp& app, const int frame) {
        if (frame == 0)
        {
            second = app.OpenSecondary();
            EXPECT_NE(second->GetId(), fra::kNoWindowId);
            EXPECT_NE(second->GetId(), app.Main().GetId());

            const auto events = app.GetApplicationEvents();
            events->Subscribe<fra::KeyPressedEvent>(
                [&](const fra::KeyPressedEvent& e) {
                    global.push_back(e.windowId);
                });
            events->SubscribeWindow<fra::KeyPressedEvent>(
                app.Main().GetId(), [&](const fra::KeyPressedEvent& e) {
                    mainOnly.push_back(e.windowId);
                });
            events->SubscribeWindow<fra::KeyPressedEvent>(
                second->GetId(), [&](const fra::KeyPressedEvent& e) {
                    secondaryOnly.push_back(e.windowId);
                });
            events->Subscribe<fra::GamepadButtonPressedEvent>(
                [&](const fra::GamepadButtonPressedEvent& e) {
                    pads.push_back(e.windowId);
                });
            app.Events(app.Main())
                ->Subscribe<fra::KeyPressedEvent>(
                    [&](const fra::KeyPressedEvent& e) {
                        scopedMain.push_back(e.windowId);
                    });
            app.Events(*second)->Subscribe<fra::KeyPressedEvent>(
                [&](const fra::KeyPressedEvent& e) {
                    scopedSecond.push_back(e.windowId);
                });

            PushKey(*second);
            SDL_Event pad {};
            pad.type           = SDL_EVENT_GAMEPAD_BUTTON_DOWN;
            pad.gbutton.button = SDL_GAMEPAD_BUTTON_SOUTH;
            SDL_PushEvent(&pad);
            return true;
        }

        const std::vector<fra::WindowId> fromSecond { second->GetId() };
        EXPECT_EQ(global, fromSecond);
        EXPECT_EQ(secondaryOnly, fromSecond);
        EXPECT_EQ(scopedSecond, fromSecond);
        EXPECT_TRUE(mainOnly.empty());
        EXPECT_TRUE(scopedMain.empty());
        EXPECT_EQ(pads, std::vector<fra::WindowId> { fra::kNoWindowId })
            << "fanned out to both windows, delivered globally once";
        ran = true;
        return false;
    });
    EXPECT_TRUE(ran);
}

TEST(SharedWindows, ClosingTheSecondaryLeavesTheMainWindowWorking)
{
    skr::Arc<fra::Window> second;
    int                   mainKeys = 0;
    bool                  ran      = false;
    RUN_APP([&](ScriptedApp& app, const int frame) {
        app.Draw(app.Main());
        switch (frame)
        {
            case 0:
                second = app.OpenSecondary();
                app.Events(app.Main())
                    ->Subscribe<fra::KeyPressedEvent>(
                        [&](const fra::KeyPressedEvent&) { ++mainKeys; });
                EXPECT_NE(
                    app.Anim(*second).EnsureClipResident(Key(1), MakeClip(1.f)),
                    kNone);
                return true;
            case 1:
                app.Draw(*second);
                return true;
            case 2: {
                SDL_Event event {};
                event.type            = SDL_EVENT_WINDOW_CLOSE_REQUESTED;
                event.window.windowID = second->GetId();
                SDL_PushEvent(&event);
                return true;
            }
            case 3:
                EXPECT_FALSE(second->IsRunning());
                EXPECT_TRUE(app.Main().IsRunning());
                PushKey(app.Main());
                return true;
            case 6:
                EXPECT_TRUE(app.SecondaryWindows().empty());
                EXPECT_EQ(app.GetRenderer(*second), nullptr);
                EXPECT_EQ(mainKeys, 1);
                EXPECT_NE(app.Anim(app.Main()).FindClipSlot(Key(1)), kNone);
                ran = true;
                return false;
            default:
                return true;
        }
    });
    EXPECT_TRUE(ran);
}

TEST(SharedWindows, IdleAndClosedSecondariesSurviveDeviceRecreation)
{
    skr::Arc<fra::Window> idle, closing;
    bool                  ran = false;
    RUN_APP([&](ScriptedApp& app, const int frame) {
        app.Draw(app.Main());
        if (frame == 0)
        {
            idle    = app.OpenSecondary();
            closing = app.OpenSecondary();
            return true;
        }
        if (frame == 2)
        {
            // Closed but not yet released by the loop.
            closing->Close();
            app.RecreateDevice();
            EXPECT_NE(app.GetRenderer(*idle), nullptr);
            EXPECT_EQ(app.GetRenderer(*closing), nullptr);
            auto& a = app.Anim(app.Main());
            EXPECT_EQ(a.GetResidentClipCount(), 0u);
            EXPECT_NE(a.EnsureClipResident(Key(1), MakeClip(1.f)), kNone);
            EXPECT_NE(app.Anim(*idle).FindClipSlot(Key(1)), kNone)
                << "the rebuilt windows share the new cache";
            return true;
        }
        if (frame == 6)
        {
            EXPECT_EQ(app.SecondaryWindows().size(), 1u);
            EXPECT_GE(ScriptedApp::secondaryUpdates, 5);
            app.Draw(*idle);
            ran = true;
            return false;
        }
        return true;
    });
    EXPECT_TRUE(ran);
}

TEST(SharedWindows, MouseGrabIsPerWindow)
{
    bool ran = false;
    RUN_APP([&](ScriptedApp& app, int) {
        const auto second = app.OpenSecondary();
        second->SetMouseGrab(true);
        EXPECT_TRUE(second->IsMouseGrab());
        EXPECT_FALSE(app.Main().IsMouseGrab());
        second->SetMouseGrab(false);
        EXPECT_FALSE(second->IsMouseGrab());
        ran = true;
        return false;
    });
    EXPECT_TRUE(ran);
}

TEST(SharedWindows, SecondaryPresentsTheMainViewport)
{
    int presented = 0;
    RUN_APP([&](ScriptedApp& app, int frame) {
        auto& main = app.RendererOf(app.Main());
        if (frame == 0)
        {
            app.OpenSecondary();
            // Nothing to mirror before the source has a viewport target.
            const auto& second = *app.SecondaryWindows().back();
            EXPECT_FALSE(
                fra::Advanced(app.RendererOf(second)).PresentViewportOf(main));
            EXPECT_FALSE(fra::Advanced(main).PresentViewportOf(main));
            ScriptedApp::onSecondary =
                [&](ScriptedApp& self, const fra::Window& window) {
                    if (fra::Advanced(self.RendererOf(window))
                            .PresentViewportOf(self.RendererOf(self.Main())))
                        ++presented;
                };
        }
        // Sizes differ from the secondary window, so the copy scales.
        const std::uint32_t size = frame < 4 ? 96u : 48u;
        EXPECT_TRUE(fra::Advanced(main).SetViewportTarget(size, size));
        // The UI pass is what leaves the main swapchain image presentable
        // while the scene goes to the viewport target, as in an editor.
        main.BeginFrame();
        main.EndScene();
        EXPECT_TRUE(fra::Advanced(main).BeginUI());
        fra::Advanced(main).EndUI();
        main.Present();
        return frame < 8;
    });
    EXPECT_GT(presented, 4);
}
