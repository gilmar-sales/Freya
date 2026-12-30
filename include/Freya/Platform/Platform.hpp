#pragma once

#include "Freya/Export.hpp"

#include "Freya/Events/Gamepad.hpp"
#include "Freya/Events/Mouse.hpp"
#include "Freya/Math/Math.hpp"
#include "Freya/Platform/Display.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace FREYA_NAMESPACE
{
    struct MouseState
    {
        float         x       = 0.f;
        float         y       = 0.f;
        std::uint32_t buttons = 0; ///< One bit per MouseButton

        [[nodiscard]] bool IsDown(const MouseButton button) const
        {
            return (buttons &
                    (1u << (static_cast<std::uint32_t>(button) - 1u))) != 0;
        }
    };

    /// Closed list of the platform hints an application may set.
    enum class PlatformHint : std::uint8_t
    {
        /// "1": the click that focuses a window is also delivered.
        MouseFocusClickthrough,
        /// "1": keep capturing the mouse while a button is held.
        MouseAutoCapture,
        /// "composition", "candidates": IME parts the application draws.
        ImeImplementedUi,
        /// "1": the screensaver may start while the application runs.
        AllowScreensaver,
        /// "1": gamepads report input while no window has focus.
        GamepadBackgroundEvents,
    };

    enum class GamepadSensor : std::uint8_t
    {
        Accelerometer, ///< m/s^2
        Gyroscope,     ///< rad/s
    };

    /**
     * @brief Process-wide system services. Call from the main thread.
     */
    class FRA_API Platform
    {
      public:
        static bool OpenUrl(const std::string& url);
        /// Version of the platform library, for diagnostics.
        [[nodiscard]] static std::string Version();
        /// Last platform error, empty when none.
        [[nodiscard]] static std::string GetError();
        static bool SetHint(PlatformHint hint, const std::string& value);
        /// Monotonic nanoseconds.
        [[nodiscard]] static std::uint64_t Ticks();

        /// "wayland", "x11", "windows"...; empty before initialization.
        [[nodiscard]] static std::string                VideoDriver();
        [[nodiscard]] static std::vector<DisplayInfo>   GetDisplays();
        [[nodiscard]] static std::optional<DisplayInfo> GetPrimaryDisplay();

        /// Position relative to the window with mouse focus, in window units.
        [[nodiscard]] static MouseState GetMouseState();
        /// Position in desktop coordinates.
        [[nodiscard]] static MouseState GetGlobalMouseState();
        /// x/y are the motion since the previous call.
        [[nodiscard]] static MouseState GetRelativeMouseState();

        /// Gamepads opened by Freya.
        [[nodiscard]] static std::vector<GamepadId> GetGamepads();
        /// Strengths are 0..1. False when the pad cannot rumble.
        static bool Rumble(GamepadId gamepad, float lowFrequency,
                           float highFrequency, std::uint32_t durationMs);
        /// Enables the sensor on first use; nullopt when the pad has none.
        [[nodiscard]] static std::optional<Vec3> GetSensorData(
            GamepadId gamepad, GamepadSensor sensor);
    };
} // namespace FREYA_NAMESPACE
