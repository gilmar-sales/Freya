#pragma once

#include "Freya/Core/UiStyle.hpp"
#include "Freya/Events/Event.hpp"
#include "Freya/Math/Math.hpp"

#include <string>

namespace FREYA_NAMESPACE
{
    enum class UiEventType
    {
        HoverEnter,
        HoverLeave,
        FocusGained,
        FocusLost,
        Pressed,
        Released,
        Clicked,
        ValueChanged,
        Selected,
        Confirmed,
        Cancelled,
        Opened,
        Closed,
        DragStarted,
        DragEnded,
        Dropped,
        Error,
        Marker
    };

    struct UiInteractionEvent : Event
    {
        UiEventType type {};
        UiId        id {};
        UiWidget    widget {};
        std::string label, variant, tag;
        Vec2        position {};
        float       previousValue = 0, currentValue = 0;
    };

    struct UiAnimationEvent : Event
    {
        std::string animation, marker;
        float       seconds = 0;
    };
} // namespace FREYA_NAMESPACE
