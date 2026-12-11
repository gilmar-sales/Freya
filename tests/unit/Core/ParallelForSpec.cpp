#include "Freya/Internal/ParallelFor.hpp"

#include <gtest/gtest.h>

#include <atomic>
#include <cstdint>
#include <numeric>
#include <stdexcept>
#include <vector>

TEST(ParallelFor, CoversEveryIndexExactlyOnce)
{
    constexpr std::uint32_t    kCount = 100'003; // not a multiple of any grain
    std::vector<std::uint32_t> hits(kCount, 0);

    fra::ParallelFor(
        kCount, 1024,
        [&](std::uint32_t begin, std::uint32_t end, std::uint32_t) {
            for (auto i = begin; i < end; ++i)
                ++hits[i];
        });

    for (std::uint32_t i = 0; i < kCount; ++i)
        ASSERT_EQ(hits[i], 1u) << "index " << i;
}

TEST(ParallelFor, ChunkIndicesAreDenseAndDisjoint)
{
    constexpr std::uint32_t kCount = 50'000;
    constexpr std::uint32_t kGrain = 512;
    const auto              chunks = fra::ParallelForChunkCount(kCount, kGrain);
    std::vector<std::uint64_t> sums(chunks, 0);
    std::atomic<std::uint32_t> calls { 0 };

    fra::ParallelFor(
        kCount, kGrain,
        [&](std::uint32_t begin, std::uint32_t end, std::uint32_t chunk) {
            ASSERT_LT(chunk, chunks);
            for (auto i = begin; i < end; ++i)
                sums[chunk] += i;
            calls.fetch_add(1);
        });

    EXPECT_EQ(calls.load(), chunks);
    const auto total =
        std::accumulate(sums.begin(), sums.end(), std::uint64_t { 0 });
    EXPECT_EQ(total, std::uint64_t { kCount } * (kCount - 1) / 2);
}

TEST(ParallelFor, SmallRangesRunInlineAsOneChunk)
{
    EXPECT_EQ(fra::ParallelForChunkCount(0, 64), 0u);
    EXPECT_EQ(fra::ParallelForChunkCount(10, 64), 1u);

    std::uint32_t calls = 0;
    fra::ParallelFor(
        10, 64,
        [&](std::uint32_t begin, std::uint32_t end, std::uint32_t chunk) {
            EXPECT_EQ(begin, 0u);
            EXPECT_EQ(end, 10u);
            EXPECT_EQ(chunk, 0u);
            ++calls;
        });
    EXPECT_EQ(calls, 1u);
}

TEST(ParallelFor, RepeatedJobsDoNotInterfere)
{
    // Back-to-back jobs reuse the pool; a late worker must never run a
    // chunk of one job with another job's state.
    for (int round = 0; round < 200; ++round)
    {
        constexpr std::uint32_t    kCount = 8192;
        std::vector<std::uint32_t> hits(kCount, 0);
        fra::ParallelFor(
            kCount, 128,
            [&](std::uint32_t begin, std::uint32_t end, std::uint32_t) {
                for (auto i = begin; i < end; ++i)
                    ++hits[i];
            });
        for (std::uint32_t i = 0; i < kCount; ++i)
            ASSERT_EQ(hits[i], 1u) << "round " << round << " index " << i;
    }
}

TEST(ParallelFor, BodyExceptionIsRethrownAfterAllChunksFinish)
{
    constexpr std::uint32_t    kCount = 16'384;
    constexpr std::uint32_t    kGrain = 64;
    std::atomic<std::uint32_t> finished { 0 };

    EXPECT_THROW(
        fra::ParallelFor(
            kCount, kGrain,
            [&](std::uint32_t begin, std::uint32_t end, std::uint32_t) {
                if (begin == 0)
                    throw std::runtime_error("body failed");
                finished.fetch_add(end - begin);
            }),
        std::runtime_error);

    // Run only returned after every other chunk completed, so the body's
    // captured state is no longer referenced by the pool.
    EXPECT_GT(finished.load(), 0u);

    // The pool stays usable after a failed job.
    std::vector<std::uint32_t> hits(kCount, 0);
    fra::ParallelFor(
        kCount, kGrain,
        [&](std::uint32_t begin, std::uint32_t end, std::uint32_t) {
            for (auto i = begin; i < end; ++i)
                ++hits[i];
        });
    for (std::uint32_t i = 0; i < kCount; ++i)
        ASSERT_EQ(hits[i], 1u) << "index " << i;
}
