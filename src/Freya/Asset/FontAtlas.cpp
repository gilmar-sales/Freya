#include "Freya/Asset/FontAtlas.hpp"

#define STB_TRUETYPE_IMPLEMENTATION
#include "Freya/Vendor/stb_truetype.h"

#include "Freya/Asset/MaterialDescriptorResources.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>
#include <iostream>
#include <msdfgen.h>
#include <vector>

namespace FREYA_NAMESPACE
{
    namespace
    {
        constexpr std::uint32_t kAtlasSize = 1024;

        std::vector<unsigned char> ReadFile(const std::string& path)
        {
            std::ifstream in(path, std::ios::binary);
            if (!in)
                return {};
            in.seekg(0, std::ios::end);
            const auto size = static_cast<std::size_t>(in.tellg());
            in.seekg(0, std::ios::beg);
            std::vector<unsigned char> bytes(size);
            in.read(reinterpret_cast<char*>(bytes.data()),
                    static_cast<std::streamsize>(size));
            return bytes;
        }
        // Convert stb's font units to glyph-local pixels, keeping Y up for
        // winding and flipping only the generated bitmap rows.
        bool BakeMsdf(const stbtt_fontinfo& info, int glyph, float scale,
                      int pad, int left, int top, int w, int h,
                      unsigned char* dst, int stride)
        {
            using namespace msdfgen;
            Shape shape;
            shape.inverseYAxis     = true;
            stbtt_vertex* vertices = nullptr;
            int           count = stbtt_GetGlyphShape(&info, glyph, &vertices);
            auto          point = [&](int x, int y) {
                return Point2(x * scale - left, y * scale + top + h);
            };
            Point2 last;
            for (int i = 0; i < count; ++i)
            {
                auto&  v   = vertices[i];
                Point2 end = point(v.x, v.y);
                if (v.type == STBTT_vmove)
                    shape.addContour();
                else if (v.type == STBTT_vline && end != last)
                    shape.contours.back().addEdge(EdgeHolder(last, end));
                else if (v.type == STBTT_vcurve)
                    shape.contours.back().addEdge(
                        EdgeHolder(last, point(v.cx, v.cy), end));
                else if (v.type == STBTT_vcubic)
                    shape.contours.back().addEdge(EdgeHolder(
                        last, point(v.cx, v.cy), point(v.cx1, v.cy1), end));
                last = end;
            }
            stbtt_FreeShape(&info, vertices);
            if (!shape.edgeCount() || !shape.validate())
                return false;
            shape.normalize();
            shape.orientContours();
            edgeColoringSimple(shape, 3.0);
            Bitmap<float, 3> bitmap(w, h);
            generateMSDF(bitmap, shape, Projection(), Range(2.0 * pad));
            for (int y = 0; y < h; ++y)
                for (int x = 0; x < w; ++x)
                {
                    auto pixel = dst + y * stride + 4 * x;
                    for (int c = 0; c < 3; ++c)
                        pixel[c] = static_cast<unsigned char>(
                            255 * std::clamp(bitmap(x, y)[c], 0.f, 1.f) + .5f);
                    pixel[3] = 255;
                }
            return true;
        }
    } // namespace

    std::uint32_t FontAtlas::HeapIndex() const
    {
        if (!mTexture.IsValid())
            return 0;
        return MaterialDescriptorResources::TextureHeapIndex(mTexture.Index());
    }

    const FontGlyph* FontAtlas::Find(const char32_t codepoint) const
    {
        const auto it = mGlyphs.find(codepoint);
        if (it != mGlyphs.end())
            return &it->second;
        return nullptr;
    }

    FontAtlas FontAtlas::Create(TexturePool& textures, const std::string& path,
                                const float         pixelHeight,
                                const std::uint32_t padding)
    {
        return Bake(textures, path, pixelHeight, padding, false);
    }

    FontAtlas FontAtlas::CreateMsdf(TexturePool&       textures,
                                    const std::string& path, float pixelHeight,
                                    std::uint32_t padding)
    {
        return Bake(textures, path, pixelHeight, padding, true);
    }

    FontAtlas FontAtlas::Bake(TexturePool& textures, const std::string& path,
                              float pixelHeight, std::uint32_t padding,
                              bool msdf)
    {
        FontAtlas atlas;
        if (!(pixelHeight > 0 && pixelHeight <= kAtlasSize) ||
            padding >= kAtlasSize / 2)
            return atlas;
        atlas.mMsdf        = msdf;
        atlas.mPixelHeight = pixelHeight;
        atlas.mPadding     = static_cast<float>(std::max(1u, padding));

        auto ttf = ReadFile(path);
        if (ttf.empty())
        {
            std::cerr << "FontAtlas: failed to read " << path << '\n';
            return atlas;
        }

        stbtt_fontinfo info {};
        if (!stbtt_InitFont(&info, ttf.data(), 0))
        {
            std::cerr << "FontAtlas: stbtt_InitFont failed for " << path
                      << '\n';
            return atlas;
        }

        const float scale = stbtt_ScaleForPixelHeight(&info, pixelHeight);
        const int   pad   = static_cast<int>(std::max(1u, padding));
        const unsigned char onEdge = 128;
        const float         distScale =
            static_cast<float>(onEdge) / static_cast<float>(pad);

        const int                  channels = msdf ? 4 : 1;
        std::vector<unsigned char> atlasPixels(
            kAtlasSize * kAtlasSize * channels, 0);

        int packX = 1;
        int packY = 1;
        int rowH  = 0;

        auto tryPack = [&](int w, int h, int& outX, int& outY) -> bool {
            if (w <= 0 || h <= 0)
                return false;
            if (packX + w + 1 > static_cast<int>(kAtlasSize))
            {
                packX = 1;
                packY += rowH + 1;
                rowH = 0;
            }
            if (packY + h + 1 > static_cast<int>(kAtlasSize))
                return false;
            outX = packX;
            outY = packY;
            packX += w + 1;
            rowH = std::max(rowH, h);
            return true;
        };

        auto bakeCodepoint = [&](char32_t cp) {
            const int glyph = stbtt_FindGlyphIndex(&info, static_cast<int>(cp));
            if (glyph == 0 && cp != U' ')
                return;

            int advance = 0;
            int lsb     = 0;
            stbtt_GetGlyphHMetrics(&info, glyph, &advance, &lsb);

            FontGlyph g {};
            g.advance = (advance * scale) / pixelHeight;

            int xoff, yoff, right, bottom;
            stbtt_GetGlyphBitmapBox(
                &info, glyph, scale, scale, &xoff, &yoff, &right, &bottom);
            if (right > xoff && bottom > yoff)
            {
                int w = right - xoff + 2 * pad, h = bottom - yoff + 2 * pad;
                xoff -= pad;
                yoff -= pad;
                int px = 0, py = 0;
                if (w + 2 > int(kAtlasSize) || !tryPack(w, h, px, py))
                {
                    std::cerr << "FontAtlas: atlas overflow\n";
                    return;
                }
                auto dst =
                    atlasPixels.data() + (py * kAtlasSize + px) * channels;
                if (msdf)
                {
                    if (!BakeMsdf(info, glyph, scale, pad, xoff, yoff, w, h,
                                  dst, kAtlasSize * channels))
                        return;
                }
                else
                {
                    unsigned char* sdf =
                        stbtt_GetGlyphSDF(&info, scale, glyph, pad, onEdge,
                                          distScale, &w, &h, &xoff, &yoff);
                    if (!sdf)
                        return;
                    for (int row = 0; row < h; ++row)
                        std::memcpy(dst + row * kAtlasSize, sdf + row * w, w);
                    stbtt_FreeSDF(sdf, nullptr);
                }

                const float invA = 1.f / static_cast<float>(kAtlasSize);
                g.uvRect         = { static_cast<float>(px) * invA,
                                     static_cast<float>(py) * invA,
                                     static_cast<float>(px + w) * invA,
                                     static_cast<float>(py + h) * invA };
                g.planeLeft      = static_cast<float>(xoff) / pixelHeight;
                g.planeTop       = -static_cast<float>(yoff) / pixelHeight;
                g.planeRight     = static_cast<float>(xoff + w) / pixelHeight;
                g.planeBottom    = -static_cast<float>(yoff + h) / pixelHeight;
            }

            atlas.mGlyphs[cp] = g;
        };

        for (char32_t cp = 32; cp <= 126; ++cp)
            bakeCodepoint(cp);
        for (char32_t cp = 160; cp <= 255; ++cp)
            bakeCodepoint(cp);

        if (msdf)
            for (const auto& [a, _] : atlas.mGlyphs)
                for (const auto& [b, unused] : atlas.mGlyphs)
                    if (int k = stbtt_GetCodepointKernAdvance(&info, a, b))
                        atlas.mKerning.emplace((std::uint64_t(a) << 32) | b,
                                               k * scale / pixelHeight);
        atlas.mTexture = textures.CreateTextureFromMemory(
            atlasPixels.data(), kAtlasSize, kAtlasSize, channels, 1);
        return atlas;
    }

} // namespace FREYA_NAMESPACE
