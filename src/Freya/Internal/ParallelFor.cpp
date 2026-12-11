#include "Freya/Internal/ParallelFor.hpp"

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <exception>
#include <mutex>
#include <thread>
#include <utility>
#include <vector>

namespace FREYA_NAMESPACE
{
    namespace
    {
        constexpr std::uint32_t kMaxWorkers = 7;

        std::uint32_t WorkerCount()
        {
            const auto hw = std::thread::hardware_concurrency();
            if (hw <= 1)
                return 0;
            return std::min<std::uint32_t>(hw - 1, kMaxWorkers);
        }

        class WorkerPool
        {
          public:
            using Body = std::function<void(
                std::uint32_t, std::uint32_t, std::uint32_t)>;

            WorkerPool()
            {
                const auto workers = WorkerCount();
                mThreads.reserve(workers);
                for (std::uint32_t i = 0; i < workers; ++i)
                    mThreads.emplace_back([this] { workerLoop(); });
            }

            ~WorkerPool()
            {
                {
                    std::lock_guard lock(mMutex);
                    mStop = true;
                }
                mWake.notify_all();
                for (auto& thread : mThreads)
                    thread.join();
            }

            void Run(const std::uint32_t count, const std::uint32_t chunks,
                     const Body& body)
            {
                // One job at a time; concurrent callers queue up here.
                std::lock_guard runLock(mRunMutex);
                {
                    std::lock_guard lock(mMutex);
                    mBody   = &body;
                    mCount  = count;
                    mChunks = chunks;
                    mError  = nullptr;
                    mNextChunk.store(0, std::memory_order_relaxed);
                    mRemaining.store(chunks, std::memory_order_relaxed);
                    ++mGeneration;
                }
                mWake.notify_all();

                runChunks();

                // Wait for all chunks AND for every worker that joined this
                // job to leave runChunks, so none touches the job state
                // after Run returns (the next Run rewrites it). This holds
                // even when a body threw: the error is rethrown only below.
                std::exception_ptr error;
                {
                    std::unique_lock lock(mMutex);
                    mDone.wait(lock, [&] {
                        return mRemaining.load(std::memory_order_acquire) ==
                                   0 &&
                               mActive == 0;
                    });
                    mBody = nullptr;
                    error = std::exchange(mError, nullptr);
                }
                if (error)
                    std::rethrow_exception(error);
            }

          private:
            // Runs chunks until none are left. A throwing body is recorded
            // (first error wins) instead of unwinding past the job state,
            // so every chunk is still accounted for and Run can wait safely.
            void runChunks()
            {
                for (;;)
                {
                    const auto chunk =
                        mNextChunk.fetch_add(1, std::memory_order_relaxed);
                    if (chunk >= mChunks)
                        return;
                    const auto begin = static_cast<std::uint32_t>(
                        (static_cast<std::uint64_t>(mCount) * chunk) / mChunks);
                    const auto end = static_cast<std::uint32_t>(
                        (static_cast<std::uint64_t>(mCount) * (chunk + 1)) /
                        mChunks);
                    try
                    {
                        (*mBody)(begin, end, chunk);
                    }
                    catch (...)
                    {
                        std::lock_guard lock(mMutex);
                        if (!mError)
                            mError = std::current_exception();
                    }
                    if (mRemaining.fetch_sub(1, std::memory_order_acq_rel) == 1)
                    {
                        std::lock_guard lock(mMutex);
                        mDone.notify_all();
                    }
                }
            }

            void workerLoop()
            {
                std::uint64_t seen = 0;
                for (;;)
                {
                    {
                        std::unique_lock lock(mMutex);
                        mWake.wait(lock, [&] {
                            return mStop || mGeneration != seen;
                        });
                        if (mStop)
                            return;
                        seen = mGeneration;
                        if (!mBody)
                            continue;
                        ++mActive;
                    }
                    runChunks();
                    {
                        std::lock_guard lock(mMutex);
                        --mActive;
                    }
                    mDone.notify_all();
                }
            }

            std::vector<std::thread> mThreads;
            std::mutex               mRunMutex;
            std::mutex               mMutex;
            std::condition_variable  mWake;
            std::condition_variable  mDone;
            bool                     mStop       = false;
            std::uint64_t            mGeneration = 0;
            std::uint32_t            mActive     = 0; ///< workers in a job
            std::exception_ptr       mError; ///< first error thrown by a body

            const Body*                mBody   = nullptr;
            std::uint32_t              mCount  = 0;
            std::uint32_t              mChunks = 0;
            std::atomic<std::uint32_t> mNextChunk { 0 };
            std::atomic<std::uint32_t> mRemaining { 0 };
        };

        WorkerPool& Pool()
        {
            static WorkerPool pool;
            return pool;
        }
    } // namespace

    std::uint32_t ParallelForChunkCount(const std::uint32_t count,
                                        const std::uint32_t minChunk)
    {
        if (count == 0)
            return 0;
        const auto grain     = std::max<std::uint32_t>(1u, minChunk);
        const auto maxChunks = std::max<std::uint32_t>(1u, count / grain);
        if (maxChunks <= 1 || WorkerCount() == 0)
            return 1;
        // A few chunks per thread smooths out uneven work.
        return std::min(maxChunks, (WorkerCount() + 1u) * 4u);
    }

    void ParallelFor(const std::uint32_t count, const std::uint32_t minChunk,
                     const std::function<void(std::uint32_t, std::uint32_t,
                                              std::uint32_t)>& body)
    {
        const auto chunks = ParallelForChunkCount(count, minChunk);
        if (chunks == 0)
            return;
        if (chunks == 1)
        {
            body(0, count, 0);
            return;
        }
        Pool().Run(count, chunks, body);
    }

} // namespace FREYA_NAMESPACE
