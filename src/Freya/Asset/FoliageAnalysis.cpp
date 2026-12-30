#include "Freya/Asset/FoliageAnalysis.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace FREYA_NAMESPACE
{
    namespace
    {
        /// Vertices closer than this (metres) weld into one.
        constexpr double        kWeldQuantum         = 1e-4;
        constexpr double        kCardLambda          = 0.8;
        constexpr double        kBladeLambda         = 0.6;
        constexpr double        kMinBoundary         = 0.4;
        constexpr double        kGroundBand          = 0.03;
        constexpr std::uint32_t kMaxFoliageTriangles = 32;
        constexpr float         kHangingBaseWeight   = 0.7f;
        constexpr std::uint32_t kNone =
            std::numeric_limits<std::uint32_t>::max();

        enum class Kind : std::uint8_t
        {
            Solid,
            Card,
            Blade
        };

        struct Component
        {
            Kind  kind        = Kind::Solid;
            float centroid[3] = {};
            float minY        = 0.f;
            float height      = 0.f; ///< maxY - minY of the component
            float maxDist     = 0.f; ///< farthest vertex from the centroid
            float phase       = 0.f;
        };

        /// Per-component sums, accumulated in one pass over the faces.
        struct Accum
        {
            double nn[6] = {}; ///< sum area * n n^T: xx, yy, zz, xy, xz, yz
            double area  = 0.0;
            double centroid[3]     = {};
            double minY            = std::numeric_limits<double>::max();
            double maxY            = std::numeric_limits<double>::lowest();
            std::uint32_t tris     = 0;
            std::uint32_t edges    = 0;
            std::uint32_t boundary = 0;
        };

        std::uint64_t Mix(std::uint64_t z)
        {
            z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ULL;
            z = (z ^ (z >> 27)) * 0x94d049bb133111ebULL;
            return z ^ (z >> 31);
        }

        struct PosKey
        {
            std::int64_t x, y, z;
            bool         operator==(const PosKey&) const = default;
        };

        struct PosKeyHash
        {
            std::size_t operator()(const PosKey& k) const noexcept
            {
                std::uint64_t h = Mix(static_cast<std::uint64_t>(k.x));
                h               = Mix(h ^ static_cast<std::uint64_t>(k.y));
                h               = Mix(h ^ static_cast<std::uint64_t>(k.z));
                return static_cast<std::size_t>(h);
            }
        };

        struct TriKey
        {
            std::uint32_t v[3];
            bool          operator==(const TriKey&) const = default;
        };

        struct TriKeyHash
        {
            std::size_t operator()(const TriKey& k) const noexcept
            {
                std::uint64_t h = Mix(k.v[0]);
                h               = Mix(h ^ k.v[1]);
                h               = Mix(h ^ k.v[2]);
                return static_cast<std::size_t>(h);
            }
        };

        std::uint64_t EdgeKey(std::uint32_t a, std::uint32_t b)
        {
            const auto lo = std::min(a, b);
            const auto hi = std::max(a, b);
            return (static_cast<std::uint64_t>(lo) << 32) | hi;
        }

        /// Union-find with path halving and union by size.
        class DisjointSet
        {
          public:
            explicit DisjointSet(std::size_t n) : mParent(n), mSize(n, 1)
            {
                for (std::size_t i = 0; i < n; ++i)
                    mParent[i] = static_cast<std::uint32_t>(i);
            }

            std::uint32_t Find(std::uint32_t v)
            {
                while (mParent[v] != v)
                {
                    mParent[v] = mParent[mParent[v]];
                    v          = mParent[v];
                }
                return v;
            }

            void Union(std::uint32_t a, std::uint32_t b)
            {
                a = Find(a);
                b = Find(b);
                if (a == b)
                    return;
                if (mSize[a] < mSize[b])
                    std::swap(a, b);
                mParent[b] = a;
                mSize[a] += mSize[b];
            }

          private:
            std::vector<std::uint32_t> mParent;
            std::vector<std::uint32_t> mSize;
        };

        /// Largest eigenvalue of the symmetric 3x3 matrix
        /// [[a, d, e], [d, b, f], [e, f, c]], closed form (no iteration).
        double LargestEigenvalue(double a, double b, double c, double d,
                                 double e, double f)
        {
            const double q  = (a + b + c) / 3.0;
            const double p1 = d * d + e * e + f * f;
            if (p1 <= 0.0)
                return std::max({ a, b, c });

            const double p2 = (a - q) * (a - q) + (b - q) * (b - q) +
                              (c - q) * (c - q) + 2.0 * p1;
            const double p  = std::sqrt(p2 / 6.0);

            // B = (M - qI) / p
            const double ba = (a - q) / p;
            const double bb = (b - q) / p;
            const double bc = (c - q) / p;
            const double bd = d / p;
            const double be = e / p;
            const double bf = f / p;
            const double det =
                ba * (bb * bc - bf * bf) - bd * (bd * bc - bf * be) +
                be * (bd * bf - bb * be);

            const double r   = std::clamp(det / 2.0, -1.0, 1.0);
            const double phi = std::acos(r) / 3.0;
            return q + 2.0 * p * std::cos(phi);
        }

        /// Stable hash of a position, mapped to 0..1.
        float HashPhase(const float (&p)[3])
        {
            const auto qx = static_cast<std::int64_t>(
                std::llround(static_cast<double>(p[0]) / kWeldQuantum));
            const auto qy = static_cast<std::int64_t>(
                std::llround(static_cast<double>(p[1]) / kWeldQuantum));
            const auto qz = static_cast<std::int64_t>(
                std::llround(static_cast<double>(p[2]) / kWeldQuantum));
            std::uint64_t h = Mix(static_cast<std::uint64_t>(qx));
            h               = Mix(h ^ static_cast<std::uint64_t>(qy));
            h               = Mix(h ^ static_cast<std::uint64_t>(qz));
            return static_cast<float>(h >> 40) * (1.0f / 16777216.0f);
        }
    } // namespace

    FoliageStats AnalyzeFoliage(std::span<Vertex>              vertices,
                                std::span<const std::uint32_t> indices)
    {
        FoliageStats      stats;
        const std::size_t n = vertices.size();
        if (n == 0)
            return stats;

        // 1. Weld by quantised position.
        std::vector<std::uint32_t> welded(n);
        std::uint32_t              weldCount = 0;
        {
            std::unordered_map<PosKey, std::uint32_t, PosKeyHash> ids;
            ids.reserve(n);
            for (std::size_t i = 0; i < n; ++i)
            {
                const auto&  p = vertices[i].position;
                const PosKey key {
                    std::llround(static_cast<double>(p.x) / kWeldQuantum),
                    std::llround(static_cast<double>(p.y) / kWeldQuantum),
                    std::llround(static_cast<double>(p.z) / kWeldQuantum)
                };
                const auto [it, inserted] = ids.try_emplace(key, weldCount);
                if (inserted)
                    ++weldCount;
                welded[i] = it->second;
            }
        }

        // 2. Unique, non-degenerate triangles. Double-sided cards repeat
        // every face with the opposite winding; keep the first copy.
        const std::size_t          triCount = indices.size() / 3;
        std::vector<std::uint32_t> faces; // first triangle of each unique face
        faces.reserve(triCount);
        {
            std::unordered_set<TriKey, TriKeyHash> seen;
            seen.reserve(triCount);
            for (std::size_t t = 0; t < triCount; ++t)
            {
                const std::uint32_t i0 = indices[3 * t];
                const std::uint32_t i1 = indices[3 * t + 1];
                const std::uint32_t i2 = indices[3 * t + 2];
                if (i0 >= n || i1 >= n || i2 >= n)
                    continue;
                const std::uint32_t a = welded[i0];
                const std::uint32_t b = welded[i1];
                const std::uint32_t c = welded[i2];
                if (a == b || b == c || a == c)
                    continue;

                const auto&  pa  = vertices[i0].position;
                const auto&  pb  = vertices[i1].position;
                const auto&  pc  = vertices[i2].position;
                const double e1x = pb.x - pa.x, e1y = pb.y - pa.y,
                             e1z = pb.z - pa.z;
                const double e2x = pc.x - pa.x, e2y = pc.y - pa.y,
                             e2z = pc.z - pa.z;
                const double cx  = e1y * e2z - e1z * e2y;
                const double cy  = e1z * e2x - e1x * e2z;
                const double cz  = e1x * e2y - e1y * e2x;
                if (cx * cx + cy * cy + cz * cz <= 0.0)
                    continue;

                TriKey key { { a, b, c } };
                std::sort(key.v, key.v + 3);
                if (seen.insert(key).second)
                    faces.push_back(static_cast<std::uint32_t>(t));
            }
        }

        // 3. Connected components through shared welded vertices.
        DisjointSet sets(weldCount);
        for (const auto t : faces)
        {
            const auto a = welded[indices[3 * t]];
            const auto b = welded[indices[3 * t + 1]];
            const auto c = welded[indices[3 * t + 2]];
            sets.Union(a, b);
            sets.Union(b, c);
        }

        // Compact id per root, created in face order.
        std::vector<std::uint32_t> compOfRoot(weldCount, kNone);
        std::vector<Accum>         accs;
        for (const auto t : faces)
        {
            const auto root = sets.Find(welded[indices[3 * t]]);
            if (compOfRoot[root] == kNone)
            {
                compOfRoot[root] = static_cast<std::uint32_t>(accs.size());
                accs.emplace_back();
            }
        }

        // 4. Edge use counts over unique faces.
        std::unordered_map<std::uint64_t, std::uint32_t> edgeUses;
        edgeUses.reserve(faces.size() * 3 / 2 + 3);
        for (const auto t : faces)
        {
            const auto a = welded[indices[3 * t]];
            const auto b = welded[indices[3 * t + 1]];
            const auto c = welded[indices[3 * t + 2]];
            ++edgeUses[EdgeKey(a, b)];
            ++edgeUses[EdgeKey(b, c)];
            ++edgeUses[EdgeKey(c, a)];
        }
        for (const auto& [key, uses] : edgeUses)
        {
            const auto a   = static_cast<std::uint32_t>(key >> 32);
            Accum&     acc = accs[compOfRoot[sets.Find(a)]];
            ++acc.edges;
            if (uses == 1)
                ++acc.boundary;
        }

        // 5. Area-weighted normal tensor and bounds per component.
        for (const auto t : faces)
        {
            const auto  i0 = indices[3 * t];
            const auto  i1 = indices[3 * t + 1];
            const auto  i2 = indices[3 * t + 2];
            const auto& pa = vertices[i0].position;
            const auto& pb = vertices[i1].position;
            const auto& pc = vertices[i2].position;

            const double e1x = pb.x - pa.x, e1y = pb.y - pa.y,
                         e1z = pb.z - pa.z;
            const double e2x = pc.x - pa.x, e2y = pc.y - pa.y,
                         e2z  = pc.z - pa.z;
            double       cx   = e1y * e2z - e1z * e2y;
            double       cy   = e1z * e2x - e1x * e2z;
            double       cz   = e1x * e2y - e1y * e2x;
            const double len  = std::sqrt(cx * cx + cy * cy + cz * cz);
            const double area = 0.5 * len;
            cx /= len;
            cy /= len;
            cz /= len;

            Accum& acc = accs[compOfRoot[sets.Find(welded[i0])]];
            acc.nn[0] += area * cx * cx;
            acc.nn[1] += area * cy * cy;
            acc.nn[2] += area * cz * cz;
            acc.nn[3] += area * cx * cy;
            acc.nn[4] += area * cx * cz;
            acc.nn[5] += area * cy * cz;
            acc.area += area;

            const double mx = (pa.x + pb.x + pc.x) / 3.0;
            const double my = (pa.y + pb.y + pc.y) / 3.0;
            const double mz = (pa.z + pb.z + pc.z) / 3.0;
            acc.centroid[0] += area * mx;
            acc.centroid[1] += area * my;
            acc.centroid[2] += area * mz;
            ++acc.tris;
            for (const auto* p : { &pa, &pb, &pc })
            {
                acc.minY = std::min(acc.minY, static_cast<double>(p->y));
                acc.maxY = std::max(acc.maxY, static_cast<double>(p->y));
            }
        }

        // Mesh extent, used for the ground test of blades.
        double meshMinY = std::numeric_limits<double>::max();
        double meshMaxY = std::numeric_limits<double>::lowest();
        for (const auto& v : vertices)
        {
            meshMinY = std::min(meshMinY, static_cast<double>(v.position.y));
            meshMaxY = std::max(meshMaxY, static_cast<double>(v.position.y));
        }
        const double meshHeight = meshMaxY - meshMinY;

        // 6. Classify each component.
        std::vector<Component> comps(accs.size());
        for (std::size_t c = 0; c < accs.size(); ++c)
        {
            const Accum& acc = accs[c];
            Component&   out = comps[c];
            if (acc.area <= 0.0)
                continue;

            const double inv = 1.0 / acc.area;
            const double l1  = LargestEigenvalue(
                acc.nn[0] * inv, acc.nn[1] * inv, acc.nn[2] * inv,
                acc.nn[3] * inv, acc.nn[4] * inv, acc.nn[5] * inv);
            const double boundaryFrac =
                acc.edges > 0 ? static_cast<double>(acc.boundary) /
                                    static_cast<double>(acc.edges)
                              : 0.0;
            const bool open  = boundaryFrac >= kMinBoundary;
            const bool small = acc.tris <= kMaxFoliageTriangles;

            // Rooted on the ground (y = 0) comes first: a grass blade is
            // nearly flat (lambda1 > 0.8) and would otherwise match the card
            // rule. The ground is the model origin, not the mesh's lowest
            // point, so a lone raised card is never rooted.
            if (small && open && l1 > kBladeLambda &&
                std::abs(acc.minY) <= kGroundBand * meshHeight)
                out.kind = Kind::Blade;
            else if (small && open && l1 > kCardLambda)
                out.kind = Kind::Card;
            else
                out.kind = Kind::Solid;

            for (int k = 0; k < 3; ++k)
                out.centroid[k] = static_cast<float>(acc.centroid[k] * inv);
            out.minY   = static_cast<float>(acc.minY);
            out.height = static_cast<float>(acc.maxY - acc.minY);
            out.phase  = HashPhase(out.centroid);

            switch (out.kind)
            {
                case Kind::Card:
                    ++stats.cards;
                    break;
                case Kind::Blade:
                    ++stats.blades;
                    break;
                case Kind::Solid:
                    ++stats.solid;
                    break;
            }
        }

        // Component of every original vertex (kNone when unreferenced).
        std::vector<std::uint32_t> compOf(n, kNone);
        for (std::size_t i = 0; i < n; ++i)
        {
            const auto c = compOfRoot[sets.Find(welded[i])];
            compOf[i]    = c;
        }

        // 7. Distance of the farthest vertex of each card from its centroid.
        for (std::size_t i = 0; i < n; ++i)
        {
            const auto c = compOf[i];
            if (c == kNone || comps[c].kind != Kind::Card)
                continue;
            const auto& p    = vertices[i].position;
            const float dx   = p.x - comps[c].centroid[0];
            const float dy   = p.y - comps[c].centroid[1];
            const float dz   = p.z - comps[c].centroid[2];
            comps[c].maxDist = std::max(
                comps[c].maxDist, std::sqrt(dx * dx + dy * dy + dz * dz));
        }

        // 8. Write weights. x is left as it was; w marks the analysis.
        for (std::size_t i = 0; i < n; ++i)
        {
            auto& w = vertices[i].weights;
            w.y     = 0.f;
            w.z     = 0.f;
            w.w     = kFoliageAnalysed;

            const auto c = compOf[i];
            if (c == kNone)
                continue;
            const Component& comp = comps[c];
            switch (comp.kind)
            {
                case Kind::Card: {
                    const auto& p  = vertices[i].position;
                    const float dx = p.x - comp.centroid[0];
                    const float dy = p.y - comp.centroid[1];
                    const float dz = p.z - comp.centroid[2];
                    const float d  = std::sqrt(dx * dx + dy * dy + dz * dz);
                    const float t = comp.maxDist > 0.f
                                        ? std::clamp(d / comp.maxDist, 0.f, 1.f)
                                        : 0.f;
                    w.y = kHangingBaseWeight + (1.f - kHangingBaseWeight) * t;
                    w.z = comp.phase;
                    break;
                }
                case Kind::Blade: {
                    const float t =
                        comp.height > 0.f
                            ? std::clamp((vertices[i].position.y - comp.minY) /
                                             comp.height,
                                         0.f, 1.f)
                            : 0.f;
                    w.y = t;
                    w.z = comp.phase;
                    break;
                }
                case Kind::Solid:
                    break;
            }
        }

        return stats;
    }

    void MarkFoliageStatic(std::span<Vertex> vertices)
    {
        for (auto& v : vertices)
        {
            v.weights.y = 0.f;
            v.weights.z = 0.f;
            v.weights.w = kFoliageStatic;
        }
    }
} // namespace FREYA_NAMESPACE
