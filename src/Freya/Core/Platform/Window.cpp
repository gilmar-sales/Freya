#include "Freya/Core/Window.hpp"

#include "Freya/Core/IPlatform.hpp"
#include "Freya/Events/Events.hpp"
#include "Freya/Internal/WindowNative.hpp"

#include <SDL3/SDL_events.h>

#include <algorithm>
#include <limits>
#include <sstream>
#include <vector>

namespace FREYA_NAMESPACE
{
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
        if (!mImpl || !mImpl->running)
            return;

        mImpl->running = false;
        if (mImpl->platform && mImpl->window)
        {
            mImpl->platform->DestroyNativeWindow(mImpl->window);
            mImpl->window = nullptr;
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
    }

    void Window::SetWindowFlags(WindowFlags flags)
    {
        const bool fullscreen = HasFlag(flags, WindowFlags::Fullscreen);
        const bool borderless = HasFlag(flags, WindowFlags::Borderless);
        mImpl->freyaOptions->windowFlags = flags;
        if (!mImpl->window)
            return;
        SDL_SetWindowFullscreen(mImpl->window, fullscreen);
        SDL_SetWindowBordered(mImpl->window, !borderless);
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
                running = false;
                if (platform && window)
                {
                    platform->DestroyNativeWindow(window);
                    window = nullptr;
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
                const auto keyEvent = KeyPressedEvent {
                    .key = static_cast<KeyCode>(sdlEvent.key.scancode)
                };
                publish(keyEvent, id, forwardGlobal);
                break;
            }
            case SDL_EVENT_KEY_UP: {
                const auto keyEvent = KeyReleasedEvent {
                    .key = static_cast<KeyCode>(sdlEvent.key.scancode)
                };
                publish(keyEvent, id, forwardGlobal);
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
                const auto gamePadEvent = GamepadButtonPressedEvent {
                    .button =
                        static_cast<GamepadButton>(sdlEvent.gbutton.button)
                };
                publish(gamePadEvent, kNoWindowId, forwardGlobal);
                break;
            }
            case SDL_EVENT_GAMEPAD_ADDED: {
                SDL_Gamepad* gamepad = SDL_OpenGamepad(sdlEvent.gdevice.which);
                if (gamepad)
                {
                    gamepads.push_back(gamepad);
                }
                break;
            }
            case SDL_EVENT_GAMEPAD_REMOVED: {
                if (auto gamepad = SDL_OpenGamepad(sdlEvent.gdevice.which))
                {
                    SDL_CloseGamepad(gamepad);
                    const auto it = std::ranges::find(gamepads, gamepad);
                    if (it != gamepads.end())
                        gamepads.erase(it);
                }
                break;
            }
            case SDL_EVENT_GAMEPAD_BUTTON_UP: {
                const auto gamePadEvent = GamepadButtonReleasedEvent {
                    .button =
                        static_cast<GamepadButton>(sdlEvent.gbutton.button)
                };
                publish(gamePadEvent, kNoWindowId, forwardGlobal);
                break;
            }
            case SDL_EVENT_GAMEPAD_AXIS_MOTION: {
                const auto gamePadEvent = GamepadAxisMotionEvent {
                    .axis  = static_cast<GamepadAxis>(sdlEvent.gaxis.axis),
                    .value = static_cast<double>(sdlEvent.gaxis.value) /
                             std::numeric_limits<std::int16_t>::max()
                };
                publish(gamePadEvent, kNoWindowId, forwardGlobal);
                break;
            }
            default:
                break;
        }
    }

} // namespace FREYA_NAMESPACE
