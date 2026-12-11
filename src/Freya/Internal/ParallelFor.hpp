#pragma once

#include "Freya/Config.hpp"

#include <cstdint>
#include <functional>

namespace FREYA_NAMESPACE
{
    /**
     * @brief Splits [0, count) into contiguous chunks and runs them on a
     * shared pool of persistent worker threads plus the calling thread.
     *
     * Blocks until every chunk has finished. If a body throws, the first
     * exception is rethrown here after all chunks have stopped. Ranges smaller
     * than `minChunk` (or a machine with a single hardware thread) run inline,
     * so small scenes pay nothing. `body(begin, end, chunkIndex)` must be
     * safe to run concurrently for disjoint ranges; `chunkIndex` is in
     * [0, ParallelForChunkCount(count, minChunk)) and lets callers keep
     * per-chunk partial results without locks.
     *
     * Not re-entrant: do not call ParallelFor from inside `body`.
     */
    void ParallelFor(std::uint32_t count, std::uint32_t minChunk,
                     const std::function<void(std::uint32_t, std::uint32_t,
                                              std::uint32_t)>& body);

    /// Number of chunks ParallelFor(count, minChunk, ...) will use.
    [[nodiscard]] std::uint32_t ParallelForChunkCount(std::uint32_t count,
                                                      std::uint32_t minChunk);

} // namespace FREYA_NAMESPACE
