#include "Freya/Core/UiDraw.hpp"
#include "Freya/Math/Math.hpp"

#include "Freya/Asset/FontAtlas.hpp"

#include <algorithm>
#include <string_view>
#include <vector>

namespace FREYA_NAMESPACE
{
    namespace
    {
        bool NextCodepoint(std::string_view utf8, std::size_t& i, char32_t& cp)
        {
            if (i >= utf8.size())
                return false;
            const auto c = static_cast<unsigned char>(utf8[i]);
            if (c < 0x80)
            {
                cp = c;
                ++i;
                return true;
            }
            if ((c & 0xE0) == 0xC0 && i + 1 < utf8.size())
            {
                cp = (static_cast<char32_t>(c & 0x1F) << 6) |
                     (static_cast<unsigned char>(utf8[i + 1]) & 0x3F);
                i += 2;
                return true;
            }
            if ((c & 0xF0) == 0xE0 && i + 2 < utf8.size())
            {
                cp = (static_cast<char32_t>(c & 0x0F) << 12) |
                     (static_cast<char32_t>(
                          static_cast<unsigned char>(utf8[i + 1]) & 0x3F)
                      << 6) |
                     (static_cast<unsigned char>(utf8[i + 2]) & 0x3F);
                i += 3;
                return true;
            }
            ++i;
            cp = U'?';
            return true;
        }

        bool IsSpace(const char32_t cp)
        {
            return cp == U' ' || cp == U'\t';
        }
    } // namespace

    float UiDraw::RichText(const UiRect&              bounds,
                           std::span<const UiTextRun> runs)
    {
        float height = 0;
        for (const auto& run : runs)
            height = std::max(height, run.size);
        if (height <= 0)
            return 0;
        float x = 0, y = 0;
        auto  next = [&] {
            x = 0;
            y += height;
        };
        for (const auto& run : runs)
        {
            if (run.size <= 0)
                continue;
            if (run.icon.texture.IsValid())
            {
                if (bounds.w > 0 && x > 0 && x + run.size > bounds.w)
                    next();
                Sprite({ bounds.x + x, bounds.y + y + height - run.size,
                         run.size, run.size },
                       run.icon, { .tint = run.color });
                x += run.size + run.tracking;
            }
            if (!run.font || !run.font->Valid())
                continue;
            std::size_t   i  = 0;
            char32_t      cp = 0;
            SpinLockGuard lock(mLock);
            char32_t      previous = 0;
            while (NextCodepoint(run.text, i, cp))
            {
                if (cp == U'\n')
                {
                    next();
                    previous = 0;
                    continue;
                }
                auto g = run.font->Find(cp);
                if (!g)
                    g = run.font->Find(U'?');
                if (!g)
                    continue;
                float kern    = run.font->Kerning(previous, cp) * run.size;
                previous      = cp;
                float advance = g->advance * run.size + run.tracking;
                if (bounds.w > 0 && x > 0 && x + kern + advance > bounds.w)
                {
                    next();
                    kern = 0;
                    if (IsSpace(cp))
                    {
                        previous = 0;
                        continue;
                    }
                }
                x += kern;
                UiQuad q {};
                q.rect  = { bounds.x + x + g->planeLeft * run.size,
                            bounds.y + y + height - g->planeTop * run.size,
                            (g->planeRight - g->planeLeft) * run.size,
                            (g->planeTop - g->planeBottom) * run.size };
                q.color = run.color;
                q.textureIndex = run.font->HeapIndex();
                q.flags =
                    run.font->IsMsdf() ? UiFlags::MsdfGlyph : UiFlags::SdfGlyph;
                q.uvRect       = g->uvRect;
                q.outlineWidth = std::clamp(
                    run.outline * .5f / std::max(1.f, run.font->Padding()), 0.f,
                    .49f);
                if (q.rect.z > 0 && q.rect.w > 0)
                    pushUnlocked(q);
                x += advance;
            }
        }
        return y + height;
    }

    std::size_t UiDraw::MeasureLines(std::string_view utf8,
                                     const FontAtlas& font,
                                     const float      heightPx,
                                     const float      wrapW)
    {
        if (heightPx <= 0.f || utf8.empty())
            return 0;

        float       penX = 0.f;
        std::size_t i    = 0;
        char32_t    cp   = 0;

        std::size_t cur     = 0;
        std::size_t maxUsed = 0;
        bool        any     = false;

        // Same wrap decisions as Text() below: newline, advance overflow
        // (non-space), and leading-space skipping.
        char32_t previous = 0;
        while (NextCodepoint(utf8, i, cp))
        {
            if (cp == U'\n')
            {
                previous = 0;
                penX     = 0.f;
                ++cur;
                continue;
            }

            const FontGlyph* g = font.Find(cp);
            if (!g)
                g = font.Find(U'?');
            if (!g)
                continue;

            const float adv  = g->advance * heightPx;
            const float kern = font.Kerning(previous, cp) * heightPx;
            previous         = cp;
            if (wrapW > 0.f && penX > 0.f && penX + kern + adv > wrapW &&
                !IsSpace(cp))
            {
                penX = 0.f;
                ++cur;
            }
            else
                penX += kern;

            if (IsSpace(cp) && wrapW > 0.f && penX + adv > wrapW)
            {
                previous = 0;
                penX     = 0.f;
                ++cur;
                continue;
            }

            any     = true;
            maxUsed = std::max(maxUsed, cur);
            penX += adv;
        }

        return any ? maxUsed + 1 : 0;
    }

    void UiDraw::Text(const UiRect& rect, std::string_view utf8,
                      const FontAtlas& font, const float heightPx,
                      const Vec4& color, const float maxWidth,
                      const float outlineWidthPx, const Vec4& outlineColor)
    {
        if (!font.Valid() || heightPx <= 0.f || utf8.empty())
            return;

        struct Placed
        {
            const FontGlyph* glyph = nullptr;
            float            x     = 0.f;
            float            y     = 0.f; ///< line top (logical px)
        };
        std::vector<Placed> placed;
        placed.reserve(utf8.size());

        const float lineHeight = heightPx;
        const float wrapW =
            maxWidth > 0.f ? maxWidth : (rect.w > 0.f ? rect.w : 0.f);

        float       penX = 0.f;
        float       penY = 0.f;
        std::size_t i    = 0;
        char32_t    cp   = 0;

        char32_t previous = 0;
        while (NextCodepoint(utf8, i, cp))
        {
            if (cp == U'\n')
            {
                previous = 0;
                penX     = 0.f;
                penY += lineHeight;
                continue;
            }

            const FontGlyph* g = font.Find(cp);
            if (!g)
                g = font.Find(U'?');
            if (!g)
                continue;

            const float adv  = g->advance * heightPx;
            const float kern = font.Kerning(previous, cp) * heightPx;
            previous         = cp;
            if (wrapW > 0.f && penX > 0.f && penX + kern + adv > wrapW &&
                !IsSpace(cp))
            {
                penX = 0.f;
                penY += lineHeight;
            }
            else
                penX += kern;

            if (IsSpace(cp) && wrapW > 0.f && penX + adv > wrapW)
            {
                previous = 0;
                penX     = 0.f;
                penY += lineHeight;
                continue;
            }

            placed.push_back({ g, rect.x + penX, rect.y + penY });
            penX += adv;
        }

        if (placed.empty())
            return;

        const float pad = std::max(font.Padding(), 1.f);
        const float outlineSdf =
            std::clamp(outlineWidthPx / pad * 0.5f, 0.f, 0.49f);

        SpinLockGuard lock(mLock);
        for (const auto& p : placed)
        {
            const auto& g  = *p.glyph;
            const float gw = (g.planeRight - g.planeLeft) * heightPx;
            const float gh = (g.planeTop - g.planeBottom) * heightPx;
            if (gw <= 1e-5f || gh <= 1e-5f)
                continue;

            // rect.y is line-box top; baseline at +heightPx (em square).
            const float baselineY = p.y + heightPx;
            const float gx        = p.x + g.planeLeft * heightPx;
            const float gy        = baselineY - g.planeTop * heightPx;

            UiQuad q {};
            q.rect         = { gx, gy, gw, gh };
            q.uvRect       = g.uvRect;
            q.color        = color;
            q.textureIndex = font.HeapIndex();
            q.flags   = font.IsMsdf() ? UiFlags::MsdfGlyph : UiFlags::SdfGlyph;
            q.clipMax = 1.f;
            q.outlineWidth = outlineSdf;
            q.outlineColor = outlineColor;
            pushUnlocked(q);
        }
    }

} // namespace FREYA_NAMESPACE
