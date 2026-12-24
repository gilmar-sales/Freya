#include "Freya/Core/UiContext.hpp"
#include "Freya/Math/Math.hpp"

#include "Freya/Core/UiModelPreview.hpp"
#include "Freya/Events/Gamepad.hpp"
#include "Freya/Platform/Clipboard.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <string>
#include <utility>

namespace FREYA_NAMESPACE
{
    namespace
    {
        // UiDraw::Text puts the baseline one font size below the origin.
        // Center the cap height so labels share a baseline even with
        // descenders.
        float CenteredTextY(const UiRect& bounds, const FontAtlas& font,
                            float size)
        {
            const auto* cap = font.Find(U'H');
            // Symmetric distance-field padding cancels in the midpoint.
            const float mid =
                cap ? (cap->planeTop + cap->planeBottom) * .5f : .5f;
            return bounds.Center().y + (mid - 1.f) * size;
        }

        constexpr std::uint32_t Fnv1a(std::string_view s)
        {
            std::uint32_t h = 2166136261u;
            for (unsigned char c : s)
            {
                h ^= c;
                h *= 16777619u;
            }
            return h;
        }
    } // namespace

    UiContext::UiContext(UiDraw* draw) : mDraw(draw)
    {
    }

    void UiContext::PushStyleColor(UiCol col, const Vec4& color)
    {
        mColorStack.push_back({ col, mStyle.Color(col) });
        mStyle.Color(col) = color;
    }

    void UiContext::PopStyleColor(int count)
    {
        while (count-- > 0 && !mColorStack.empty())
        {
            auto mod = mColorStack.back();
            mColorStack.pop_back();
            mStyle.Color(mod.col) = mod.backup;
        }
    }

    void UiContext::PushStyleVar(UiVar var, float value)
    {
        mVarStack.push_back({ var, mStyle.Var(var) });
        mStyle.Var(var) = value;
    }

    void UiContext::PopStyleVar(int count)
    {
        while (count-- > 0 && !mVarStack.empty())
        {
            auto mod = mVarStack.back();
            mVarStack.pop_back();
            mStyle.Var(mod.var) = mod.backup;
        }
    }

    void UiContext::Begin(float dt, UVec2 fbExtent)
    {
        mDt = dt;
        mTime += dt;
        mFbExtent      = fbExtent;
        mHasBegun      = true;
        mScale         = ScaleForExtent(fbExtent);
        mLogicalSize   = Vec2 { static_cast<float>(fbExtent.x) / mScale,
                                static_cast<float>(fbExtent.y) / mScale };
        mMouseLogicalX = mMouseX / mScale;
        mMouseLogicalY = mMouseY / mScale;

        mWantMouse = mWantKeyboard = mWantGamepad = false;
        mWantTextInput                            = false;
        mTextInputSeen                            = false;
        mMouseCursor                              = UiMouseCursor::Arrow;
        mFocusables.clear();
        mParents.clear();
        mGrids.clear();
        mLists.clear();
        mTabs.clear();
        mColumns.clear();
        mScrolls.clear();
        mWindows.clear();
        mLastHovered = mLastActive = mLastClicked = false;
        mLastDoubleClicked                        = false;
        mLastRect                                 = {};
        mLastId                                   = 0;
        mCloseTopModal                            = false;
        mInTooltip                                = false;
        mOverlayDepth                             = 0;
        // mTextSubmit is set by PumpEvents (Return) before Begin; consume
        // in TextInput and clear in End.
        // Mouse/wheel edges are filled by PumpEvents before Begin; consume
        // them during widgets and clear in End().

        UiRect root { mSafeArea.x, mSafeArea.y,
                      mLogicalSize.x - mSafeArea.x - mSafeArea.w,
                      mLogicalSize.y - mSafeArea.y - mSafeArea.h };
        mParents.push_back({ root, root.x, root.y, 0.f });
    }

    void UiContext::End()
    {
        DrawToasts();
        if (mDrag.active)
        {
            mMouseCursor = UiMouseCursor::Move;
            mWantMouse   = true;
            if (mDraw && mDrag.preview.texture.IsValid())
            {
                mDraw->BeginOverlay();
                constexpr float kS = 56.f;
                UiImageOpts     opts {};
                opts.tint     = { 1.f, 1.f, 1.f, 0.88f };
                opts.rounding = 6.f;
                opts.uvRect   = mDrag.preview.uvRect;
                mDraw->Rect(
                    { mMouseLogicalX + 10.f, mMouseLogicalY + 10.f, kS, kS },
                    { 0.08f, 0.09f, 0.10f, 0.75f }, 6.f, 1.f,
                    mStyle.Color(UiCol::Border));
                mDraw->Image({ mMouseLogicalX + 14.f, mMouseLogicalY + 14.f,
                               kS - 8.f, kS - 8.f },
                             mDrag.preview.texture, opts);
                mDraw->EndOverlay();
            }
            if (!mMouseDown[static_cast<int>(MouseButton::Left)])
                mDrag.active = false;
        }

        mActivateId = 0;
        mFocusNext  = false;
        mVariant.clear();
        ProcessNav();
        while (!mColorStack.empty())
            PopStyleColor();
        while (!mVarStack.empty())
            PopStyleVar();
        mParents.clear();
        if (mModalLayer > 0)
        {
            mWantMouse = mWantKeyboard = mWantGamepad = true;
        }
        if (!mTextInputSeen)
        {
            mWantTextInput = false;
            mTextInputId   = 0;
            mComposition.clear();
        }
        for (auto& c : mMouseClicked)
            c = false;
        for (auto& c : mMouseReleased)
            c = false;
        mWheel      = 0.f;
        mTextSubmit = false;
        FlushEvents();
    }

    void UiContext::BindEvents(EventManager& events)
    {
        if (mBoundEvents)
            UnbindEvents(*mBoundEvents);
        mBoundEvents = &events;
        mSubs.push_back(events.Subscribe<MouseMoveEvent>(
            [this](MouseMoveEvent& e) { FeedMouseMove(e.x, e.y); }));
        mSubs.push_back(events.Subscribe<MouseButtonPressedEvent>(
            [this](MouseButtonPressedEvent& e) {
                FeedMouseButton(e.button, true);
            }));
        mSubs.push_back(events.Subscribe<MouseButtonReleasedEvent>(
            [this](MouseButtonReleasedEvent& e) {
                FeedMouseButton(e.button, false);
            }));
        mSubs.push_back(events.Subscribe<MouseWheelEvent>(
            [this](MouseWheelEvent& e) { FeedScroll(e.y); }));
        mSubs.push_back(
            events.Subscribe<KeyPressedEvent>([this](KeyPressedEvent& e) {
                // Shortcuts follow the keyboard layout.
                FeedKey(e.layoutKey != KeyCode::Unknown ? e.layoutKey : e.key,
                        true);
            }));
        mSubs.push_back(
            events.Subscribe<KeyReleasedEvent>([this](KeyReleasedEvent& e) {
                FeedKey(e.layoutKey != KeyCode::Unknown ? e.layoutKey : e.key,
                        false);
            }));
        mSubs.push_back(events.Subscribe<TextInputEvent>(
            [this](TextInputEvent& e) { FeedText(e.text); }));
        mSubs.push_back(events.Subscribe<GamepadButtonPressedEvent>(
            [this](GamepadButtonPressedEvent& e) {
                mWantGamepad = mModalLayer > 0 || mFocusId != 0;
                if (e.button == GamepadButton::GamepadButtonEast &&
                    mModalLayer > 0)
                    mCloseTopModal = true;
                if (e.button == GamepadButton::GamepadButtonSouth &&
                    mFocusId != 0)
                    mActivateId = mFocusId;
                if (e.button == GamepadButton::GamepadButtonDpadUp ||
                    e.button == GamepadButton::GamepadButtonDpadDown ||
                    e.button == GamepadButton::GamepadButtonDpadLeft ||
                    e.button == GamepadButton::GamepadButtonDpadRight)
                {
                    // Defer to ProcessNav via focusables order
                    if (!mFocusables.empty())
                    {
                        int idx = 0;
                        for (std::size_t i = 0; i < mFocusables.size(); ++i)
                        {
                            if (mFocusables[i].id == mFocusId)
                            {
                                idx = static_cast<int>(i);
                                break;
                            }
                        }
                        if (e.button == GamepadButton::GamepadButtonDpadDown ||
                            e.button == GamepadButton::GamepadButtonDpadRight)
                            idx = (idx + 1) %
                                  static_cast<int>(mFocusables.size());
                        else
                            idx = (idx - 1 +
                                   static_cast<int>(mFocusables.size())) %
                                  static_cast<int>(mFocusables.size());
                        mFocusId =
                            mFocusables[static_cast<std::size_t>(idx)].id;
                    }
                }
            }));
        mSubs.push_back(
            events.Subscribe<TextEditingEvent>([this](TextEditingEvent& e) {
                if (mTextInputId != 0)
                    mComposition = e.text;
            }));
    }

    void UiContext::UnbindEvents(EventManager& events)
    {
        if (mBoundEvents != &events)
            return;
        events.Unsubscribe<MouseMoveEvent>(mSubs[0]);
        events.Unsubscribe<MouseButtonPressedEvent>(mSubs[1]);
        events.Unsubscribe<MouseButtonReleasedEvent>(mSubs[2]);
        events.Unsubscribe<MouseWheelEvent>(mSubs[3]);
        events.Unsubscribe<KeyPressedEvent>(mSubs[4]);
        events.Unsubscribe<KeyReleasedEvent>(mSubs[5]);
        events.Unsubscribe<TextInputEvent>(mSubs[6]);
        events.Unsubscribe<GamepadButtonPressedEvent>(mSubs[7]);
        events.Unsubscribe<TextEditingEvent>(mSubs[8]);
        mComposition.clear();
        mBoundEvents  = nullptr;
        mDragEvent    = {};
        mSuppressNext = false;
        mEventTag.clear();
        mEdges.clear();
        mPendingEvents.clear();
        mMarkers.clear();
        mSubs.clear();
    }

    UiId UiContext::HashId(std::string_view id) const
    {
        return Fnv1a(id);
    }

    UiId UiContext::HashId(std::string_view id, int index) const
    {
        return Fnv1a(id) ^ (static_cast<UiId>(index) * 0x9E3779B9u);
    }

    UiContext::WidgetState& UiContext::State(UiId id)
    {
        return mStates[id];
    }

    UiRect UiContext::CurrentParent() const
    {
        if (mParents.empty())
            return { 0, 0, mLogicalSize.x, mLogicalSize.y };
        return mParents.back().rect;
    }

    void UiContext::PushParent(const UiRect& rect)
    {
        mParents.push_back({ rect, rect.x, rect.y, 0.f });
    }

    void UiContext::PopParent()
    {
        if (mParents.size() > 1)
            mParents.pop_back();
    }

    void UiContext::AdvanceCursor(Vec2 size)
    {
        if (mParents.empty())
            return;
        auto& p = mParents.back();
        p.lineH = std::max(p.lineH, size.y);
        p.cursorY += size.y + mStyle.Var(UiVar::ItemSpacing);
        p.cursorX = p.rect.x;
        p.lineH   = 0.f;
    }

    UiRect UiContext::Place(Vec2 size)
    {
        // Tooltips/popups push their own parent; never consume grid/column
        // slots while laying out overlay content.
        if (mOverlayDepth == 0 && !mGrids.empty())
        {
            auto&     g   = mGrids.back();
            const int col = g.index % g.cols;
            const int row = g.index / g.cols;
            ++g.index;
            return { g.area.x + col * (g.cell.x + g.gap),
                     g.area.y + row * (g.cell.y + g.gap), g.cell.x, g.cell.y };
        }
        if (mOverlayDepth == 0 && !mColumns.empty())
        {
            auto& c = mColumns.back();
            float x = c.area.x;
            for (int i = 0; i < c.index && i < c.count; ++i)
                x += c.widths[i];
            float w = (c.index < c.count) ? c.widths[c.index] : size.x;
            if (size.x <= 0.f)
                size.x = w;
            auto&  p = mParents.back();
            UiRect r { x, p.cursorY, size.x, size.y };
            p.cursorY += size.y + mStyle.Var(UiVar::ItemSpacing);
            c.maxBottom = std::max(c.maxBottom, p.cursorY);
            return r;
        }
        auto&  p = mParents.back();
        UiRect r { p.cursorX, p.cursorY, size.x, size.y };
        AdvanceCursor(size);
        return r;
    }

    bool UiContext::Hit(const UiRect& r) const
    {
        if (!r.Contains(mMouseLogicalX, mMouseLogicalY))
            return false;
        // Clipped-away content (scrolled out, window overflow) is not
        // hittable; overlay content (tooltips, popups, dropdowns) bypasses.
        if (mOverlayDepth == 0 && mDraw)
        {
            UiRect clip {};
            if (mDraw->CurrentClip(&clip) &&
                !clip.Contains(mMouseLogicalX, mMouseLogicalY))
                return false;
        }
        return true;
    }

    void UiContext::RegisterFocusable(UiId id, const UiRect& r)
    {
        if (IsDisabled())
            return;
        if (mFocusNext)
        {
            mFocusId   = id;
            mFocusNext = false;
        }
        mFocusables.push_back({ id, r, mModalLayer });
    }

    void UiContext::DrawFocusRing(const UiRect& r)
    {
        if (!mDraw || mFocusId == 0)
            return;
        mDraw->Rect(
            r.Expand(2.f), { 0.f, 0.f, 0.f, 0.f }, mStyle.Var(UiVar::Rounding),
            mStyle.Var(UiVar::FocusRingWidth), mStyle.Color(UiCol::FocusRing));
    }

    void UiContext::SetPointerFramebuffer(float x, float y)
    {
        mMouseX = x;
        mMouseY = y;

        if (mScale > 0.f)
        {
            mMouseLogicalX = x / mScale;
            mMouseLogicalY = y / mScale;
        }
    }

    void UiContext::FeedMouseMove(float x, float y)
    {
        SetPointerFramebuffer(x, y);
    }

    void UiContext::FeedMouseButton(MouseButton button, bool down)
    {
        const int i = static_cast<int>(button);
        if (i < 0 || i >= 8)
            return;
        if (down)
        {
            mMouseDown[i]    = true;
            mMouseClicked[i] = true;
        }
        else
        {
            mMouseDown[i]     = false;
            mMouseReleased[i] = true;
        }
    }

    void UiContext::FeedKey(KeyCode key, bool down)
    {
        if (key == KeyCode::LCtrl || key == KeyCode::RCtrl)
        {
            mCtrlHeld = down;
            return;
        }
        if (!down)
            return;
        if (key == KeyCode::Escape && mModalLayer > 0)
            mCloseTopModal = true;
        if (!mTextInputId && (key == KeyCode::Return || key == KeyCode::Space))
            mActivateId = mFocusId;
        if ((key == KeyCode::Tab ||
             (!mTextInputId && (key == KeyCode::Up || key == KeyCode::Down))) &&
            !mFocusables.empty())
        {
            int idx = 0;
            for (std::size_t i = 0; i < mFocusables.size(); ++i)
            {
                if (mFocusables[i].id == mFocusId)
                {
                    idx = static_cast<int>(i);
                    break;
                }
            }
            const int count = static_cast<int>(mFocusables.size());
            idx      = (idx + (key == KeyCode::Up ? count - 1 : 1)) % count;
            mFocusId = mFocusables[static_cast<std::size_t>(idx)].id;
            mWantKeyboard = true;
        }
        if (mTextInputId != 0)
        {
            // Clipboard shortcuts (Ctrl held).
            if (mCtrlHeld && key == KeyCode::C)
            {
                SetClipboard(mTextEditBuffer);
                return;
            }
            if (mCtrlHeld && key == KeyCode::X)
            {
                SetClipboard(mTextEditBuffer);
                mTextEditBuffer.clear();
                mTextCursor = 0;
                return;
            }
            if (mCtrlHeld && key == KeyCode::V)
            {
                auto text = fra::Clipboard::GetText().value_or(mClipboard);
                // The field holds a single line.
                std::erase(text, '\r');
                std::replace(text.begin(), text.end(), '\n', ' ');
                mTextEditBuffer.insert(mTextCursor, text);
                mTextCursor += text.size();
                return;
            }
            if (mCtrlHeld && key == KeyCode::A)
            {
                mTextCursor = mTextEditBuffer.size();
                return;
            }
            if (key == KeyCode::Left && mTextCursor > 0)
            {
                --mTextCursor;
                while (
                    mTextCursor > 0 &&
                    (static_cast<unsigned char>(mTextEditBuffer[mTextCursor]) &
                     0xC0) == 0x80)
                    --mTextCursor;
                return;
            }
            if (key == KeyCode::Right && mTextCursor < mTextEditBuffer.size())
            {
                ++mTextCursor;
                while (
                    mTextCursor < mTextEditBuffer.size() &&
                    (static_cast<unsigned char>(mTextEditBuffer[mTextCursor]) &
                     0xC0) == 0x80)
                    ++mTextCursor;
                return;
            }
            if (key == KeyCode::Home)
            {
                mTextCursor = 0;
                return;
            }
            if (key == KeyCode::End)
            {
                mTextCursor = mTextEditBuffer.size();
                return;
            }
            if (key == KeyCode::Delete && mTextCursor < mTextEditBuffer.size())
            {
                std::size_t end = mTextCursor + 1;
                while (end < mTextEditBuffer.size() &&
                       (static_cast<unsigned char>(mTextEditBuffer[end]) &
                        0xC0) == 0x80)
                    ++end;
                mTextEditBuffer.erase(mTextCursor, end - mTextCursor);
                return;
            }
            if (key == KeyCode::Backspace && mTextCursor > 0 &&
                !mTextEditBuffer.empty())
            {
                std::size_t start = mTextCursor - 1;
                while (start > 0 &&
                       (static_cast<unsigned char>(mTextEditBuffer[start]) &
                        0xC0) == 0x80)
                    --start;
                mTextEditBuffer.erase(start, mTextCursor - start);
                mTextCursor = start;
                return;
            }
        }
        if (mTextInputId != 0 && key == KeyCode::Return)
            mTextSubmit = true;
    }

    void UiContext::SetClipboard(std::string text)
    {
        mClipboard = std::move(text);
        fra::Clipboard::SetText(mClipboard);
    }

    void UiContext::FeedText(std::string_view text)
    {
        mComposition.clear();
        if (mTextInputId == 0)
            return;
        mTextEditBuffer.insert(mTextCursor, text);
        mTextCursor += text.size();
    }

    void UiContext::FeedScroll(float dy)
    {
        mWheel += dy;
    }

    void UiContext::ProcessNav()
    {
        if (mCloseTopModal && mModalLayer > 0)
        {
            // Signal handled by EndModal checking flag
        }
    }

    int UiContext::BeginResponsiveGrid(std::string_view id, float minWidth,
                                       float height, float gap, int maxCols)
    {
        const float width = std::max(0.f, CurrentParent().w);
        gap               = std::max(0.f, gap);
        int cols          = std::clamp(
            static_cast<int>((width + gap) / (std::max(1.f, minWidth) + gap)),
            1, std::max(1, maxCols));
        BeginGrid(id, cols,
                  { (width - (cols - 1) * gap) / cols, std::max(1.f, height) },
                  gap);
        return cols;
    }

    int UiContext::RadialMenu(std::span<const std::string_view> labels,
                              Vec2 center, float radius, int selected,
                              Vec2 cell)
    {
        int result = -1;
        for (std::size_t i = 0; i < labels.size(); ++i)
        {
            const float a = 6.2831853f * i / labels.size();
            const auto  p =
                center + Vec2(std::sin(a), -std::cos(a)) * radius - cell * .5f;
            PushParent({ p.x, p.y, cell.x, cell.y });
            SetNextVariant("radial");
            SetNextEventTag(labels[i]);
            if (Selectable(labels[i], selected == static_cast<int>(i), cell))
                result = static_cast<int>(i);
            PopParent();
        }
        return result;
    }

    void UiContext::SegmentedBar(float fill, int segments, Vec2 size, float gap)
    {
        if (segments <= 0 || gap < 0)
            return;
        const float width = (size.x - gap * (segments - 1)) / segments;
        if (width <= 0 || size.y <= 0)
            return;
        auto r    = Place(size);
        mLastRect = r;
        if (!mDraw)
            return;
        r.w = width;
        for (int i = 0; i < segments; ++i)
        {
            mDraw->ProgressBar(
                r, std::clamp(fill * segments - i, 0.f, 1.f),
                mStyle.Color(UiCol::FrameBg), mStyle.Color(UiCol::ProgressFill),
                mStyle.Var(UiVar::Rounding));
            r.x += width + gap;
        }
    }

    void UiContext::BeginAnchor(UiAnchor anchor, Vec2 offset)
    {
        const UiRect p = CurrentParent();
        Vec2         pos { p.x, p.y };
        switch (anchor)
        {
            case UiAnchor::TopLeft:
                pos = { p.x, p.y };
                break;
            case UiAnchor::Top:
                pos = { p.x + p.w * 0.5f, p.y };
                break;
            case UiAnchor::TopRight:
                pos = { p.x + p.w, p.y };
                break;
            case UiAnchor::Left:
                pos = { p.x, p.y + p.h * 0.5f };
                break;
            case UiAnchor::Center:
                pos = { p.x + p.w * 0.5f, p.y + p.h * 0.5f };
                break;
            case UiAnchor::Right:
                pos = { p.x + p.w, p.y + p.h * 0.5f };
                break;
            case UiAnchor::BottomLeft:
                pos = { p.x, p.y + p.h };
                break;
            case UiAnchor::Bottom:
                pos = { p.x + p.w * 0.5f, p.y + p.h };
                break;
            case UiAnchor::BottomRight:
                pos = { p.x + p.w, p.y + p.h };
                break;
        }
        pos += offset;
        // Use remaining space as child parent starting at pos
        PushParent({ pos.x, pos.y, p.x + p.w - pos.x, p.y + p.h - pos.y });
    }

    void UiContext::EndAnchor()
    {
        PopParent();
    }

    void UiContext::Background(TextureHandle texture, UiImageFit fit,
                               const Vec4& tint)
    {
        if (!mDraw)
            return;
        const UiRect r = CurrentParent();
        if (texture.IsValid())
        {
            UiImageOpts o {};
            o.fit          = fit;
            o.tint         = tint;
            o.sliceMargins = mStyle.sliceMargins;
            mDraw->Image(r, texture, o);
        }
        else
        {
            mDraw->Rect(r, tint * mStyle.Color(UiCol::WindowBg),
                        mStyle.Var(UiVar::Rounding));
        }
    }

    void UiContext::Image(TextureHandle texture, Vec2 size,
                          const UiImageOpts& opts)
    {
        Image(texture, Place(size), opts);
    }

    void UiContext::Image(TextureHandle texture, const UiRect& rect,
                          const UiImageOpts& opts)
    {
        mLastRect = rect;
        if (!mDraw || !texture.IsValid())
            return;
        UiImageOpts o = opts;
        if (o.fit == UiImageFit::Slice &&
            (o.sliceMargins.x == 8.f && o.sliceMargins.y == 8.f))
            o.sliceMargins = mStyle.sliceMargins;
        mDraw->Image(rect, texture, o);
    }

    void UiContext::ModelPreview(std::string_view id, TextureHandle texture,
                                 Vec2 size, UiModelPreview* orbitTarget,
                                 const bool drawFrame)
    {
        const UiId   sid   = HashId(id);
        const UiRect r     = Place(size);
        mLastId            = sid;
        mLastRect          = r;
        const bool hovered = Hit(r);
        mLastHovered       = hovered;

        if (orbitTarget)
        {
            orbitTarget->SetFrameDelta(mDt);
            const auto orbit = orbitTarget->Orbit();
            if (orbit.enabled)
            {
                const int btn = static_cast<int>(orbit.dragButton);
                if (hovered && mMouseClicked[btn])
                {
                    mActiveId = sid;
                    orbitTarget->FeedMouseButton(orbit.dragButton, true);
                    mWantMouse = true;
                }
                if (mActiveId == sid)
                {
                    mWantMouse   = true;
                    mMouseCursor = UiMouseCursor::Hand;
                    // Absolute mouse moves: approximate deltas from logical pos
                    // via previous frame storage on WidgetState.
                    auto& st = State(sid);
                    if (st.dragging || mMouseDown[btn])
                    {
                        if (!st.dragging)
                        {
                            st.dragging = true;
                            st.popupPos = { mMouseLogicalX, mMouseLogicalY };
                        }
                        const float dx = mMouseLogicalX - st.popupPos.x;
                        const float dy = mMouseLogicalY - st.popupPos.y;
                        if (dx != 0.f || dy != 0.f)
                            orbitTarget->FeedMouseMove(dx, dy);
                        st.popupPos = { mMouseLogicalX, mMouseLogicalY };
                    }
                    if (mMouseReleased[btn])
                    {
                        orbitTarget->FeedMouseButton(orbit.dragButton, false);
                        st.dragging = false;
                        mActiveId   = 0;
                    }
                }
            }
        }

        if (mDraw)
        {
            if (drawFrame)
                mDraw->Rect(r, mStyle.Color(UiCol::FrameBg),
                            mStyle.Var(UiVar::Rounding),
                            mStyle.Var(UiVar::BorderWidth),
                            mStyle.Color(UiCol::Border));
            if (texture.IsValid())
            {
                const float pad = drawFrame ? 2.f : 0.f;
                UiImageOpts opts {};
                opts.rounding = mStyle.Var(UiVar::Rounding);
                mDraw->Image(
                    { r.x + pad, r.y + pad, r.w - pad * 2.f, r.h - pad * 2.f },
                    texture, opts);
            }
            if (mFocusId == sid)
                DrawFocusRing(r);
        }

        mLastActive = mActiveId == sid;
        mLastClicked =
            hovered && mMouseClicked[static_cast<int>(MouseButton::Left)];
        RegisterFocusable(sid, r);
    }

    bool UiContext::BeginPanel(std::string_view id, Vec2 size,
                               const UiPanelOpts& opts)
    {
        const UiRect r = Place(size);
        mLastRect      = r;
        if (!Paint(UiWidget::Panel, HashId(id), r, id, false) && mDraw)
        {
            if (opts.bg.IsValid())
            {
                UiImageOpts o {};
                o.fit          = opts.fit;
                o.tint         = opts.tint;
                o.sliceMargins = mStyle.sliceMargins;
                mDraw->Image(r, opts.bg, o);
            }
            else
            {
                mDraw->Rect(r, mStyle.Color(UiCol::PanelBg) * opts.tint,
                            mStyle.Var(UiVar::Rounding),
                            mStyle.Var(UiVar::BorderWidth),
                            mStyle.Color(UiCol::Border));
            }
        }
        const float pad = mStyle.Var(UiVar::WindowPadding);
        PushParent({ r.x + pad, r.y + pad, r.w - pad * 2.f, r.h - pad * 2.f });
        if (mDraw)
            mDraw->PushClip(r);
        return true;
    }

    void UiContext::EndPanel()
    {
        PopParent();
        if (mDraw)
            mDraw->PopClip();
    }

    bool UiContext::BeginModal(std::string_view id, Vec2 size,
                               const UiPanelOpts& opts)
    {
        const UiId mid = HashId(id);
        (void) mid;
        if (mDraw)
        {
            // Fullscreen root: the dim must not inherit any outer clip.
            mDraw->PushClipReset({ 0.f, 0.f, mLogicalSize.x, mLogicalSize.y });
            mDraw->Rect({ 0, 0, mLogicalSize.x, mLogicalSize.y },
                        mStyle.Color(UiCol::ModalDim));
        }
        const UiRect centered { (mLogicalSize.x - size.x) * 0.5f,
                                (mLogicalSize.y - size.y) * 0.5f, size.x,
                                size.y };
        // Temporarily place without advancing root cursor
        if (mParents.empty())
            PushParent({ 0, 0, mLogicalSize.x, mLogicalSize.y });
        auto&       p  = mParents.back();
        const float cx = p.cursorX;
        const float cy = p.cursorY;
        p.cursorX      = centered.x;
        p.cursorY      = centered.y;
        UiPanelOpts o  = opts;
        o.modalDim     = true;
        BeginPanel(id, size, o);
        mParents[mParents.size() - 2].cursorX = cx;
        mParents[mParents.size() - 2].cursorY = cy;
        ++mModalLayer;
        mWantMouse = mWantKeyboard = mWantGamepad = true;
        if (mCloseTopModal)
        {
            mCloseTopModal = false;
            // stay open this frame; app checks separately via Escape
        }
        return true;
    }

    void UiContext::EndModal()
    {
        EndPanel();
        if (mDraw)
            mDraw->PopClip();
        if (mModalLayer > 0)
            --mModalLayer;
    }

    void UiContext::Label(std::string_view text, float fontSize,
                          const Vec4* color)
    {
        const float fs =
            fontSize > 0.f ? fontSize : mStyle.Var(UiVar::FontSize);
        // Fill the available width so text only wraps when space is truly
        // gone; reserve the measured height so wrapped lines are never cut.
        const float w = CurrentParent().w;
        float       h = fs;
        if (mStyle.font && !text.empty())
        {
            h = fs * static_cast<float>(std::max<std::size_t>(
                         1, UiDraw::MeasureLines(text, *mStyle.font, fs, w)));
        }
        const UiRect r = Place({ w, h });
        mLastRect      = r;
        if (!mDraw || !mStyle.font)
            return;
        const auto& c = color ? *color : mStyle.Color(UiCol::Text);
        mDraw->Text({ r.x, r.y, r.w, r.h }, text, *mStyle.font, fs, c, 0.f,
                    1.5f, mStyle.Color(UiCol::TextOutline));
    }

    void UiContext::TextWrapped(std::string_view text, float maxWidth,
                                float fontSize)
    {
        const float fs =
            fontSize > 0.f ? fontSize : mStyle.Var(UiVar::FontSize);
        float w = maxWidth > 0.f ? maxWidth : 400.f;
        // Never overflow the parent: an oversized maxWidth got hard-cut by
        // container clips instead of wrapping.
        const float parentW = CurrentParent().w;
        if (parentW > 0.f)
            w = std::min(w, parentW);
        float lines;
        if (mStyle.font && !text.empty())
        {
            lines = static_cast<float>(std::max<std::size_t>(
                1, UiDraw::MeasureLines(text, *mStyle.font, fs, w)));
        }
        else
        {
            // Approximate height: one line; wrap handled in UiDraw::Text
            lines =
                maxWidth > 0.f
                    ? std::max(1.f, std::ceil(static_cast<float>(text.size()) *
                                              fs * 0.5f / maxWidth))
                    : 1.f;
        }
        const UiRect r = Place({ w, fs * lines });
        mLastRect      = r;
        if (!mDraw || !mStyle.font)
            return;
        mDraw->Text(r, text, *mStyle.font, fs, mStyle.Color(UiCol::Text), w,
                    1.5f, mStyle.Color(UiCol::TextOutline));
    }

    void UiContext::ProgressBar(float fill01, Vec2 size)
    {
        const UiRect r = Place(size);
        mLastRect      = r;
        if (Paint(UiWidget::Progress, 0, r, {}, false, false,
                  std::clamp(fill01, 0.f, 1.f)) ||
            !mDraw)
            return;
        mDraw->ProgressBar(r, fill01, mStyle.Color(UiCol::FrameBg),
                           mStyle.Color(UiCol::ProgressFill),
                           mStyle.Var(UiVar::Rounding));
    }

    void UiContext::Separator()
    {
        const UiRect r = Place({ CurrentParent().w, 2.f });
        if (mDraw)
            mDraw->Rect(r, mStyle.Color(UiCol::Border));
    }

    Vec4 UiContext::ApplyDisabled(Vec4 c) const
    {
        if (mDisabledDepth > 0)
            c.w *= mStyle.Var(UiVar::DisabledAlpha);
        return c;
    }

    void UiContext::TrackClick(UiId id, const UiRect& r)
    {
        (void) r;
        const float kDoubleS = 0.4f;
        mLastDoubleClicked =
            (id == mLastClickId) && (mTime - mLastClickTime < kDoubleS);
        mLastClickId   = id;
        mLastClickTime = mTime;
    }

    bool UiContext::IsItemLongPressed(float duration) const
    {
        if (mLastId == 0 || mPressId != mLastId)
            return false;
        if (!mMouseDown[static_cast<int>(MouseButton::Left)])
            return false;
        return (mTime - mPressTime) >= duration;
    }

    void UiContext::BeginDisabled(bool disabled)
    {
        if (disabled)
            ++mDisabledDepth;
    }

    void UiContext::EndDisabled()
    {
        if (mDisabledDepth > 0)
            --mDisabledDepth;
    }

    bool UiContext::Paint(UiWidget widget, UiId id, UiRect rect,
                          std::string_view label, bool hovered, bool selected,
                          float progress, UiSlotPaint slot)
    {
        auto variant = std::exchange(mVariant, {});
        if (!mDraw || !mStyle.painter)
            return false;
        auto& st = State(id);
        if (id && widget != UiWidget::Button)
        {
            const float delta = mDt * mStyle.Var(UiVar::AnimSpeed);
            st.hoverT         = std::clamp(
                st.hoverT + ((hovered || id == mFocusId) ? delta : -delta), 0.f,
                1.f);
        }
        return mStyle.painter(
            { *mDraw, mStyle, widget, rect, label, hovered,
              id && id == mFocusId, id && id == mActiveId, IsDisabled(),
              selected, st.hoverT, mTime, progress, variant, slot });
    }

    bool UiContext::Button(std::string_view label, Vec2 size)
    {
        return ButtonImpl(label, size, UiIcon::None);
    }

    bool UiContext::ButtonImpl(std::string_view label, Vec2 size, UiIcon icon)
    {
        const UiId   id = HashId(label);
        const UiRect r  = Place(size);
        mLastRect       = r;
        mLastId         = id;
        RegisterFocusable(id, r);
        const bool disabled = IsDisabled();
        const bool hovered  = !disabled && Hit(r);
        mLastHovered        = hovered;
        auto&       st      = State(id);
        const float animK =
            std::clamp(mStyle.Var(UiVar::AnimSpeed) * mDt, 0.f, 1.f);
        st.hoverT =
            std::clamp(st.hoverT + (hovered ? animK : -animK), 0.f, 1.f);
        if (hovered)
        {
            mWantMouse   = true;
            mMouseCursor = UiMouseCursor::Hand;
        }
        if (!disabled && hovered &&
            mMouseClicked[static_cast<int>(MouseButton::Left)])
        {
            mActiveId  = id;
            mPressId   = id;
            mPressTime = mTime;
        }
        const bool clicked =
            !disabled &&
            (mActivateId == id ||
             (hovered && mActiveId == id &&
              mMouseReleased[static_cast<int>(MouseButton::Left)]));
        mLastClicked = clicked;
        mLastActive  = mActiveId == id;
        if (clicked)
        {
            TrackClick(id, r);
            mActiveId = 0;
        }

        Vec4 col = AnimMix(mStyle.Color(UiCol::Button),
                           mStyle.Color(UiCol::ButtonHovered), st.hoverT);
        if (mActiveId == id)
            col = mStyle.Color(UiCol::ButtonActive);
        if (disabled)
            col = mStyle.Color(UiCol::ButtonDisabled);
        col = ApplyDisabled(col);

        Observe(UiWidget::Button, id, r, label, hovered, clicked);
        if (!Paint(UiWidget::Button, id, r, label, hovered) && mDraw)
        {
            TextureHandle slice = mStyle.buttonSlice;
            if (slice.IsValid())
            {
                UiImageOpts o {};
                o.fit          = UiImageFit::Slice;
                o.tint         = col;
                o.sliceMargins = mStyle.sliceMargins;
                mDraw->Image(r, slice, o);
            }
            else
            {
                mDraw->Rect(r, col, mStyle.Var(UiVar::Rounding),
                            mStyle.Var(UiVar::BorderWidth),
                            mStyle.Color(UiCol::Border));
            }
            if (icon != UiIcon::None)
            {
                const float side = std::min({ r.w, r.h, 20.f });
                mDraw->Icon(icon,
                            { r.Center().x - side / 2, r.Center().y - side / 2,
                              side, side },
                            ApplyDisabled(mStyle.Color(UiCol::Text)));
            }
            else if (mStyle.font)
            {
                const float fs = mStyle.Var(UiVar::FontSizeSmall);
                const auto  tc =
                    ApplyDisabled(disabled ? mStyle.Color(UiCol::TextDisabled)
                                           : mStyle.Color(UiCol::Text));
                mDraw->Text({ r.x + mStyle.Var(UiVar::FramePadding),
                              CenteredTextY(r, *mStyle.font, fs), r.w, fs },
                            label, *mStyle.font, fs, tc, 0.f, 1.f,
                            mStyle.Color(UiCol::TextOutline));
            }
            if (mFocusId == id)
                DrawFocusRing(r);
        }
        return clicked;
    }

    bool UiContext::Checkbox(std::string_view label, bool* value)
    {
        return Checkbox(label, value, { 200.f, 22.f });
    }

    bool UiContext::Checkbox(std::string_view label, bool* value, Vec2 size)
    {
        if (!value)
            return false;
        const float  box = std::min(22.f, size.y);
        const UiId   id  = HashId(label);
        const UiRect r   = Place(size);
        const UiRect boxR { r.x, r.y + (r.h - box) * .5f, box, box };
        mLastRect = r;
        mLastId   = id;
        RegisterFocusable(id, r);
        const bool hovered = !IsDisabled() && Hit(r);
        mLastHovered       = hovered;
        if (hovered)
            mWantMouse = true;
        bool changed = false;
        if (!IsDisabled() &&
            (mActivateId == id ||
             (hovered && mMouseClicked[static_cast<int>(MouseButton::Left)])))
        {
            mFocusId = id;
            *value   = !*value;
            changed  = true;
        }
        mLastClicked = changed;
        Observe(UiWidget::Checkbox, id, r, label, hovered, changed, !*value,
                *value);
        if (!Paint(UiWidget::Checkbox, id, r, label, hovered, *value) && mDraw)
        {
            if (mFocusId == id)
                DrawFocusRing(r);
            const auto accent = mStyle.Color(UiCol::CheckMark);
            const auto bg     = mStyle.Color(UiCol::FrameBg);
            mDraw->Rect(
                boxR, ApplyDisabled(*value ? accent : bg), 5.f,
                *value ? 0.f : 1.f,
                ApplyDisabled(hovered ? accent : mStyle.Color(UiCol::Border)));
            if (*value)
            {
                const float luma = Dot(Vec3(accent), Vec3(.213f, .715f, .072f));
                mDraw->Icon(UiIcon::Check, boxR,
                            ApplyDisabled(luma > .55f ? Vec4(.04f, .07f, .1f, 1)
                                                      : Vec4(1)));
            }
            if (mStyle.font)
                mDraw->Text({ boxR.x + box + 8, boxR.y, r.w - box - 8, box },
                            label, *mStyle.font,
                            mStyle.Var(UiVar::FontSizeSmall),
                            mStyle.Color(UiCol::Text));
        }
        return changed;
    }

    bool UiContext::SliderFloat(std::string_view label, float* value,
                                float vMin, float vMax, Vec2 size)
    {
        if (!value)
            return false;
        return SliderFloatImpl(HashId(label), label, value, vMin, vMax, size);
    }

    bool UiContext::SliderFloatImpl(UiId id, std::string_view label,
                                    float* value, float vMin, float vMax,
                                    Vec2 size, bool integral)
    {
        if (!value)
            return false;
        if (!label.empty())
            Label(label, mStyle.Var(UiVar::FontSizeSmall));
        const UiRect r = Place(size);
        mLastRect      = r;
        RegisterFocusable(id, r);
        const float oldValue = *value;
        const bool  hovered  = !IsDisabled() && Hit(r);
        if (hovered)
            mWantMouse = true;
        bool      changed = false;
        const int left    = static_cast<int>(MouseButton::Left);
        if (!IsDisabled() && mMouseDown[left] &&
            (mActiveId == id || (hovered && mMouseClicked[left])))
        {
            mActiveId     = id;
            const float t = std::clamp(
                (mMouseLogicalX - r.x) / std::max(r.w, 1.f), 0.f, 1.f);
            float nv = vMin + t * (vMax - vMin);
            if (integral)
                nv = std::round(nv);
            if (nv != *value)
            {
                *value  = nv;
                changed = true;
            }
        }
        if (mMouseReleased[static_cast<int>(MouseButton::Left)] &&
            mActiveId == id)
            mActiveId = 0;
        const float t = std::clamp(
            (*value - vMin) / std::max(vMax - vMin, 1e-5f), 0.f, 1.f);
        Observe(UiWidget::Slider, id, r, label, hovered, changed, oldValue,
                *value);
        if (!Paint(UiWidget::Slider, id, r, label, hovered, false, t) && mDraw)
        {
            const float d      = std::min({ r.h, r.w, 18.f });
            const float x      = r.x + t * (r.w - d);
            const float y      = r.Center().y;
            const float track  = d * .36f;
            auto        accent = ApplyDisabled(mStyle.Color(UiCol::SliderGrab));
            auto        bg     = ApplyDisabled(mStyle.Color(UiCol::FrameBg));
            mDraw->Rect({ r.x, y - track / 2, r.w, track }, bg, track / 2);
            mDraw->Rect({ r.x, y - track / 2, x - r.x + d / 2, track }, accent,
                        track / 2);
            mDraw->Rect({ x, y - d / 2, d, d }, accent, d / 2);
            if (!hovered && mActiveId != id)
                mDraw->Rect({ x + d * .3f, y - d * .2f, d * .4f, d * .4f }, bg,
                            d * .2f);
        }
        return changed;
    }

    bool UiContext::Selectable(std::string_view label, bool selected, Vec2 size)
    {
        if (size.x <= 0.f)
            size.x = CurrentParent().w;
        if (size.y <= 0.f)
            size.y = 28.f;
        const UiId   id = HashId(label);
        const UiRect r  = Place(size);
        mLastRect       = r;
        mLastId         = id;
        RegisterFocusable(id, r);
        const bool disabled = IsDisabled();
        const bool hovered  = !disabled && Hit(r);
        mLastHovered        = hovered;
        if (hovered)
            mWantMouse = true;
        const bool clicked =
            !disabled &&
            (mActivateId == id ||
             (hovered && mMouseClicked[static_cast<int>(MouseButton::Left)]));
        mLastClicked = clicked;
        if (clicked)
            TrackClick(id, r);
        Observe(UiWidget::Selectable, id, r, label, hovered, clicked);
        if (!Paint(UiWidget::Selectable, id, r, label, hovered, selected) &&
            mDraw)
        {
            if (mFocusId == id)
                DrawFocusRing(r);
            if (selected || hovered)
                mDraw->Rect(r, ApplyDisabled(mStyle.Color(UiCol::ListSelected)),
                            mStyle.Var(UiVar::Rounding));
            if (mStyle.font)
                mDraw->Text({ r.x + 8, r.y + 4, r.w - 8, r.h }, label,
                            *mStyle.font, mStyle.Var(UiVar::FontSizeSmall),
                            ApplyDisabled(mStyle.Color(UiCol::Text)));
        }
        return clicked;
    }

    bool UiContext::BeginScrollView(std::string_view id, Vec2 size,
                                    float contentHeight)
    {
        const UiId   sid = HashId(id);
        const UiRect r   = Place(size);
        auto&        st  = State(sid);
        if (Hit(r))
        {
            mWantMouse = true;
            st.scrollY -= mWheel * 40.f;
        }
        const float maxScroll = std::max(0.f, contentHeight - size.y);
        st.scrollY            = std::clamp(st.scrollY, 0.f, maxScroll);
        mScrolls.push_back({ sid, r, contentHeight });
        PushParent({ r.x, r.y - st.scrollY, r.w, contentHeight });
        if (mDraw)
            mDraw->PushClip(r);
        return true;
    }

    void UiContext::EndScrollView()
    {
        PopParent();
        if (mDraw)
            mDraw->PopClip();
        if (!mScrolls.empty())
            mScrolls.pop_back();
    }

    void UiContext::SetScrollHereY(float ratio)
    {
        if (mScrolls.empty())
            return;
        auto&       sc        = mScrolls.back();
        auto&       st        = State(sc.id);
        const float maxScroll = std::max(0.f, sc.contentH - sc.view.h);
        st.scrollY            = std::clamp(ratio, 0.f, 1.f) * maxScroll;
    }

    bool UiContext::BeginList(std::string_view id, Vec2 size, int itemCount,
                              float itemHeight, int* scrollIndex)
    {
        const UiId sid = HashId(id);
        BeginScrollView(id, size, itemCount * itemHeight);
        auto&   st = State(sid);
        ListCtx ctx {};
        ctx.itemHeight   = itemHeight;
        ctx.itemCount    = itemCount;
        ctx.area         = mScrolls.back().view;
        ctx.firstVisible = static_cast<int>(st.scrollY / itemHeight);
        ctx.visibleCount = static_cast<int>(std::ceil(size.y / itemHeight)) + 1;
        if (scrollIndex)
            *scrollIndex = ctx.firstVisible;
        mLists.push_back(ctx);
        return true;
    }

    bool UiContext::ListItem(int index, std::string_view label, bool selected)
    {
        if (mLists.empty())
            return false;
        const auto& ctx = mLists.back();
        if (index < ctx.firstVisible ||
            index >= ctx.firstVisible + ctx.visibleCount)
            return false;
        return Selectable(label, selected, { 0.f, ctx.itemHeight });
    }

    void UiContext::EndList()
    {
        if (!mLists.empty())
            mLists.pop_back();
        EndScrollView();
    }

    bool UiContext::BeginGrid(std::string_view id, int cols, Vec2 cellSize,
                              float gap)
    {
        (void) id;
        const float w = cols * cellSize.x + std::max(0, cols - 1) * gap;
        // height grows with content — use parent remaining
        const UiRect area = Place({ w, CurrentParent().h });
        // rewind cursor for grid cells
        if (!mParents.empty())
        {
            mParents.back().cursorY = area.y;
            mParents.back().cursorX = area.x;
        }
        mGrids.push_back({ cols, cellSize, gap, 0, area });
        return true;
    }

    void UiContext::EndGrid()
    {
        if (mGrids.empty())
            return;
        auto&     g    = mGrids.back();
        const int rows = (g.index + g.cols - 1) / std::max(1, g.cols);
        if (!mParents.empty())
        {
            mParents.back().cursorY = g.area.y + rows * (g.cell.y + g.gap);
            mParents.back().cursorX = g.area.x;
        }
        mGrids.pop_back();
    }

    bool UiContext::BeginTabBar(std::string_view id)
    {
        const UiId tid = HashId(id);
        mTabs.push_back({ tid, State(tid).activeTab, 0 });
        return true;
    }

    bool UiContext::Tab(std::string_view label)
    {
        if (mTabs.empty())
            return false;
        auto&      tab      = mTabs.back();
        const int  i        = tab.drawn++;
        const bool selected = (i == tab.index);
        if (Button(label, { 100.f, 32.f }))
        {
            tab.index               = i;
            State(tab.id).activeTab = i;
        }
        return selected || State(tab.id).activeTab == i;
    }

    void UiContext::EndTabBar()
    {
        if (!mTabs.empty())
            mTabs.pop_back();
    }

    bool UiContext::ItemSlot(std::string_view id, UiSprite icon, int stackCount,
                             bool selected, Vec2 size)
    {
        const UiId   sid = HashId(id);
        const UiRect r   = Place(size);
        mLastRect        = r;
        mLastId          = sid;
        RegisterFocusable(sid, r);
        const bool hovered = !IsDisabled() && Hit(r);
        mLastHovered       = hovered;
        if (hovered)
        {
            mWantMouse = true;
            if (!mDrag.active)
                mMouseCursor = UiMouseCursor::Hand;
            State(sid).hoverTime += mDt;
        }
        else
            State(sid).hoverTime = 0.f;

        if (hovered && mMouseClicked[static_cast<int>(MouseButton::Left)])
            mActiveId = sid;
        if (mActiveId == sid &&
            mMouseDown[static_cast<int>(MouseButton::Left)] &&
            (std::abs(mMouseLogicalX - r.Center().x) > 4.f ||
             std::abs(mMouseLogicalY - r.Center().y) > 4.f))
            State(sid).dragging = true;

        const bool clicked =
            !IsDisabled() &&
            (mActivateId == sid ||
             (hovered && mMouseReleased[static_cast<int>(MouseButton::Left)] &&
              !State(sid).dragging));
        if (mMouseReleased[static_cast<int>(MouseButton::Left)] &&
            mActiveId == sid)
        {
            State(sid).dragging = false;
            mActiveId           = 0;
        }
        mLastClicked = clicked;

        const bool isDragSource = mDrag.active && State(sid).dragging;
        if (mDrag.active && hovered)
            mMouseCursor = UiMouseCursor::Move;

        Observe(UiWidget::ItemSlot, sid, r, id, hovered, clicked);
        if (!Paint(UiWidget::ItemSlot, sid, r, id, hovered, selected, 0.f,
                   { icon, stackCount, isDragSource }) &&
            mDraw)
        {
            Vec4 bg = mStyle.Color(UiCol::FrameBg);
            if (selected || hovered || (mDrag.active && hovered))
                bg = mStyle.Color(UiCol::ListSelected);
            if (isDragSource)
                bg.w *= 0.45f;
            mDraw->Rect(r, bg, 4.f, 1.f, mStyle.Color(UiCol::Border));
            if (icon.texture.IsValid())
            {
                const float pad = 4.f;
                UiImageOpts opts {};
                opts.uvRect = icon.uvRect;
                if (isDragSource)
                    opts.tint = { 1.f, 1.f, 1.f, 0.35f };
                mDraw->Image(
                    { r.x + pad, r.y + pad, r.w - pad * 2, r.h - pad * 2 },
                    icon.texture, opts);
            }
            if (stackCount > 1)
                IconBadge(std::to_string(stackCount), r);
            if (mFocusId == sid)
                DrawFocusRing(r);
        }
        return clicked;
    }

    void UiContext::IconBadge(std::string_view text, const UiRect& slot)
    {
        if (!mDraw || !mStyle.font)
            return;
        const float fs = 14.f;
        mDraw->Text(
            { slot.x + slot.w - 18.f, slot.y + slot.h - fs - 2.f, 20.f, fs },
            text, *mStyle.font, fs, mStyle.Color(UiCol::Text), 0.f, 1.f,
            mStyle.Color(UiCol::TextOutline));
    }

    bool UiContext::AbilitySlot(std::string_view id, UiSprite icon,
                                std::string_view hotkey,
                                float cooldownRemaining01, Vec2 size)
    {
        const UiId   sid = HashId(id);
        const UiRect r   = Place(size);
        mLastRect        = r;
        mLastId          = sid;
        RegisterFocusable(sid, r);
        const bool hovered = !IsDisabled() && Hit(r);
        mLastHovered       = hovered;
        const float rem    = std::clamp(cooldownRemaining01, 0.f, 1.f);
        const bool  ready  = rem <= 1e-3f;
        if (hovered)
        {
            mWantMouse = true;
            if (ready)
                mMouseCursor = UiMouseCursor::Hand;
            State(sid).hoverTime += mDt;
        }
        else
            State(sid).hoverTime = 0.f;

        if (hovered && ready &&
            mMouseClicked[static_cast<int>(MouseButton::Left)])
            mActiveId = sid;
        const bool clicked =
            !IsDisabled() && ready &&
            (mActivateId == sid ||
             (hovered && mActiveId == sid &&
              mMouseReleased[static_cast<int>(MouseButton::Left)]));
        mLastClicked = clicked;
        mLastActive  = mActiveId == sid;
        if (clicked)
            mActiveId = 0;
        if (mMouseReleased[static_cast<int>(MouseButton::Left)] &&
            mActiveId == sid)
            mActiveId = 0;

        Observe(UiWidget::AbilitySlot, sid, r, id, hovered, clicked);
        if (!Paint(UiWidget::AbilitySlot, sid, r, id, hovered, false, rem,
                   { icon, 0, false, hotkey }) &&
            mDraw)
        {
            Vec4 bg = mStyle.Color(UiCol::FrameBg);
            if (hovered && ready)
                bg = mStyle.Color(UiCol::ListSelected);
            mDraw->Rect(r, bg, 6.f, 1.f, mStyle.Color(UiCol::Border));
            if (icon.texture.IsValid())
            {
                const float pad = 4.f;
                UiImageOpts opts {};
                opts.uvRect = icon.uvRect;
                if (!ready)
                    opts.tint = { 0.55f, 0.55f, 0.55f, 1.f };
                mDraw->Image(
                    { r.x + pad, r.y + pad, r.w - pad * 2.f, r.h - pad * 2.f },
                    icon.texture, opts);
            }
            if (rem > 1e-3f)
                mDraw->CooldownRadial(r, rem, { 0.02f, 0.03f, 0.05f, 0.72f },
                                      6.f);
            if (!hotkey.empty() && mStyle.font)
            {
                const float fs = 13.f;
                mDraw->Rect(
                    { r.x + 3.f, r.y + r.h - fs - 6.f, fs + 6.f, fs + 4.f },
                    { 0.05f, 0.05f, 0.06f, 0.85f }, 3.f);
                mDraw->Text({ r.x + 5.f, r.y + r.h - fs - 4.f, 24.f, fs },
                            hotkey, *mStyle.font, fs, mStyle.Color(UiCol::Text),
                            0.f, 1.f, mStyle.Color(UiCol::TextOutline));
            }
            if (mFocusId == sid)
                DrawFocusRing(r);
        }
        return clicked;
    }

    bool UiContext::BeginTooltip(std::string_view id, float delay)
    {
        (void) id;
        if (!mLastHovered || State(mLastId).hoverTime < delay)
            return false;
        mInTooltip = true;
        ++mOverlayDepth;
        if (mDraw)
            mDraw->BeginOverlay();

        constexpr float kW   = 240.f;
        constexpr float kH   = 110.f;
        constexpr float kPad = 12.f;
        const float     minX = mSafeArea.x;
        const float     minY = mSafeArea.y;
        const float     maxX = mLogicalSize.x - mSafeArea.w - kW;
        const float     maxY = mLogicalSize.y - mSafeArea.h - kH;

        // Prefer below-right; flip above / left when near screen edges.
        float x = mMouseLogicalX + kPad;
        float y = mMouseLogicalY + kPad;
        if (y + kH > mLogicalSize.y - mSafeArea.h)
            y = mMouseLogicalY - kPad - kH;
        if (x + kW > mLogicalSize.x - mSafeArea.w)
            x = mMouseLogicalX - kPad - kW;
        x = std::clamp(x, minX, std::max(minX, maxX));
        y = std::clamp(y, minY, std::max(minY, maxY));

        const UiRect tip { x, y, kW, kH };
        if (mDraw)
            mDraw->Rect(tip, mStyle.Color(UiCol::PanelBg), 4.f, 1.f,
                        mStyle.Color(UiCol::Border));
        PushParent({ tip.x + 8, tip.y + 8, tip.w - 16, tip.h - 16 });
        return true;
    }

    void UiContext::EndTooltip()
    {
        if (mInTooltip)
        {
            PopParent();
            mInTooltip = false;
            if (mOverlayDepth > 0)
                --mOverlayDepth;
            if (mDraw)
                mDraw->EndOverlay();
        }
    }

    bool UiContext::BeginPopupContextItem(std::string_view id)
    {
        const UiId pid = HashId(id);
        auto&      st  = State(pid);
        if (mLastHovered && mMouseClicked[static_cast<int>(MouseButton::Right)])
        {
            if (mPopupId != 0 && mPopupId != pid)
                State(mPopupId).open = false;
            mPopupOpen         = true;
            mPopupId           = pid;
            st.open            = true;
            constexpr float kW = 160.f;
            constexpr float kH = 120.f;
            float           x  = mLastRect.x + mLastRect.w + 4.f;
            float           y  = mLastRect.y;
            if (x + kW > mLogicalSize.x - mSafeArea.w)
                x = mLastRect.x - kW - 4.f;
            if (y + kH > mLogicalSize.y - mSafeArea.h)
                y = mLogicalSize.y - mSafeArea.h - kH;
            x = std::clamp(
                x, mSafeArea.x,
                std::max(mSafeArea.x, mLogicalSize.x - mSafeArea.w - kW));
            y = std::clamp(
                y, mSafeArea.y,
                std::max(mSafeArea.y, mLogicalSize.y - mSafeArea.h - kH));
            st.popupPos = { x, y };
        }
        if (!st.open)
            return false;
        mPopupOpen = true;
        mPopupId   = pid;
        ++mOverlayDepth;
        if (mDraw)
            mDraw->BeginOverlay();
        constexpr float kW = 160.f;
        constexpr float kH = 120.f;
        const UiRect    tip { st.popupPos.x, st.popupPos.y, kW, kH };
        st.popupRect = tip;
        if (mDraw)
            mDraw->Rect(tip, mStyle.Color(UiCol::PanelBg), 4.f, 1.f,
                        mStyle.Color(UiCol::Border));
        PushParent({ tip.x + 4, tip.y + 4, tip.w - 8, tip.h - 8 });
        mWantMouse   = true;
        mMouseCursor = UiMouseCursor::Hand;
        return true;
    }

    void UiContext::EndPopup()
    {
        PopParent();
        if (mOverlayDepth > 0)
            --mOverlayDepth;
        if (mDraw)
            mDraw->EndOverlay();
        if (mPopupId == 0)
            return;
        auto&      st = State(mPopupId);
        const bool clickOutside =
            mMouseClicked[static_cast<int>(MouseButton::Left)] &&
            !Hit(st.popupRect);
        if (mLastClicked || clickOutside)
        {
            st.open    = false;
            mPopupOpen = false;
            mPopupId   = 0;
        }
    }

    bool UiContext::BeginDragDropSource(std::string_view type,
                                        std::uint64_t payload, UiSprite preview)
    {
        if (mLastId == 0)
            return false;
        if (!State(mLastId).dragging && mActiveId != mLastId)
            return false;
        if (!State(mLastId).dragging)
            return false;
        if (!mDrag.active && mBoundEvents && mEventsEnabled)
        {
            auto it = mEdges.find(mLastId);
            if (it != mEdges.end())
            {
                mDragEvent      = it->second.event;
                mDragEvent.type = UiEventType::DragStarted;
                mPendingEvents.push_back(mDragEvent);
            }
        }
        mDrag.type    = std::string(type);
        mDrag.value   = payload;
        mDrag.active  = true;
        mDrag.preview = preview;
        mMouseCursor  = UiMouseCursor::Move;
        return true;
    }

    bool UiContext::AcceptDragDropPayload(std::string_view type,
                                          std::uint64_t*   outPayload)
    {
        if (!mDrag.active || mDrag.type != type)
            return false;
        if (!mLastHovered)
            return false;
        if (!mMouseReleased[static_cast<int>(MouseButton::Left)])
            return false;
        if (outPayload)
            *outPayload = mDrag.value;
        if (mDragEvent.id)
        {
            if (auto it = mEdges.find(mLastId); it != mEdges.end())
            {
                auto e = it->second.event;
                e.type = UiEventType::Dropped;
                mPendingEvents.push_back(std::move(e));
            }
        }
        mDrag.active = false;
        return true;
    }

    void UiContext::FocusTextInput(std::string_view id, std::string_view text)
    {
        mPendingTextFocusId = HashId(id);
        mPendingTextFocus   = true;
        mTextEditBuffer     = std::string(text);
        mTextCursor         = mTextEditBuffer.size();
        mTextInputId        = mPendingTextFocusId;
        mFocusId            = mPendingTextFocusId;
        mWantTextInput      = true;
    }

    bool UiContext::TextInput(std::string_view id, std::string& buffer,
                              std::size_t maxLen, Vec2 size)
    {
        const UiId   tid = HashId(id);
        const UiRect r   = Place(size);
        mLastRect        = r;
        mLastId          = tid;
        RegisterFocusable(tid, r);
        mTextInputSeen = true;
        if (mPendingTextFocus && mPendingTextFocusId == tid)
        {
            mTextInputId    = tid;
            mFocusId        = tid;
            mTextEditBuffer = buffer.empty() ? mTextEditBuffer : buffer;
            if (!mTextEditBuffer.empty())
                buffer = mTextEditBuffer;
            mTextCursor       = mTextEditBuffer.size();
            mPendingTextFocus = false;
        }
        const bool disabled = IsDisabled();
        const bool hovered  = !disabled && Hit(r);
        if (hovered)
        {
            mWantMouse   = true;
            mMouseCursor = UiMouseCursor::IBeam;
        }
        if (!disabled && hovered &&
            mMouseClicked[static_cast<int>(MouseButton::Left)])
        {
            if (mTextInputId != tid)
                mComposition.clear();
            mTextInputId    = tid;
            mTextEditBuffer = buffer;
            mTextCursor     = mTextEditBuffer.size();
            mFocusId        = tid;
        }
        else if (mMouseClicked[static_cast<int>(MouseButton::Left)] &&
                 !hovered && mTextInputId == tid)
        {
            mTextInputId = 0;
            mComposition.clear();
        }
        const bool focused = mTextInputId == tid;
        if (focused)
        {
            mWantTextInput = true;
            mWantKeyboard  = true;
            mTextCursor    = std::min(mTextCursor, mTextEditBuffer.size());
            buffer         = mTextEditBuffer;
            if (buffer.size() > maxLen)
            {
                buffer.resize(maxLen);
                mTextCursor = std::min(mTextCursor, maxLen);
            }
            mTextEditBuffer = buffer;
            mMouseCursor    = UiMouseCursor::IBeam;

            float caret = 0.f;
            if (mStyle.font)
            {
                // Glyph advances are in em units.
                const float size = mStyle.Var(UiVar::FontSizeSmall);
                for (std::size_t i = 0; i < mTextCursor; ++i)
                {
                    const auto byte = static_cast<unsigned char>(buffer[i]);
                    if ((byte & 0xC0) == 0x80)
                        continue;
                    // Approximate beyond ASCII: it only places the IME list.
                    if (const auto* glyph = mStyle.font->Find(
                            byte < 0x80 ? char32_t { byte } : U'n'))
                        caret += glyph->advance * size;
                }
            }
            const float x  = r.x + 6.f + std::min(caret, r.w - 12.f);
            mTextInputArea = { static_cast<std::int32_t>(x * mScale),
                               static_cast<std::int32_t>(r.y * mScale), 1,
                               static_cast<std::int32_t>(r.h * mScale) };
        }
        bool submitted = false;
        if (focused && !disabled && mTextSubmit)
        {
            submitted   = true;
            mTextSubmit = false;
        }
        Observe(UiWidget::TextInput, tid, r, id, hovered, submitted);
        if (mDraw)
        {
            mDraw->Rect(r, ApplyDisabled(mStyle.Color(UiCol::FrameBg)), 4.f,
                        1.f,
                        focused ? mStyle.Color(UiCol::FocusRing)
                                : mStyle.Color(UiCol::Border));
            if (mStyle.font)
            {
                std::string display = buffer;
                if (focused && !disabled)
                    display.insert(std::min(mTextCursor, display.size()),
                                   mComposition + "|");
                mDraw->Text({ r.x + 6, r.y + 4, r.w - 12, r.h }, display,
                            *mStyle.font, mStyle.Var(UiVar::FontSizeSmall),
                            ApplyDisabled(mStyle.Color(UiCol::Text)));
            }
        }
        return submitted && !disabled;
    }

    bool UiContext::BeginColumns(std::string_view id, int count, float widths[])
    {
        (void) id;
        count = std::clamp(count, 1, 8);
        ColCtx c {};
        c.count     = count;
        c.index     = 0;
        c.area      = CurrentParent();
        c.startY    = mParents.empty() ? 0.f : mParents.back().cursorY;
        c.maxBottom = c.startY;
        for (int i = 0; i < count; ++i)
            c.widths[i] = widths ? widths[i] : c.area.w / count;
        mColumns.push_back(c);
        return true;
    }

    void UiContext::NextColumn()
    {
        if (mColumns.empty())
            return;
        auto& c = mColumns.back();
        c.index = std::min(c.index + 1, c.count - 1);
        if (!mParents.empty())
            mParents.back().cursorY = c.startY;
    }

    void UiContext::EndColumns()
    {
        if (mColumns.empty())
            return;
        // Resume flow below the tallest column, not the last one.
        const float bottom = mColumns.back().maxBottom;
        mColumns.pop_back();
        if (!mParents.empty())
            mParents.back().cursorY = std::max(mParents.back().cursorY, bottom);
    }

    // --- Group 1: input widgets ---

    bool UiContext::RadioButton(std::string_view label, bool active, Vec2 size)
    {
        if (size.x <= 0.f)
            size.x = 200.f;
        const UiId   id  = HashId(label);
        const UiRect r   = Place(size);
        const float  dot = std::min(size.y, 22.f);
        const UiRect circle { r.x, r.y + (r.h - dot) * 0.5f, dot, dot };
        mLastRect = r;
        mLastId   = id;
        RegisterFocusable(id, r);
        const bool disabled = IsDisabled();
        const bool hovered  = !disabled && Hit(r);
        mLastHovered        = hovered;
        if (hovered)
            mWantMouse = true;
        const bool clicked = !disabled && hovered &&
                             mMouseClicked[static_cast<int>(MouseButton::Left)];
        mLastClicked       = clicked;
        if (clicked)
            TrackClick(id, r);
        Observe(UiWidget::Radio, id, r, label, hovered, clicked);
        if (mDraw)
        {
            mDraw->Rect(circle, ApplyDisabled(mStyle.Color(UiCol::FrameBg)),
                        dot * 0.5f, 1.5f,
                        ApplyDisabled(mStyle.Color(UiCol::Border)));
            if (active)
                mDraw->Rect({ circle.x + dot * 0.28f, circle.y + dot * 0.28f,
                              dot * 0.44f, dot * 0.44f },
                            ApplyDisabled(mStyle.Color(UiCol::CheckMark)),
                            dot * 0.22f);
            if (mStyle.font)
                mDraw->Text({ circle.x + dot + 8.f, r.y, r.w - dot - 8.f, r.h },
                            label, *mStyle.font,
                            mStyle.Var(UiVar::FontSizeSmall),
                            ApplyDisabled(mStyle.Color(UiCol::Text)));
            if (mFocusId == id)
                DrawFocusRing(r);
        }
        return clicked;
    }

    bool UiContext::ToggleSwitch(std::string_view label, bool* value, Vec2 size)
    {
        if (!value)
            return false;
        const UiId   id = HashId(label);
        const UiRect r  = Place({ size.x + 8.f + 140.f, size.y });
        const UiRect sw { r.x, r.y, size.x, size.y };
        mLastRect = r;
        mLastId   = id;
        RegisterFocusable(id, sw);
        const bool disabled = IsDisabled();
        const bool hovered  = !disabled && Hit(sw);
        mLastHovered        = hovered;
        if (hovered)
        {
            mWantMouse   = true;
            mMouseCursor = UiMouseCursor::Hand;
        }
        bool changed = false;
        if (!disabled && hovered &&
            mMouseClicked[static_cast<int>(MouseButton::Left)])
        {
            *value  = !*value;
            changed = true;
            TrackClick(id, sw);
        }
        Observe(UiWidget::Toggle, id, sw, label, hovered, changed, !*value,
                *value);
        if (mDraw)
        {
            const auto bg = *value ? mStyle.Color(UiCol::SliderGrab)
                                   : mStyle.Color(UiCol::FrameBg);
            mDraw->Rect(sw, ApplyDisabled(bg), size.y * 0.5f, 1.f,
                        ApplyDisabled(mStyle.Color(UiCol::Border)));
            const float knob = size.y - 6.f;
            const float kx   = *value ? sw.x + sw.w - knob - 3.f : sw.x + 3.f;
            mDraw->Rect({ kx, sw.y + 3.f, knob, knob },
                        ApplyDisabled(mStyle.Color(UiCol::Text)), knob * 0.5f);
            if (mStyle.font)
                mDraw->Text({ sw.x + sw.w + 8.f, r.y, 140.f, r.h }, label,
                            *mStyle.font, mStyle.Var(UiVar::FontSizeSmall),
                            ApplyDisabled(mStyle.Color(UiCol::Text)));
        }
        return changed;
    }

    bool UiContext::SliderInt(std::string_view label, int* value, int vMin,
                              int vMax, Vec2 size)
    {
        if (!value)
            return false;
        return SliderIntImpl(HashId(label), label, value, vMin, vMax, size);
    }

    bool UiContext::SliderIntImpl(UiId id, std::string_view label, int* value,
                                  int vMin, int vMax, Vec2 size)
    {
        if (!value)
            return false;
        float      f = static_cast<float>(*value);
        const bool changed =
            SliderFloatImpl(id, label, &f, static_cast<float>(vMin),
                            static_cast<float>(vMax), size, true);
        const int rounded = static_cast<int>(std::round(f));
        const int clamped = std::clamp(rounded, vMin, vMax);
        if (clamped != *value)
            *value = clamped;
        return changed;
    }

    bool UiContext::SpinBox(std::string_view id, int* value, int vMin, int vMax,
                            int step, Vec2 size)
    {
        if (!value)
            return false;
        const float btnW     = 32.f;
        float       widths[] = { btnW, size.x - btnW * 2.f, btnW };
        BeginColumns(id, 3, widths);
        bool changed = false;
        if (ButtonImpl("-", { btnW, size.y }, UiIcon::Minus) && !IsDisabled())
        {
            *value  = std::max(vMin, *value - step);
            changed = true;
        }
        NextColumn();
        // No inner label: the host draws its own caption (if any) so the
        // SpinBox id never leaks into the display.
        SliderIntImpl(HashId(id), {}, value, vMin, vMax, { widths[1], size.y });
        // SliderInt already reports change; fold in.
        NextColumn();
        if (ButtonImpl("+", { btnW, size.y }, UiIcon::Plus) && !IsDisabled())
        {
            *value  = std::min(vMax, *value + step);
            changed = true;
        }
        EndColumns();
        return changed;
    }

    bool UiContext::ComboBox(std::string_view                  id,
                             std::span<const std::string_view> items,
                             int* selected, Vec2 size)
    {
        if (!selected || items.empty())
            return false;
        *selected =
            std::clamp(*selected, 0, static_cast<int>(items.size()) - 1);
        const float  fs       = mStyle.Var(UiVar::FontSizeSmall);
        const int    original = *selected;
        const UiId   cid      = HashId(id);
        auto&        st       = State(cid);
        const UiRect r        = Place(size);
        mLastRect             = r;
        mLastId               = cid;
        RegisterFocusable(cid, r);
        const bool disabled = IsDisabled();
        const bool hovered  = !disabled && Hit(r);
        mLastHovered        = hovered;
        if (hovered)
        {
            mWantMouse   = true;
            mMouseCursor = UiMouseCursor::Hand;
        }
        bool changed = false;
        if (!disabled &&
            (mActivateId == cid ||
             (hovered && mMouseClicked[static_cast<int>(MouseButton::Left)])))
            st.open = !st.open;
        if (mDraw)
        {
            mDraw->Rect(r, ApplyDisabled(mStyle.Color(UiCol::FrameBg)),
                        mStyle.Var(UiVar::Rounding), 1.f,
                        ApplyDisabled(mStyle.Color(UiCol::Border)));
            if (mStyle.font)
                mDraw->Text({ r.x + 8, CenteredTextY(r, *mStyle.font, fs),
                              r.w - 28, fs },
                            items[static_cast<std::size_t>(*selected)],
                            *mStyle.font, fs,
                            ApplyDisabled(mStyle.Color(UiCol::Text)));
            mDraw->Icon(
                st.open ? UiIcon::ChevronUp : UiIcon::ChevronDown,
                { r.x + r.w - 24, r.y, 20, r.h },
                ApplyDisabled(mStyle.Color(
                    hovered || st.open ? UiCol::CheckMark : UiCol::Text)));
        }
        if (st.open && !disabled)
        {
            ++mOverlayDepth;
            if (mDraw)
                mDraw->BeginOverlay();
            const float itemH   = 28.f;
            const float padding = 4.f;
            const float count   = static_cast<float>(items.size());
            const float listH =
                count * itemH + (count - 1.f) * mStyle.Var(UiVar::ItemSpacing) +
                2.f * padding;
            const UiRect list { r.x, r.y + r.h + 2.f, r.w, listH };
            if (mDraw)
                mDraw->Rect(list, mStyle.Color(UiCol::PanelBg), 4.f, 1.f,
                            mStyle.Color(UiCol::Border));
            PushParent({ list.x + padding, list.y + padding,
                         list.w - 2.f * padding, list.h - 2.f * padding });
            for (std::size_t i = 0; i < items.size(); ++i)
            {
                // Unique per-combo identity, but the row displays the item
                // text (never the internal id).
                const UiId   rowId = HashId(id, static_cast<int>(i) + 1);
                const UiRect row   = Place({ list.w - 8, itemH });
                mLastRect          = row;
                mLastId            = rowId;
                RegisterFocusable(rowId, row);
                const bool rowHovered = !disabled && Hit(row);
                mLastHovered          = rowHovered;
                if (rowHovered)
                    mWantMouse = true;
                const bool rowClicked =
                    !disabled &&
                    (mActivateId == rowId ||
                     (rowHovered &&
                      mMouseClicked[static_cast<int>(MouseButton::Left)]));
                mLastClicked = rowClicked;
                if (rowClicked)
                    TrackClick(rowId, row);
                if (mDraw)
                {
                    if (static_cast<int>(i) == *selected || rowHovered)
                        mDraw->Rect(row, mStyle.Color(UiCol::ListSelected),
                                    mStyle.Var(UiVar::Rounding));
                    if (mStyle.font)
                        mDraw->Text(
                            { row.x + 8, CenteredTextY(row, *mStyle.font, fs),
                              row.w - 8, fs },
                            items[i], *mStyle.font, fs,
                            mStyle.Color(UiCol::Text));
                }
                if (rowClicked)
                {
                    // The popup covers widgets submitted later in the frame.
                    if (rowHovered)
                        mMouseClicked[static_cast<int>(MouseButton::Left)] =
                            false;
                    *selected = static_cast<int>(i);
                    changed   = true;
                    st.open   = false;
                }
            }
            PopParent();
            if (mDraw)
                mDraw->EndOverlay();
            if (mOverlayDepth > 0)
                --mOverlayDepth;
            mWantMouse = true;
            if (mMouseClicked[static_cast<int>(MouseButton::Left)] && !hovered)
                st.open = false;
        }
        Observe(UiWidget::ComboBox, cid, r, id, hovered, *selected != original,
                original, *selected);
        return changed;
    }

    bool UiContext::ColorEdit(std::string_view id, Vec3* rgb)
    {
        if (!rgb)
            return false;
        bool        changed  = false;
        float       c[3]     = { rgb->x, rgb->y, rgb->z };
        const char* names[3] = { "R", "G", "B" };
        for (int i = 0; i < 3; ++i)
        {
            if (SliderFloatImpl(HashId(id, i), names[i], &c[i], 0.f, 1.f,
                                { 200.f, 22.f }))
                changed = true;
        }
        if (changed)
            *rgb = { c[0], c[1], c[2] };
        if (mDraw)
        {
            const UiRect sw { mParents.back().cursorX, mParents.back().cursorY,
                              200.f, 18.f };
            AdvanceCursor({ 200.f, 18.f });
            mDraw->Rect(sw, { rgb->x, rgb->y, rgb->z, 1.f }, 4.f, 1.f,
                        mStyle.Color(UiCol::Border));
        }
        return changed;
    }

    bool UiContext::SearchBox(std::string_view id, std::string& buffer,
                              std::size_t maxLen, Vec2 size)
    {
        const float clearW   = 32.f;
        float       widths[] = { size.x - clearW - 4.f, clearW };
        BeginColumns(id, 2, widths);
        const bool submitted =
            TextInput(id, buffer, maxLen, { widths[0], size.y });
        NextColumn();
        bool cleared = false;
        if (ButtonImpl("x", { clearW, size.y }, UiIcon::Close))
        {
            buffer.clear();
            cleared = true;
        }
        EndColumns();
        return submitted || cleared;
    }

    // --- Group 2: display widgets ---

    void UiContext::Heading(std::string_view text)
    {
        Label(text, mStyle.Var(UiVar::FontSizeTitle));
        Separator();
    }

    void UiContext::Bullet(std::string_view text, float fontSize)
    {
        const float fs =
            fontSize > 0.f ? fontSize : mStyle.Var(UiVar::FontSizeSmall);
        const float w = CurrentParent().w;
        float       h = fs + 4.f;
        if (mStyle.font && !text.empty())
        {
            h = fs * static_cast<float>(std::max<std::size_t>(
                         1, UiDraw::MeasureLines(text, *mStyle.font, fs,
                                                 std::max(0.f, w - 18.f)))) +
                4.f;
        }
        const UiRect r = Place({ w, h });
        mLastRect      = r;
        if (!mDraw || !mStyle.font)
            return;
        mDraw->Rect({ r.x + 6.f, r.y + fs * 0.4f, 5.f, 5.f },
                    mStyle.Color(UiCol::Text), 2.5f);
        mDraw->Text({ r.x + 18.f, r.y, r.w - 18.f, r.h }, text, *mStyle.font,
                    fs, mStyle.Color(UiCol::Text));
    }

    void UiContext::LabelColored(std::string_view text, const Vec4& color,
                                 float fontSize)
    {
        Label(text, fontSize, &color);
    }

    bool UiContext::CollapsingHeader(std::string_view id,
                                     std::string_view label, bool defaultOpen)
    {
        const UiId cid = HashId(id);
        if (mStates.find(cid) == mStates.end())
            mStates[cid].open = defaultOpen;
        auto&        st = State(cid);
        const UiRect r  = Place({ CurrentParent().w, 32.f });
        mLastRect       = r;
        mLastId         = cid;
        RegisterFocusable(cid, r);
        const bool disabled = IsDisabled();
        const bool hovered  = !disabled && Hit(r);
        mLastHovered        = hovered;
        if (hovered)
        {
            mWantMouse   = true;
            mMouseCursor = UiMouseCursor::Hand;
        }
        const bool wasOpen = st.open;
        if (!disabled &&
            (mActivateId == cid ||
             (hovered && mMouseClicked[static_cast<int>(MouseButton::Left)])))
            st.open = !st.open;
        Observe(UiWidget::Header, cid, r, label, hovered, wasOpen != st.open,
                !st.open, st.open);
        if (!Paint(UiWidget::Header, cid, r, label, hovered, st.open) && mDraw)
        {
            mDraw->Rect(r, mStyle.Color(UiCol::HeaderBg),
                        mStyle.Var(UiVar::Rounding));
            if (mFocusId == cid)
                DrawFocusRing(r);
            mDraw->Icon(
                st.open ? UiIcon::ChevronDown : UiIcon::ChevronRight,
                { r.x + 5, r.y, 20, r.h },
                ApplyDisabled(mStyle.Color(
                    hovered || st.open ? UiCol::CheckMark : UiCol::Text)));
            if (mStyle.font)
            {
                mDraw->Text({ r.x + 28, r.y + 4, r.w - 28, r.h }, label,
                            *mStyle.font, mStyle.Var(UiVar::FontSizeSmall),
                            mStyle.Color(UiCol::Text));
            }
        }
        return st.open;
    }

    void UiContext::Spinner(std::string_view id, Vec2 size)
    {
        const UiId   sid = HashId(id);
        const UiRect r   = Place(size);
        mLastRect        = r;
        mLastId          = sid;
        if (!mDraw)
            return;
        const float phase = std::fmod(mTime * 1.5f, 1.f);
        mDraw->Rect(r, mStyle.Color(UiCol::FrameBg), std::min(r.w, r.h) * 0.5f);
        mDraw->CooldownRadial(r, 1.f - phase, mStyle.Color(UiCol::SliderGrab),
                              12.f);
    }

    void UiContext::ShowToast(std::string text, float duration)
    {
        mToasts.push_back({ std::move(text), duration, duration });
    }

    void UiContext::DrawToasts()
    {
        if (!mDraw || mToasts.empty())
            return;
        float y = 80.f;
        for (auto it = mToasts.begin(); it != mToasts.end();)
        {
            it->remaining -= mDt;
            if (it->remaining <= 0.f)
            {
                it = mToasts.erase(it);
                continue;
            }
            const float w    = 440.f;
            const float h    = 44.f;
            const float x    = (mLogicalSize.x - w) * 0.5f;
            const float fade = std::clamp(it->remaining / 0.5f, 0.f, 1.f);
            auto        bg   = mStyle.Color(UiCol::ToastBg);
            bg.w *= fade;
            auto fg = mStyle.Color(UiCol::Text);
            fg.w *= fade;
            mDraw->BeginOverlay();
            mDraw->Rect({ x, y, w, h }, bg, mStyle.Var(UiVar::Rounding), 1.f,
                        mStyle.Color(UiCol::Border));
            if (mStyle.font)
                mDraw->Text({ x + 12, y + 10, w - 24, h - 12 }, it->text,
                            *mStyle.font, mStyle.Var(UiVar::FontSizeSmall), fg);
            mDraw->EndOverlay();
            y += h + 8.f;
            ++it;
        }
    }

    // --- Group 3: layout containers ---

    bool UiContext::BeginRow(std::string_view       id,
                             std::span<const float> weights, float gap,
                             float height)
    {
        const int count = static_cast<int>(weights.size());
        if (count <= 0 || count > 8)
            return false;
        const float totalW = CurrentParent().w;
        const float gaps   = gap * static_cast<float>(count - 1);
        float       sum    = 0.f;
        for (float w : weights)
            sum += std::max(w, 0.001f);
        float widths[8] = {};
        for (int i = 0; i < count; ++i)
            widths[i] = (std::max(weights[i], 0.001f) / sum) * (totalW - gaps);
        (void) height;
        (void) id;
        return BeginColumns(id, count, widths);
    }

    void UiContext::NextCell()
    {
        NextColumn();
    }

    void UiContext::EndRow()
    {
        EndColumns();
    }

    bool UiContext::BeginMargin(std::string_view id, float pad)
    {
        (void) id;
        const UiRect p = CurrentParent();
        PushParent({ p.x + pad, p.y + pad, std::max(0.f, p.w - pad * 2.f),
                     std::max(0.f, p.h - pad * 2.f) });
        return true;
    }

    void UiContext::EndMargin()
    {
        PopParent();
    }

    bool UiContext::BeginCenter(std::string_view id, Vec2 size)
    {
        (void) id;
        const UiRect p = CurrentParent();
        const float  x = p.x + (p.w - size.x) * 0.5f;
        const float  y = p.y + (p.h - size.y) * 0.5f;
        PushParent({ x, y, size.x, size.y });
        return true;
    }

    void UiContext::EndCenter()
    {
        PopParent();
    }

    bool UiContext::BeginVStack(std::string_view id, float gap)
    {
        (void) id;
        mVStackGapBackup               = mStyle.Var(UiVar::ItemSpacing);
        mStyle.Var(UiVar::ItemSpacing) = gap;
        mInVStack                      = true;
        return true;
    }

    void UiContext::EndVStack()
    {
        mStyle.Var(UiVar::ItemSpacing) = mVStackGapBackup;
        mInVStack                      = false;
    }

    // --- Group 4: windows / navigation ---

    UiContext::WidgetState* UiContext::FindState(UiId id)
    {
        auto it = mStates.find(id);
        return it != mStates.end() ? &it->second : nullptr;
    }

    const UiContext::WidgetState* UiContext::FindState(UiId id) const
    {
        auto it = mStates.find(id);
        return it != mStates.end() ? &it->second : nullptr;
    }

    namespace
    {
        constexpr float kWinTitleH = 30.f;
        constexpr float kWinGrip   = 18.f;
    } // namespace

    bool UiContext::BeginWindow(std::string_view id, std::string_view title,
                                Vec2 size, const UiWindowOpts& opts)
    {
        const UiId wid = HashId(id);
        auto&      st  = State(wid);
        if (!st.winInit)
        {
            st.winPos  = opts.defaultPos;
            st.winSize = { size.x > 0.f ? size.x : opts.defaultSize.x,
                           size.y > 0.f ? size.y : opts.defaultSize.y };
            st.open    = true;
            st.winInit = true;
        }
        auto report = [&](bool hover) {
            Observe(UiWidget::Window, wid,
                    { st.winPos.x, st.winPos.y, st.winSize.x, kWinTitleH },
                    title, hover, st.announced != st.open, st.announced,
                    st.open);
            st.announced = st.open;
        };
        if (!st.open)
        {
            report(false);
            mWindows.push_back({ wid, false });
            return false;
        }

        const int btn = static_cast<int>(MouseButton::Left);
        UiRect    win { st.winPos.x, st.winPos.y, st.winSize.x, st.winSize.y };
        UiRect    bar { win.x, win.y, win.w, kWinTitleH };
        UiRect    grip { win.x + win.w - kWinGrip, win.y + win.h - kWinGrip,
                         kWinGrip, kWinGrip };

        // Close / collapse buttons (right side of title bar).
        const float bb = 22.f;
        UiRect      closeR, collR;
        auto        placeControls = [&] {
            closeR = { bar.x + bar.w - bb - 4.f, bar.y + 4.f, bb, bb };
            collR  = closeR;
            if (opts.closable)
                collR.x -= bb + 4.f;
        };
        placeControls();

        const bool barHover  = opts.draggable && !IsDisabled() && Hit(bar);
        const bool gripHover = opts.resizable && !IsDisabled() && Hit(grip);
        const bool winHover  = !IsDisabled() && Hit(win);
        if (winHover || barHover || gripHover)
            mWantMouse = true;

        const bool onBtn =
            (opts.closable && Hit(closeR)) || (opts.collapsible && Hit(collR));
        if (!onBtn && barHover && mMouseClicked[btn] && mWinActiveId == 0)
        {
            mWinActiveId   = wid;
            st.winDragging = true;
            st.grabOffset  = { mMouseLogicalX - st.winPos.x,
                               mMouseLogicalY - st.winPos.y };
        }
        if (!onBtn && gripHover && mMouseClicked[btn] && mWinActiveId == 0)
        {
            mWinActiveId   = wid;
            st.winResizing = true;
            st.grabOffset  = { mMouseLogicalX - st.winPos.x - st.winSize.x,
                               mMouseLogicalY - st.winPos.y - st.winSize.y };
        }
        if (mWinActiveId == wid)
        {
            mWantMouse = true;
            mMouseCursor =
                st.winResizing ? UiMouseCursor::HSize : UiMouseCursor::Move;
            if (mMouseDown[btn])
            {
                if (st.winDragging)
                {
                    st.winPos   = { mMouseLogicalX - st.grabOffset.x,
                                    mMouseLogicalY - st.grabOffset.y };
                    st.winPos.x = std::clamp(
                        st.winPos.x, 0.f, std::max(0.f, mLogicalSize.x - 60.f));
                    st.winPos.y = std::clamp(
                        st.winPos.y, 0.f, std::max(0.f, mLogicalSize.y - 20.f));
                }
                else if (st.winResizing)
                {
                    st.winSize = {
                        mMouseLogicalX - st.grabOffset.x - st.winPos.x,
                        mMouseLogicalY - st.grabOffset.y - st.winPos.y
                    };
                    st.winSize.x =
                        std::clamp(st.winSize.x, 160.f, mLogicalSize.x);
                    st.winSize.y = std::clamp(
                        st.winSize.y, kWinTitleH + 40.f, mLogicalSize.y);
                }
            }
            else
            {
                st.winDragging = false;
                st.winResizing = false;
                mWinActiveId   = 0;
            }
            win  = { st.winPos.x, st.winPos.y, st.winSize.x, st.winSize.y };
            bar  = { win.x, win.y, win.w, kWinTitleH };
            grip = { win.x + win.w - kWinGrip, win.y + win.h - kWinGrip,
                     kWinGrip, kWinGrip };
            placeControls();
        }
        else if (gripHover)
        {
            mMouseCursor = UiMouseCursor::HSize;
        }

        if (opts.closable && !IsDisabled() && Hit(closeR) && mMouseClicked[btn])
        {
            st.open = false;
            report(false);
            mWindows.push_back({ wid, false });
            return false;
        }
        if (opts.collapsible && !IsDisabled() && Hit(collR) &&
            mMouseClicked[btn])
            st.collapsed = !st.collapsed;

        mLastRect = win;
        mLastId   = wid;
        RegisterFocusable(wid, bar);
        report(Hit(bar));

        if (mDraw)
        {
            const float drawH = st.collapsed ? kWinTitleH : win.h;
            mDraw->Rect({ win.x, win.y, win.w, drawH },
                        ApplyDisabled(mStyle.Color(UiCol::PanelBg)),
                        mStyle.Var(UiVar::Rounding),
                        mStyle.Var(UiVar::BorderWidth),
                        mStyle.Color(UiCol::Border));
            mDraw->Rect(bar, ApplyDisabled(mStyle.Color(UiCol::HeaderBg)),
                        mStyle.Var(UiVar::Rounding));
            if (mStyle.font)
            {
                mDraw->Text(
                    { bar.x + 10.f, bar.y + 5.f,
                      bar.w - (opts.closable ? 70.f : 40.f), kWinTitleH - 6.f },
                    title, *mStyle.font, mStyle.Var(UiVar::FontSizeSmall),
                    ApplyDisabled(mStyle.Color(UiCol::Text)));
            }
            auto control = [&](UiIcon icon, const UiRect& rect) {
                const bool hover = !IsDisabled() && Hit(rect);
                if (hover)
                    mDraw->Rect(rect, mStyle.Color(UiCol::ButtonHovered), 5);
                mDraw->Icon(icon, rect,
                            ApplyDisabled(mStyle.Color(UiCol::Text)));
            };
            if (opts.collapsible)
                control(st.collapsed ? UiIcon::ChevronDown : UiIcon::ChevronUp,
                        collR);
            if (opts.closable)
                control(UiIcon::Close, closeR);
            if (!st.collapsed && opts.resizable)
                mDraw->Icon(UiIcon::Resize, grip,
                            ApplyDisabled(mStyle.Color(
                                gripHover ? UiCol::CheckMark : UiCol::Border)));
        }

        if (st.collapsed)
        {
            mWindows.push_back({ wid, false });
            return false;
        }
        const float  pad = mStyle.Var(UiVar::WindowPadding);
        const UiRect content { win.x + pad, win.y + kWinTitleH + pad,
                               win.w - pad * 2.f,
                               win.h - kWinTitleH - pad * 2.f };
        PushParent(content);
        if (mDraw)
            mDraw->PushClipReset(content);
        mWindows.push_back({ wid, true });
        return true;
    }

    void UiContext::EndWindow()
    {
        if (mWindows.empty())
            return;
        const auto f = mWindows.back();
        mWindows.pop_back();
        if (f.content)
        {
            PopParent();
            if (mDraw)
                mDraw->PopClip();
        }
    }

    UiRect UiContext::WindowRect(std::string_view id) const
    {
        const UiId sid = Fnv1a(id);
        const auto it  = mStates.find(sid);
        if (it == mStates.end() || !it->second.winInit)
            return {};
        return { it->second.winPos.x, it->second.winPos.y, it->second.winSize.x,
                 it->second.winSize.y };
    }

    bool UiContext::IsWindowOpen(std::string_view id) const
    {
        const auto* st = FindState(Fnv1a(id));
        return st != nullptr && st->open;
    }

    void UiContext::SetWindowOpen(std::string_view id, bool open)
    {
        State(HashId(id)).open = open;
    }

    bool UiContext::BeginSwitcher(std::string_view id, Vec2 size)
    {
        (void) id;
        const UiRect r = Place(size);
        mLastRect      = r;
        PushParent({ r.x, r.y, r.w, r.h });
        if (mDraw)
            mDraw->PushClip(r);
        return true;
    }

    void UiContext::EndSwitcher()
    {
        PopParent();
        if (mDraw)
            mDraw->PopClip();
    }

    bool UiContext::BeginWizard(std::string_view                  id,
                                std::span<const std::string_view> steps,
                                int current, Vec2 size)
    {
        const UiRect r = Place(size);
        mLastRect      = r;
        if (mDraw)
        {
            mDraw->Rect(r, ApplyDisabled(mStyle.Color(UiCol::PanelBg)),
                        mStyle.Var(UiVar::Rounding),
                        mStyle.Var(UiVar::BorderWidth),
                        mStyle.Color(UiCol::Border));
        }
        // Step header: numbered dots + labels.
        const float headerH = 40.f;
        if (mDraw && mStyle.font && !steps.empty())
        {
            float x = r.x + 12.f;
            for (std::size_t i = 0; i < steps.size(); ++i)
            {
                const bool done = static_cast<int>(i) < current;
                const bool here = static_cast<int>(i) == current;
                const auto dot  = here   ? mStyle.Color(UiCol::SliderGrab)
                                  : done ? mStyle.Color(UiCol::CheckMark)
                                         : mStyle.Color(UiCol::FrameBg);
                mDraw->Rect({ x, r.y + 9.f, 22.f, 22.f }, dot, 11.f, 1.f,
                            mStyle.Color(UiCol::Border));
                mDraw->Text({ x + 6.f, r.y + 11.f, 14.f, 18.f },
                            std::to_string(i + 1), *mStyle.font, 14.f,
                            mStyle.Color(UiCol::Text));
                mDraw->Text(
                    { x + 28.f, r.y + 11.f, 110.f, 20.f }, steps[i],
                    *mStyle.font, mStyle.Var(UiVar::FontSizeSmall),
                    ApplyDisabled(here ? mStyle.Color(UiCol::Text)
                                       : mStyle.Color(UiCol::TextDisabled)));
                x += 150.f;
                if (x > r.x + r.w - 20.f)
                    break;
            }
        }
        const UiRect body {
            r.x + mStyle.Var(UiVar::WindowPadding), r.y + headerH,
            r.w - mStyle.Var(UiVar::WindowPadding) * 2.f, r.h - headerH
        };
        PushParent(body);
        if (mDraw)
            mDraw->PushClip(body);
        (void) id;
        return true;
    }

    void UiContext::EndWizard()
    {
        PopParent();
        if (mDraw)
            mDraw->PopClip();
    }

    int UiContext::WizardNav(std::string_view id, int current, int stepCount,
                             Vec2 size)
    {
        if (size.x <= 0.f)
            size.x = CurrentParent().w;
        const UiRect r      = Place(size);
        mLastRect           = r;
        const bool last     = current >= stepCount - 1 || stepCount <= 1;
        float      widths[] = { 120.f, 120.f };
        BeginColumns(id, 2, widths);
        int nav = 0;
        BeginDisabled(current <= 0);
        if (Button("Back", { 120.f, 32.f }))
            nav = -1;
        EndDisabled();
        NextColumn();
        if (Button(last ? "Finish" : "Next", { 120.f, 32.f }))
            nav = 1;
        EndColumns();
        (void) r;
        return nav;
    }

    bool UiContext::BeginDrawer(std::string_view id, UiAnchor side, float width)
    {
        const UiId did = HashId(id);
        auto&      st  = State(did);
        if (!st.winInit)
        {
            st.open    = true;
            st.winInit = true;
        }
        if (!st.open)
            return false;
        const bool left = side == UiAnchor::Left;
        if (side != UiAnchor::Left && side != UiAnchor::Right)
            return false;
        const float  strip = 32.f;
        const float  w     = st.collapsed ? strip : width;
        const float  x = left ? mSafeArea.x : mLogicalSize.x - mSafeArea.w - w;
        const UiRect r { x, mSafeArea.y, w,
                         mLogicalSize.y - mSafeArea.y - mSafeArea.h };
        mLastRect = r;
        mLastId   = did;
        if (Hit(r))
            mWantMouse = true;
        if (mDraw)
        {
            mDraw->Rect(r, ApplyDisabled(mStyle.Color(UiCol::PanelBg)), 0.f,
                        mStyle.Var(UiVar::BorderWidth),
                        mStyle.Color(UiCol::Border));
        }
        // Collapse toggle at top outer edge.
        const UiRect tog { left ? r.x + r.w - strip : r.x, r.y + 8.f, 24.f,
                           24.f };
        if (!IsDisabled() && Hit(tog) &&
            mMouseClicked[static_cast<int>(MouseButton::Left)])
            st.collapsed = !st.collapsed;
        if (mDraw)
            mDraw->Icon(left == st.collapsed ? UiIcon::ChevronRight
                                             : UiIcon::ChevronLeft,
                        tog, ApplyDisabled(mStyle.Color(UiCol::Text)));
        if (st.collapsed)
            return false;
        const float pad = mStyle.Var(UiVar::WindowPadding);
        PushParent({ r.x + pad, r.y + pad + 28.f, r.w - pad * 2.f,
                     r.h - pad * 2.f - 28.f });
        if (mDraw)
            mDraw->PushClipReset(r);
        mWindows.push_back({ did, true });
        return true;
    }

    void UiContext::EndDrawer()
    {
        if (mWindows.empty())
            return;
        const auto f = mWindows.back();
        mWindows.pop_back();
        if (f.content)
        {
            PopParent();
            if (mDraw)
                mDraw->PopClip();
        }
    }

    bool UiContext::IsDrawerOpen(std::string_view id) const
    {
        const auto* st = FindState(Fnv1a(id));
        return st != nullptr && !st->collapsed;
    }

    void UiContext::OpenDrawer(std::string_view id, bool open)
    {
        auto& st     = State(HashId(id));
        st.open      = true;
        st.winInit   = true;
        st.collapsed = !open;
    }

    bool UiContext::Paginate(std::string_view id, int itemCount, int pageSize,
                             int* page)
    {
        if (!page || pageSize <= 0)
            return false;
        const int pages = std::max(1, (itemCount + pageSize - 1) / pageSize);
        *page           = std::clamp(*page, 0, pages - 1);
        const UiRect r  = Place({ 220.f, 32.f });
        mLastRect       = r;
        const UiRect prev { r.x, r.y, 40.f, 32.f };
        const UiRect next { r.x + r.w - 40.f, r.y, 40.f, 32.f };
        const int    before = *page;
        // Steal-free mini buttons (do not disturb grid parents).
        const int  btn  = static_cast<int>(MouseButton::Left);
        const bool dis  = IsDisabled();
        auto       mini = [&](const UiRect& b, UiIcon icon, bool enabled) {
            const bool hov = enabled && !dis && Hit(b);
            if (hov)
                mWantMouse = true;
            const bool clicked = hov && mMouseClicked[btn];
            if (mDraw)
            {
                mDraw->Rect(b,
                            ApplyDisabled(
                                enabled ? mStyle.Color(UiCol::Button)
                                        : mStyle.Color(UiCol::ButtonDisabled)),
                            4.f, 1.f, mStyle.Color(UiCol::Border));
                mDraw->Icon(
                    icon, { b.x + 10, b.y, 20, b.h },
                    ApplyDisabled(mStyle.Color(!enabled ? UiCol::TextDisabled
                                               : hov    ? UiCol::CheckMark
                                                        : UiCol::Text)));
            }
            return clicked;
        };
        if (mini(prev, UiIcon::ChevronLeft, *page > 0))
            *page = *page - 1;
        if (mini(next, UiIcon::ChevronRight, *page < pages - 1))
            *page = *page + 1;
        if (mDraw && mStyle.font)
        {
            const std::string t =
                std::to_string(*page + 1) + "/" + std::to_string(pages);
            mDraw->Text({ r.x + 44.f, r.y + 6.f, r.w - 88.f, 22.f }, t,
                        *mStyle.font, mStyle.Var(UiVar::FontSizeSmall),
                        mStyle.Color(UiCol::Text));
        }
        (void) id;
        return *page != before;
    }

    void UiContext::PageRange(int itemCount, int pageSize, int page, int* first,
                              int* count)
    {
        if (pageSize <= 0)
        {
            if (first)
                *first = 0;
            if (count)
                *count = 0;
            return;
        }
        const int pages = std::max(1, (itemCount + pageSize - 1) / pageSize);
        const int p     = std::clamp(page, 0, pages - 1);
        if (first)
            *first = p * pageSize;
        if (count)
            *count = std::min(pageSize, std::max(0, itemCount - p * pageSize));
    }

    void UiContext::OpenFileDialog(std::string_view id, std::string directory)
    {
        auto& st     = State(HashId(id));
        st.open      = true;
        st.dialogDir = std::move(directory);
        st.dialogSel.clear();
    }

    bool UiContext::FileDialog(std::string_view id, std::string_view title,
                               const UiFileDialogOpts& opts,
                               std::string* outPath, Vec2 size)
    {
        const UiId fid = HashId(id);
        auto&      st  = State(fid);
        if (!st.open)
            return false;
        if (st.dialogDir.empty())
            st.dialogDir = opts.directory;

        if (mDraw)
        {
            // Fullscreen root: the dim must not inherit any outer clip.
            mDraw->PushClipReset({ 0.f, 0.f, mLogicalSize.x, mLogicalSize.y });
            mDraw->Rect({ 0, 0, mLogicalSize.x, mLogicalSize.y },
                        mStyle.Color(UiCol::ModalDim));
        }
        const UiRect m { (mLogicalSize.x - size.x) * 0.5f,
                         (mLogicalSize.y - size.y) * 0.5f, size.x, size.y };
        if (mDraw)
            mDraw->Rect(
                m, mStyle.Color(UiCol::PanelBg), mStyle.Var(UiVar::Rounding),
                mStyle.Var(UiVar::BorderWidth), mStyle.Color(UiCol::Border));
        const float pad = mStyle.Var(UiVar::WindowPadding);
        PushParent({ m.x + pad, m.y + pad, m.w - pad * 2.f, m.h - pad * 2.f });
        ++mModalLayer;
        mWantMouse = mWantKeyboard = mWantGamepad = true;
        if (mCloseTopModal)
        {
            mCloseTopModal = false;
            st.open        = false;
        }

        Label(title, mStyle.Var(UiVar::FontSizeTitle));
        Label(st.dialogDir, mStyle.Var(UiVar::FontSizeSmall));

        // Collect entries (dirs first, then extension-filtered files).
        struct Entry
        {
            std::string name;
            bool        dir = false;
        };
        std::vector<Entry> entries;
        std::error_code    ec;
        if (opts.allowParent)
            entries.push_back({ "..", true });
        namespace fs = std::filesystem;
        fs::directory_iterator it(st.dialogDir, ec), end;
        if (!ec)
        {
            std::vector<Entry> dirs, files;
            for (; it != end; it.increment(ec))
            {
                if (ec)
                    break;
                const auto&       p    = it->path();
                const std::string name = p.filename().string();
                if (name.empty())
                    continue;
                std::error_code dc;
                if (it->is_directory(dc))
                    dirs.push_back({ name, true });
                else if (it->is_regular_file(dc))
                {
                    if (!opts.extensions.empty())
                    {
                        const std::string ext   = p.extension().string();
                        bool              match = false;
                        for (const auto& e : opts.extensions)
                        {
                            if (e == ext)
                            {
                                match = true;
                                break;
                            }
                        }
                        if (!match)
                            continue;
                    }
                    files.push_back({ name, false });
                }
            }
            auto byName = [](const Entry& a, const Entry& b) {
                return a.name < b.name;
            };
            std::sort(dirs.begin(), dirs.end(), byName);
            std::sort(files.begin(), files.end(), byName);
            entries.insert(entries.end(), dirs.begin(), dirs.end());
            entries.insert(entries.end(), files.begin(), files.end());
        }

        const float rowH = 28.f;
        BeginScrollView(std::string(id) + "##files",
                        { CurrentParent().w, 220.f },
                        static_cast<float>(entries.size()) * rowH);
        for (std::size_t i = 0; i < entries.size(); ++i)
        {
            const std::string rowId =
                std::string(id) + "##f" + std::to_string(i);
            const UiId   rid = HashId(rowId);
            const UiRect rr  = Place({ CurrentParent().w, rowH });
            mLastRect        = rr;
            mLastId          = rid;
            RegisterFocusable(rid, rr);
            const bool hov = !IsDisabled() && Hit(rr);
            if (hov)
                mWantMouse = true;
            const bool clicked =
                hov && mMouseClicked[static_cast<int>(MouseButton::Left)];
            mLastHovered = hov;
            mLastClicked = clicked;
            if (clicked)
            {
                TrackClick(rid, rr);
                st.dialogSel = entries[i].name;
                if (entries[i].dir)
                {
                    fs::path np = fs::path(st.dialogDir) / entries[i].name;
                    std::error_code nc;
                    st.dialogDir = fs::weakly_canonical(np, nc).string();
                    st.dialogSel.clear();
                    if (nc)
                        st.dialogDir = np.string();
                }
            }
            const bool sel = st.dialogSel == entries[i].name;
            if (!entries[i].dir && sel && IsItemDoubleClicked())
            {
                fs::path full = fs::path(st.dialogDir) / st.dialogSel;
                if (outPath)
                    *outPath = full.string();
                st.open = false;
                if (mModalLayer > 0)
                    --mModalLayer;
                PopParent();
                if (mDraw)
                    mDraw->PopClip();
                return true;
            }
            if (mDraw)
            {
                if (sel || hov)
                    mDraw->Rect(rr, mStyle.Color(UiCol::ListSelected),
                                mStyle.Var(UiVar::Rounding));
                if (mStyle.font)
                {
                    const std::string glyph = entries[i].dir ? "[D] " : "";
                    mDraw->Text({ rr.x + 8, rr.y + 4, rr.w - 8, rr.h },
                                glyph + entries[i].name, *mStyle.font,
                                mStyle.Var(UiVar::FontSizeSmall),
                                mStyle.Color(UiCol::Text));
                }
            }
        }
        EndScrollView();

        bool  confirmed = false;
        float bwidths[] = { 120.f, 120.f };
        BeginColumns(std::string(id) + "##btns", 2, bwidths);
        if (Button("Cancel", { 120.f, 32.f }))
            st.open = false;
        NextColumn();
        BeginDisabled(st.dialogSel.empty());
        if (Button("Select", { 120.f, 32.f }) && !st.dialogSel.empty())
        {
            fs::path        full = fs::path(st.dialogDir) / st.dialogSel;
            std::error_code fc;
            if (fs::is_directory(full, fc))
            {
                std::error_code nc;
                st.dialogDir = fs::weakly_canonical(full, nc).string();
                st.dialogSel.clear();
                if (nc)
                    st.dialogDir = full.string();
            }
            else
            {
                if (outPath)
                    *outPath = full.string();
                st.open   = false;
                confirmed = true;
            }
        }
        EndDisabled();
        EndColumns();

        if (mModalLayer > 0)
            --mModalLayer;
        PopParent();
        if (mDraw)
            mDraw->PopClip();
        return confirmed;
    }

} // namespace FREYA_NAMESPACE
