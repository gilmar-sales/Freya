#pragma once

#include <cstdint>
#include <string>

namespace FREYA_NAMESPACE
{
    /// Position in desktop window coordinates.
    struct ScreenPoint
    {
        std::int32_t x = 0;
        std::int32_t y = 0;
    };

    /// Size in window coordinates (not pixels; see Window::GetPixelSize).
    struct ScreenSize
    {
        std::int32_t width  = 0;
        std::int32_t height = 0;
    };

    struct ScreenRect
    {
        std::int32_t x      = 0;
        std::int32_t y      = 0;
        std::int32_t width  = 0;
        std::int32_t height = 0;
    };

    /// Thickness of the OS frame around a window.
    struct WindowBorders
    {
        std::int32_t top    = 0;
        std::int32_t left   = 0;
        std::int32_t bottom = 0;
        std::int32_t right  = 0;
    };

    struct DisplayInfo
    {
        std::uint32_t id = 0; ///< 0 means no display
        std::string   name;
        ScreenRect    bounds;
        /// Bounds without taskbars, docks and menu bars.
        ScreenRect usableBounds;
        float      contentScale = 1.0f;
        float      pixelDensity = 1.0f;
        float      refreshRate  = 0.0f; ///< Hz, 0 when unknown
    };

    /// What a point of a borderless window does (Window::SetHitTest).
    enum class HitTestResult : std::uint8_t
    {
        Normal,
        Draggable,
        ResizeTopLeft,
        ResizeTop,
        ResizeTopRight,
        ResizeRight,
        ResizeBottomRight,
        ResizeBottom,
        ResizeBottomLeft,
        ResizeLeft,
    };
} // namespace FREYA_NAMESPACE
