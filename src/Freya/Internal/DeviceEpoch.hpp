#pragma once

#include "Freya/Config.hpp"

#include <cstdint>

namespace FREYA_NAMESPACE
{
    /**
     * @brief Counts device (re)creations (internal).
     *
     * Pool slot generations start at GenerationBase(), so a handle minted on
     * an earlier device never matches a slot of the current one. The base
     * advances by 2^20 per epoch; the generation space wraps after 4095
     * recreations, which is not expected in practice.
     */
    struct DeviceEpoch
    {
        std::uint32_t value = 0;

        [[nodiscard]] std::uint32_t GenerationBase() const
        {
            return value * kGenerationsPerEpoch + 1u;
        }

        static constexpr std::uint32_t kGenerationsPerEpoch = 1u << 20;
    };
} // namespace FREYA_NAMESPACE
