#include "Freya/Core/UiDraw.hpp"

#include <algorithm>
#include <cmath>
#include <vector>

namespace FREYA_NAMESPACE
{
    namespace
    {
        UiQuad MakeBase(const UiRect& r, const glm::vec4& color,
                        const std::uint32_t textureIndex)
        {
            UiQuad q {};
            q.rect         = { r.x, r.y, r.w, r.h };
            q.color        = color;
            q.textureIndex = textureIndex;
            q.clipMax      = 1.f;
            return q;
        }

        void EmitStretch(const UiRect& r, const std::uint32_t textureIndex,
                         const UiImageOpts& opts, auto&& push)
        {
            UiQuad q = MakeBase(r, opts.tint, textureIndex);
            q.uvRect = opts.uvRect;
            if (opts.rounding > 0.f)
            {
                q.rounding = opts.rounding;
                q.flags |= UiFlags::SdfRounded;
            }
            push(q);
        }

        void FitContainCover(UiRect& dest, glm::vec4& uv, const UiRect& r,
                             const UiImageOpts& opts, const bool cover)
        {
            dest       = r;
            uv         = opts.uvRect;
            float srcW = opts.sourceSize.x > 0.f
                             ? opts.sourceSize.x
                             : std::max(1e-5f, opts.uvRect.z - opts.uvRect.x);
            float srcH = opts.sourceSize.y > 0.f
                             ? opts.sourceSize.y
                             : std::max(1e-5f, opts.uvRect.w - opts.uvRect.y);
            const float srcAspect = srcW / srcH;
            const float dstAspect = r.w / std::max(r.h, 1e-5f);

            if (!cover)
            {
                // Contain: letterbox dest.
                if (srcAspect > dstAspect)
                {
                    const float h = r.w / srcAspect;
                    dest.y        = r.y + 0.5f * (r.h - h);
                    dest.h        = h;
                }
                else
                {
                    const float w = r.h * srcAspect;
                    dest.x        = r.x + 0.5f * (r.w - w);
                    dest.w        = w;
                }
                return;
            }

            // Cover: crop UV.
            const float u0 = opts.uvRect.x;
            const float v0 = opts.uvRect.y;
            const float u1 = opts.uvRect.z;
            const float v1 = opts.uvRect.w;
            const float uS = u1 - u0;
            const float vS = v1 - v0;
            if (srcAspect > dstAspect)
            {
                const float keep = dstAspect / srcAspect;
                const float pad  = 0.5f * (1.f - keep);
                uv               = { u0 + pad * uS, v0, u1 - pad * uS, v1 };
            }
            else
            {
                const float keep = srcAspect / dstAspect;
                const float pad  = 0.5f * (1.f - keep);
                uv               = { u0, v0 + pad * vS, u1, v1 - pad * vS };
            }
        }

        void EmitSlice(const UiRect& r, const std::uint32_t textureIndex,
                       const UiImageOpts& opts, auto&& push)
        {
            const float u0 = opts.uvRect.x;
            const float v0 = opts.uvRect.y;
            const float u1 = opts.uvRect.z;
            const float v1 = opts.uvRect.w;
            const float uS = u1 - u0;
            const float vS = v1 - v0;

            const float mlPx = std::clamp(opts.sliceMargins.x, 0.f, r.w * 0.5f);
            const float mrPx = std::clamp(opts.sliceMargins.y, 0.f, r.w * 0.5f);
            const float mtPx = std::clamp(opts.sliceMargins.z, 0.f, r.h * 0.5f);
            const float mbPx = std::clamp(opts.sliceMargins.w, 0.f, r.h * 0.5f);

            float uMl = 0.f;
            float uMr = 0.f;
            float vMt = 0.f;
            float vMb = 0.f;
            if (opts.sourceSize.x > 0.f && opts.sourceSize.y > 0.f)
            {
                uMl = opts.sliceMargins.x / opts.sourceSize.x * uS;
                uMr = opts.sliceMargins.y / opts.sourceSize.x * uS;
                vMt = opts.sliceMargins.z / opts.sourceSize.y * vS;
                vMb = opts.sliceMargins.w / opts.sourceSize.y * vS;
            }
            else
            {
                // Symmetric mapping when atlas pixel size is unknown.
                uMl = (r.w > 1e-5f) ? mlPx / r.w * uS : 0.f;
                uMr = (r.w > 1e-5f) ? mrPx / r.w * uS : 0.f;
                vMt = (r.h > 1e-5f) ? mtPx / r.h * vS : 0.f;
                vMb = (r.h > 1e-5f) ? mbPx / r.h * vS : 0.f;
            }

            const float xs[4] = { r.x, r.x + mlPx, r.x + r.w - mrPx,
                                  r.x + r.w };
            const float ys[4] = { r.y, r.y + mtPx, r.y + r.h - mbPx,
                                  r.y + r.h };
            const float us[4] = { u0, u0 + uMl, u1 - uMr, u1 };
            const float vs[4] = { v0, v0 + vMt, v1 - vMb, v1 };

            for (int row = 0; row < 3; ++row)
            {
                const float h = ys[row + 1] - ys[row];
                if (h <= 1e-5f)
                    continue;
                for (int col = 0; col < 3; ++col)
                {
                    const float w = xs[col + 1] - xs[col];
                    if (w <= 1e-5f)
                        continue;
                    UiQuad q = MakeBase({ xs[col], ys[row], w, h }, opts.tint,
                                        textureIndex);
                    q.uvRect = { us[col], vs[row], us[col + 1], vs[row + 1] };
                    push(q);
                }
            }
        }

        void EmitTile(const UiRect& r, const std::uint32_t textureIndex,
                      const UiImageOpts& opts, auto&& push)
        {
            float tileW = opts.sourceSize.x > 0.f ? opts.sourceSize.x : r.w;
            float tileH = opts.sourceSize.y > 0.f ? opts.sourceSize.y : r.h;
            tileW       = std::max(tileW, 1.f);
            tileH       = std::max(tileH, 1.f);

            for (float y = r.y; y < r.y + r.h - 1e-4f; y += tileH)
            {
                const float h = std::min(tileH, r.y + r.h - y);
                for (float x = r.x; x < r.x + r.w - 1e-4f; x += tileW)
                {
                    const float w = std::min(tileW, r.x + r.w - x);
                    const float u1 =
                        opts.uvRect.x +
                        (opts.uvRect.z - opts.uvRect.x) * (w / tileW);
                    const float v1 =
                        opts.uvRect.y +
                        (opts.uvRect.w - opts.uvRect.y) * (h / tileH);
                    UiQuad q =
                        MakeBase({ x, y, w, h }, opts.tint, textureIndex);
                    q.uvRect = { opts.uvRect.x, opts.uvRect.y, u1, v1 };
                    if (opts.rounding > 0.f)
                    {
                        q.rounding = opts.rounding;
                        q.flags |= UiFlags::SdfRounded;
                    }
                    push(q);
                }
            }
        }
    } // namespace

    UiDraw::UiDraw(const std::uint32_t maxQuads) :
        mMaxQuads(std::max(1u, maxQuads))
    {
        mQuads.reserve(std::min(mMaxQuads, 256u));
        mOverlayQuads.reserve(64);
    }

    void UiDraw::RequestSceneBlur(float radiusPx)
    {
        SpinLockGuard lock(mLock);
        mSceneBlur = std::max(mSceneBlur, std::min(radiusPx, 24.f));
    }

    float UiDraw::SceneBlur() const
    {
        SpinLockGuard lock(mLock);
        return mSceneBlur;
    }

    void UiDraw::Clear()
    {
        SpinLockGuard lock(mLock);
        mSceneBlur = 0;
        mQuads.clear();
        mOverlayQuads.clear();
        mClips.clear();
        mOverlayDepth = 0;
    }

    void UiDraw::BeginOverlay()
    {
        SpinLockGuard lock(mLock);
        ++mOverlayDepth;
    }

    void UiDraw::EndOverlay()
    {
        SpinLockGuard lock(mLock);
        if (mOverlayDepth > 0)
            --mOverlayDepth;
    }

    bool UiDraw::Empty() const
    {
        SpinLockGuard lock(mLock);
        return mQuads.empty() && mOverlayQuads.empty();
    }

    void UiDraw::Snapshot(std::vector<UiQuad>& out) const
    {
        SpinLockGuard lock(mLock);
        out = mQuads;
        out.insert(out.end(), mOverlayQuads.begin(), mOverlayQuads.end());
    }

    void UiDraw::pushUnlocked(const UiQuad& quad)
    {
        if (mQuads.size() + mOverlayQuads.size() >= mMaxQuads)
            return;
        UiQuad q = quad;
        if (mOverlayDepth == 0 && !mClips.empty())
        {
            UiRect clip = mClips.front();
            for (std::size_t i = 1; i < mClips.size(); ++i)
                clip = clip.Intersect(mClips[i]);
            q.clipRect = { clip.x, clip.y, clip.w, clip.h };
            q.flags |= UiFlags::ClipRect;
        }
        auto& dst = mOverlayDepth > 0 ? mOverlayQuads : mQuads;
        dst.push_back(q);
    }

    void UiDraw::PushClip(const UiRect& rect)
    {
        SpinLockGuard lock(mLock);
        mClips.push_back(rect);
    }

    void UiDraw::PushClipReset(const UiRect& rect)
    {
        SpinLockGuard lock(mLock);
        mClips.clear();
        mClips.push_back(rect);
    }

    void UiDraw::PopClip()
    {
        SpinLockGuard lock(mLock);
        if (!mClips.empty())
            mClips.pop_back();
    }

    bool UiDraw::CurrentClip(UiRect* out) const
    {
        SpinLockGuard lock(mLock);
        if (mClips.empty())
            return false;
        UiRect clip = mClips.front();
        for (std::size_t i = 1; i < mClips.size(); ++i)
            clip = clip.Intersect(mClips[i]);
        if (out)
            *out = clip;
        return true;
    }

    void UiDraw::Fill(const UiRect& r, const UiBrush& b)
    {
        if (r.w <= 0 || r.h <= 0)
            return;
        if (b.texture.IsValid())
        {
            auto opts = b.image;
            opts.tint *= b.color;
            opts.rounding = b.rounding;
            Image(r, b.texture, opts);
            return;
        }
        if (!b.endColor)
            return Rect(r, b.color, b.rounding);
        auto q         = MakeBase(r, b.color, 0);
        q.flags        = UiFlags::Gradient;
        q.rounding     = b.rounding;
        q.outlineColor = *b.endColor;
        q.clipMax      = static_cast<float>(b.direction);
        Quad(q);
    }

    void UiDraw::Icon(UiIcon icon, const UiRect& bounds, glm::vec4 color)
    {
        // Centered 20-unit grid. Line supplies rounded caps and antialiasing.
        const float scale = std::min(bounds.w, bounds.h) / 20.f;
        if (scale <= 0 || icon == UiIcon::None)
            return;
        const auto center = bounds.Center();
        auto       stroke = [&](glm::vec2 a, glm::vec2 b, float weight = 2.f) {
            Line(center + scale * a, center + scale * b, weight * scale, color);
        };
        auto chevron = [&](glm::vec2 tip) {
            const glm::vec2 arm { -2 * tip.y, 2 * tip.x };
            stroke(arm - tip, tip);
            stroke(tip, -arm - tip);
        };
        switch (icon)
        {
            case UiIcon::ChevronDown:
                chevron({ 0, 2.5f });
                break;
            case UiIcon::ChevronUp:
                chevron({ 0, -2.5f });
                break;
            case UiIcon::ChevronLeft:
                chevron({ -2.5f, 0 });
                break;
            case UiIcon::ChevronRight:
                chevron({ 2.5f, 0 });
                break;
            case UiIcon::Check:
                stroke({ -5.5f, 0 }, { -1.6f, 4 }, 2.5f);
                stroke({ -1.6f, 4 }, { 5.8f, -4 }, 2.5f);
                break;
            case UiIcon::Close:
                stroke({ -5, -5 }, { 5, 5 });
                stroke({ -5, 5 }, { 5, -5 });
                break;
            case UiIcon::Plus:
                stroke({ 0, -5.5f }, { 0, 5.5f });
                [[fallthrough]];
            case UiIcon::Minus:
                stroke({ -5.5f, 0 }, { 5.5f, 0 });
                break;
            case UiIcon::Resize:
                stroke({ -5, 6 }, { 6, -5 });
                stroke({ 1, 6 }, { 6, 1 });
                break;
            case UiIcon::None:
                break;
        }
    }

    void UiDraw::Line(glm::vec2 from, glm::vec2 to, float width,
                      glm::vec4 color)
    {
        if (width <= 0 || from == to)
            return;
        const float pad  = width * 0.5f + 1.f;
        const auto  pos  = glm::min(from, to) - pad;
        const auto  size = glm::abs(from - to) + 2.f * pad;
        auto        q    = MakeBase({ pos.x, pos.y, size.x, size.y }, color, 0);
        q.flags          = UiFlags::Line;
        q.uvRect         = { (from - pos) / size, (to - pos) / size };
        q.rounding       = width * 0.5f;
        Quad(q);
    }

    void UiDraw::Shadow(const UiRect& r, float rounding, float softness,
                        glm::vec4 color, glm::vec2 offset)
    {
        if (r.w <= 0 || r.h <= 0 || softness <= 0)
            return;
        auto area = r.Expand(softness);
        area.x += offset.x;
        area.y += offset.y;
        auto q        = MakeBase(area, color, 0);
        q.flags       = UiFlags::Shadow;
        q.rounding    = rounding;
        q.borderWidth = softness;
        Quad(q);
    }

    std::optional<glm::vec2> ProjectUiPoint(
        glm::vec3 world, const glm::mat4& vp, UiRect viewport)
    {
        const auto clip = vp * glm::vec4(world, 1);
        if (!(clip.w > 0 && clip.z >= 0 && clip.z <= clip.w &&
              std::abs(clip.x) <= clip.w && std::abs(clip.y) <= clip.w &&
              viewport.w > 0 && viewport.h > 0))
            return std::nullopt;
        return viewport.Center() +
               glm::vec2(clip) * glm::vec2(viewport.w, viewport.h) *
                   (.5f / clip.w);
    }

    UiPose SampleUiAnimation(std::span<const UiKeyframe> keys, float seconds)
    {
        if (keys.empty())
            return {};
        if (seconds < keys.front().seconds)
            return keys.front().pose;
        for (std::size_t i = 1; i < keys.size(); ++i)
        {
            const auto& a = keys[i - 1];
            const auto& b = keys[i];
            if (seconds >= b.seconds)
                continue;
            float t = (seconds - a.seconds) / (b.seconds - a.seconds);
            if (a.ease == UiEase::Smooth)
                t = t * t * (3.f - 2.f * t);
            else if (a.ease == UiEase::OutCubic)
                t = 1.f - (1.f - t) * (1.f - t) * (1.f - t);
            return { glm::mix(a.pose.offset, b.pose.offset, t),
                     glm::mix(a.pose.scale, b.pose.scale, t),
                     glm::mix(a.pose.radians, b.pose.radians, t),
                     glm::mix(a.pose.opacity, b.pose.opacity, t) };
        }
        return keys.back().pose;
    }

    void UiDraw::Sprite(const UiRect& r, UiSprite sprite, const UiMaterial& m,
                        const UiPose& pose)
    {
        if (r.w <= 0 || r.h <= 0 || pose.scale <= 0 || pose.opacity <= 0 ||
            m.tint.a <= 0)
            return;
        const auto size = glm::vec2(r.w, r.h) * pose.scale;
        const auto pos  = r.Center() + pose.offset - size * .5f;
        auto       q    = MakeBase({ pos.x, pos.y, size.x, size.y }, m.tint,
                                   TexturePool::BindlessIndex(sprite.texture));
        q.color.a *= std::min(1.f, pose.opacity);
        q.uvRect         = sprite.uvRect;
        q.flags          = UiFlags::Material;
        q.rounding       = m.rounding * pose.scale;
        q.maskIndex      = TexturePool::BindlessIndex(m.alphaMask);
        q.materialParams = {
            static_cast<float>(m.mask),
            static_cast<float>(m.effect) +
                (m.effect == UiEffect::Custom ? m.customId : 0),
            std::clamp(m.phase, 0.f, 1.f), pose.radians
        };
        q.outlineColor = m.accent;
        q.outlineWidth = std::clamp(m.strength, 0.f, 1.f);
        Quad(q);
    }

    void UiDraw::Layers(const UiRect& r, std::span<const UiLayer> layers)
    {
        for (const auto& layer : layers)
        {
            if (!layer.visible)
                continue;
            const auto& i = layer.inset;
            Sprite({ r.x + i.x, r.y + i.y, r.w - i.x - i.z, r.h - i.y - i.w },
                   layer.sprite, layer.material, layer.pose);
        }
    }

    void UiDraw::Burst(glm::vec2 origin, float elapsed, const UiBurst& burst)
    {
        if (elapsed < 0 || elapsed >= burst.duration || burst.size <= 0 ||
            !burst.count)
            return;
        // A local sequence makes seeking and varying frame rates deterministic.
        unsigned seed = burst.seed;
        auto     unit = [&] {
            seed = 1664525u * seed + 1013904223u;
            return static_cast<float>(seed >> 8) * (1.f / 16777216.f);
        };
        SpinLockGuard  lock(mLock);
        const unsigned count = std::min(256u, burst.count);
        for (unsigned i = 0; i < count; ++i)
        {
            const float angle    = 6.2831853f * (i + unit()) / count;
            const auto  velocity = glm::vec2(std::cos(angle), std::sin(angle)) *
                                   (burst.speed * (.45f + .55f * unit()));
            const float t = elapsed / (burst.duration * (.6f + .4f * unit()));
            if (t >= 1)
                continue;
            const auto p =
                origin + velocity * elapsed +
                glm::vec2(0, .5f * burst.gravity * elapsed * elapsed);
            const float radius = burst.size * (1.f - t) * .5f;
            auto        color  = burst.color;
            color.a *= 1.f - t * t;
            auto q =
                MakeBase({ p.x - radius, p.y - radius, 2 * radius, 2 * radius },
                         color, 0);
            q.flags    = UiFlags::SdfRounded;
            q.rounding = radius;
            pushUnlocked(q);
        }
    }

    void UiDraw::Quad(const UiQuad& quad)
    {
        SpinLockGuard lock(mLock);
        pushUnlocked(quad);
    }

    void UiDraw::Quads(const std::span<const UiQuad> quads)
    {
        SpinLockGuard lock(mLock);
        for (const auto& q : quads)
            pushUnlocked(q);
    }

    void UiDraw::Rect(const UiRect& rect, const glm::vec4& color,
                      const float rounding, const float borderWidth,
                      const glm::vec4& borderColor)
    {
        if (rect.w <= 0.f || rect.h <= 0.f)
            return;

        UiQuad q = MakeBase(rect, color, 0);
        if (rounding > 0.f || borderWidth > 0.f)
        {
            q.rounding     = rounding;
            q.borderWidth  = borderWidth;
            q.outlineColor = borderColor;
            q.flags |= UiFlags::SdfRounded;
        }

        SpinLockGuard lock(mLock);
        pushUnlocked(q);
    }

    void UiDraw::pushImageUnlocked(const UiRect&       rect,
                                   const std::uint32_t textureIndex,
                                   const UiImageOpts&  opts)
    {
        if (rect.w <= 0.f || rect.h <= 0.f)
            return;

        auto push = [this](const UiQuad& q) { pushUnlocked(q); };

        switch (opts.fit)
        {
            case UiImageFit::Contain: {
                UiRect    dest {};
                glm::vec4 uv {};
                FitContainCover(dest, uv, rect, opts, false);
                UiImageOpts local = opts;
                local.uvRect      = uv;
                local.fit         = UiImageFit::Stretch;
                EmitStretch(dest, textureIndex, local, push);
                break;
            }
            case UiImageFit::Cover: {
                UiRect    dest {};
                glm::vec4 uv {};
                FitContainCover(dest, uv, rect, opts, true);
                UiImageOpts local = opts;
                local.uvRect      = uv;
                local.fit         = UiImageFit::Stretch;
                EmitStretch(dest, textureIndex, local, push);
                break;
            }
            case UiImageFit::Slice:
                EmitSlice(rect, textureIndex, opts, push);
                break;
            case UiImageFit::Tile:
                EmitTile(rect, textureIndex, opts, push);
                break;
            case UiImageFit::Stretch:
            default:
                EmitStretch(rect, textureIndex, opts, push);
                break;
        }
    }

    void UiDraw::Image(const UiRect& rect, const std::uint32_t textureIndex,
                       const UiImageOpts& opts)
    {
        SpinLockGuard lock(mLock);
        pushImageUnlocked(rect, textureIndex, opts);
    }

    void UiDraw::Image(const UiRect& rect, const TextureHandle texture,
                       const UiImageOpts& opts)
    {
        Image(rect, TexturePool::BindlessIndex(texture), opts);
    }

    void UiDraw::ProgressBar(const UiRect& rect, const float fill01,
                             const glm::vec4& bg, const glm::vec4& fg,
                             const float rounding)
    {
        if (rect.w <= 0.f || rect.h <= 0.f)
            return;

        const float fill  = std::clamp(fill01, 0.f, 1.f);
        UiQuad      plate = MakeBase(rect, bg, 0);
        if (rounding > 0.f)
        {
            plate.rounding = rounding;
            plate.flags |= UiFlags::SdfRounded;
        }

        SpinLockGuard lock(mLock);
        plate.color   = bg;
        plate.clipMax = 1.f;
        pushUnlocked(plate);

        plate.color   = fg;
        plate.clipMax = fill;
        plate.flags |= UiFlags::ClipU;
        pushUnlocked(plate);
    }

    void UiDraw::CooldownRadial(const UiRect& rect, const float remaining01,
                                const glm::vec4& color, const float rounding)
    {
        if (rect.w <= 0.f || rect.h <= 0.f)
            return;
        const float rem = std::clamp(remaining01, 0.f, 1.f);
        if (rem <= 1e-4f)
            return;

        UiQuad q = MakeBase(rect, color, 0);
        q.flags |= UiFlags::ClipRadial;
        q.clipMax = rem;
        if (rounding > 0.f)
        {
            q.rounding = rounding;
            q.flags |= UiFlags::SdfRounded;
        }

        SpinLockGuard lock(mLock);
        pushUnlocked(q);
    }

} // namespace FREYA_NAMESPACE
