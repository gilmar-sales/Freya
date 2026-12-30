#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <span>
#include <tuple>
#include <utility>

namespace FREYA_NAMESPACE
{
    /// Histogram resolution of the auto exposure luminance measurement.
    /// Mirrored by `Shaders/Post/exposure_histogram.comp` and
    /// `Shaders/Post/exposure_resolve.comp`.
    inline constexpr std::uint32_t kAutoExposureBins = 256;

    /// Middle grey the scene average is adapted to (linear, pre-tonemap).
    inline constexpr float kAutoExposureKey = 0.18f;

    /// Parameters of one resolve: the histogram range and the adaptation.
    struct AutoExposureParams
    {
        /// Log2 luminance covered by the histogram, [min, max].
        float minLog2Lum = -8.0f;
        float maxLog2Lum = 4.0f;
        /// Only the pixels between these fractions of the sorted histogram
        /// contribute to the average. Ignores the darkest and brightest tails.
        float lowPercentile  = 0.5f;
        float highPercentile = 0.95f;
        /// Extra exposure in EV on top of the metered one.
        float compensationEv = 0.0f;
        /// Clamp of the exposure EV (log2 of the multiplier).
        float minEv = -8.0f;
        float maxEv = 4.0f;
        /// Adaptation speed (1/s) when the target is brighter / darker.
        float speedUp   = 2.0f;
        float speedDown = 1.0f;

        // --- Physical windows ---
        /// Pre-exposure of the metered scene color; 0 selects the relative
        /// mode, whose range fields above are log2 of scene color instead of
        /// EV100.
        float preExposure = 0.0f;
        /// Metered when the frame has nothing to measure.
        float manualEv100 = 15.0f;
        /// Jump to the target instead of adapting (first frame, camera cut).
        bool snap = false;
    };

    /// EV100 that meters an average luminance in nits, as a reflected light
    /// meter with K = 12.5 does.
    inline float AutoExposureEv100(float averageLog2Nits)
    {
        return averageLog2Nits + 3.0f; // log2(100 / 12.5)
    }

    /// Log2 of a linear luminance, floored so black maps to a finite value.
    inline float AutoExposureLog2Luminance(float luminance)
    {
        return std::log2(std::max(luminance, 1e-6f));
    }

    /// Histogram bin of a log2 luminance. Values outside the range clamp to
    /// the first or last bin.
    inline std::uint32_t AutoExposureBin(float log2Lum, float minLog2Lum,
                                         float maxLog2Lum)
    {
        if (std::isnan(log2Lum))
            return 0;
        const float t = (log2Lum - minLog2Lum) / (maxLog2Lum - minLog2Lum);
        const float scaled =
            std::floor(t * static_cast<float>(kAutoExposureBins));
        const float clamped =
            std::clamp(scaled, 0.0f, static_cast<float>(kAutoExposureBins - 1));
        return static_cast<std::uint32_t>(clamped);
    }

    /// Log2 luminance at the centre of @p bin.
    inline float AutoExposureBinLog2Luminance(
        std::uint32_t bin, float minLog2Lum, float maxLog2Lum)
    {
        const float t = (static_cast<float>(bin) + 0.5f) /
                        static_cast<float>(kAutoExposureBins);
        return minLog2Lum + t * (maxLog2Lum - minLog2Lum);
    }

    /**
     * @brief Log2 luminance average of the histogram between two percentiles.
     *
     * Each bin contributes in proportion to how much of its count falls in
     * [lowPercentile, highPercentile] of the total. Empty histograms, or
     * ranges with no weight, fall back to the minimum or the full average.
     */
    inline float AutoExposureAverageLog2Luminance(
        std::span<const std::uint32_t> histogram, float minLog2Lum,
        float maxLog2Lum, float lowPercentile, float highPercentile)
    {
        double total = 0.0;
        for (const auto count : histogram)
            total += static_cast<double>(count);
        if (total <= 0.0)
            return minLog2Lum;

        const auto weighted = [&](double lo, double hi) {
            double sumW  = 0.0;
            double sumWL = 0.0;
            double cum   = 0.0;
            for (std::uint32_t bin = 0; bin < histogram.size(); ++bin)
            {
                const double count = static_cast<double>(histogram[bin]);
                const double begin = cum;
                cum += count;
                const double overlap =
                    std::max(0.0, std::min(cum, hi) - std::max(begin, lo));
                sumW += overlap;
                sumWL +=
                    overlap * static_cast<double>(AutoExposureBinLog2Luminance(
                                  bin, minLog2Lum, maxLog2Lum));
            }
            return std::pair { sumW, sumWL };
        };

        auto [sumW, sumWL] =
            weighted(static_cast<double>(lowPercentile) * total,
                     static_cast<double>(highPercentile) * total);
        if (sumW <= 0.0)
            std::tie(sumW, sumWL) = weighted(0.0, total);
        return static_cast<float>(sumWL / sumW);
    }

    /// Exposure EV that maps the metered average to the key value.
    inline float AutoExposureTargetEv(
        float averageLog2Lum, float compensationEv, float minEv, float maxEv)
    {
        const float ev =
            std::log2(kAutoExposureKey) - averageLog2Lum + compensationEv;
        return std::clamp(ev, minEv, maxEv);
    }

    /// One exponential step toward @p target. Uses @p speedUp when brighter
    /// than the current value, @p speedDown otherwise.
    inline float AutoExposureAdapt(float current, float target,
                                   float deltaSeconds, float speedUp,
                                   float speedDown)
    {
        const float speed = target > current ? speedUp : speedDown;
        const float dt    = std::max(deltaSeconds, 0.0f);
        return current + (target - current) * (1.0f - std::exp(-dt * speed));
    }

    /// Full resolve for one frame: histogram in, adapted exposure EV out.
    inline float AutoExposureResolve(std::span<const std::uint32_t> histogram,
                                     const AutoExposureParams&      params,
                                     float currentEv, float deltaSeconds)
    {
        const float average = AutoExposureAverageLog2Luminance(
            histogram, params.minLog2Lum, params.maxLog2Lum,
            params.lowPercentile, params.highPercentile);
        float target = AutoExposureTargetEv(
            average, params.compensationEv, params.minEv, params.maxEv);
        if (params.preExposure > 0.0f)
        {
            // The log2 multiplier of the metered EV100: 2^c / (1.2 * 2^EV).
            const bool  empty = std::all_of(histogram.begin(), histogram.end(),
                                            [](auto n) { return n == 0; });
            const float ev100 = empty ? params.manualEv100
                                      : std::clamp(AutoExposureEv100(average),
                                                   params.minEv, params.maxEv);
            target            = params.compensationEv - ev100 - std::log2(1.2f);
        }
        return AutoExposureAdapt(
            params.snap ? target : currentEv, target, deltaSeconds,
            params.speedUp, params.speedDown);
    }

    /// Multiplier applied to the scene for an exposure EV.
    inline float AutoExposureFactor(float ev)
    {
        return std::exp2(ev);
    }
} // namespace FREYA_NAMESPACE
