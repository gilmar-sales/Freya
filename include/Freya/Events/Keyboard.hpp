#pragma once

#include "Freya/Events/Event.hpp"
#include "Freya/Events/KeyCode.hpp"

#include <cstdint>
#include <string>

namespace FREYA_NAMESPACE
{
    /**
     * @brief Modifier keys held during a key event (bitmask).
     */
    enum class KeyModifiers : std::uint8_t
    {
        None  = 0,
        Shift = 1u,
        Ctrl  = 2u,
        Alt   = 4u,
        /// Windows / Command / Super key.
        Gui = 8u
    };

    constexpr KeyModifiers operator|(const KeyModifiers a, const KeyModifiers b)
    {
        return static_cast<KeyModifiers>(
            static_cast<std::uint8_t>(a) | static_cast<std::uint8_t>(b));
    }

    constexpr bool HasModifier(const KeyModifiers set,
                               const KeyModifiers modifier)
    {
        return (static_cast<std::uint8_t>(set) &
                static_cast<std::uint8_t>(modifier)) != 0;
    }

    /**
     * @brief Event fired when a key is pressed.
     *
     * @param key Scancode of pressed key
     */
    struct KeyPressedEvent : Event
    {
        KeyCode key;
        /// The key under the active keyboard layout, for letters and digits
        /// (Ctrl+C on AZERTY or Dvorak). Equal to `key` for every other key;
        /// Unknown on events an application builds without it. Use `key` for
        /// position-based bindings (WASD) and this for shortcuts.
        KeyCode      layoutKey = KeyCode::Unknown;
        KeyModifiers modifiers = KeyModifiers::None;
        /// True for the OS auto-repeat of a held key.
        bool repeat = false;
    };

    /**
     * @brief Event fired when a key is released.
     *
     * @param key Scancode of released key
     */
    struct KeyReleasedEvent : Event
    {
        KeyCode key;
        /// See KeyPressedEvent::layoutKey.
        KeyCode      layoutKey = KeyCode::Unknown;
        KeyModifiers modifiers = KeyModifiers::None;
    };

    /**
     * @brief UTF-8 text committed by the OS (IME / keyboard).
     */
    struct TextInputEvent : Event
    {
        std::string text;
    };

    /**
     * @brief IME composition in progress (optional).
     */
    struct TextEditingEvent : Event
    {
        std::string  text;
        std::int32_t start  = 0;
        std::int32_t length = 0;
    };
} // namespace FREYA_NAMESPACE
