#pragma once

#include <memory>
#include <mutex>
#include <unordered_map>

#include "Freya/Events/Events.hpp"
#include "Freya/Events/Publisher.hpp"

namespace FREYA_NAMESPACE
{
    /**
     * @brief Pub/sub event dispatcher for type-safe event handling.
     *
     * Thread-safe: the publisher map is guarded by a mutex. Publishers are
     * never removed before the manager is destroyed, so the pointer returned
     * by FindPublisher stays valid after the lock is released.
     */
    class EventManager
    {
      public:
        template <typename T>
            requires IsEvent<T>
        EventSubscription Subscribe(auto&& listener)
        {
            return GetPublisher<T>()->Subscribe(
                std::forward<decltype(listener)>(listener));
        }

        template <typename T>
            requires IsEvent<T>
        void Unsubscribe(EventSubscription subscription)
        {
            if (auto* publisher = FindPublisher<T>())
                publisher->Unsubscribe(subscription);
        }

        template <typename T>
            requires IsEvent<T>
        void Send(T event)
        {
            if (auto* publisher = FindPublisher<T>())
                publisher->Publish(event);
        }

      private:
        template <typename T>
            requires IsEvent<T>
        Publisher<T>* GetPublisher()
        {
            std::lock_guard lock { mMutex };
            auto&           slot = mPublishers[GetEventId<T>()];
            if (!slot)
                slot = std::make_unique<Publisher<T>>();
            return static_cast<Publisher<T>*>(slot.get());
        }

        template <typename T>
            requires IsEvent<T>
        Publisher<T>* FindPublisher()
        {
            std::lock_guard lock { mMutex };
            const auto      it = mPublishers.find(GetEventId<T>());
            return it == mPublishers.end()
                       ? nullptr
                       : static_cast<Publisher<T>*>(it->second.get());
        }

        std::mutex                                               mMutex;
        std::unordered_map<EventId, std::unique_ptr<IPublisher>> mPublishers;
    };
} // namespace FREYA_NAMESPACE
