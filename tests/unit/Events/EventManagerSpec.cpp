#include <Freya/Events/ApplicationEvents.hpp>
#include <Freya/Events/EventManager.hpp>
#include <Freya/Events/Keyboard.hpp>

#include <Skirnir/Skirnir.hpp>
#include <atomic>
#include <chrono>
#include <future>
#include <thread>
#include <vector>

#include <gtest/gtest.h>

TEST(EventManager, GetEventIdStablePerTypeAndUniqueAcrossTypes)
{
    const auto pressed  = fra::GetEventId<fra::KeyPressedEvent>();
    const auto pressed2 = fra::GetEventId<fra::KeyPressedEvent>();
    const auto released = fra::GetEventId<fra::KeyReleasedEvent>();

    EXPECT_EQ(pressed, pressed2);
    EXPECT_NE(pressed, released);
}

TEST(EventManager, DeliversAndUnsubscribesListeners)
{
    fra::EventManager events;
    int               pressed  = 0;
    int               released = 0;

    const auto pressSub = events.Subscribe<fra::KeyPressedEvent>(
        [&](fra::KeyPressedEvent&) { ++pressed; });
    events.Subscribe<fra::KeyReleasedEvent>([&](fra::KeyReleasedEvent&) {
        ++released;
    });

    events.Send(fra::KeyPressedEvent {});
    events.Send(fra::KeyReleasedEvent {});
    EXPECT_EQ(pressed, 1);
    EXPECT_EQ(released, 1);

    events.Unsubscribe<fra::KeyPressedEvent>(pressSub);
    events.Send(fra::KeyPressedEvent {});
    events.Send(fra::KeyReleasedEvent {});
    EXPECT_EQ(pressed, 1);
    EXPECT_EQ(released, 2);
}

TEST(EventManager, DestructorReleasesPublishers)
{
    int calls = 0;
    {
        fra::EventManager events;
        events.Subscribe<fra::KeyPressedEvent>([&](fra::KeyPressedEvent&) {
            ++calls;
        });
        events.Send(fra::KeyPressedEvent {});
    }
    EXPECT_EQ(calls, 1);
}

namespace
{
    // Runs `work` on a helper thread and reports whether it finished in time.
    // A deadlock leaves the helper blocked; the test fails and the process
    // exits without waiting for it.
    template <typename Fn>
    bool FinishesWithin(std::chrono::milliseconds limit, Fn work)
    {
        auto done = skr::MakeArc<std::promise<void>>();
        auto fut  = done->get_future();
        std::thread([done, work = std::move(work)]() mutable {
            work();
            done->set_value();
        }).detach();
        return fut.wait_for(limit) == std::future_status::ready;
    }
} // namespace

TEST(EventManager, ListenerMayUnsubscribeItselfWithoutDeadlock)
{
    // Regression: Publisher::Publish held its mutex while invoking listeners,
    // so a listener calling Unsubscribe on the same event type deadlocked.
    auto events = skr::MakeArc<fra::EventManager>();
    auto sub    = skr::MakeArc<fra::EventSubscription>(0);
    int  calls  = 0;

    *sub = events->Subscribe<fra::KeyPressedEvent>(
        [events, sub, &calls](fra::KeyPressedEvent&) {
            ++calls;
            events->Unsubscribe<fra::KeyPressedEvent>(*sub);
        });

    const bool finished = FinishesWithin(std::chrono::seconds(5), [events] {
        events->Send(fra::KeyPressedEvent {});
    });
    ASSERT_TRUE(finished) << "Send deadlocked when a listener unsubscribed";
    EXPECT_EQ(calls, 1);
}

TEST(EventManager, ListenerMaySubscribeNewListenerWithoutDeadlock)
{
    // Regression: same mutex re-entry as above, via Subscribe.
    auto events = skr::MakeArc<fra::EventManager>();
    auto added  = skr::MakeArc<std::atomic<int>>(0);

    events->Subscribe<fra::KeyPressedEvent>(
        [events, added](fra::KeyPressedEvent&) {
            events->Subscribe<fra::KeyPressedEvent>(
                [added](fra::KeyPressedEvent&) {});
            added->fetch_add(1);
        });

    const bool finished = FinishesWithin(std::chrono::seconds(5), [events] {
        events->Send(fra::KeyPressedEvent {});
    });
    ASSERT_TRUE(finished) << "Send deadlocked when a listener subscribed";
    EXPECT_EQ(added->load(), 1);
}

TEST(EventManager, ConcurrentSubscribeAndSendAreSafe)
{
    // Regression: EventManager::GetPublisher inserted into mPublishers
    // without any lock, so concurrent first-time Subscribe calls raced on the
    // unordered_map. Run under ThreadSanitizer to observe the race directly.
    constexpr int kThreads   = 8;
    constexpr int kPerThread = 200;

    fra::EventManager        events;
    std::atomic<int>         delivered { 0 };
    std::vector<std::thread> workers;
    workers.reserve(kThreads);
    for (int t = 0; t < kThreads; ++t)
    {
        workers.emplace_back([&events, &delivered] {
            for (int i = 0; i < kPerThread; ++i)
            {
                events.Subscribe<fra::KeyPressedEvent>(
                    [&delivered](fra::KeyPressedEvent&) {
                        delivered.fetch_add(1);
                    });
                events.Send(fra::KeyPressedEvent {});
            }
        });
    }
    for (auto& w : workers)
        w.join();

    // Every Send delivers to all listeners subscribed at that moment; at least
    // the final Send in each thread observed its own listener.
    EXPECT_GE(delivered.load(), kThreads);
    events.Send(fra::KeyPressedEvent {});
    EXPECT_GT(delivered.load(), 0);
}

TEST(ApplicationEvents, SubscribeWindowFiltersBySourceAndUnsubscribes)
{
    fra::ApplicationEvents events;
    int                    matched = 0;
    const auto             sub = events.SubscribeWindow<fra::KeyPressedEvent>(
        7, [&](const fra::KeyPressedEvent&) { ++matched; });

    fra::KeyPressedEvent event {};
    events.Send(event);
    event.windowId = 8;
    events.Send(event);
    EXPECT_EQ(matched, 0);

    event.windowId = 7;
    events.Send(event);
    EXPECT_EQ(matched, 1);

    events.Unsubscribe<fra::KeyPressedEvent>(sub);
    events.Send(event);
    EXPECT_EQ(matched, 1);
}
