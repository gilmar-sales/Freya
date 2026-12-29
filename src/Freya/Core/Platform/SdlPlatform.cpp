#include "Freya/Core/Platform/SdlPlatform.hpp"

#include "Freya/Core/Platform/SdlConversions.hpp"
#include "Freya/Internal/WindowNative.hpp"

#include <SDL3/SDL.h>
#include <SDL3/SDL_vulkan.h>

#include <cstdlib>
#include <string_view>
#include <vector>

namespace FREYA_NAMESPACE
{
    namespace
    {
        // FREYA_HEADLESS=1 creates windows hidden: the Vulkan surface and
        // swapchain still exist, but nothing is shown on screen. Unset or "0"
        // keeps the normal visible window.
        bool HeadlessRequested()
        {
            const char* value = std::getenv("FREYA_HEADLESS");
            return value && *value && std::string_view(value) != "0";
        }
    } // namespace

    SdlPlatform::SdlPlatform(const skr::Arc<skr::Logger<SdlPlatform>>& logger) :
        mLogger(logger)
    {
        // SDL turns SIGINT/SIGTERM into SDL_EVENT_QUIT, which stops the
        // application. It must not also follow the last window's close
        // request, or WindowCloseRequestedEvent::Cancel() would be ignored.
        SDL_SetHint(SDL_HINT_QUIT_ON_LAST_WINDOW_CLOSE, "0");

        mLogger->Assert(SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMEPAD),
                        "Failed to initialize SDL3");

        const auto vulkanLoad = SDL_Vulkan_LoadLibrary(nullptr);
        mLogger->LogTrace("Vulkan loaded: {}", vulkanLoad);
    }

    SdlPlatform::~SdlPlatform()
    {
        mWindowsById.clear();
        for (auto*& c : mCursors)
        {
            if (c)
            {
                SDL_DestroyCursor(c);
                c = nullptr;
            }
        }
        ClearCustomCursor();
        SDL_Vulkan_UnloadLibrary();
        SDL_Quit();
    }

    void* SdlPlatform::CreateNativeWindow(const NativeWindowDesc& desc,
                                          WindowOptions&          options)
    {
        auto windowFlags = SDL_WINDOW_VULKAN | SDL_WINDOW_RESIZABLE |
                           SDL_WINDOW_HIGH_PIXEL_DENSITY;

        options.title  = desc.title;
        options.width  = desc.width;
        options.height = desc.height;
        SetFlag(options.windowFlags, WindowFlags::Fullscreen,
                HasFlag(desc.windowFlags, WindowFlags::Fullscreen));
        SetFlag(options.windowFlags, WindowFlags::Borderless,
                HasFlag(desc.windowFlags, WindowFlags::Borderless));
        if (HasFlag(desc.windowFlags, WindowFlags::Borderless))
        {
            windowFlags |= SDL_WINDOW_BORDERLESS;
        }
        if (HasFlag(desc.windowFlags, WindowFlags::Maximized))
            windowFlags |= SDL_WINDOW_MAXIMIZED;
        if (HasFlag(desc.windowFlags, WindowFlags::NotResizable))
            windowFlags &= ~SDL_WINDOW_RESIZABLE;
        if (HasFlag(desc.windowFlags, WindowFlags::LowPixelDensity))
            windowFlags &= ~SDL_WINDOW_HIGH_PIXEL_DENSITY;

        const bool headless = HeadlessRequested();
        if (headless || HasFlag(desc.windowFlags, WindowFlags::Hidden))
        {
            windowFlags |= SDL_WINDOW_HIDDEN;
        }

        if (HasFlag(desc.windowFlags, WindowFlags::Fullscreen))
        {
            windowFlags |= SDL_WINDOW_FULLSCREEN;
        }
        else
        {
            const auto             displayId = SDL_GetPrimaryDisplay();
            const SDL_DisplayMode* mode = SDL_GetCurrentDisplayMode(displayId);

            if (mode && options.width == static_cast<std::uint32_t>(mode->w) &&
                options.height == static_cast<std::uint32_t>(mode->h))
            {
                mLogger->LogWarning(
                    "Window size matches display resolution, "
                    "reducing resolution to avoid forced fullscreen");

                SDL_Rect usableBounds;
                if (SDL_GetDisplayUsableBounds(displayId, &usableBounds))
                {
                    options.width  = usableBounds.w;
                    options.height = usableBounds.h - 46;
                }
                else
                {
                    options.width -= 10;
                    options.height -= 60;
                }
            }
        }

        auto* window = SDL_CreateWindow(
            options.title.c_str(), static_cast<int>(options.width),
            static_cast<int>(options.height), windowFlags);

        mLogger->Assert(window != nullptr, "Failed to create SDL3 Window");

        int width  = 0;
        int height = 0;
        SDL_GetWindowSizeInPixels(window, &width, &height);
        options.width  = static_cast<std::uint32_t>(width);
        options.height = static_cast<std::uint32_t>(height);

        mLogger->LogTrace(
            "Created native window {}x{} vsync={} hidden={}", options.width,
            options.height, HasFlag(options.windowFlags, WindowFlags::VSync),
            headless);

        return window;
    }

    void SdlPlatform::DestroyNativeWindow(void* nativeWindow)
    {
        if (!nativeWindow)
            return;

        auto* window = static_cast<SDL_Window*>(nativeWindow);
        DetachWindow(nativeWindow);
        SDL_DestroyWindow(window);
    }

    void SdlPlatform::AttachWindow(void* nativeWindow, void* windowToken)
    {
        if (!nativeWindow || !windowToken)
            return;

        const auto id = SDL_GetWindowID(static_cast<SDL_Window*>(nativeWindow));
        mWindowsById[id] = windowToken;
    }

    void SdlPlatform::DetachWindow(void* nativeWindow)
    {
        if (!nativeWindow)
            return;

        const auto id = SDL_GetWindowID(static_cast<SDL_Window*>(nativeWindow));
        mWindowsById.erase(id);
    }

    float SdlPlatform::GetDisplayContentScale(void* nativeWindow) const
    {
        if (!nativeWindow)
            return 1.0f;

        const SDL_DisplayID displayId =
            SDL_GetDisplayForWindow(static_cast<SDL_Window*>(nativeWindow));
        return SDL_GetDisplayContentScale(displayId);
    }

    void SdlPlatform::SetNativeEventObserver(const NativeEventObserver observer,
                                             void*                     user)
    {
        mEventObserver = observer;
        mEventUser     = user;
    }

    void SdlPlatform::PumpEvents()
    {
        SDL_Event sdlEvent;
        while (SDL_PollEvent(&sdlEvent))
        {
            if (mEventObserver)
                mEventObserver(&sdlEvent, mEventUser);

            const auto type = sdlEvent.type;
            const bool broadcast =
                type == SDL_EVENT_QUIT ||
                (type >= SDL_EVENT_DISPLAY_FIRST &&
                 type <= SDL_EVENT_DISPLAY_LAST) ||
                type == SDL_EVENT_GAMEPAD_BUTTON_DOWN ||
                type == SDL_EVENT_GAMEPAD_BUTTON_UP ||
                type == SDL_EVENT_GAMEPAD_ADDED ||
                type == SDL_EVENT_GAMEPAD_REMOVED ||
                type == SDL_EVENT_GAMEPAD_AXIS_MOTION ||
                type == SDL_EVENT_CLIPBOARD_UPDATE ||
                type == SDL_EVENT_KEYBOARD_ADDED ||
                type == SDL_EVENT_KEYBOARD_REMOVED ||
                type == SDL_EVENT_MOUSE_ADDED ||
                type == SDL_EVENT_MOUSE_REMOVED;
            if (broadcast)
            {
                // Not window-scoped; fan out, but tell application-wide
                // subscribers only once. Snapshot: a listener may open or
                // close windows.
                std::vector<void*> tokens;
                tokens.reserve(mWindowsById.size());
                for (const auto& [id, token] : mWindowsById)
                    tokens.push_back(token);
                bool first = true;
                for (auto* token : tokens)
                {
                    Window::Impl::DispatchEvent(
                        static_cast<Window::Impl*>(token), sdlEvent, first);
                    first = false;
                }
                continue;
            }

            std::uint32_t windowId = 0;
            if (type >= SDL_EVENT_WINDOW_FIRST && type <= SDL_EVENT_WINDOW_LAST)
                windowId = sdlEvent.window.windowID;
            else
                switch (type)
                {
                    case SDL_EVENT_KEY_DOWN:
                    case SDL_EVENT_KEY_UP:
                        windowId = sdlEvent.key.windowID;
                        break;
                    case SDL_EVENT_MOUSE_MOTION:
                        windowId = sdlEvent.motion.windowID;
                        break;
                    case SDL_EVENT_MOUSE_BUTTON_DOWN:
                    case SDL_EVENT_MOUSE_BUTTON_UP:
                        windowId = sdlEvent.button.windowID;
                        break;
                    case SDL_EVENT_MOUSE_WHEEL:
                        windowId = sdlEvent.wheel.windowID;
                        break;
                    case SDL_EVENT_TEXT_INPUT:
                        windowId = sdlEvent.text.windowID;
                        break;
                    case SDL_EVENT_TEXT_EDITING:
                        windowId = sdlEvent.edit.windowID;
                        break;
                    case SDL_EVENT_DROP_BEGIN:
                    case SDL_EVENT_DROP_FILE:
                    case SDL_EVENT_DROP_TEXT:
                    case SDL_EVENT_DROP_COMPLETE:
                        windowId = sdlEvent.drop.windowID;
                        break;
                    default:
                        continue;
                }

            const auto it = mWindowsById.find(windowId);
            if (it == mWindowsById.end())
                continue;

            Window::Impl::DispatchEvent(
                static_cast<Window::Impl*>(it->second), sdlEvent);
        }
    }

    void SdlPlatform::WaitEvents()
    {
        // Leaves the event queued for the next PumpEvents.
        SDL_WaitEvent(nullptr);
    }

    void SdlPlatform::StartTextInput(void* nativeWindow)
    {
        if (auto* window = static_cast<SDL_Window*>(nativeWindow))
            SDL_StartTextInput(window);
    }

    void SdlPlatform::StopTextInput(void* nativeWindow)
    {
        if (auto* window = static_cast<SDL_Window*>(nativeWindow))
            SDL_StopTextInput(window);
    }

    SDL_Cursor* SdlPlatform::ensureCursor(SystemCursor cursor)
    {
        const auto i = static_cast<std::uint8_t>(cursor);
        if (i >= 7)
            return nullptr;
        if (mCursors[i])
            return mCursors[i];
        SDL_SystemCursor sys = SDL_SYSTEM_CURSOR_DEFAULT;
        switch (cursor)
        {
            case SystemCursor::Hand:
                sys = SDL_SYSTEM_CURSOR_POINTER;
                break;
            case SystemCursor::Move:
                sys = SDL_SYSTEM_CURSOR_MOVE;
                break;
            case SystemCursor::NotAllowed:
                sys = SDL_SYSTEM_CURSOR_NOT_ALLOWED;
                break;
            case SystemCursor::IBeam:
                sys = SDL_SYSTEM_CURSOR_TEXT;
                break;
            case SystemCursor::HSize:
                sys = SDL_SYSTEM_CURSOR_EW_RESIZE;
                break;
            case SystemCursor::VSize:
                sys = SDL_SYSTEM_CURSOR_NS_RESIZE;
                break;
            case SystemCursor::Arrow:
            default:
                sys = SDL_SYSTEM_CURSOR_DEFAULT;
                break;
        }
        mCursors[i] = SDL_CreateSystemCursor(sys);
        return mCursors[i];
    }

    void SdlPlatform::SetSystemCursor(SystemCursor cursor)
    {
        if (mCustomCursor || cursor == mCurrentCursor)
            return;
        if (auto* c = ensureCursor(cursor))
        {
            SDL_SetCursor(c);
            mCurrentCursor = cursor;
        }
    }

    void SdlPlatform::SetTextInputArea(void*             nativeWindow,
                                       const ScreenRect& area)
    {
        SetSdlTextInputArea(static_cast<SDL_Window*>(nativeWindow), area);
    }

    void SdlPlatform::SetCursorVisible(const bool visible)
    {
        if (visible)
            SDL_ShowCursor();
        else
            SDL_HideCursor();
    }

    bool SdlPlatform::SetCustomCursor(
        const std::span<const std::uint8_t> rgba, const std::uint32_t width,
        const std::uint32_t height, const std::int32_t hotX,
        const std::int32_t hotY)
    {
        if (width == 0 || height == 0 ||
            rgba.size() < std::size_t { width } * height * 4)
            return false;

        auto* surface = SDL_CreateSurfaceFrom(
            static_cast<int>(width), static_cast<int>(height),
            SDL_PIXELFORMAT_RGBA32, const_cast<std::uint8_t*>(rgba.data()),
            static_cast<int>(width * 4));
        if (!surface)
            return false;
        auto* cursor = SDL_CreateColorCursor(surface, hotX, hotY);
        SDL_DestroySurface(surface);
        if (!cursor)
            return false;

        SDL_SetCursor(cursor);
        if (mCustomCursor)
            SDL_DestroyCursor(mCustomCursor);
        mCustomCursor = cursor;
        return true;
    }

    void SdlPlatform::ClearCustomCursor()
    {
        if (!mCustomCursor)
            return;
        auto* previous = ensureCursor(mCurrentCursor);
        SDL_SetCursor(previous ? previous : SDL_GetDefaultCursor());
        SDL_DestroyCursor(mCustomCursor);
        mCustomCursor = nullptr;
    }

} // namespace FREYA_NAMESPACE
