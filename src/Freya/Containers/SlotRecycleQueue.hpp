#pragma once

#include "Freya/Config.hpp"

#include <cstdint>
#include <mutex>
#include <utility>
#include <vector>

namespace FREYA_NAMESPACE
{
    /**
     * @brief Slot indices waiting for the GPU to release them (internal).
     *
     * A pool hands this to the Retire callbacks of its released assets through
     * an skr::Arc, so the callbacks never touch the pool itself and can run
     * after the pool is gone. Push comes from any thread; Drain is called by
     * the pool under its own lock and takes only this queue's mutex.
     */
    class SlotRecycleQueue
    {
      public:
        void Push(const std::uint32_t index)
        {
            std::lock_guard lock(mMutex);
            mIndices.push_back(index);
        }

        /// Calls fn(index) for every queued index and empties the queue.
        template <typename Fn>
        void Drain(Fn&& fn)
        {
            std::vector<std::uint32_t> ready;
            {
                std::lock_guard lock(mMutex);
                ready.swap(mIndices);
            }
            for (const auto index : ready)
                fn(index);
        }

      private:
        std::mutex                 mMutex;
        std::vector<std::uint32_t> mIndices;
    };
} // namespace FREYA_NAMESPACE
