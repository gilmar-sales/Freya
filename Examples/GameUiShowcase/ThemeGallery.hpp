#pragma once

#include "Freya/Math/Math.hpp"
#include <Freya/Freya.hpp>

#include <array>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>

namespace
{
    class ThemeGallery
    {
        using Rect   = fra::UiRect;
        using Draw   = fra::UiDraw;
        using Color  = fra::Vec4;
        using Col    = fra::UiCol;
        using Point  = fra::Vec2;
        using Widget = fra::UiWidget;

        enum Theme
        {
            Royal,
            Gothic,
            Arcane,
            Cybernetic,
            Retro,
            Count
        };
        static constexpr std::array     names { "Royal", "Gothic", "Arcane",
                                                "Cybernetic", "Retro" };
        int                             current      = Royal;
        int                             requested    = Royal;
        bool                            initialFocus = true;
        fra::FontAtlas                  serif;
        std::filesystem::file_time_type modified {};
        float                           poll = 0;

        static void text(Draw& d, const fra::FontAtlas& font, Point center,
                         std::string_view label, float size, Color color)
        {
            float width = 0;
            for (unsigned char c : label)
                if (auto g = font.Find(c))
                    width += g->advance * size;
            d.Text(
                { center.x - width / 2, center.y - size * .68f, width, size },
                label, font, size, color);
        }

        static void diamond(Draw& d, Point p, float w, float h, Color c,
                            float stroke = 2)
        {
            Point x { w, 0 }, y { 0, h };
            for (float s : { -1.f, 1.f })
            {
                d.Line(p + x * s, p + y, stroke, c);
                d.Line(p + x * s, p - y, stroke, c);
            }
        }

        void ornament(Draw& d, Point p, Color accent, float size) const
        {
            if (current == Retro)
            {
                for (int i = -2; i <= 2; ++i)
                {
                    float k = size * .4f;
                    float w = (2 - std::abs(i)) * k;
                    d.Rect(
                        { p.x - w - k / 2, p.y + i * k - k / 2, 2 * w + k, k },
                        accent);
                }
                return;
            }
            if (current == Cybernetic)
            {
                for (int i = -1; i <= 1; ++i)
                    d.Line(
                        p + Point { i * size * .65f - size * .3f, size * .7f },
                        p + Point { i * size * .65f + size * .3f, -size * .7f },
                        3, accent);
                return;
            }
            diamond(d, p, size * .6f, size, accent);
            diamond(d, p, size * .19f, size * .38f, accent);
            if (current == Gothic)
                diamond(d, p, size * 1.4f, size * .45f, accent);
            if (current == Arcane)
                d.Rect({ p.x - size, p.y - size, 2 * size, 2 * size }, Color(0),
                       size, 1, accent);
        }

        bool paint(const fra::UiPaintContext& c) const
        {
            auto&       d      = c.draw;
            auto        r      = c.rect;
            auto        p      = r.Center();
            auto&       s      = c.style;
            const auto  gold   = s.Color(Col::FocusRing);
            auto        ink    = s.Color(Col::Text);
            auto        line   = s.Color(Col::Border);
            const auto  dark   = s.Color(Col::FrameBg);
            auto        active = s.Color(Col::ListSelected);
            const float radius = s.Var(fra::UiVar::Rounding);
            const bool  hot    = c.focused || c.hovered;
            if (c.widget == Widget::Panel &&
                (c.label == "inventory" || c.label == "ability_bar" ||
                 c.label == "vitals" || c.label == "shortcuts"))
            {
                d.Shadow(r, radius, 32, { 0, 0, 0, .65f }, { 0, 8 });
                d.Fill(r, { s.Color(Col::PanelBg), dark,
                            fra::UiGradient::Vertical, radius });
                d.Rect(r, Color(0), radius, 2, line);
                if (c.label == "inventory")
                {
                    d.Rect(r.Expand(-9), Color(0), radius, 1, line);
                    for (float a : { -1.f, 1.f })
                        for (float b : { -1.f, 1.f })
                        {
                            Point corner =
                                p + Point { a * r.w / 2, b * r.h / 2 };
                            d.Line(corner, corner - Point { a * 92, 0 }, 3,
                                   gold);
                            d.Line(corner, corner - Point { 0, b * 92 }, 3,
                                   gold);
                            ornament(d, corner, gold, 16);
                        }
                }
                return true;
            }
            if (c.widget == Widget::AbilitySlot || c.widget == Widget::ItemSlot)
            {
                const auto& slot    = c.slot;
                const bool  ability = c.widget == Widget::AbilitySlot;
                const bool  lit     = hot || c.selected;
                const float curve   = std::min(radius, r.w * .25f);
                if (lit)
                    d.Shadow(r, curve, 9, Color(gold.x, gold.y, gold.z, .4f));
                d.Rect(r, lit ? active : dark, curve, lit ? 3 : 1,
                       lit ? gold : line);
                if (slot.icon.texture.IsValid())
                {
                    fra::UiMaterial material {};
                    material.rounding = std::max(0.f, curve - 4);
                    material.accent   = gold;
                    if (slot.dragging)
                        material.tint.w = .35f;
                    if (motion && lit && !slot.dragging && c.progress == 0)
                    {
                        material.effect =
                            current == Cybernetic ? fra::UiEffect::Scanlines
                                                  : fra::UiEffect::Shimmer;
                        material.phase    = std::fmod(c.time * .6f, 1.f);
                        material.strength = .5f;
                    }
                    const fra::UiLayer layers[] = {
                        { .sprite   = slot.icon,
                          .material = material,
                          .inset    = Color(5) },
                        { .material = { .rounding = curve,
                                        .tint = Color(gold.x, gold.y, gold.z,
                                                      .1f) },
                          .inset    = Color(5),
                          .visible  = hot }
                    };
                    d.Layers(r, layers);
                }
                else
                    ornament(d, p, line, 9);
                if (ability && c.progress > .001f)
                    d.CooldownRadial(r.Expand(-4), c.progress,
                                     { 0, 0, 0, .78f }, curve);
                if (!s.font)
                    return true;
                if (ability && !slot.hotkey.empty())
                {
                    Rect key { r.x + 3, r.y + r.h - 29, 27, 26 };
                    d.Rect(key, dark, 4, 1, line);
                    text(d, *s.font, key.Center(), slot.hotkey, 21, ink);
                }
                if (slot.stackCount > 1)
                {
                    auto  n = std::to_string(slot.stackCount);
                    float w = 14 + 13 * n.size();
                    Rect  tag { r.x + r.w - w - 3, r.y + r.h - 31, w, 28 };
                    d.Rect(tag, dark, 5, 1, line);
                    text(d, *s.font, tag.Center(), n, 22, gold);
                }
                return true;
            }
            if (c.widget == Widget::Progress)
            {
                d.Rect(r, dark, radius);
                r.w *= c.progress;
                auto fill = s.Color(Col::ProgressFill);
                d.Fill(r, { fill * .75f, fill, fra::UiGradient::Horizontal,
                            radius });
                return true;
            }
            if (!s.font)
                return false;
            if (c.variant == "timeline")
            {
                d.Rect(r, dark, 6, 1, hot ? gold : line);
                const float width = c.progress * r.w;
                d.Fill({ r.x, r.y, width, r.h },
                       { active, gold, fra::UiGradient::Horizontal, 6 });
                d.Rect({ r.x + width - 6, r.y - 4, 12, r.h + 8 }, ink, 4);
                return true;
            }
            if (c.variant == "radial")
            {
                d.Rect(r, c.selected || hot ? active : dark, radius,
                       hot ? 3 : 1, hot ? gold : line);
                text(d, *s.font, p, c.label, 24, ink);
                return true;
            }
            if (c.variant == "theme")
            {
                if (c.selected)
                {
                    d.Fill(r,
                           { dark, active, fra::UiGradient::Vertical, radius });
                    d.Rect({ r.x, r.y + r.h - 3, r.w, 3 }, gold);
                }
                if (hot)
                    d.Rect(r, Color(0), radius, c.focused ? 2 : 1,
                           c.focused ? ink : line);
                text(d, *s.font, p, c.label, 25, c.selected ? gold : ink);
                return true;
            }
            if (c.widget == Widget::Button && !s.buttonSlice.IsValid())
            {
                auto bg = fra::Mix(s.Color(Col::Button),
                                   s.Color(Col::ButtonHovered), c.transition);
                if (c.pressed)
                    bg = s.Color(Col::ButtonActive);
                if (c.disabled)
                {
                    bg  = s.Color(Col::ButtonDisabled);
                    ink = s.Color(Col::TextDisabled);
                }
                d.Rect(r, bg, radius, hot ? 2 : 1, hot ? gold : line);
                text(d, *s.font, p, c.label, s.Var(fra::UiVar::FontSizeSmall),
                     ink);
                return true;
            }
            if (c.variant != "setting")
                return false;
            if (c.focused && motion)
                r = r.Expand(3 * c.transition);
            if (current == Gothic || current == Retro)
                d.Rect(r, c.focused ? active : dark, 0, hot ? 2 : 0, gold);
            else
            {
                d.Fill(r, { fra::Mix(dark, active,
                                     c.focused ? 1.f : .25f * c.transition),
                            dark, fra::UiGradient::Horizontal, radius });
                d.Rect(r, Color(0), radius, hot ? 2 : 1, hot ? gold : line);
            }
            if (c.focused)
            {
                const float dx = motion ? 3 * std::sin(4 * c.time) : 0.f;
                ornament(d, { r.x - 25 + dx, p.y }, gold, 14);
                if (current == Gothic)
                    ornament(d, { r.x + r.w + 25 - dx, p.y }, gold, 14);
            }
            const auto& font =
                current == Gothic && serif.Valid() ? serif : *s.font;
            d.Text({ r.x + 32, p.y - 19, r.w - 160, 32 }, c.label, font, 28,
                   hot ? gold : ink);
            Point knob { r.x + r.w - 66, p.y };
            if (current == Gothic || current == Retro)
            {
                d.Rect({ knob.x - 15, knob.y - 15, 30, 30 }, dark, 0, 2, gold);
                if (c.selected)
                    ornament(d, knob, gold, 10);
            }
            else
            {
                float round = current == Cybernetic ? 0 : 16;
                d.Rect({ knob.x - 34, p.y - 16, 68, 32 },
                       c.selected ? active : dark, round, 2,
                       c.selected ? gold : line);
                knob.x += c.selected ? 18 : -18;
                d.Rect({ knob.x - 11, p.y - 11, 22, 22 },
                       c.selected ? gold : ink, round);
            }
            return true;
        }

        void backdrop(Draw& d, Point screen, float time, Color panel,
                      Color gold, Color line) const
        {
            Point      center = screen * .5f;
            const auto x = center.x, y = center.y;
            if (current == Cybernetic)
            {
                auto grid = gold;
                grid.w    = .09f;
                for (float i = 0; i < screen.x; i += 64)
                    d.Line({ i, 0 }, { i, screen.y }, 1, grid);
                for (float i = 0; i < screen.y; i += 64)
                    d.Line({ 0, i }, { screen.x, i }, 1, grid);
                for (float sign : { -1.f, 1.f })
                    for (int i = -4; i <= 4; ++i)
                    {
                        auto q = center + Point { sign * 580, i * 68 };
                        auto elbow =
                            q + Point { sign * (60 + 12 * std::abs(i)), 0 };
                        auto tip =
                            elbow + Point { sign * 95, i > 0 ? 95 : -95 };
                        d.Line(q, elbow, 2, line);
                        d.Line(elbow, tip, 2, line);
                        d.Rect({ tip.x - 4, tip.y - 4, 8, 8 }, gold);
                    }
                return;
            }
            if (current == Retro)
            {
                for (int i = 0; i < 130; ++i)
                {
                    Point q { std::fmod(i * 619.f, screen.x),
                              std::fmod(i * i * 37.f, screen.y) };
                    if (i % 7 == 0)
                        ornament(d, q, gold, 10);
                    else
                        d.Rect({ q.x, q.y, 5, 5 }, line);
                }
                for (float i = 0; i < screen.x; i += 32)
                {
                    float h = 64 + 32 * std::floor(3 + 2 * std::sin(i * .009f) +
                                                   std::sin(i * .02f));
                    d.Rect({ i, screen.y - h, 32, h }, panel);
                    d.Rect({ i, screen.y - h, 32, 8 }, line);
                }
                return;
            }
            if (current == Gothic)
            {
                for (float i = -screen.x; i < screen.x; i += 160)
                    for (float j = -screen.y; j < screen.y; j += 240)
                    {
                        auto tint = gold;
                        tint.w    = .15f;
                        diamond(d, center + Point { i, j }, 80, 120, tint, 1);
                        ornament(d, center + Point { i, j }, tint, 24);
                    }
                return;
            }
            if (current == Arcane)
            {
                for (float r : { 650, 680, 790, 804, 904 })
                    d.Rect({ x - r, y - r, 2 * r, 2 * r }, Color(0), r, 2,
                           line);
                for (int i = 0; i < 12; ++i)
                {
                    float a = i * .5235988f + (motion ? time * .025f : 0.f);
                    d.Line(center + Point { std::cos(a), std::sin(a) } * 790.f,
                           center + Point { std::cos(a + 2.0944f),
                                            std::sin(a + 2.0944f) } *
                                        790.f,
                           1, line);
                }
            }
            // A halo of engraved rays surrounds the settings frame.
            for (int i = 0; i < 120; ++i)
            {
                const float a = i * .05235988f + (motion ? time * .008f : 0);
                Point       v { std::cos(a), std::sin(a) };
                auto        tint = gold;
                tint.w           = i % 5 == 0 ? .18f : .07f;
                d.Line(center + v * 550.f,
                       center + v * (i % 5 == 0 ? 850.f : 775.f), 1, tint);
                if (i % 10 == 0)
                    ornament(d, center + v * 872.f, line, 12);
            }
        }

      public:
        bool health = true, skills = true, hints = true, motion = true,
             notifications = true;

        void inventoryHeading(fra::UiContext& ui, Point center)
        {
            auto& s = ui.Style();
            if (!ui.GetDraw() || !s.font)
                return;
            auto& d      = *ui.GetDraw();
            auto  accent = s.Color(Col::FocusRing);
            auto  line   = s.Color(Col::Border);
            text(d, current <= Arcane && serif.Valid() ? serif : *s.font,
                 center + Point { 0, -308 }, "Inventory", 48,
                 s.Color(Col::Text));
            for (float side : { -1.f, 1.f })
            {
                Point start = center + Point { side * 160, -308 };
                d.Line(start, center + Point { side * 500, -308 }, 1, line);
                ornament(d, start, accent, 11);
            }
            d.Line(center + Point { -68, -248 }, center + Point { -68, 265 }, 1,
                   line);
        }

        void init(fra::TexturePool& pool)
        {
            if (const char* choice = std::getenv("FREYA_UI_THEME"))
                for (int i = 0; i < Count; ++i)
                    if (std::string_view(choice) == names[i])
                        requested = i;
            serif = fra::FontAtlas::CreateMsdf(
                pool, "./Resources/Fonts/NotoSerif-Regular.ttf");
        }
        void open() { initialFocus = true; }
        void cycle(int delta)
        {
            requested = (requested + delta + Count) % Count;
        }

        void update(fra::UiContext& ui, float dt)
        {
            poll -= dt;
            if (current == requested && poll > 0)
                return;
            poll                 = .5f;
            auto            path = std::filesystem::path("Resources/Themes") /
                                   (std::string(names[requested]) + ".ini");
            std::error_code ec;
            auto            stamp = std::filesystem::last_write_time(path, ec);
            if (current == requested && modified == stamp && ui.Style().painter)
                return;
            auto               next = fra::UiStyle::Default();
            std::ifstream      in(path);
            std::ostringstream data;
            data << in.rdbuf();
            if (ec || !in || data.str().empty() || !next.LoadIni(data.str()))
            {
                std::cerr << "Unable to load UI theme " << path << '\n';
                requested = current;
                return;
            }
            modified     = stamp;
            current      = requested;
            next.font    = ui.Style().font;
            next.painter = [this](const auto& ctx) { return paint(ctx); };
            ui.SetStyle(next);
        }
        bool draw(fra::UiContext& ui, float time)
        {
            auto& s = ui.Style();
            if (!ui.GetDraw() || !s.font)
                return false;
            auto&       d      = *ui.GetDraw();
            const auto  screen = ui.LogicalSize();
            const Point center = screen * .5f;
            const auto  x = center.x, y = center.y;
            auto gold = s.Color(Col::FocusRing), line = s.Color(Col::Border);
            auto ink = s.Color(Col::Text), panel = s.Color(Col::PanelBg);
            auto dark          = s.Color(Col::WindowBg);
            const float radius = s.Var(fra::UiVar::Rounding);
            d.Fill({ 0, 0, screen.x, screen.y },
                   { panel, dark, fra::UiGradient::Radial });
            backdrop(d, screen, time, panel, gold, line);
            Rect frame { x - 580, y - 411, 1160, 822 };
            d.Shadow(frame, radius, 70, { 0, 0, 0, .8f }, { 0, 14 });
            d.Fill(frame, { panel, dark, fra::UiGradient::Vertical, radius });
            d.Rect(frame, Color(0), radius, 2, line);
            if (current == Gothic || current == Royal)
                d.Rect(frame.Expand(-10), Color(0), 2, 1, line);
            for (float a : { -1.f, 1.f })
            {
                for (float b : { -1.f, 1.f })
                {
                    Point q = center + Point { a * 580, b * 411 };
                    d.Line(q, q - Point { a * 105, 0 }, 3, gold);
                    d.Line(q, q - Point { 0, b * 105 }, 3, gold);
                    ornament(d, q, gold, 18);
                    if (current == Gothic)
                    {
                        for (int i = 1; i < 5; ++i)
                            diamond(d, q - Point { a * i * 11, b * i * 11 }, 18,
                                    18, line);
                    }
                }
                d.Line({ x + a * 45, y - 411 }, { x + a * 360, y - 411 }, 1,
                       gold);
            }
            d.Rect({ x - 50, y - 461, 100, 100 }, dark,
                   current >= Cybernetic ? 0 : 50, 2, gold);
            ornament(d, { x, y - 411 }, gold, 32);
            const auto& title =
                current <= Arcane && serif.Valid() ? serif : *s.font;
            text(d, title, { x, y - 314 }, "Interface", 58, ink);
            ui.BeginAnchor(fra::UiAnchor::Center, { -490, -250 });
            ui.BeginGrid("themes", 5, { 188, 54 }, 10);
            for (int i = 0; i < Count; ++i)
            {
                ui.SetNextVariant("theme");
                if (ui.Selectable(names[i], current == i, { 188, 54 }))
                    requested = i;
            }
            ui.EndGrid();
            ui.EndAnchor();
            struct Setting
            {
                const char* label;
                bool*       value;
                const char* hint;
            };
            const Setting rows[] = {
                { "Health bar", &health,
                  "Show the portrait and health meter." },
                { "Ability bar", &skills,
                  "Show equipped abilities and their cooldowns." },
                { "Shortcut hints", &hints,
                  "Show keyboard shortcuts during play." },
                { "Notifications", &notifications,
                  "Show action confirmations during play." },
                { "Motion effects", &motion,
                  "Animate the focus marker, backdrop and health preview." }
            };
            ui.BeginAnchor(fra::UiAnchor::Center, { -490, -158 });
            if (initialFocus)
                ui.FocusNextItem();
            initialFocus = false;
            std::string_view hint =
                "Choose a theme to change the entire interface.";
            std::string_view hovered;
            for (auto& row : rows)
            {
                ui.SetNextVariant("setting");
                ui.Checkbox(row.label, row.value, { 980, 68 });
                if (ui.IsItemFocused())
                    hint = row.hint;
                if (ui.IsItemHovered())
                    hovered = row.hint;
            }
            ui.EndAnchor();
            text(d, *s.font, { x, y + 264 }, hovered.empty() ? hint : hovered,
                 24, gold);
            ui.BeginAnchor(fra::UiAnchor::Center, { -240, 312 });
            ui.BeginGrid("actions", 2, { 232, 54 }, 16);
            ui.PushStyleVar(fra::UiVar::FontSizeSmall, 24);
            if (ui.Button("Restore defaults", { 232, 54 }))
                health = skills = hints = motion = notifications = true;
            ui.PushStyleColor(Col::Button, s.Color(Col::ListSelected));
            const bool close = ui.Button("Resume", { 232, 54 });
            ui.PopStyleColor();
            ui.PopStyleVar();
            ui.EndGrid();
            ui.EndAnchor();
            if (current == Retro)
                d.Rect({ x - 570, y + 446, 1140, 56 }, dark);
            text(d, *s.font, { x, y + 474 },
                 "Left / Right    Theme          Up / Down    Navigate         "
                 " Enter    Select          F8    Effects      Esc    Back",
                 22, ink);
            return close;
        }
    };
} // namespace
