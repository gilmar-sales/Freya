#include "Freya/Asset/ImpostorProcessing.hpp"

#include "Freya/Internal/ParallelFor.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <vector>

namespace FREYA_NAMESPACE
{
    namespace
    {
        float SrgbToLinear(const float c)
        {
            return c <= 0.04045f ? c / 12.92f
                                 : std::pow((c + 0.055f) / 1.055f, 2.4f);
        }

        float LinearToSrgb(const float c)
        {
            return c <= 0.0031308f ? c * 12.92f
                                   : 1.055f * std::pow(c, 1.0f / 2.4f) - 0.055f;
        }

        std::uint8_t ToByte(const float v)
        {
            return static_cast<std::uint8_t>(
                std::clamp(v, 0.0f, 1.0f) * 255.0f + 0.5f);
        }

        float ToUnit(const std::uint8_t v)
        {
            return static_cast<float>(v) / 255.0f;
        }

        /// One texel of the three maps, decoded for averaging.
        struct Texel
        {
            std::array<float, 3> albedo {}; ///< linear
            std::array<float, 3> normal {};
            float                depth = 0.0f;
            std::array<float, 4> material {};
            float                alpha = 0.0f;
        };

        /// Weighted sum of texels.
        struct Accumulator
        {
            Texel sum;
            float weight = 0.0f;

            void Add(const Texel& t, const float w)
            {
                for (int i = 0; i < 3; ++i)
                {
                    sum.albedo[i] += t.albedo[i] * w;
                    sum.normal[i] += t.normal[i] * w;
                }
                for (int i = 0; i < 4; ++i)
                    sum.material[i] += t.material[i] * w;
                sum.depth += t.depth * w;
                weight += w;
            }

            [[nodiscard]] Texel Resolve() const
            {
                Texel out = sum;
                if (weight <= 0.0f)
                    return out;
                for (auto& v : out.albedo)
                    v /= weight;
                for (auto& v : out.material)
                    v /= weight;
                out.depth /= weight;
                const float length = std::sqrt(out.normal[0] * out.normal[0] +
                                               out.normal[1] * out.normal[1] +
                                               out.normal[2] * out.normal[2]);
                if (length > 1e-6f)
                {
                    for (auto& v : out.normal)
                        v /= length;
                }
                return out;
            }
        };

        using Frame = std::vector<Texel>;

        /// Fill empty texels with their nearest covered neighbour, so
        /// filtering at the silhouette never reads the clear colour.
        void Dilate(Frame& frame, const std::uint32_t size)
        {
            std::vector<std::uint32_t> queue;
            std::vector<std::uint8_t>  filled(frame.size(), 0);
            queue.reserve(frame.size());
            for (std::uint32_t i = 0; i < frame.size(); ++i)
            {
                if (frame[i].alpha > 0.0f)
                {
                    filled[i] = 1;
                    queue.push_back(i);
                }
            }

            for (std::size_t head = 0; head < queue.size(); ++head)
            {
                const auto index = queue[head];
                const auto x     = index % size;
                const auto y     = index / size;
                const auto visit = [&](const std::uint32_t next) {
                    if (filled[next] != 0)
                        return;
                    filled[next]      = 1;
                    frame[next]       = frame[index];
                    frame[next].alpha = 0.0f;
                    queue.push_back(next);
                };
                if (x > 0)
                    visit(index - 1);
                if (x + 1 < size)
                    visit(index + 1);
                if (y > 0)
                    visit(index - size);
                if (y + 1 < size)
                    visit(index + size);
            }
        }

        Frame Halve(const Frame& source, const std::uint32_t size)
        {
            const auto half = size / 2;
            Frame      out(static_cast<std::size_t>(half) * half);
            for (std::uint32_t y = 0; y < half; ++y)
            {
                for (std::uint32_t x = 0; x < half; ++x)
                {
                    const std::array<const Texel*, 4> block {
                        &source[(2 * y) * size + 2 * x],
                        &source[(2 * y) * size + 2 * x + 1],
                        &source[(2 * y + 1) * size + 2 * x],
                        &source[(2 * y + 1) * size + 2 * x + 1],
                    };
                    float alpha = 0.0f;
                    for (const auto* t : block)
                        alpha += t->alpha;

                    Accumulator acc;
                    for (const auto* t : block)
                        acc.Add(*t, alpha > 0.0f ? t->alpha : 1.0f);
                    Texel texel       = acc.Resolve();
                    texel.alpha       = alpha * 0.25f;
                    out[y * half + x] = texel;
                }
            }
            return out;
        }

        /// Fraction of texels that pass the alpha test.
        float Coverage(const Frame& frame, const float scale)
        {
            std::size_t passed = 0;
            for (const auto& t : frame)
            {
                if (ToByte(t.alpha * scale) >= kImpostorAlphaCutoff)
                    ++passed;
            }
            return static_cast<float>(passed) /
                   static_cast<float>(frame.size());
        }

        /// Alpha gain that keeps the silhouette from shrinking or growing at
        /// a smaller level.
        float CoverageScale(const Frame& frame, const float target)
        {
            float low   = 0.0f;
            float high  = 8.0f;
            float best  = 1.0f;
            float error = std::abs(Coverage(frame, 1.0f) - target);
            for (int i = 0; i < 12; ++i)
            {
                const float mid      = 0.5f * (low + high);
                const float coverage = Coverage(frame, mid);
                if (std::abs(coverage - target) < error)
                {
                    best  = mid;
                    error = std::abs(coverage - target);
                }
                if (coverage < target)
                    low = mid;
                else
                    high = mid;
            }
            return best;
        }
    } // namespace

    std::uint32_t ImpostorMipCount(const std::uint32_t frameSize)
    {
        return frameSize < 4
                   ? 1u
                   : static_cast<std::uint32_t>(std::bit_width(frameSize / 4u));
    }

    ImpostorPixels ProcessImpostorAtlas(
        const std::span<const std::uint8_t> albedo,
        const std::span<const std::uint8_t> normalDepth,
        const std::span<const std::uint8_t> material,
        const std::uint32_t gridSize, const std::uint32_t frameSize,
        const std::uint32_t supersample)
    {
        const auto levels    = ImpostorMipCount(frameSize);
        const auto atlasSize = gridSize * frameSize;
        const auto sourceRow =
            static_cast<std::size_t>(atlasSize) * supersample;

        ImpostorPixels out;
        for (auto* map : { &out.albedo, &out.normalDepth, &out.material })
        {
            map->resize(levels);
            for (std::uint32_t level = 0; level < levels; ++level)
            {
                const auto size = static_cast<std::size_t>(atlasSize >> level);
                (*map)[level].resize(size * size * 4);
            }
        }

        std::array<float, 256> linear {};
        for (std::uint32_t i = 0; i < 256; ++i)
            linear[i] = SrgbToLinear(static_cast<float>(i) / 255.0f);

        const auto resolveFrame = [&](const std::uint32_t column,
                                      const std::uint32_t row) {
            Frame       frame(static_cast<std::size_t>(frameSize) * frameSize);
            const float samples = static_cast<float>(supersample * supersample);
            for (std::uint32_t y = 0; y < frameSize; ++y)
            {
                for (std::uint32_t x = 0; x < frameSize; ++x)
                {
                    Accumulator acc;
                    for (std::uint32_t sy = 0; sy < supersample; ++sy)
                    {
                        for (std::uint32_t sx = 0; sx < supersample; ++sx)
                        {
                            const auto px =
                                (column * frameSize + x) * supersample + sx;
                            const auto py =
                                (row * frameSize + y) * supersample + sy;
                            const auto at = (py * sourceRow + px) * 4;
                            if (albedo[at + 3] == 0)
                                continue;
                            Texel sample;
                            for (int i = 0; i < 3; ++i)
                            {
                                sample.albedo[i] = linear[albedo[at + i]];
                                sample.normal[i] =
                                    ToUnit(normalDepth[at + i]) * 2.0f - 1.0f;
                            }
                            sample.depth = ToUnit(normalDepth[at + 3]);
                            for (int i = 0; i < 4; ++i)
                                sample.material[i] = ToUnit(material[at + i]);
                            acc.Add(sample, 1.0f);
                        }
                    }
                    Texel texel              = acc.Resolve();
                    texel.alpha              = acc.weight / samples;
                    frame[y * frameSize + x] = texel;
                }
            }
            Dilate(frame, frameSize);

            const float   target = Coverage(frame, 1.0f);
            std::uint32_t size   = frameSize;
            for (std::uint32_t level = 0; level < levels; ++level)
            {
                if (level > 0)
                {
                    frame = Halve(frame, size);
                    size /= 2;
                }
                // The gain is applied on write only, so the next level is
                // filtered from the unscaled alpha.
                const float gain =
                    level == 0 ? 1.0f : CoverageScale(frame, target);
                const auto levelRow =
                    static_cast<std::size_t>(atlasSize >> level);
                for (std::uint32_t y = 0; y < size; ++y)
                {
                    for (std::uint32_t x = 0; x < size; ++x)
                    {
                        const auto& t = frame[y * size + x];
                        const auto  at =
                            ((row * size + y) * levelRow + column * size + x) *
                            4;
                        for (int i = 0; i < 3; ++i)
                        {
                            out.albedo[level][at + i] =
                                ToByte(LinearToSrgb(t.albedo[i]));
                            out.normalDepth[level][at + i] =
                                ToByte(t.normal[i] * 0.5f + 0.5f);
                        }
                        out.albedo[level][at + 3]      = ToByte(t.alpha * gain);
                        out.normalDepth[level][at + 3] = ToByte(t.depth);
                        for (int i = 0; i < 4; ++i)
                        {
                            out.material[level][at + i] = ToByte(t.material[i]);
                        }
                    }
                }
            }
        };

        // Frames write disjoint texels.
        ParallelFor(gridSize * gridSize, 1u,
                    [&](const std::uint32_t begin, const std::uint32_t end,
                        const std::uint32_t) {
                        for (std::uint32_t i = begin; i < end; ++i)
                            resolveFrame(i % gridSize, i / gridSize);
                    });
        return out;
    }

} // namespace FREYA_NAMESPACE
