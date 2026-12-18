#include "Freya/Core/UiContext.hpp"

#include <utility>

namespace FREYA_NAMESPACE
{
    void UiContext::SetEventsEnabled(bool enabled)
    {
        mEventsEnabled = enabled;
        if (!enabled)
        {
            mEdges.clear();
            mPendingEvents.clear();
            mMarkers.clear();
            mDragEvent = {};
            mEventTag.clear();
            mSuppressNext = false;
        }
    }

    void UiContext::Notify(UiEventType type, std::string_view tag)
    {
        if (!mBoundEvents || !mEventsEnabled)
            return;
        UiInteractionEvent e {};
        e.type   = type;
        e.id     = HashId(tag);
        e.widget = UiWidget::Menu;
        e.tag    = tag;
        mPendingEvents.push_back(std::move(e));
    }

    void UiContext::AnimationMarker(std::string_view animation,
                                    std::string_view marker, float seconds,
                                    float previous, float current)
    {
        if (mEventsEnabled && mBoundEvents && previous < seconds &&
            seconds <= current)
            mMarkers.push_back(
                { {}, std::string(animation), std::string(marker), seconds });
    }

    void UiContext::Observe(UiWidget kind, UiId id, UiRect rect,
                            std::string_view label, bool hover, bool action,
                            float before, float after)
    {
        const bool suppressed = std::exchange(mSuppressNext, false);
        auto       tag        = std::exchange(mEventTag, {});
        if (!mBoundEvents || !mEventsEnabled)
            return;
        if (suppressed || IsDisabled())
        {
            mEdges.erase(id);
            return;
        }
        const bool focus = id == mFocusId;
        if (!hover && !focus && !action && !mEdges.contains(id))
            return;
        auto& edge      = mEdges[id];
        auto& e         = edge.event;
        e.id            = id;
        e.widget        = kind;
        e.label         = label;
        e.variant       = mVariant;
        e.tag           = tag;
        e.position      = rect.Center();
        e.previousValue = before;
        e.currentValue  = after;
        edge.seen       = true;
        auto emit       = [&](UiEventType type) {
            e.type = type;
            mPendingEvents.push_back(e);
        };
        if (edge.hovered != hover)
            emit(hover ? UiEventType::HoverEnter : UiEventType::HoverLeave);
        if (edge.focused != focus)
            emit(focus ? UiEventType::FocusGained : UiEventType::FocusLost);
        edge.hovered       = hover;
        edge.focused       = focus;
        constexpr int left = static_cast<int>(MouseButton::Left);
        if (hover && mMouseClicked[left])
        {
            edge.pressed = true;
            emit(UiEventType::Pressed);
        }
        if (edge.pressed && mMouseReleased[left])
        {
            edge.pressed = false;
            emit(UiEventType::Released);
        }
        if (!action)
            return;
        switch (kind)
        {
            case UiWidget::ComboBox:
            case UiWidget::Slider:
            case UiWidget::Checkbox:
            case UiWidget::Toggle:
                emit(UiEventType::ValueChanged);
                break;
            case UiWidget::Selectable:
            case UiWidget::Radio:
                emit(UiEventType::Selected);
                break;
            case UiWidget::Window:
            case UiWidget::Header:
                emit(after ? UiEventType::Opened : UiEventType::Closed);
                break;
            case UiWidget::TextInput:
                emit(UiEventType::Confirmed);
                break;
            default:
                emit(UiEventType::Clicked);
                break;
        }
    }

    void UiContext::FlushEvents()
    {
        mSuppressNext = false;
        mEventTag.clear();
        if (!mBoundEvents || !mEventsEnabled)
            return;
        for (auto it = mEdges.begin(); it != mEdges.end();)
        {
            auto& a = it->second;
            if (!a.seen)
            {
                auto emit = [&](UiEventType type) {
                    a.event.type = type;
                    mPendingEvents.push_back(a.event);
                };
                if (a.hovered)
                    emit(UiEventType::HoverLeave);
                if (a.focused)
                    emit(UiEventType::FocusLost);
                if (a.pressed)
                    emit(UiEventType::Cancelled);
            }
            if (!a.seen || !(a.hovered || a.focused || a.pressed))
                it = mEdges.erase(it);
            else
            {
                a.seen = false;
                ++it;
            }
        }
        if (!mDrag.active && mDragEvent.id)
        {
            mDragEvent.type = UiEventType::DragEnded;
            mPendingEvents.push_back(std::exchange(mDragEvent, {}));
        }
        // Callbacks can change subscriptions or queue events for the next
        // frame.
        auto* manager = mBoundEvents;
        auto  events  = std::exchange(mPendingEvents, {});
        auto  markers = std::exchange(mMarkers, {});
        for (auto& e : events)
            if (mBoundEvents == manager && mEventsEnabled)
                manager->Send(std::move(e));
        for (auto& e : markers)
            if (mBoundEvents == manager && mEventsEnabled)
                manager->Send(std::move(e));
    }
} // namespace FREYA_NAMESPACE
