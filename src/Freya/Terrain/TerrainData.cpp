#include "Freya/Terrain/TerrainData.hpp"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <stdexcept>

namespace FREYA_NAMESPACE
{
    namespace
    {
        std::uint64_t NextRevision()
        {
            static std::atomic<std::uint64_t> sRevision { 0 };
            return ++sRevision;
        }

        float Saturate(const float v)
        {
            return std::clamp(v, 0.0f, 1.0f);
        }

        // Binary format: magic, desc, then run length encoded byte planes.
        constexpr std::uint32_t kMagic = 0x31525446; // "FTR1"

        void Put(std::vector<std::byte>& out, const void* data,
                 const std::size_t size)
        {
            const auto* bytes = static_cast<const std::byte*>(data);
            out.insert(out.end(), bytes, bytes + size);
        }

        /// Pairs of (run length - 1, value).
        void PutPlane(std::vector<std::byte>&          out,
                      const std::vector<std::uint8_t>& plane)
        {
            for (std::size_t i = 0; i < plane.size();)
            {
                std::size_t run = 1;
                while (run < 256 && i + run < plane.size() &&
                       plane[i + run] == plane[i])
                    ++run;
                out.push_back(static_cast<std::byte>(run - 1));
                out.push_back(static_cast<std::byte>(plane[i]));
                i += run;
            }
        }

        bool Get(std::span<const std::byte>& in, void* data,
                 const std::size_t size)
        {
            if (in.size() < size)
                return false;
            std::memcpy(data, in.data(), size);
            in = in.subspan(size);
            return true;
        }

        bool GetPlane(std::span<const std::byte>& in,
                      std::vector<std::uint8_t>&  plane)
        {
            for (std::size_t i = 0; i < plane.size();)
            {
                std::uint8_t pair[2];
                if (!Get(in, pair, 2))
                    return false;
                const std::size_t run = std::size_t(pair[0]) + 1;
                if (i + run > plane.size())
                    return false;
                std::fill_n(plane.begin() + static_cast<std::ptrdiff_t>(i), run,
                            pair[1]);
                i += run;
            }
            return true;
        }
    } // namespace

    void TerrainRect::Add(const std::uint32_t x, const std::uint32_t z)
    {
        Add(TerrainRect { x, z, x, z });
    }

    void TerrainRect::Add(const TerrainRect& other)
    {
        if (other.Empty())
            return;
        if (Empty())
        {
            *this = other;
            return;
        }
        x0 = std::min(x0, other.x0);
        z0 = std::min(z0, other.z0);
        x1 = std::max(x1, other.x1);
        z1 = std::max(z1, other.z1);
    }

    float TerrainBrush::Weight(const float distance) const
    {
        if (!(radius > 0.0f) || distance >= radius)
            return 0.0f;
        const float t    = distance / radius;
        const float hard = std::clamp(hardness, 0.0f, 1.0f);
        if (t <= hard)
            return 1.0f;
        const float u = (t - hard) / (1.0f - hard);
        switch (falloff)
        {
            case TerrainFalloff::Linear:
                return 1.0f - u;
            case TerrainFalloff::Sphere:
                return std::sqrt(std::max(0.0f, 1.0f - u * u));
            case TerrainFalloff::Tip:
                return (1.0f - u) * (1.0f - u);
            case TerrainFalloff::Smooth:
                break;
        }
        return 1.0f - u * u * (3.0f - 2.0f * u);
    }

    bool TerrainData::IsValid(const TerrainDesc& d)
    {
        return d.resolution >= 5 && d.resolution <= kTerrainMaxResolution &&
               d.chunkSize >= 4 && d.chunkSize <= 128 &&
               (d.resolution - 1) % d.chunkSize == 0 &&
               std::isfinite(d.width) && std::isfinite(d.depth) &&
               d.width > 0.0f && d.depth > 0.0f && std::isfinite(d.minHeight) &&
               std::isfinite(d.maxHeight) && d.minHeight < d.maxHeight;
    }

    TerrainData::TerrainData(const TerrainDesc& desc,
                             const float        initialHeight) : mDesc(desc)
    {
        if (!IsValid(desc) || !std::isfinite(initialHeight))
            throw std::invalid_argument("Invalid terrain description");
        const auto samples =
            static_cast<std::size_t>(desc.resolution) * desc.resolution;
        mHeights.assign(samples, clampHeight(initialHeight));
        mWeights.assign(samples, TerrainWeights { 255 });
        mHoles.assign(static_cast<std::size_t>(desc.resolution - 1) *
                          (desc.resolution - 1),
                      0);
        const auto chunks =
            static_cast<std::size_t>(ChunksPerSide()) * ChunksPerSide();
        mRevision = NextRevision();
        mGeometryRevisions.assign(chunks, mRevision);
        mWeightRevisions.assign(chunks, mRevision);
    }

    Vec2 TerrainData::Spacing() const
    {
        const auto cells = static_cast<float>(mDesc.resolution - 1);
        return { mDesc.width / cells, mDesc.depth / cells };
    }

    Vec2 TerrainData::SamplePosition(const std::uint32_t x,
                                     const std::uint32_t z) const
    {
        const Vec2 spacing = Spacing();
        return { static_cast<float>(x) * spacing.x - mDesc.width * 0.5f,
                 static_cast<float>(z) * spacing.y - mDesc.depth * 0.5f };
    }

    float TerrainData::clampHeight(const float height) const
    {
        return std::clamp(height, mDesc.minHeight, mDesc.maxHeight);
    }

    float TerrainData::Height(const std::uint32_t x,
                              const std::uint32_t z) const
    {
        if (x >= mDesc.resolution || z >= mDesc.resolution)
            throw std::out_of_range("Terrain sample");
        return mHeights[index(x, z)];
    }

    void TerrainData::SetHeight(const std::uint32_t x, const std::uint32_t z,
                                const float height)
    {
        if (x >= mDesc.resolution || z >= mDesc.resolution)
            throw std::out_of_range("Terrain sample");
        if (!std::isfinite(height))
            throw std::invalid_argument("Invalid terrain height");
        mHeights[index(x, z)] = clampHeight(height);
        touchGeometry({ x, z, x, z });
    }

    TerrainWeights TerrainData::Weights(const std::uint32_t x,
                                        const std::uint32_t z) const
    {
        if (x >= mDesc.resolution || z >= mDesc.resolution)
            throw std::out_of_range("Terrain sample");
        return mWeights[index(x, z)];
    }

    void TerrainData::SetWeights(const std::uint32_t x, const std::uint32_t z,
                                 const TerrainWeights& weights)
    {
        if (x >= mDesc.resolution || z >= mDesc.resolution)
            throw std::out_of_range("Terrain sample");
        mWeights[index(x, z)] = weights;
        touchWeights({ x, z, x, z });
    }

    bool TerrainData::CellHole(const std::uint32_t x,
                               const std::uint32_t z) const
    {
        const auto cells = mDesc.resolution - 1;
        return x < cells && z < cells &&
               mHoles[static_cast<std::size_t>(z) * cells + x] != 0;
    }

    void TerrainData::SetCellHole(const std::uint32_t x, const std::uint32_t z,
                                  const bool hole)
    {
        const auto cells = mDesc.resolution - 1;
        if (x >= cells || z >= cells)
            throw std::out_of_range("Terrain cell");
        mHoles[static_cast<std::size_t>(z) * cells + x] = hole ? 1 : 0;
        touchGeometry({ x, z, x + 1, z + 1 });
    }

    bool TerrainData::Contains(const Vec2 position) const
    {
        return std::abs(position.x) <= mDesc.width * 0.5f &&
               std::abs(position.y) <= mDesc.depth * 0.5f;
    }

    float TerrainData::SampleHeight(const Vec2 position) const
    {
        const Vec2  spacing = Spacing();
        const auto  last    = static_cast<float>(mDesc.resolution - 1);
        const float u       = std::clamp(
            (position.x + mDesc.width * 0.5f) / spacing.x, 0.0f, last);
        const float v = std::clamp(
            (position.y + mDesc.depth * 0.5f) / spacing.y, 0.0f, last);
        const auto x =
            std::min(static_cast<std::uint32_t>(u), mDesc.resolution - 2);
        const auto z =
            std::min(static_cast<std::uint32_t>(v), mDesc.resolution - 2);
        const float fx  = u - static_cast<float>(x);
        const float fz  = v - static_cast<float>(z);
        const float h00 = mHeights[index(x, z)];
        const float h11 = mHeights[index(x + 1, z + 1)];
        // Same diagonal as the mesh and the physics heightfield.
        if (fx > fz)
        {
            const float h10 = mHeights[index(x + 1, z)];
            return h00 + (h10 - h00) * fx + (h11 - h10) * fz;
        }
        const float h01 = mHeights[index(x, z + 1)];
        return h00 + (h11 - h01) * fx + (h01 - h00) * fz;
    }

    Vec3 TerrainData::SampleNormal(const Vec2 position) const
    {
        const Vec2  s     = Spacing();
        const float left  = SampleHeight({ position.x - s.x, position.y });
        const float right = SampleHeight({ position.x + s.x, position.y });
        const float back  = SampleHeight({ position.x, position.y - s.y });
        const float front = SampleHeight({ position.x, position.y + s.y });
        return Normalize(Vec3((left - right) / (2.0f * s.x), 1.0f,
                              (back - front) / (2.0f * s.y)));
    }

    float TerrainData::SlopeDegrees(const Vec2 position) const
    {
        const float up = std::clamp(SampleNormal(position).y, -1.0f, 1.0f);
        return std::acos(up) * 57.29577951f;
    }

    bool TerrainData::IsHole(const Vec2 position) const
    {
        if (!Contains(position))
            return false;
        const Vec2 spacing = Spacing();
        const auto cell    = [this](const float v, const float step) {
            return std::min(
                static_cast<std::uint32_t>(std::max(0.0f, v / step)),
                mDesc.resolution - 2);
        };
        return CellHole(cell(position.x + mDesc.width * 0.5f, spacing.x),
                        cell(position.y + mDesc.depth * 0.5f, spacing.y));
    }

    std::optional<float> TerrainData::Raycast(const Ray& ray) const
    {
        const Vec3 half(mDesc.width * 0.5f, 0.0f, mDesc.depth * 0.5f);
        // Clip to the bounding box, then walk the cells it crosses in XZ.
        float       enter = 0.0f;
        float       leave = 1.0e30f;
        const float lo[3] = { -half.x, mDesc.minHeight - 1.0f, -half.z };
        const float hi[3] = { half.x, mDesc.maxHeight + 1.0f, half.z };
        const float o[3]  = { ray.origin.x, ray.origin.y, ray.origin.z };
        const float d[3]  = { ray.direction.x, ray.direction.y,
                              ray.direction.z };
        for (int i = 0; i < 3; ++i)
        {
            if (!std::isfinite(o[i]) || !std::isfinite(d[i]))
                return std::nullopt;
            if (std::abs(d[i]) < 1.0e-9f)
            {
                if (o[i] < lo[i] || o[i] > hi[i])
                    return std::nullopt;
                continue;
            }
            float a = (lo[i] - o[i]) / d[i];
            float b = (hi[i] - o[i]) / d[i];
            if (a > b)
                std::swap(a, b);
            enter = std::max(enter, a);
            leave = std::min(leave, b);
        }
        if (enter > leave)
            return std::nullopt;

        const Vec2 spacing = Spacing();
        const auto cells   = static_cast<int>(mDesc.resolution - 1);
        const Vec3 start   = ray.At(enter);
        const auto cellOf  = [cells](const float v) {
            return std::clamp(static_cast<int>(std::floor(v)), 0, cells - 1);
        };
        int x = cellOf((start.x + half.x) / spacing.x);
        int z = cellOf((start.z + half.z) / spacing.y);

        const auto axis = [enter](const float origin, const float direction,
                                  const float offset, const float step,
                                  const int cell, float& next, float& delta,
                                  int& stride) {
            if (std::abs(direction) < 1.0e-9f)
            {
                next = delta = 1.0e30f;
                stride       = 0;
                return;
            }
            stride = direction > 0.0f ? 1 : -1;
            const float border =
                static_cast<float>(cell + (direction > 0.0f ? 1 : 0)) * step -
                offset;
            next  = std::max(enter, (border - origin) / direction);
            delta = step / std::abs(direction);
        };
        float nextX, nextZ, deltaX, deltaZ;
        int   strideX, strideZ;
        axis(ray.origin.x, ray.direction.x, half.x, spacing.x, x, nextX, deltaX,
             strideX);
        axis(ray.origin.z, ray.direction.z, half.z, spacing.y, z, nextZ, deltaZ,
             strideZ);

        while (x >= 0 && z >= 0 && x < cells && z < cells)
        {
            if (!CellHole(static_cast<std::uint32_t>(x),
                          static_cast<std::uint32_t>(z)))
            {
                const auto point = [&](const int i, const int j) {
                    const Vec2 p =
                        SamplePosition(static_cast<std::uint32_t>(i),
                                       static_cast<std::uint32_t>(j));
                    return Vec3(p.x,
                                mHeights[index(static_cast<std::uint32_t>(i),
                                               static_cast<std::uint32_t>(j))],
                                p.y);
                };
                const Vec3 v00   = point(x, z);
                const Vec3 v11   = point(x + 1, z + 1);
                auto       first = fra::Raycast(ray, v00, point(x, z + 1), v11);
                auto second      = fra::Raycast(ray, v00, v11, point(x + 1, z));
                if (first && *first < 0.0f)
                    first.reset();
                if (second && *second < 0.0f)
                    second.reset();
                if (first && second)
                    return std::min(*first, *second);
                if (first)
                    return first;
                if (second)
                    return second;
            }
            if (std::min(nextX, nextZ) > leave)
                break;
            if (nextX < nextZ)
            {
                nextX += deltaX;
                x += strideX;
            }
            else
            {
                nextZ += deltaZ;
                z += strideZ;
            }
        }
        return std::nullopt;
    }

    TerrainPatch TerrainData::Capture(const TerrainRect& rect) const
    {
        TerrainPatch patch;
        if (rect.Empty() || rect.x1 >= mDesc.resolution ||
            rect.z1 >= mDesc.resolution)
            return patch;
        patch.rect       = rect;
        const auto cells = mDesc.resolution - 1;
        for (auto z = rect.z0; z <= rect.z1; ++z)
            for (auto x = rect.x0; x <= rect.x1; ++x)
            {
                patch.heights.push_back(mHeights[index(x, z)]);
                patch.weights.push_back(mWeights[index(x, z)]);
                patch.holes.push_back(
                    x < cells && z < cells
                        ? mHoles[static_cast<std::size_t>(z) * cells + x]
                        : 0);
            }
        return patch;
    }

    TerrainRect TerrainData::Apply(const TerrainPatch& patch)
    {
        const auto& rect = patch.rect;
        if (rect.Empty() || rect.x1 >= mDesc.resolution ||
            rect.z1 >= mDesc.resolution)
            return {};
        const auto count = static_cast<std::size_t>(rect.x1 - rect.x0 + 1) *
                           (rect.z1 - rect.z0 + 1);
        if (patch.heights.size() != count || patch.weights.size() != count ||
            patch.holes.size() != count)
            return {};

        const auto  cells = mDesc.resolution - 1;
        std::size_t i     = 0;
        TerrainRect geometry;
        TerrainRect paint;
        for (auto z = rect.z0; z <= rect.z1; ++z)
            for (auto x = rect.x0; x <= rect.x1; ++x, ++i)
            {
                auto& height = mHeights[index(x, z)];
                if (height != patch.heights[i])
                {
                    height = patch.heights[i];
                    geometry.Add(x, z);
                }
                auto& weights = mWeights[index(x, z)];
                if (weights != patch.weights[i])
                {
                    weights = patch.weights[i];
                    paint.Add(x, z);
                }
                if (x < cells && z < cells)
                {
                    auto& hole =
                        mHoles[static_cast<std::size_t>(z) * cells + x];
                    if (hole != patch.holes[i])
                    {
                        hole = patch.holes[i];
                        geometry.Add({ x, z, x + 1, z + 1 });
                    }
                }
            }
        touchGeometry(geometry);
        touchWeights(paint);
        geometry.Add(paint);
        return geometry;
    }

    TerrainData TerrainData::Resample(const TerrainDesc& desc) const
    {
        TerrainData out(desc);
        const auto  cells = desc.resolution - 1;
        const Vec2 scale { mDesc.width / desc.width, mDesc.depth / desc.depth };
        const auto last    = static_cast<float>(mDesc.resolution - 1);
        const Vec2 spacing = Spacing();
        const auto nearest =
            [&](const float v, const float half, const float step) {
                return static_cast<std::uint32_t>(
                    std::clamp(std::round((v + half) / step), 0.0f, last));
            };
        for (std::uint32_t z = 0; z < desc.resolution; ++z)
            for (std::uint32_t x = 0; x < desc.resolution; ++x)
            {
                // The landscape keeps its relative layout when resized.
                const Vec2 p = out.SamplePosition(x, z) * scale;
                out.mHeights[out.index(x, z)] =
                    out.clampHeight(SampleHeight(p));
                out.mWeights[out.index(x, z)] = mWeights[index(
                    nearest(p.x, mDesc.width * 0.5f, spacing.x),
                    nearest(p.y, mDesc.depth * 0.5f, spacing.y))];
                if (x < cells && z < cells)
                {
                    const Vec2 center = (out.SamplePosition(x, z) +
                                         out.SamplePosition(x + 1, z + 1)) *
                                        0.5f * scale;
                    out.mHoles[static_cast<std::size_t>(z) * cells + x] =
                        IsHole(center) ? 1 : 0;
                }
            }
        return out;
    }

    bool TerrainData::ImportRaw16(const std::span<const std::byte> bytes)
    {
        const auto count = bytes.size() / 2;
        const auto side  = static_cast<std::uint32_t>(
            std::llround(std::sqrt(static_cast<double>(count))));
        if (bytes.size() % 2 != 0 || side < 2 ||
            static_cast<std::size_t>(side) * side != count)
            return false;

        const auto value = [&](const std::uint32_t x, const std::uint32_t z) {
            const auto i = (static_cast<std::size_t>(z) * side + x) * 2;
            return static_cast<float>(
                std::to_integer<int>(bytes[i]) |
                (std::to_integer<int>(bytes[i + 1]) << 8));
        };
        const float ratio = static_cast<float>(side - 1) /
                            static_cast<float>(mDesc.resolution - 1);
        const float range = mDesc.maxHeight - mDesc.minHeight;
        for (std::uint32_t z = 0; z < mDesc.resolution; ++z)
            for (std::uint32_t x = 0; x < mDesc.resolution; ++x)
            {
                const float u = static_cast<float>(x) * ratio;
                const float v = static_cast<float>(z) * ratio;
                const auto  x0 =
                    std::min(static_cast<std::uint32_t>(u), side - 2);
                const auto z0 =
                    std::min(static_cast<std::uint32_t>(v), side - 2);
                const float fx = u - static_cast<float>(x0);
                const float fz = v - static_cast<float>(z0);
                const float top =
                    value(x0, z0) * (1 - fx) + value(x0 + 1, z0) * fx;
                const float bottom =
                    value(x0, z0 + 1) * (1 - fx) + value(x0 + 1, z0 + 1) * fx;
                mHeights[index(x, z)] = clampHeight(
                    mDesc.minHeight +
                    range * (top * (1 - fz) + bottom * fz) / 65535.0f);
            }
        touchGeometry({ 0, 0, mDesc.resolution - 1, mDesc.resolution - 1 });
        return true;
    }

    std::vector<std::byte> TerrainData::ExportRaw16() const
    {
        std::vector<std::byte> out;
        out.reserve(mHeights.size() * 2);
        const float range = mDesc.maxHeight - mDesc.minHeight;
        for (const float height : mHeights)
        {
            const auto v = static_cast<std::uint32_t>(std::lround(
                Saturate((height - mDesc.minHeight) / range) * 65535.0f));
            out.push_back(static_cast<std::byte>(v & 255u));
            out.push_back(static_cast<std::byte>(v >> 8));
        }
        return out;
    }

    std::vector<std::byte> TerrainData::Serialize() const
    {
        std::vector<std::byte> out;
        Put(out, &kMagic, sizeof(kMagic));
        Put(out, &mDesc.resolution, 4);
        Put(out, &mDesc.chunkSize, 4);
        Put(out, &mDesc.width, 4);
        Put(out, &mDesc.depth, 4);
        Put(out, &mDesc.minHeight, 4);
        Put(out, &mDesc.maxHeight, 4);

        // Heights as deltas of the quantised values: smooth ground gives long
        // runs, above all in the high byte.
        const auto                raw = ExportRaw16();
        std::vector<std::uint8_t> low(mHeights.size());
        std::vector<std::uint8_t> high(mHeights.size());
        std::uint16_t             previous = 0;
        for (std::size_t i = 0; i < mHeights.size(); ++i)
        {
            const auto v = static_cast<std::uint16_t>(
                std::to_integer<int>(raw[2 * i]) |
                (std::to_integer<int>(raw[2 * i + 1]) << 8));
            const auto delta = static_cast<std::uint16_t>(v - previous);
            previous         = v;
            low[i]           = static_cast<std::uint8_t>(delta & 255u);
            high[i]          = static_cast<std::uint8_t>(delta >> 8);
        }
        PutPlane(out, low);
        PutPlane(out, high);

        std::vector<std::uint8_t> plane(mWeights.size());
        for (std::uint32_t layer = 0; layer < kTerrainMaxLayers; ++layer)
        {
            for (std::size_t i = 0; i < mWeights.size(); ++i)
                plane[i] = mWeights[i][layer];
            PutPlane(out, plane);
        }
        PutPlane(out, mHoles);
        return out;
    }

    std::optional<TerrainData> TerrainData::Deserialize(
        std::span<const std::byte> bytes)
    {
        std::uint32_t magic = 0;
        TerrainDesc   desc;
        if (!Get(bytes, &magic, 4) || magic != kMagic ||
            !Get(bytes, &desc.resolution, 4) ||
            !Get(bytes, &desc.chunkSize, 4) || !Get(bytes, &desc.width, 4) ||
            !Get(bytes, &desc.depth, 4) || !Get(bytes, &desc.minHeight, 4) ||
            !Get(bytes, &desc.maxHeight, 4) || !IsValid(desc))
            return std::nullopt;

        TerrainData               data(desc);
        const auto                samples = data.mHeights.size();
        std::vector<std::uint8_t> low(samples);
        std::vector<std::uint8_t> high(samples);
        if (!GetPlane(bytes, low) || !GetPlane(bytes, high))
            return std::nullopt;
        const float   range    = desc.maxHeight - desc.minHeight;
        std::uint16_t previous = 0;
        for (std::size_t i = 0; i < samples; ++i)
        {
            previous = static_cast<std::uint16_t>(
                previous + (low[i] | (high[i] << 8)));
            data.mHeights[i] = data.clampHeight(
                desc.minHeight +
                range * static_cast<float>(previous) / 65535.0f);
        }
        std::vector<std::uint8_t> plane(samples);
        for (std::uint32_t layer = 0; layer < kTerrainMaxLayers; ++layer)
        {
            if (!GetPlane(bytes, plane))
                return std::nullopt;
            for (std::size_t i = 0; i < samples; ++i)
                data.mWeights[i][layer] = plane[i];
        }
        if (!GetPlane(bytes, data.mHoles) || !bytes.empty())
            return std::nullopt;
        return data;
    }

    std::uint64_t TerrainData::GeometryRevision(const std::uint32_t cx,
                                                const std::uint32_t cz) const
    {
        return mGeometryRevisions.at(cz * ChunksPerSide() + cx);
    }

    std::uint64_t TerrainData::WeightRevision(const std::uint32_t cx,
                                              const std::uint32_t cz) const
    {
        return mWeightRevisions.at(cz * ChunksPerSide() + cx);
    }

    void TerrainData::touch(std::vector<std::uint64_t>& revisions,
                            const TerrainRect& rect, const std::uint32_t halo)
    {
        if (rect.Empty())
            return;
        // Chunks share border samples, and normals read one sample beyond.
        const auto last = mDesc.resolution - 1;
        const auto size = mDesc.chunkSize;
        const auto lo   = [&](const std::uint32_t v) {
            return (std::max(v, halo) - halo) / size;
        };
        const auto hi = [&](const std::uint32_t v) {
            return std::min(v + halo - std::min(halo, 1u), last - 1) / size;
        };
        mRevision = NextRevision();
        for (auto z = lo(rect.z0); z <= hi(rect.z1); ++z)
            for (auto x = lo(rect.x0); x <= hi(rect.x1); ++x)
                revisions[z * ChunksPerSide() + x] = mRevision;
    }

    void TerrainData::touchGeometry(const TerrainRect& rect)
    {
        touch(mGeometryRevisions, rect, 2);
    }

    void TerrainData::touchWeights(const TerrainRect& rect)
    {
        touch(mWeightRevisions, rect, 1);
    }

} // namespace FREYA_NAMESPACE
