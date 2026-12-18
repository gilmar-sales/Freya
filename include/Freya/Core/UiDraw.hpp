#pragma once

#include "Freya/Export.hpp"

#include "Freya/Asset/TexturePool.hpp"
#include "Freya/Core/Flags.hpp"
#include "Freya/Core/SpinLock.hpp"
#include "Freya/Core/UiTypes.hpp"

#include <cstdint>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

#include <glm/glm.hpp>

namespace FREYA_NAMESPACE
{
    enum class UiFlags : std::uint32_t
    {
        None       = 0,
        SdfGlyph   = 1u,
        SdfRounded = 2u,
        ClipU      = 4u,
        /** Radial wipe: `clipMax` = remaining fraction (1=full, 0=none). */
        ClipRadial = 8u,
        /** Hard scissor: discard fragments outside `clipRect` (xywh logical).
         */
        ClipRect = 16u,
        Gradient = 32u,
        Line     = 64u,
        Shadow   = 128u,
        Material = 256u,
        MsdfGlyph = 512u
    };

    enum class UiIcon
    {
        None,
        ChevronDown,
        ChevronUp,
        ChevronRight,
        ChevronLeft,
        Check,
        Close,
        Plus,
        Minus,
        Resize
    };

    enum class UiGradient
    {
        Horizontal,
        Vertical,
        Radial
    };

    enum class UiMask
    {
        Rectangle,
        Ellipse,
        Diamond,
        Hexagon
    };
    enum class UiEffect
    {
        None,
        Shimmer,
        Dissolve,
        Scanlines,
        Blur,
        Custom = 16
    };

    struct UiMaterial
    {
        UiMask        mask = UiMask::Rectangle;
        TextureHandle alphaMask {};
        UiEffect      effect   = UiEffect::None;
        std::uint16_t customId = 0;
        float         phase = 0.f; ///< Normalized sweep or dissolve visibility.
        float         strength = 1.f;
        float         rounding = 0.f;
        glm::vec4     tint { 1.f };
        glm::vec4     accent { 1.f };
    };

    struct UiPose
    {
        glm::vec2 offset {};
        float     scale   = 1.f;
        float     radians = 0.f;
        float     opacity = 1.f;
    };

    enum class UiEase
    {
        Linear,
        Smooth,
        OutCubic
    };

    struct UiKeyframe
    {
        float  seconds;
        UiPose pose;
        UiEase ease = UiEase::Smooth; ///< Easing to the next key.
    };

    /// Sample ordered keys. Holds the first and last poses outside the track.
    FRA_API UiPose SampleUiAnimation(std::span<const UiKeyframe> keys,
                                     float                       seconds);

    struct UiBurst
    {
        glm::vec4 color { 1.f };
        float     duration = .65f;
        float     speed    = 130.f;
        float     gravity  = 140.f;
        float     size     = 5.f;
        unsigned  count    = 24;
        unsigned  seed     = 1;
    };

    /// Layers are painted in declaration order. Insets are L, T, R, B.
    struct UiLayer
    {
        UiSprite   sprite {};
        UiMaterial material {};
        glm::vec4  inset {};
        UiPose     pose {};
        bool       visible = true;
    };

    struct UiTextRun
    {
        std::string_view       text {};
        const class FontAtlas* font = nullptr;
        float                  size = 22.f;
        glm::vec4              color { 1.f };
        float                  tracking = 0.f;
        float                  outline  = 0.f;
        UiSprite               icon {};
    };

    /// Reversible normalized transition, advanced once per frame.
    struct UiTransition
    {
        float progress = 0;
        float duration = .25f;
        float Advance(float dt, bool open, bool reducedMotion = false)
        {
            if (reducedMotion || duration <= 0)
                progress = open ? 1.f : 0.f;
            else
                progress =
                    glm::clamp(progress + (open ? 1.f : -1.f) *
                                              glm::max(dt, 0.f) / duration,
                               0.f, 1.f);
            return progress * progress * (3.f - 2.f * progress);
        }
    };

    /// Project into a top-left UI viewport using a Vulkan view-projection.
    FRA_API std::optional<glm::vec2> ProjectUiPoint(
        glm::vec3 world, const glm::mat4& viewProjection, UiRect viewport);

    struct UiBrush
    {
        glm::vec4                color { 1.f };
        std::optional<glm::vec4> endColor;
        UiGradient               direction = UiGradient::Horizontal;
        float                    rounding  = 0.f;
        TextureHandle            texture {};
        UiImageOpts              image {};
    };

    /**
     * @brief One screen-space UI quad.
     *
     * `rect` is logical pixels (xywh, top-left origin). The pass resolves
     * logical → framebuffer using the reference/viewport scale.
     *
     * `textureIndex` is a bindless heap slot (0 = white). Convert
     * TexturePool handles with TexturePool::BindlessIndex.
     */
    struct UiQuad
    {
        glm::vec4     rect { 0.f }; ///< xywh logical pixels
        glm::vec4     uvRect { 0.f, 0.f, 1.f, 1.f };
        glm::vec4     color { 1.f };
        std::uint32_t textureIndex = 0;
        UiFlags       flags        = UiFlags::None;
        float         rounding     = 0.f;
        float         borderWidth  = 0.f;
        float         clipMax      = 1.f;
        float         outlineWidth = 0.f; ///< SDF units, 0 = no outline
        glm::vec4     outlineColor { 0.f, 0.f, 0.f, 1.f };
        float         z         = 0.f;
        std::uint32_t maskIndex = 0;
        glm::vec4     materialParams {}; ///< Mask, effect, phase, rotation.
        glm::vec4     clipRect { 0.f };  ///< xywh logical px, UiFlags::ClipRect
    };

    /**
     * @brief Per-frame CPU UI quad queue (cleared each BeginFrame).
     *
     * Concurrent Rect/Image/Text/ProgressBar/Quads submits are safe
     * (SpinLock). Readers must use Snapshot — never iterate the live queue.
     */
    class FRA_API UiDraw
    {
      public:
        static constexpr std::uint32_t kDefaultMaxQuads = 1u << 14; // 16384

        explicit UiDraw(std::uint32_t maxQuads = kDefaultMaxQuads);

        void Clear();
        /// Blur the underlying 3D composite until Clear(). Largest request wins.
        void RequestSceneBlur(float radiusPx);
        [[nodiscard]] float SceneBlur() const;

        /**
         * @brief Route subsequent quads to the overlay list (drawn last).
         * Main-thread / matching Begin/End pairs. Nested depth supported.
         */
        void BeginOverlay();
        void EndOverlay();

        /**
         * @brief Intersect subsequent quads with @p rect (container clip).
         *
         * Quads emitted while any clip is active carry the intersection in
         * `clipRect` (+ UiFlags::ClipRect) for GPU scissoring; overlay quads
         * (tooltips, popups, dropdowns, toasts) bypass clipping. Workers
         * emitting Rect/Image concurrently should do so outside container
         * building, otherwise their quads inherit the active clip.
         * Main-thread / matching Push/PopClip pairs.
         */
        void PushClip(const UiRect& rect);

        /**
         * @brief Replace the clip stack with @p rect (top-level roots:
         * windows, drawers, modals).
         */
        void PushClipReset(const UiRect& rect);

        void PopClip();

        /** @brief Current intersection, or false when unclipped. */
        [[nodiscard]] bool CurrentClip(UiRect* out) const;

        [[nodiscard]] bool Empty() const;

        /**
         * @brief Copy the current queue under lock into @p out
         * (base quads then overlays). Total size never exceeds
         * MaxQuads().
         */
        void Snapshot(std::vector<UiQuad>& out) const;

        [[nodiscard]] std::uint32_t MaxQuads() const { return mMaxQuads; }

        void Fill(const UiRect& rect, const UiBrush& brush);
        /// Center a vector symbol in the largest square inside bounds.
        void Icon(UiIcon icon, const UiRect& bounds, glm::vec4 color);
        void Line(glm::vec2 from, glm::vec2 to, float width, glm::vec4 color);
        void Shadow(const UiRect& rect, float rounding, float softness,
                    glm::vec4 color, glm::vec2 offset = {});

        void Quad(const UiQuad& quad);

        /**
         * @brief Append many quads under one lock (soft-capped at
         * MaxQuads() combined across base and overlay lists).
         */
        void Quads(std::span<const UiQuad> quads);

        /**
         * @brief Solid / rounded / bordered rectangle (white texture).
         */
        void Rect(const UiRect& rect, const glm::vec4& color,
                  float rounding = 0.f, float borderWidth = 0.f,
                  const glm::vec4& borderColor = { 0.f, 0.f, 0.f, 1.f });

        /**
         * @brief Textured rect with fit mode
         * (Stretch/Contain/Cover/Slice/Tile).
         */
        void Image(const UiRect& rect, std::uint32_t textureIndex,
                   const UiImageOpts& opts = {});

        void Image(const UiRect& rect, TextureHandle texture,
                   const UiImageOpts& opts = {});

        /// Stretch a sprite around its center, with optional masking and FX.
        void Sprite(const UiRect& rect, UiSprite sprite,
                    const UiMaterial& material = {}, const UiPose& pose = {});

        /// Mixed UTF-8 text and inline icons. Returns consumed height.
        float RichText(const UiRect& bounds, std::span<const UiTextRun> runs);
        void  Layers(const UiRect& bounds, std::span<const UiLayer> layers);

        /// Stateless burst, evaluated at elapsed seconds. At most 256 sparks.
        void Burst(glm::vec2 origin, float elapsed, const UiBurst& burst = {});

        /**
         * @brief Background + left-aligned fill (uses ClipU on the fill).
         */
        void ProgressBar(const UiRect& rect, float fill01, const glm::vec4& bg,
                         const glm::vec4& fg, float rounding = 0.f);

        /**
         * @brief Square/rounded cooldown sweep over @p rect (clockwise from
         * top). @p remaining01: 1 = fully covered, 0 = invisible.
         */
        void CooldownRadial(const UiRect& rect, float remaining01,
                            const glm::vec4& color = { 0.f, 0.f, 0.f, 0.65f },
                            float            rounding = 0.f);

        /**
         * @brief Screen-space LTR SDF text from @p rect top-left.
         *
         * @param heightPx     Glyph height in logical pixels.
         * @param maxWidth     Wrap width in logical px; 0 = no wrap.
         * @param outlineWidthPx Outline in atlas pixels (SDF padding range).
         */
        void Text(const UiRect& rect, std::string_view utf8,
                  const class FontAtlas& font, float heightPx,
                  const glm::vec4& color, float maxWidth = 0.f,
                  float            outlineWidthPx = 0.f,
                  const glm::vec4& outlineColor   = { 0.f, 0.f, 0.f, 1.f });

        /**
         * @brief Line count Text() would emit for the same arguments.
         *
         * Uses the same wrap decisions (newline / advance overflow /
         * space skipping); 0 for empty text or non-positive height.
         * Widgets use it to reserve matching height so wrapped text is
         * never cut by following content or container clips.
         */
        [[nodiscard]] static std::size_t MeasureLines(
            std::string_view utf8, const class FontAtlas& font, float heightPx,
            float wrapW);

      private:
        void pushUnlocked(const UiQuad& quad);
        void pushImageUnlocked(const UiRect& rect, std::uint32_t textureIndex,
                               const UiImageOpts& opts);

        std::uint32_t       mMaxQuads = kDefaultMaxQuads;
        std::vector<UiQuad> mQuads;
        std::vector<UiQuad> mOverlayQuads;
        std::vector<UiRect> mClips;
        float mSceneBlur = 0;
        int                 mOverlayDepth = 0;
        mutable SpinLock    mLock;
    };

} // namespace FREYA_NAMESPACE
