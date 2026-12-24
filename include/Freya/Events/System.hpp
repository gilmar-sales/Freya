#pragma once

#include "Freya/Events/Event.hpp"

#include <cstdint>

/**
 * Events with no source window: windowId is kNoWindowId, every window's
 * EventManager receives them, and ApplicationEvents receives them once.
 */
namespace FREYA_NAMESPACE
{
    struct DisplayAddedEvent : Event
    {
        std::uint32_t display = 0; ///< DisplayInfo::id
    };

    struct DisplayRemovedEvent : Event
    {
        std::uint32_t display = 0;
    };

    /// A display moved or changed its desktop mode or content scale.
    struct DisplayChangedEvent : Event
    {
        std::uint32_t display = 0;
    };

    /// The system clipboard changed.
    struct ClipboardUpdateEvent : Event
    {
    };

    struct KeyboardAddedEvent : Event
    {
        std::uint32_t device = 0;
    };

    struct KeyboardRemovedEvent : Event
    {
        std::uint32_t device = 0;
    };

    struct MouseAddedEvent : Event
    {
        std::uint32_t device = 0;
    };

    struct MouseRemovedEvent : Event
    {
        std::uint32_t device = 0;
    };
} // namespace FREYA_NAMESPACE
