#include "Freya/Core/Window.hpp"

#include "Freya/Core/IPlatform.hpp"
#include "Freya/Core/Platform/SdlConversions.hpp"
#include "Freya/Events/Events.hpp"
#include "Freya/Internal/WindowNative.hpp"

#include <SDL3/SDL.h>

#include <algorithm>
#include <sstream>
#include <vector>

namespace FREYA_NAMESPACE
{
    namespace
    {
        KeyCode LayoutKey(const SDL_KeyboardEvent& key)
        {
            const auto offset = [](const KeyCode first, const SDL_Keycode by) {
                return static_cast<KeyCode>(
                    static_cast<int>(first) + static_cast<int>(by));
            };
            if (key.key >= SDLK_A && key.key <= SDLK_Z)
                return offset(KeyCode::A, key.key - SDLK_A);
            if (key.key >= SDLK_1 && key.key <= SDLK_9)
                return offset(KeyCode::Num1, key.key - SDLK_1);
            if (key.key == SDLK_0)
                return KeyCode::Num0;
            return static_cast<KeyCode>(key.scancode);
        }

        KeyModifiers Modifiers(const SDL_Keymod mod)
        {
            auto result = KeyModifiers::None;
            if (mod & SDL_KMOD_SHIFT)
                result = result | KeyModifiers::Shift;
            if (mod & SDL_KMOD_CTRL)
                result = result | KeyModifiers::Ctrl;
            if (mod & SDL_KMOD_ALT)
                result = result | KeyModifiers::Alt;
            if (mod & SDL_KMOD_GUI)
                result = result | KeyModifiers::Gui;
            return result;
        }

        SDL_HitTestResult SDLCALL
        HitTestThunk(SDL_Window*, const SDL_Point* point, void* data)
        {
            const auto* impl = static_cast<Window::Impl*>(data);
            if (!impl->hitTest)
                return SDL_HITTEST_NORMAL;
            // HitTestResult mirrors SDL_HitTestResult value for value.
            return static_cast<SDL_HitTestResult>(
                impl->hitTest(point->x, point->y));
        }
    } // namespace

    DisplayInfo MakeDisplayInfo(const SDL_DisplayID id)
    {
        DisplayInfo info;
        SDL_Rect    bounds {};
        if (id == 0 || !SDL_GetDisplayBounds(id, &bounds))
            return info;

        info.id = id;
        if (const char* name = SDL_GetDisplayName(id))
            info.name = name;
        info.bounds = { bounds.x, bounds.y, bounds.w, bounds.h };
        SDL_Rect usable {};
        info.usableBounds =
            SDL_GetDisplayUsableBounds(id, &usable)
                ? ScreenRect { usable.x, usable.y, usable.w, usable.h }
                : info.bounds;
        if (const float scale = SDL_GetDisplayContentScale(id); scale > 0.f)
            info.contentScale = scale;
        if (const auto* mode = SDL_GetCurrentDisplayMode(id))
        {
            info.pixelDensity = mode->pixel_density;
            info.refreshRate  = mode->refresh_rate;
        }
        return info;
    }

    void SetSdlTextInputArea(SDL_Window* window, const ScreenRect& area)
    {
        if (!window)
            return;
        float density = SDL_GetWindowPixelDensity(window);
        if (density <= 0.f)
            density = 1.f;
        const auto unit = [density](const std::int32_t value) {
            return static_cast<int>(static_cast<float>(value) / density);
        };
        const SDL_Rect rect { unit(area.x), unit(area.y), unit(area.width),
                              unit(area.height) };
        SDL_SetTextInputArea(window, &rect, 0);
    }

    Window::Window(std::unique_ptr<Impl> impl) : mImpl(std::move(impl))
    {
    }

    Window::~Window()
    {
        if (!mImpl)
            return;

        if (mImpl->platform && mImpl->window)
        {
            mImpl->platform->DestroyNativeWindow(mImpl->window);
            mImpl->window = nullptr;
        }

        for (const auto gamepad : mImpl->gamepads)
        {
            SDL_CloseGamepad(gamepad);
        }
        mImpl->gamepads.clear();
    }

    SDL_Window* WindowNative::Get(const Window& window)
    {
        return window.mImpl->window;
    }

    void Window::Update()
    {
        if (!mImpl->timingInitialized)
        {
            mImpl->previousCounter   = SDL_GetPerformanceCounter();
            mImpl->timingInitialized = true;
        }

        const auto currentCount = SDL_GetPerformanceCounter();

        mImpl->deltaTime =
            static_cast<float>(currentCount - mImpl->previousCounter) /
            static_cast<float>(SDL_GetPerformanceFrequency());

        mImpl->secondTime += mImpl->deltaTime;
        mImpl->previousCounter = currentCount;
    }

    WindowId Window::GetId() const
    {
        return mImpl->id;
    }

    bool Window::HasKeyboardFocus() const
    {
        return mImpl->window && (SDL_GetWindowFlags(mImpl->window) &
                                 SDL_WINDOW_INPUT_FOCUS) != 0;
    }

    bool Window::IsMinimized() const
    {
        return mImpl->window &&
               (SDL_GetWindowFlags(mImpl->window) & SDL_WINDOW_MINIMIZED) != 0;
    }

    std::uint32_t Window::GetWidth() const
    {
        return mImpl->freyaOptions->width;
    }

    std::uint32_t Window::GetHeight() const
    {
        return mImpl->freyaOptions->height;
    }

    float Window::GetScale() const
    {
        if (!mImpl->window)
            return 1.0f;

        if (mImpl->platform)
            return mImpl->platform->GetDisplayContentScale(mImpl->window);

        SDL_DisplayID display_id = SDL_GetDisplayForWindow(mImpl->window);
        return SDL_GetDisplayContentScale(display_id);
    }

    Extent2D Window::GetPixelSize() const
    {
        int width  = 0;
        int height = 0;
        if (mImpl->window &&
            SDL_GetWindowSizeInPixels(mImpl->window, &width, &height))
        {
            return { static_cast<std::uint32_t>(width),
                     static_cast<std::uint32_t>(height) };
        }
        return { GetWidth(), GetHeight() };
    }

    void Window::Resize(const std::uint32_t width, const std::uint32_t height)
    {
        mImpl->freyaOptions->width  = width;
        mImpl->freyaOptions->height = height;
    }

    bool Window::IsRunning() const
    {
        return mImpl->running;
    }

    void Window::Close()
    {
        if (mImpl)
            mImpl->close();
    }

    void Window::Impl::close()
    {
        if (!running)
            return;

        running = false;
        if (platform && window)
        {
            platform->DestroyNativeWindow(window);
            window = nullptr;
        }
    }

    float Window::GetDeltaTime() const
    {
        return mImpl->deltaTime;
    }

    void* Window::NativeWindow() const
    {
        return reinterpret_cast<void*>(mImpl->window);
    }

    bool Window::IsFullscreen() const
    {
        if (!mImpl->window)
            return false;
        return HasFlag(mImpl->freyaOptions->windowFlags,
                       WindowFlags::Fullscreen);
    }

    WindowFlags Window::GetWindowFlags() const
    {
        return mImpl->freyaOptions->windowFlags;
    }

    void Window::SetFullscreen(const bool fullscreen)
    {
        SetFlag(mImpl->freyaOptions->windowFlags, WindowFlags::Fullscreen,
                fullscreen);

        if (!mImpl->window)
            return;

        SDL_SetWindowFullscreen(mImpl->window, fullscreen);
        SDL_SyncWindow(mImpl->window);
    }

    bool Window::IsBorderless() const
    {
        return HasFlag(mImpl->freyaOptions->windowFlags,
                       WindowFlags::Borderless);
    }

    void Window::SetBorderless(const bool borderless)
    {
        SetFlag(mImpl->freyaOptions->windowFlags, WindowFlags::Borderless,
                borderless);
        if (!mImpl->window)
            return;
        SDL_SetWindowBordered(mImpl->window, !borderless);
        SDL_SyncWindow(mImpl->window);
    }

    void Window::SetWindowFlags(WindowFlags flags)
    {
        const bool fullscreen = HasFlag(flags, WindowFlags::Fullscreen);
        const bool borderless = HasFlag(flags, WindowFlags::Borderless);
        const auto old        = mImpl->freyaOptions->windowFlags;
        mImpl->freyaOptions->windowFlags = flags;
        if (!mImpl->window)
            return;
        SDL_SetWindowFullscreen(mImpl->window, fullscreen);
        SDL_SetWindowBordered(mImpl->window, !borderless);
        if (fullscreen != HasFlag(old, WindowFlags::Fullscreen) ||
            borderless != HasFlag(old, WindowFlags::Borderless))
            SDL_SyncWindow(mImpl->window);
    }

    bool Window::IsMouseGrab() const
    {
        if (!mImpl->window)
            return false;
        return SDL_GetWindowFlags(mImpl->window) & SDL_WINDOW_MOUSE_GRABBED;
    }

    void Window::SetMouseGrab(const bool grab) const
    {
        if (!mImpl->window)
            return;
        SDL_SetWindowRelativeMouseMode(mImpl->window, grab);
        SDL_SetWindowMouseGrab(mImpl->window, grab);
    }

    void Window::Minimize()
    {
        if (mImpl->window)
            SDL_MinimizeWindow(mImpl->window);
    }

    void Window::Maximize()
    {
        if (mImpl->window)
            SDL_MaximizeWindow(mImpl->window);
    }

    void Window::Restore()
    {
        if (mImpl->window)
            SDL_RestoreWindow(mImpl->window);
    }

    void Window::Show()
    {
        SetFlag(mImpl->freyaOptions->windowFlags, WindowFlags::Hidden, false);
        if (mImpl->window)
            SDL_ShowWindow(mImpl->window);
    }

    void Window::Hide()
    {
        if (mImpl->window)
            SDL_HideWindow(mImpl->window);
    }

    void Window::Raise()
    {
        if (mImpl->window)
            SDL_RaiseWindow(mImpl->window);
    }

    bool Window::IsMaximized() const
    {
        return mImpl->window &&
               (SDL_GetWindowFlags(mImpl->window) & SDL_WINDOW_MAXIMIZED) != 0;
    }

    bool Window::IsHidden() const
    {
        return mImpl->window &&
               (SDL_GetWindowFlags(mImpl->window) & SDL_WINDOW_HIDDEN) != 0;
    }

    void Window::Sync()
    {
        if (mImpl->window)
            SDL_SyncWindow(mImpl->window);
    }

    void Window::SetTitle(const std::string& title)
    {
        mImpl->freyaOptions->title = title;
        if (mImpl->window)
            SDL_SetWindowTitle(mImpl->window, title.c_str());
    }

    ScreenPoint Window::GetPosition() const
    {
        int x = 0;
        int y = 0;
        if (mImpl->window)
            SDL_GetWindowPosition(mImpl->window, &x, &y);
        return { x, y };
    }

    void Window::SetPosition(const ScreenPoint position)
    {
        if (mImpl->window)
            SDL_SetWindowPosition(mImpl->window, position.x, position.y);
    }

    ScreenSize Window::GetSize() const
    {
        int width  = 0;
        int height = 0;
        if (mImpl->window)
            SDL_GetWindowSize(mImpl->window, &width, &height);
        return { width, height };
    }

    void Window::SetSize(const ScreenSize size)
    {
        if (mImpl->window)
            SDL_SetWindowSize(mImpl->window, size.width, size.height);
    }

    void Window::SetMinimumSize(const ScreenSize size)
    {
        if (mImpl->window)
            SDL_SetWindowMinimumSize(mImpl->window, size.width, size.height);
    }

    WindowBorders Window::GetBordersSize() const
    {
        WindowBorders b;
        if (mImpl->window)
            SDL_GetWindowBordersSize(
                mImpl->window, &b.top, &b.left, &b.bottom, &b.right);
        return b;
    }

    void Window::SetOpacity(const float opacity)
    {
        if (mImpl->window)
            SDL_SetWindowOpacity(mImpl->window, std::clamp(opacity, 0.f, 1.f));
    }

    void Window::SetIcon(const std::span<const std::uint8_t> rgba,
                         const std::uint32_t width, const std::uint32_t height)
    {
        if (!mImpl->window || width == 0 || height == 0 ||
            rgba.size() < std::size_t { width } * height * 4)
            return;

        // SDL copies the pixels; it does not write through the pointer.
        if (auto* surface = SDL_CreateSurfaceFrom(
                static_cast<int>(width), static_cast<int>(height),
                SDL_PIXELFORMAT_RGBA32, const_cast<std::uint8_t*>(rgba.data()),
                static_cast<int>(width * 4)))
        {
            SDL_SetWindowIcon(mImpl->window, surface);
            SDL_DestroySurface(surface);
        }
    }

    void Window::SetAlwaysOnTop(const bool enabled)
    {
        if (mImpl->window)
            SDL_SetWindowAlwaysOnTop(mImpl->window, enabled);
    }

    void Window::SetParent(const Window* parent)
    {
        if (mImpl->window)
            SDL_SetWindowParent(mImpl->window,
                                parent ? parent->mImpl->window : nullptr);
    }

    DisplayInfo Window::GetDisplay() const
    {
        if (!mImpl->window)
            return {};
        return MakeDisplayInfo(SDL_GetDisplayForWindow(mImpl->window));
    }

    float Window::GetDisplayScale() const
    {
        const float scale =
            mImpl->window ? SDL_GetWindowDisplayScale(mImpl->window) : 0.f;
        return scale > 0.f ? scale : 1.f;
    }

    float Window::GetPixelDensity() const
    {
        const float density =
            mImpl->window ? SDL_GetWindowPixelDensity(mImpl->window) : 0.f;
        return density > 0.f ? density : 1.f;
    }

    void Window::SetHitTest(
        std::function<HitTestResult(std::int32_t, std::int32_t)> hitTest)
    {
        mImpl->hitTest = std::move(hitTest);
        if (mImpl->window)
            SDL_SetWindowHitTest(
                mImpl->window, mImpl->hitTest ? HitTestThunk : nullptr,
                mImpl.get());
    }

    bool Window::HasMouseFocus() const
    {
        return mImpl->window && SDL_GetMouseFocus() == mImpl->window;
    }

    Vec2 Window::GetMousePosition() const
    {
        float x = 0.f;
        float y = 0.f;
        SDL_GetMouseState(&x, &y);
        const float density = GetPixelDensity();
        return Vec2(x * density, y * density);
    }

    void Window::SetRelativeMouseMode(const bool enabled)
    {
        if (mImpl->window)
            SDL_SetWindowRelativeMouseMode(mImpl->window, enabled);
    }

    bool Window::IsRelativeMouseMode() const
    {
        return mImpl->window && SDL_GetWindowRelativeMouseMode(mImpl->window);
    }

    void Window::WarpMouse(const float x, const float y)
    {
        if (mImpl->window)
            SDL_WarpMouseInWindow(mImpl->window, x, y);
    }

    void Window::SetKeyboardGrab(const bool grab)
    {
        if (mImpl->window)
            SDL_SetWindowKeyboardGrab(mImpl->window, grab);
    }

    bool Window::IsKeyboardGrab() const
    {
        return mImpl->window && SDL_GetWindowKeyboardGrab(mImpl->window);
    }

    void Window::SetTextInputArea(const ScreenRect& area)
    {
        SetSdlTextInputArea(mImpl->window, area);
    }

    void Window::Impl::DispatchEvent(Impl* impl, const SDL_Event& sdlEvent,
                                     const bool forwardGlobal)
    {
        if (impl)
            impl->handleEvent(sdlEvent, forwardGlobal);
    }

    void Window::Impl::handleEvent(const SDL_Event& sdlEvent,
                                   const bool       forwardGlobal)
    {
        switch (sdlEvent.type)
        {
            case SDL_EVENT_WINDOW_CLOSE_REQUESTED: {
                bool                      cancelled = false;
                WindowCloseRequestedEvent request {};
                request.cancel = &cancelled;
                publish(request, id, forwardGlobal);
                if (cancelled)
                    break;

                close();
                break;
            }
            case SDL_EVENT_QUIT:
                // Ctrl+C or a termination request: not cancellable.
                close();
                break;
            case SDL_EVENT_WINDOW_FOCUS_GAINED:
                publish(WindowFocusGainedEvent {}, id, forwardGlobal);
                break;
            case SDL_EVENT_WINDOW_FOCUS_LOST:
                publish(WindowFocusLostEvent {}, id, forwardGlobal);
                break;
            case SDL_EVENT_WINDOW_MINIMIZED:
                publish(WindowMinimizedEvent {}, id, forwardGlobal);
                break;
            case SDL_EVENT_WINDOW_MAXIMIZED:
                publish(WindowMaximizedEvent {}, id, forwardGlobal);
                break;
            case SDL_EVENT_WINDOW_RESTORED:
                publish(WindowRestoredEvent {}, id, forwardGlobal);
                break;
            case SDL_EVENT_WINDOW_OCCLUDED:
                publish(WindowOccludedEvent {}, id, forwardGlobal);
                break;
            case SDL_EVENT_WINDOW_MOVED: {
                WindowMovedEvent event {};
                event.x = sdlEvent.window.data1;
                event.y = sdlEvent.window.data2;
                publish(event, id, forwardGlobal);
                break;
            }
            case SDL_EVENT_WINDOW_DISPLAY_SCALE_CHANGED: {
                WindowDisplayScaleChangedEvent event {};
                if (platform && window)
                    event.scale = platform->GetDisplayContentScale(window);
                publish(event, id, forwardGlobal);
                break;
            }
            case SDL_EVENT_WINDOW_DISPLAY_CHANGED: {
                WindowDisplayChangedEvent event {};
                event.display =
                    static_cast<std::uint32_t>(sdlEvent.window.data1);
                publish(event, id, forwardGlobal);
                break;
            }
            case SDL_EVENT_DROP_BEGIN:
                publish(DropBeginEvent {}, id, forwardGlobal);
                break;
            case SDL_EVENT_DROP_FILE:
            case SDL_EVENT_DROP_TEXT: {
                if (!sdlEvent.drop.data)
                    break;
                float density =
                    window ? SDL_GetWindowPixelDensity(window) : 1.f;
                if (density <= 0.f)
                    density = 1.f;
                const float x = sdlEvent.drop.x * density;
                const float y = sdlEvent.drop.y * density;
                if (sdlEvent.type == SDL_EVENT_DROP_FILE)
                {
                    DropFileEvent event {};
                    event.path = sdlEvent.drop.data;
                    event.x    = x;
                    event.y    = y;
                    publish(std::move(event), id, forwardGlobal);
                }
                else
                {
                    DropTextEvent event {};
                    event.text = sdlEvent.drop.data;
                    event.x    = x;
                    event.y    = y;
                    publish(std::move(event), id, forwardGlobal);
                }
                break;
            }
            case SDL_EVENT_DROP_COMPLETE:
                publish(DropCompleteEvent {}, id, forwardGlobal);
                break;
            case SDL_EVENT_DISPLAY_ADDED: {
                DisplayAddedEvent event {};
                event.display = sdlEvent.display.displayID;
                publish(event, kNoWindowId, forwardGlobal);
                break;
            }
            case SDL_EVENT_DISPLAY_REMOVED: {
                DisplayRemovedEvent event {};
                event.display = sdlEvent.display.displayID;
                publish(event, kNoWindowId, forwardGlobal);
                break;
            }
            case SDL_EVENT_DISPLAY_MOVED:
            case SDL_EVENT_DISPLAY_DESKTOP_MODE_CHANGED:
            case SDL_EVENT_DISPLAY_CONTENT_SCALE_CHANGED: {
                DisplayChangedEvent event {};
                event.display = sdlEvent.display.displayID;
                publish(event, kNoWindowId, forwardGlobal);
                break;
            }
            case SDL_EVENT_CLIPBOARD_UPDATE:
                publish(ClipboardUpdateEvent {}, kNoWindowId, forwardGlobal);
                break;
            case SDL_EVENT_KEYBOARD_ADDED:
            case SDL_EVENT_KEYBOARD_REMOVED: {
                if (sdlEvent.type == SDL_EVENT_KEYBOARD_ADDED)
                {
                    KeyboardAddedEvent event {};
                    event.device = sdlEvent.kdevice.which;
                    publish(event, kNoWindowId, forwardGlobal);
                }
                else
                {
                    KeyboardRemovedEvent event {};
                    event.device = sdlEvent.kdevice.which;
                    publish(event, kNoWindowId, forwardGlobal);
                }
                break;
            }
            case SDL_EVENT_MOUSE_ADDED:
            case SDL_EVENT_MOUSE_REMOVED: {
                if (sdlEvent.type == SDL_EVENT_MOUSE_ADDED)
                {
                    MouseAddedEvent event {};
                    event.device = sdlEvent.mdevice.which;
                    publish(event, kNoWindowId, forwardGlobal);
                }
                else
                {
                    MouseRemovedEvent event {};
                    event.device = sdlEvent.mdevice.which;
                    publish(event, kNoWindowId, forwardGlobal);
                }
                break;
            }
            case SDL_EVENT_WINDOW_RESIZED:
            case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED: {
                if (!window)
                    break;
                int width  = 0;
                int height = 0;
                SDL_GetWindowSizeInPixels(window, &width, &height);

                logger->LogInformation(
                    "Window pixel size: {}, {}", width, height);

                const auto resizeEvent =
                    WindowResizeEvent { .width = width, .height = height };

                publish(resizeEvent, id, forwardGlobal);
                break;
            }
            case SDL_EVENT_KEY_DOWN: {
                KeyPressedEvent event {};
                event.key       = static_cast<KeyCode>(sdlEvent.key.scancode);
                event.layoutKey = LayoutKey(sdlEvent.key);
                event.modifiers = Modifiers(sdlEvent.key.mod);
                event.repeat    = sdlEvent.key.repeat;
                publish(event, id, forwardGlobal);
                break;
            }
            case SDL_EVENT_KEY_UP: {
                KeyReleasedEvent event {};
                event.key       = static_cast<KeyCode>(sdlEvent.key.scancode);
                event.layoutKey = LayoutKey(sdlEvent.key);
                event.modifiers = Modifiers(sdlEvent.key.mod);
                publish(event, id, forwardGlobal);
                break;
            }
            case SDL_EVENT_MOUSE_MOTION: {
                const float density =
                    window ? SDL_GetWindowPixelDensity(window) : 1.f;
                const auto mouseEvent =
                    MouseMoveEvent { .x      = sdlEvent.motion.x * density,
                                     .y      = sdlEvent.motion.y * density,
                                     .deltaX = sdlEvent.motion.xrel,
                                     .deltaY = sdlEvent.motion.yrel };
                publish(mouseEvent, id, forwardGlobal);
                break;
            }
            case SDL_EVENT_MOUSE_BUTTON_DOWN: {
                const auto mouseEvent = MouseButtonPressedEvent {
                    .button = static_cast<MouseButton>(sdlEvent.button.button)
                };
                publish(mouseEvent, id, forwardGlobal);
                break;
            }
            case SDL_EVENT_MOUSE_BUTTON_UP: {
                const auto mouseEvent = MouseButtonReleasedEvent {
                    .button = static_cast<MouseButton>(sdlEvent.button.button)
                };
                publish(mouseEvent, id, forwardGlobal);
                break;
            }
            case SDL_EVENT_MOUSE_WHEEL: {
                const auto wheelEvent =
                    MouseWheelEvent { .x = sdlEvent.wheel.x,
                                      .y = sdlEvent.wheel.y };
                publish(wheelEvent, id, forwardGlobal);
                break;
            }
            case SDL_EVENT_TEXT_INPUT: {
                if (sdlEvent.text.text)
                {
                    TextInputEvent textEvent {};
                    textEvent.text = sdlEvent.text.text;
                    publish(std::move(textEvent), id, forwardGlobal);
                }
                break;
            }
            case SDL_EVENT_TEXT_EDITING: {
                if (sdlEvent.edit.text)
                {
                    TextEditingEvent editEvent {};
                    editEvent.text   = sdlEvent.edit.text;
                    editEvent.start  = sdlEvent.edit.start;
                    editEvent.length = sdlEvent.edit.length;
                    publish(std::move(editEvent), id, forwardGlobal);
                }
                break;
            }
            case SDL_EVENT_GAMEPAD_BUTTON_DOWN: {
                GamepadButtonPressedEvent event {};
                event.button =
                    static_cast<GamepadButton>(sdlEvent.gbutton.button);
                event.gamepad = sdlEvent.gbutton.which;
                publish(event, kNoWindowId, forwardGlobal);
                break;
            }
            case SDL_EVENT_GAMEPAD_BUTTON_UP: {
                GamepadButtonReleasedEvent event {};
                event.button =
                    static_cast<GamepadButton>(sdlEvent.gbutton.button);
                event.gamepad = sdlEvent.gbutton.which;
                publish(event, kNoWindowId, forwardGlobal);
                break;
            }
            case SDL_EVENT_GAMEPAD_ADDED: {
                SDL_Gamepad* gamepad = SDL_OpenGamepad(sdlEvent.gdevice.which);
                if (!gamepad)
                    break;
                // Already opened at window creation: drop the extra reference.
                if (std::ranges::find(gamepads, gamepad) != gamepads.end())
                    SDL_CloseGamepad(gamepad);
                else
                    gamepads.push_back(gamepad);
                break;
            }
            case SDL_EVENT_GAMEPAD_REMOVED: {
                // A removed id can no longer be opened, only looked up.
                SDL_Gamepad* gamepad =
                    SDL_GetGamepadFromID(sdlEvent.gdevice.which);
                if (gamepad && std::erase(gamepads, gamepad) != 0)
                    SDL_CloseGamepad(gamepad);
                break;
            }
            case SDL_EVENT_GAMEPAD_AXIS_MOTION: {
                GamepadAxisMotionEvent event {};
                event.axis    = static_cast<GamepadAxis>(sdlEvent.gaxis.axis);
                event.value   = std::max(-1.0, sdlEvent.gaxis.value / 32767.0);
                event.gamepad = sdlEvent.gaxis.which;
                publish(event, kNoWindowId, forwardGlobal);
                break;
            }
            default:
                break;
        }
    }

} // namespace FREYA_NAMESPACE
