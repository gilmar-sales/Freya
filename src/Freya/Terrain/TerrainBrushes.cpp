#include "Freya/Terrain/TerrainData.hpp"

#include <algorithm>
#include <cmath>

namespace FREYA_NAMESPACE
{
    namespace
    {
        float Saturate(const float v)
        {
            return std::clamp(v, 0.0f, 1.0f);
        }

        float SmoothEdge(const float t)
        {
            return t * t * (3.0f - 2.0f * t);
        }

        std::uint32_t Hash(std::uint32_t v)
        {
            v ^= v >> 16;
            v *= 0x7feb352du;
            v ^= v >> 15;
            v *= 0x846ca68bu;
            return v ^ (v >> 16);
        }

        float Lattice(const int x, const int z, const std::uint32_t seed)
        {
            const auto h =
                Hash(seed ^ Hash(static_cast<std::uint32_t>(x) ^
                                 Hash(static_cast<std::uint32_t>(z))));
            return static_cast<float>(h & 0xffffffu) / 8388607.5f - 1.0f;
        }

        /// Value noise in [-1, 1].
        float Value(const float x, const float z, const std::uint32_t seed)
        {
            const float fx = std::floor(x);
            const float fz = std::floor(z);
            const int   ix = static_cast<int>(fx);
            const int   iz = static_cast<int>(fz);
            const float tx = SmoothEdge(x - fx);
            const float tz = SmoothEdge(z - fz);
            const float a  = Lattice(ix, iz, seed);
            const float b  = Lattice(ix + 1, iz, seed);
            const float c  = Lattice(ix, iz + 1, seed);
            const float d  = Lattice(ix + 1, iz + 1, seed);
            return (a + (b - a) * tx) * (1 - tz) + (c + (d - c) * tx) * tz;
        }

        /// Fractal noise in about [-1, 1] at a position in metres.
        float Fbm(Vec2 p, const TerrainNoise& noise)
        {
            if (noise.warp > 0.0f)
            {
                const float f = noise.frequency * 2.0f;
                p += Vec2(Value(p.x * f, p.y * f, noise.seed + 101),
                          Value(p.x * f, p.y * f, noise.seed + 202)) *
                     noise.warp;
            }
            float      frequency = noise.frequency;
            float      amplitude = 1.0f;
            float      sum       = 0.0f;
            float      total     = 0.0f;
            const auto octaves   = std::clamp(noise.octaves, 1u, 10u);
            for (std::uint32_t o = 0; o < octaves; ++o)
            {
                float v = Value(p.x * frequency, p.y * frequency,
                                noise.seed + o * 31);
                if (noise.ridged)
                {
                    v = 1.0f - std::abs(v);
                    v = v * v * 2.0f - 1.0f;
                }
                sum += v * amplitude;
                total += amplitude;
                amplitude *= noise.gain;
                frequency *= noise.lacunarity;
            }
            return total > 0.0f ? sum / total : 0.0f;
        }

        float Terraced(const float height, const float step)
        {
            const float level = height / step;
            const float base  = std::floor(level);
            const float t     = Saturate((level - base - 0.6f) / 0.4f);
            return (base + SmoothEdge(t)) * step;
        }

        float BandWeight(const float v, const float lo, const float hi,
                         const float blend)
        {
            const float soft = std::max(blend, 1.0e-3f);
            return Saturate((v - lo) / soft + 1.0f) *
                   Saturate((hi - v) / soft + 1.0f);
        }

        /// Moves weight towards one layer keeping the sum at 255.
        TerrainWeights Towards(const TerrainWeights& from,
                               const std::uint32_t layer, const float amount)
        {
            const float current = static_cast<float>(from[layer]);
            auto        target  = static_cast<int>(
                std::lround(current + (255.0f - current) * amount));
            if (amount > 0.0f && target == from[layer] && target < 255)
                ++target;

            TerrainWeights out {};
            int            others = 0;
            for (std::uint32_t i = 0; i < kTerrainMaxLayers; ++i)
                if (i != layer)
                    others += from[i];
            int left = 255 - target;
            if (others > 0)
            {
                const float keep =
                    static_cast<float>(left) / static_cast<float>(others);
                for (std::uint32_t i = 0; i < kTerrainMaxLayers; ++i)
                {
                    if (i == layer)
                        continue;
                    out[i] = static_cast<std::uint8_t>(
                        static_cast<float>(from[i]) * keep);
                    left -= out[i];
                }
            }
            out[layer] = static_cast<std::uint8_t>(target + left);
            return out;
        }

        bool ValidBrush(const TerrainBrush& b)
        {
            return std::isfinite(b.center.x) && std::isfinite(b.center.y) &&
                   std::isfinite(b.radius) && b.radius > 0.0f &&
                   std::isfinite(b.hardness);
        }
    } // namespace

    TerrainRect TerrainData::brushRect(const Vec2& lo, const Vec2& hi) const
    {
        const Vec2 spacing = Spacing();
        const Vec2 half(mDesc.width * 0.5f, mDesc.depth * 0.5f);
        if (hi.x < -half.x || hi.y < -half.y || lo.x > half.x || lo.y > half.y)
            return {};
        const auto last = static_cast<float>(mDesc.resolution - 1);
        const auto axis = [last](const float v) {
            return static_cast<std::uint32_t>(std::clamp(v, 0.0f, last));
        };
        return { axis(std::ceil((lo.x + half.x) / spacing.x)),
                 axis(std::ceil((lo.y + half.y) / spacing.y)),
                 axis(std::floor((hi.x + half.x) / spacing.x)),
                 axis(std::floor((hi.y + half.y) / spacing.y)) };
    }

    // Calls fn(x, z, weight) for every sample under the brush.
#define FRA_TERRAIN_EACH(brush, x, z, w)                                       \
    if (const auto area = brushRect(                                           \
            (brush).center - (brush).radius, (brush).center + (brush).radius); \
        ValidBrush(brush) && !area.Empty())                                    \
        for (auto z = area.z0; z <= area.z1; ++z)                              \
            for (auto x = area.x0; x <= area.x1; ++x)                          \
                if (const float w = (brush).Weight(                            \
                        Distance(SamplePosition(x, z), (brush).center));       \
                    w > 0.0f)

    TerrainRect TerrainData::Raise(const TerrainBrush& brush,
                                   const float         metres)
    {
        TerrainRect changed;
        if (!std::isfinite(metres))
            return changed;
        FRA_TERRAIN_EACH(brush, x, z, w)
        {
            auto&       h     = mHeights[index(x, z)];
            const float after = clampHeight(h + metres * w);
            if (after != h)
            {
                h = after;
                changed.Add(x, z);
            }
        }
        touchGeometry(changed);
        return changed;
    }

    TerrainRect TerrainData::Flatten(const TerrainBrush& brush,
                                     const float height, const float amount)
    {
        TerrainRect changed;
        if (!std::isfinite(height) || !std::isfinite(amount))
            return changed;
        FRA_TERRAIN_EACH(brush, x, z, w)
        {
            auto&       h = mHeights[index(x, z)];
            const float after =
                clampHeight(h + (height - h) * Saturate(amount * w));
            if (after != h)
            {
                h = after;
                changed.Add(x, z);
            }
        }
        touchGeometry(changed);
        return changed;
    }

    TerrainRect TerrainData::Smooth(const TerrainBrush& brush,
                                    const float         amount)
    {
        TerrainRect changed;
        if (!ValidBrush(brush) || !std::isfinite(amount))
            return changed;
        const auto rect =
            brushRect(brush.center - brush.radius, brush.center + brush.radius);
        if (rect.Empty())
            return changed;

        const auto         last = mDesc.resolution - 1;
        std::vector<float> smoothed;
        const auto at = [&](const std::uint32_t x, const std::uint32_t z) {
            float sum   = 0.0f;
            float count = 0.0f;
            for (auto j = z > 1 ? z - 2 : 0; j <= std::min(z + 2, last); ++j)
                for (auto i = x > 1 ? x - 2 : 0; i <= std::min(x + 2, last);
                     ++i)
                {
                    sum += mHeights[index(i, j)];
                    count += 1.0f;
                }
            return sum / count;
        };
        for (auto z = rect.z0; z <= rect.z1; ++z)
            for (auto x = rect.x0; x <= rect.x1; ++x)
                smoothed.push_back(at(x, z));

        std::size_t i = 0;
        for (auto z = rect.z0; z <= rect.z1; ++z)
            for (auto x = rect.x0; x <= rect.x1; ++x, ++i)
            {
                const float w =
                    brush.Weight(Distance(SamplePosition(x, z), brush.center));
                auto&       h = mHeights[index(x, z)];
                const float after =
                    h + (smoothed[i] - h) * Saturate(amount * w);
                if (after != h)
                {
                    h = after;
                    changed.Add(x, z);
                }
            }
        touchGeometry(changed);
        return changed;
    }

    TerrainRect TerrainData::Noise(const TerrainBrush& brush,
                                   const TerrainNoise& noise,
                                   const float         metres)
    {
        TerrainRect changed;
        if (!std::isfinite(metres))
            return changed;
        FRA_TERRAIN_EACH(brush, x, z, w)
        {
            auto&       h = mHeights[index(x, z)];
            const float after =
                clampHeight(h + Fbm(SamplePosition(x, z), noise) * metres * w);
            if (after != h)
            {
                h = after;
                changed.Add(x, z);
            }
        }
        touchGeometry(changed);
        return changed;
    }

    TerrainRect TerrainData::Terrace(const TerrainBrush& brush,
                                     const float step, const float amount)
    {
        TerrainRect changed;
        if (!(step > 0.0f) || !std::isfinite(amount))
            return changed;
        FRA_TERRAIN_EACH(brush, x, z, w)
        {
            auto&       h = mHeights[index(x, z)];
            const float after =
                clampHeight(h + (Terraced(h, step) - h) * Saturate(amount * w));
            if (after != h)
            {
                h = after;
                changed.Add(x, z);
            }
        }
        touchGeometry(changed);
        return changed;
    }

    TerrainRect TerrainData::Stamp(
        const TerrainBrush& brush, const std::span<const float> image,
        const std::uint32_t imageWidth, const std::uint32_t imageHeight,
        const float metres, const float radians)
    {
        TerrainRect changed;
        if (imageWidth < 2 || imageHeight < 2 ||
            image.size() !=
                static_cast<std::size_t>(imageWidth) * imageHeight ||
            !std::isfinite(metres) || !std::isfinite(radians))
            return changed;
        const float c = std::cos(radians);
        const float s = std::sin(radians);
        FRA_TERRAIN_EACH(brush, x, z, w)
        {
            const Vec2  p = SamplePosition(x, z) - brush.center;
            const Vec2  r(p.x * c + p.y * s, -p.x * s + p.y * c);
            const float u = Saturate(r.x / (2.0f * brush.radius) + 0.5f) *
                            static_cast<float>(imageWidth - 1);
            const float v = Saturate(r.y / (2.0f * brush.radius) + 0.5f) *
                            static_cast<float>(imageHeight - 1);
            const auto  i =
                std::min(static_cast<std::uint32_t>(u), imageWidth - 2);
            const auto j =
                std::min(static_cast<std::uint32_t>(v), imageHeight - 2);
            const float fx = u - static_cast<float>(i);
            const float fz = v - static_cast<float>(j);
            const auto  px = [&](const std::uint32_t a, const std::uint32_t b) {
                return image[static_cast<std::size_t>(b) * imageWidth + a];
            };
            const float value =
                (px(i, j) * (1 - fx) + px(i + 1, j) * fx) * (1 - fz) +
                (px(i, j + 1) * (1 - fx) + px(i + 1, j + 1) * fx) * fz;
            auto&       h     = mHeights[index(x, z)];
            const float after = clampHeight(h + value * metres * w);
            if (after != h)
            {
                h = after;
                changed.Add(x, z);
            }
        }
        touchGeometry(changed);
        return changed;
    }

    TerrainRect TerrainData::Ramp(const Vec3& from, const Vec3& to,
                                  const float halfWidth, const float hardness)
    {
        TerrainRect changed;
        const Vec2  a(from.x, from.z);
        const Vec2  b(to.x, to.z);
        const Vec2  ab     = b - a;
        const float length = Dot(ab, ab);
        if (!(halfWidth > 0.0f) || !(length > 1.0e-6f) ||
            !std::isfinite(from.y) || !std::isfinite(to.y))
            return changed;
        const Vec2 lo(std::min(a.x, b.x) - halfWidth,
                      std::min(a.y, b.y) - halfWidth);
        const Vec2 hi(std::max(a.x, b.x) + halfWidth,
                      std::max(a.y, b.y) + halfWidth);
        const auto rect = brushRect(lo, hi);
        if (rect.Empty())
            return changed;
        TerrainBrush edge;
        edge.radius   = halfWidth;
        edge.hardness = hardness;
        for (auto z = rect.z0; z <= rect.z1; ++z)
            for (auto x = rect.x0; x <= rect.x1; ++x)
            {
                const Vec2  p = SamplePosition(x, z);
                const float t = Saturate(Dot(p - a, ab) / length);
                const float w = edge.Weight(Distance(p, a + ab * t));
                if (w <= 0.0f)
                    continue;
                auto&       h      = mHeights[index(x, z)];
                const float target = from.y + (to.y - from.y) * t;
                const float after  = clampHeight(h + (target - h) * w);
                if (after != h)
                {
                    h = after;
                    changed.Add(x, z);
                }
            }
        touchGeometry(changed);
        return changed;
    }

    TerrainRect TerrainData::ThermalErosion(const TerrainBrush& brush,
                                            const float         talusDegrees,
                                            const std::uint32_t iterations)
    {
        TerrainRect changed;
        if (!ValidBrush(brush) || !std::isfinite(talusDegrees))
            return changed;
        const auto rect =
            brushRect(brush.center - brush.radius, brush.center + brush.radius);
        if (rect.Empty())
            return changed;
        const Vec2  spacing = Spacing();
        const float talus =
            std::tan(std::clamp(talusDegrees, 0.0f, 89.0f) * 0.01745329252f);
        for (std::uint32_t pass = 0; pass < std::min(iterations, 64u); ++pass)
            for (auto z = rect.z0; z <= rect.z1; ++z)
                for (auto x = rect.x0; x <= rect.x1; ++x)
                {
                    const float w = brush.Weight(
                        Distance(SamplePosition(x, z), brush.center));
                    if (w <= 0.0f)
                        continue;
                    // Move towards each lower neighbour past the talus.
                    const auto relax = [&](const std::uint32_t nx,
                                           const std::uint32_t nz,
                                           const float         distance) {
                        auto&       a      = mHeights[index(x, z)];
                        auto&       b      = mHeights[index(nx, nz)];
                        const float excess = std::abs(a - b) - talus * distance;
                        if (excess <= 0.0f)
                            return;
                        const float move =
                            excess * 0.2f * w * (a > b ? 1.0f : -1.0f);
                        a = clampHeight(a - move);
                        b = clampHeight(b + move);
                        changed.Add(x, z);
                        changed.Add(nx, nz);
                    };
                    if (x + 1 < mDesc.resolution)
                        relax(x + 1, z, spacing.x);
                    if (z + 1 < mDesc.resolution)
                        relax(x, z + 1, spacing.y);
                }
        touchGeometry(changed);
        return changed;
    }

    TerrainRect TerrainData::HydraulicErosion(const TerrainBrush&   brush,
                                              const TerrainErosion& erosion)
    {
        TerrainRect changed;
        if (!ValidBrush(brush))
            return changed;
        const auto rect =
            brushRect(brush.center - brush.radius, brush.center + brush.radius);
        if (rect.Empty() || rect.x1 - rect.x0 < 2 || rect.z1 - rect.z0 < 2)
            return changed;

        // Heights in sample units, so slopes do not depend on the spacing.
        const Vec2  spacing = Spacing();
        const float unit    = (spacing.x + spacing.y) * 0.5f;

        std::uint32_t state  = Hash(erosion.seed + 1);
        const auto    random = [&state] {
            state = state * 747796405u + 2891336453u;
            return static_cast<float>(Hash(state) & 0xffffffu) / 16777216.0f;
        };

        const auto droplets = std::min(erosion.droplets, 500000u);
        for (std::uint32_t n = 0; n < droplets; ++n)
        {
            Vec2  pos(static_cast<float>(rect.x0) +
                          random() * static_cast<float>(rect.x1 - rect.x0),
                      static_cast<float>(rect.z0) +
                          random() * static_cast<float>(rect.z1 - rect.z0));
            Vec2  direction(0.0f, 0.0f);
            float speed    = 1.0f;
            float water    = 1.0f;
            float sediment = 0.0f;

            for (std::uint32_t life = 0; life < erosion.lifetime; ++life)
            {
                const auto x = static_cast<std::uint32_t>(pos.x);
                const auto z = static_cast<std::uint32_t>(pos.y);
                if (pos.x < 0 || pos.y < 0 || x >= rect.x1 || z >= rect.z1 ||
                    x < rect.x0 || z < rect.z0)
                    break;
                const float fx  = pos.x - static_cast<float>(x);
                const float fz  = pos.y - static_cast<float>(z);
                const float h00 = mHeights[index(x, z)] / unit;
                const float h10 = mHeights[index(x + 1, z)] / unit;
                const float h01 = mHeights[index(x, z + 1)] / unit;
                const float h11 = mHeights[index(x + 1, z + 1)] / unit;
                const Vec2  gradient((h10 - h00) * (1 - fz) + (h11 - h01) * fz,
                                     (h01 - h00) * (1 - fx) + (h11 - h10) * fx);
                const float height = (h00 * (1 - fx) + h10 * fx) * (1 - fz) +
                                     (h01 * (1 - fx) + h11 * fx) * fz;

                direction          = direction * erosion.inertia -
                                     gradient * (1.0f - erosion.inertia);
                const float length = Length(direction);
                if (length < 1.0e-6f)
                    break;
                direction = direction / length;
                pos += direction;

                const auto nx = static_cast<std::uint32_t>(pos.x);
                const auto nz = static_cast<std::uint32_t>(pos.y);
                if (pos.x < 0 || pos.y < 0 || nx >= rect.x1 || nz >= rect.z1 ||
                    nx < rect.x0 || nz < rect.z0)
                    break;
                const float gx = pos.x - static_cast<float>(nx);
                const float gz = pos.y - static_cast<float>(nz);
                const float next =
                    ((mHeights[index(nx, nz)] * (1 - gx) +
                      mHeights[index(nx + 1, nz)] * gx) *
                         (1 - gz) +
                     (mHeights[index(nx, nz + 1)] * (1 - gx) +
                      mHeights[index(nx + 1, nz + 1)] * gx) *
                         gz) /
                    unit;
                const float delta = next - height;

                const float capacity =
                    std::max(-delta * speed * water * erosion.capacity, 0.01f);
                float amount; // Positive deposits at the old position.
                if (sediment > capacity || delta > 0.0f)
                    amount = delta > 0.0f
                                 ? std::min(delta, sediment)
                                 : (sediment - capacity) * erosion.deposition;
                else
                    amount = -std::min((capacity - sediment) * erosion.erosion,
                                       -delta);
                sediment -= amount;

                const float falloff =
                    brush.Weight(Distance(SamplePosition(x, z), brush.center));
                if (falloff > 0.0f)
                {
                    const auto add = [&](const std::uint32_t i,
                                         const std::uint32_t j, const float w) {
                        auto& h = mHeights[index(i, j)];
                        h       = clampHeight(h + amount * unit * w * falloff);
                        changed.Add(i, j);
                    };
                    add(x, z, (1 - fx) * (1 - fz));
                    add(x + 1, z, fx * (1 - fz));
                    add(x, z + 1, (1 - fx) * fz);
                    add(x + 1, z + 1, fx * fz);
                }

                speed = std::sqrt(
                    std::max(0.0f, speed * speed - delta * erosion.gravity));
                water *= 1.0f - erosion.evaporation;
            }
        }
        touchGeometry(changed);
        return changed;
    }

    TerrainRect TerrainData::Generate(const TerrainGenerator& g)
    {
        const auto last = mDesc.resolution - 1;
        for (std::uint32_t z = 0; z <= last; ++z)
            for (std::uint32_t x = 0; x <= last; ++x)
            {
                const Vec2 p = SamplePosition(x, z);
                float      h = g.baseHeight + Fbm(p, g.noise) * g.amplitude;
                if (g.island > 0.0f)
                {
                    const float d    = Length(Vec2(p.x / (mDesc.width * 0.5f),
                                                   p.y / (mDesc.depth * 0.5f)));
                    const float edge = SmoothEdge(Saturate((d - 0.5f) / 0.5f));
                    h -= edge * Saturate(g.island) *
                         (g.amplitude * 2.0f + std::max(0.0f, h));
                }
                if (g.terrace > 0.0f)
                    h = Terraced(h, g.terrace);
                mHeights[index(x, z)] = clampHeight(h);
            }
        const TerrainRect all { 0, 0, last, last };
        touchGeometry(all);
        return all;
    }

    TerrainRect TerrainData::Paint(const TerrainBrush& brush,
                                   const std::uint32_t layer,
                                   const float         amount)
    {
        TerrainRect changed;
        if (layer >= kTerrainMaxLayers || !std::isfinite(amount))
            return changed;
        FRA_TERRAIN_EACH(brush, x, z, w)
        {
            auto&      weights = mWeights[index(x, z)];
            const auto after   = Towards(weights, layer, Saturate(amount * w));
            if (after != weights)
            {
                weights = after;
                changed.Add(x, z);
            }
        }
        touchWeights(changed);
        return changed;
    }

    TerrainRect TerrainData::AutoPaint(
        const std::span<const TerrainPaintRule> rules)
    {
        const auto last = mDesc.resolution - 1;
        for (std::uint32_t z = 0; z <= last; ++z)
            for (std::uint32_t x = 0; x <= last; ++x)
            {
                const Vec2     p      = SamplePosition(x, z);
                const float    height = mHeights[index(x, z)];
                const float    slope  = SlopeDegrees(p);
                TerrainWeights weights { 255 };
                for (const auto& rule : rules)
                {
                    if (rule.layer >= kTerrainMaxLayers)
                        continue;
                    const float amount =
                        BandWeight(height, rule.minHeight, rule.maxHeight,
                                   rule.blend) *
                        BandWeight(slope, rule.minSlope, rule.maxSlope,
                                   rule.blend);
                    if (amount > 0.0f)
                        weights = Towards(weights, rule.layer, amount);
                }
                mWeights[index(x, z)] = weights;
            }
        const TerrainRect all { 0, 0, last, last };
        touchWeights(all);
        return all;
    }

    TerrainRect TerrainData::SetHoles(const TerrainBrush& brush,
                                      const bool          hole)
    {
        TerrainRect changed;
        if (!ValidBrush(brush))
            return changed;
        const Vec2 spacing = Spacing();
        const auto rect    = brushRect(
            brush.center - brush.radius - spacing, brush.center + brush.radius);
        const auto cells = mDesc.resolution - 1;
        if (rect.Empty())
            return changed;
        for (auto z = rect.z0; z < std::min(rect.z1 + 1, cells); ++z)
            for (auto x = rect.x0; x < std::min(rect.x1 + 1, cells); ++x)
            {
                const Vec2 center = SamplePosition(x, z) + spacing * 0.5f;
                if (Distance(center, brush.center) > brush.radius)
                    continue;
                auto& cell = mHoles[static_cast<std::size_t>(z) * cells + x];
                if (cell != static_cast<std::uint8_t>(hole))
                {
                    cell = hole ? 1 : 0;
                    changed.Add({ x, z, x + 1, z + 1 });
                }
            }
        touchGeometry(changed);
        return changed;
    }

#undef FRA_TERRAIN_EACH

} // namespace FREYA_NAMESPACE
