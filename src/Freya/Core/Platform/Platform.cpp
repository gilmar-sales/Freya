#include "Freya/Platform/Clipboard.hpp"
#include "Freya/Platform/Paths.hpp"
#include "Freya/Platform/Platform.hpp"

#include "Freya/Core/Platform/SdlConversions.hpp"

#include <algorithm>

namespace FREYA_NAMESPACE
{
    namespace
    {
        bool HasVideo()
        {
            return (SDL_WasInit(SDL_INIT_VIDEO) & SDL_INIT_VIDEO) != 0;
        }

        std::filesystem::path FromUtf8(const char* text)
        {
            const std::string_view view(text);
            return std::filesystem::path(
                std::u8string(view.begin(), view.end()));
        }

        template <typename Query>
        MouseState QueryMouse(Query query)
        {
            MouseState state;
            state.buttons = query(&state.x, &state.y);
            return state;
        }
    } // namespace

    std::optional<std::string> Clipboard::GetText()
    {
        if (!HasVideo())
            return std::nullopt;
        char* raw = SDL_GetClipboardText();
        if (!raw)
            return std::nullopt;
        std::string text(raw);
        SDL_free(raw);
        return text;
    }

    bool Clipboard::SetText(const std::string_view text)
    {
        return HasVideo() && SDL_SetClipboardText(std::string(text).c_str());
    }

    bool Clipboard::HasText()
    {
        return HasVideo() && SDL_HasClipboardText();
    }

    std::filesystem::path Paths::PrefPath(const std::string& organization,
                                          const std::string& application)
    {
        char* raw =
            SDL_GetPrefPath(organization.c_str(), application.c_str());
        if (!raw)
            return {};
        auto path = FromUtf8(raw);
        SDL_free(raw);
        return path;
    }

    std::filesystem::path Paths::UserFolder(const UserFolderKind kind)
    {
        SDL_Folder folder = SDL_FOLDER_HOME;
        switch (kind)
        {
            case UserFolderKind::Home:
                folder = SDL_FOLDER_HOME;
                break;
            case UserFolderKind::Desktop:
                folder = SDL_FOLDER_DESKTOP;
                break;
            case UserFolderKind::Documents:
                folder = SDL_FOLDER_DOCUMENTS;
                break;
            case UserFolderKind::Downloads:
                folder = SDL_FOLDER_DOWNLOADS;
                break;
            case UserFolderKind::Music:
                folder = SDL_FOLDER_MUSIC;
                break;
            case UserFolderKind::Pictures:
                folder = SDL_FOLDER_PICTURES;
                break;
            case UserFolderKind::Videos:
                folder = SDL_FOLDER_VIDEOS;
                break;
        }
        const char* raw = SDL_GetUserFolder(folder);
        return raw ? FromUtf8(raw) : std::filesystem::path {};
    }

    bool Platform::OpenUrl(const std::string& url)
    {
        return SDL_OpenURL(url.c_str());
    }

    std::string Platform::Version()
    {
        const int version = SDL_GetVersion();
        return "SDL " + std::to_string(SDL_VERSIONNUM_MAJOR(version)) + "." +
               std::to_string(SDL_VERSIONNUM_MINOR(version)) + "." +
               std::to_string(SDL_VERSIONNUM_MICRO(version));
    }

    std::string Platform::GetError()
    {
        return SDL_GetError();
    }

    bool Platform::SetHint(const PlatformHint hint, const std::string& value)
    {
        const char* name = nullptr;
        switch (hint)
        {
            case PlatformHint::MouseFocusClickthrough:
                name = SDL_HINT_MOUSE_FOCUS_CLICKTHROUGH;
                break;
            case PlatformHint::MouseAutoCapture:
                name = SDL_HINT_MOUSE_AUTO_CAPTURE;
                break;
            case PlatformHint::ImeImplementedUi:
                name = SDL_HINT_IME_IMPLEMENTED_UI;
                break;
            case PlatformHint::AllowScreensaver:
                name = SDL_HINT_VIDEO_ALLOW_SCREENSAVER;
                break;
            case PlatformHint::GamepadBackgroundEvents:
                name = SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS;
                break;
        }
        return name && SDL_SetHint(name, value.c_str());
    }

    std::uint64_t Platform::Ticks()
    {
        return SDL_GetTicksNS();
    }

    std::string Platform::VideoDriver()
    {
        const char* driver = SDL_GetCurrentVideoDriver();
        return driver ? driver : "";
    }

    std::vector<DisplayInfo> Platform::GetDisplays()
    {
        std::vector<DisplayInfo> displays;
        int                      count = 0;
        SDL_DisplayID*           ids   = SDL_GetDisplays(&count);
        for (int i = 0; ids && i < count; ++i)
            displays.push_back(MakeDisplayInfo(ids[i]));
        SDL_free(ids);
        return displays;
    }

    std::optional<DisplayInfo> Platform::GetPrimaryDisplay()
    {
        auto info = MakeDisplayInfo(SDL_GetPrimaryDisplay());
        if (info.id == 0)
            return std::nullopt;
        return info;
    }

    MouseState Platform::GetMouseState()
    {
        return QueryMouse(SDL_GetMouseState);
    }

    MouseState Platform::GetGlobalMouseState()
    {
        return QueryMouse(SDL_GetGlobalMouseState);
    }

    MouseState Platform::GetRelativeMouseState()
    {
        return QueryMouse(SDL_GetRelativeMouseState);
    }

    std::vector<GamepadId> Platform::GetGamepads()
    {
        std::vector<GamepadId> result;
        int                    count = 0;
        SDL_JoystickID*        ids   = SDL_GetGamepads(&count);
        for (int i = 0; ids && i < count; ++i)
            if (SDL_GetGamepadFromID(ids[i]))
                result.push_back(ids[i]);
        SDL_free(ids);
        return result;
    }

    bool Platform::Rumble(const GamepadId gamepad, const float lowFrequency,
                          const float         highFrequency,
                          const std::uint32_t durationMs)
    {
        auto*      pad      = SDL_GetGamepadFromID(gamepad);
        const auto strength = [](const float value) {
            return static_cast<Uint16>(std::clamp(value, 0.f, 1.f) * 65535.f);
        };
        return pad && SDL_RumbleGamepad(pad, strength(lowFrequency),
                                        strength(highFrequency), durationMs);
    }

    std::optional<Vec3> Platform::GetSensorData(const GamepadId     gamepad,
                                                const GamepadSensor sensor)
    {
        auto*      pad  = SDL_GetGamepadFromID(gamepad);
        const auto type = sensor == GamepadSensor::Accelerometer
                              ? SDL_SENSOR_ACCEL
                              : SDL_SENSOR_GYRO;
        if (!pad || !SDL_GamepadHasSensor(pad, type))
            return std::nullopt;
        if (!SDL_GamepadSensorEnabled(pad, type) &&
            !SDL_SetGamepadSensorEnabled(pad, type, true))
            return std::nullopt;
        float data[3] {};
        if (!SDL_GetGamepadSensorData(pad, type, data, 3))
            return std::nullopt;
        return Vec3(data[0], data[1], data[2]);
    }
} // namespace FREYA_NAMESPACE
