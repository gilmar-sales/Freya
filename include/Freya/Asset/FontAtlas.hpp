#pragma once

#include "Freya/Export.hpp"

#include "Freya/Asset/TexturePool.hpp"

#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include <glm/glm.hpp>

namespace FREYA_NAMESPACE
{
    struct FontGlyph
    {
        glm::vec4 uvRect { 0.f, 0.f, 1.f, 1.f };
        float     planeLeft   = 0.f;
        float     planeBottom = 0.f;
        float     planeRight  = 0.f;
        float     planeTop    = 0.f;
        float     advance     = 0.f;
    };

    /**
     * @brief CPU-baked SDF atlas for Latin-1 nameplates (TMP/Slate-style).
     */
    class FRA_API FontAtlas
    {
      public:
        static FontAtlas Create(TexturePool& textures, const std::string& path,
                                float         pixelHeight = 48.f,
                                std::uint32_t padding     = 8);

        /// Multi-channel distance field for screen text with sharp corners.
        static FontAtlas CreateMsdf(TexturePool& textures, const std::string& path,
                                    float pixelHeight = 48.f,
                                    std::uint32_t padding = 8);
        [[nodiscard]] bool IsMsdf() const { return mMsdf; }
        [[nodiscard]] float Kerning(char32_t left, char32_t right) const
        {
            if (!left || mKerning.empty()) return 0;
            const auto it = mKerning.find((std::uint64_t(left) << 32) | right);
            return it == mKerning.end() ? 0 : it->second;
        }

        [[nodiscard]] bool Valid() const { return mTexture.IsValid(); }

        [[nodiscard]] TextureHandle TextureId() const { return mTexture; }

        [[nodiscard]] std::uint32_t HeapIndex() const;

        [[nodiscard]] const FontGlyph* Find(char32_t codepoint) const;

        [[nodiscard]] float PixelHeight() const { return mPixelHeight; }

        [[nodiscard]] float Padding() const { return mPadding; }

      private:
        static FontAtlas Bake(TexturePool&, const std::string&, float, std::uint32_t, bool);
        bool mMsdf = false;
        std::unordered_map<std::uint64_t, float> mKerning;
        TextureHandle                           mTexture {};
        float                                   mPixelHeight = 48.f;
        float                                   mPadding     = 8.f;
        std::unordered_map<char32_t, FontGlyph> mGlyphs;
    };

} // namespace FREYA_NAMESPACE
