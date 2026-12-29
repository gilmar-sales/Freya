#include <gtest/gtest.h>

#include "Freya/Events/Events.hpp"
#include "Freya/Internal/WindowNative.hpp"

#include <SDL3/SDL.h>

#include <algorithm>
#include <string>
#include <vector>

namespace
{
    // Translation needs no native window: the Impl is driven directly.
    struct Translator
    {
        Translator()
        {
            impl.eventManager      = skr::MakeArc<fra::EventManager>();
            impl.applicationEvents = skr::MakeArc<fra::ApplicationEvents>();
            impl.id                = 7;
        }

        void Send(const SDL_Event& event)
        {
            fra::Window::Impl::DispatchEvent(&impl, event);
        }

        template <typename T>
        std::vector<T>& Capture(std::vector<T>& out)
        {
            impl.eventManager->Subscribe<T>(
                [&out](T& event) { out.push_back(event); });
            return out;
        }

        fra::Window::Impl impl;
    };

    SDL_Event Key(const SDL_Scancode scancode, const SDL_Keycode key,
                  const SDL_Keymod mod, const bool repeat)
    {
        SDL_Event event {};
        event.type         = SDL_EVENT_KEY_DOWN;
        event.key.scancode = scancode;
        event.key.key      = key;
        event.key.mod      = mod;
        event.key.repeat   = repeat;
        return event;
    }

    SDL_Event Axis(const Sint16 value)
    {
        SDL_Event event {};
        event.type        = SDL_EVENT_GAMEPAD_AXIS_MOTION;
        event.gaxis.which = 3;
        event.gaxis.value = value;
        return event;
    }
} // namespace

TEST(EventTranslation, KeyKeepsScancodeAndAddsLayoutKeyModifiersRepeat)
{
    Translator                        translator;
    std::vector<fra::KeyPressedEvent> keys;
    translator.Capture(keys);

    // AZERTY: the key at the QWERTY "Q" position types "a".
    translator.Send(Key(SDL_SCANCODE_Q, SDLK_A,
                        SDL_KMOD_LCTRL | SDL_KMOD_RSHIFT, true));
    translator.Send(Key(SDL_SCANCODE_F5, SDLK_F5, SDL_KMOD_NONE, false));

    ASSERT_EQ(keys.size(), 2u);
    EXPECT_EQ(keys[0].key, fra::KeyCode::Q);
    EXPECT_EQ(keys[0].layoutKey, fra::KeyCode::A);
    EXPECT_TRUE(
        fra::HasModifier(keys[0].modifiers, fra::KeyModifiers::Ctrl));
    EXPECT_TRUE(
        fra::HasModifier(keys[0].modifiers, fra::KeyModifiers::Shift));
    EXPECT_FALSE(
        fra::HasModifier(keys[0].modifiers, fra::KeyModifiers::Alt));
    EXPECT_TRUE(keys[0].repeat);
    EXPECT_EQ(keys[0].windowId, 7u);
    EXPECT_EQ(keys[1].layoutKey, keys[1].key);
    EXPECT_FALSE(keys[1].repeat);
}

TEST(EventTranslation, GamepadAxisStaysWithinUnitRange)
{
    Translator                               translator;
    std::vector<fra::GamepadAxisMotionEvent> axes;
    translator.Capture(axes);

    translator.Send(Axis(SDL_MIN_SINT16));
    translator.Send(Axis(SDL_MAX_SINT16));
    translator.Send(Axis(0));

    ASSERT_EQ(axes.size(), 3u);
    EXPECT_DOUBLE_EQ(axes[0].value, -1.0);
    EXPECT_DOUBLE_EQ(axes[1].value, 1.0);
    EXPECT_DOUBLE_EQ(axes[2].value, 0.0);
    EXPECT_EQ(axes[0].gamepad, 3u);
}

TEST(EventTranslation, CloseRequestCanBeCancelled)
{
    Translator translator;
    bool       keepOpen = true;
    int        requests = 0;
    translator.impl.applicationEvents
        ->Subscribe<fra::WindowCloseRequestedEvent>(
            [&](fra::WindowCloseRequestedEvent& event) {
                ++requests;
                if (keepOpen)
                    event.Cancel();
            });

    SDL_Event close {};
    close.type = SDL_EVENT_WINDOW_CLOSE_REQUESTED;
    translator.Send(close);
    EXPECT_TRUE(translator.impl.running);

    keepOpen = false;
    translator.Send(close);
    EXPECT_FALSE(translator.impl.running);
    EXPECT_EQ(requests, 2);
}

TEST(EventTranslation, QuitStopsTheWindowWithoutAskingToClose)
{
    Translator translator;
    int        requests = 0;
    translator.impl.applicationEvents
        ->Subscribe<fra::WindowCloseRequestedEvent>(
            [&](fra::WindowCloseRequestedEvent& event) {
                ++requests;
                event.Cancel();
            });

    SDL_Event quit {};
    quit.type = SDL_EVENT_QUIT;
    translator.Send(quit);

    EXPECT_FALSE(translator.impl.running);
    EXPECT_EQ(requests, 0);
}

TEST(EventTranslation, DropFocusAndDisplayEvents)
{
    Translator                               translator;
    std::vector<fra::DropFileEvent>          files;
    std::vector<fra::WindowFocusLostEvent>   focus;
    std::vector<fra::WindowMovedEvent>       moves;
    std::vector<fra::DisplayRemovedEvent>    displays;
    translator.Capture(files);
    translator.Capture(focus);
    translator.Capture(moves);
    translator.Capture(displays);

    SDL_Event drop {};
    drop.type      = SDL_EVENT_DROP_FILE;
    drop.drop.data = "/tmp/model.glb";
    drop.drop.x    = 4.f;
    drop.drop.y    = 8.f;
    translator.Send(drop);

    SDL_Event lost {};
    lost.type = SDL_EVENT_WINDOW_FOCUS_LOST;
    translator.Send(lost);

    SDL_Event moved {};
    moved.type         = SDL_EVENT_WINDOW_MOVED;
    moved.window.data1 = 10;
    moved.window.data2 = -20;
    translator.Send(moved);

    SDL_Event removed {};
    removed.type              = SDL_EVENT_DISPLAY_REMOVED;
    removed.display.displayID = 5;
    translator.Send(removed);

    ASSERT_EQ(files.size(), 1u);
    EXPECT_EQ(files[0].path, "/tmp/model.glb");
    EXPECT_FLOAT_EQ(files[0].x, 4.f);
    EXPECT_EQ(focus.size(), 1u);
    ASSERT_EQ(moves.size(), 1u);
    EXPECT_EQ(moves[0].x, 10);
    EXPECT_EQ(moves[0].y, -20);
    ASSERT_EQ(displays.size(), 1u);
    EXPECT_EQ(displays[0].display, 5u);
    EXPECT_EQ(displays[0].windowId, fra::kNoWindowId);
}

TEST(EventTranslation, RemovedGamepadIsClosedAndForgotten)
{
    if (!SDL_InitSubSystem(SDL_INIT_GAMEPAD))
        GTEST_SKIP() << SDL_GetError();

    SDL_VirtualJoystickDesc desc;
    SDL_INIT_INTERFACE(&desc);
    desc.type     = SDL_JOYSTICK_TYPE_GAMEPAD;
    desc.nbuttons = SDL_GAMEPAD_BUTTON_COUNT;
    desc.naxes    = SDL_GAMEPAD_AXIS_COUNT;
    const SDL_JoystickID id = SDL_AttachVirtualJoystick(&desc);
    ASSERT_NE(id, 0u) << SDL_GetError();

    {
        Translator translator;
        SDL_Event  added {};
        added.type          = SDL_EVENT_GAMEPAD_ADDED;
        added.gdevice.which = id;
        translator.Send(added);
        translator.Send(added); // must not be listed twice
        ASSERT_EQ(translator.impl.gamepads.size(), 1u);

        ASSERT_TRUE(SDL_DetachVirtualJoystick(id));
        SDL_Event removed {};
        removed.type          = SDL_EVENT_GAMEPAD_REMOVED;
        removed.gdevice.which = id;
        translator.Send(removed);

        EXPECT_TRUE(translator.impl.gamepads.empty());
        EXPECT_EQ(SDL_GetGamepadFromID(id), nullptr);
    }
    SDL_QuitSubSystem(SDL_INIT_GAMEPAD);
}
