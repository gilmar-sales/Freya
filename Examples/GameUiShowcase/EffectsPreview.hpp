#pragma once

#include "Freya/Math/Math.hpp"
#include <Freya/Freya.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <format>
#include <span>
#include <vector>

namespace
{
    class EffectsPreview
    {
        fra::TextureHandle     seal;
        int                    mask = 4, effect = 1, icon = 0;
        bool                   playing = true, focus = true;
        float                  clock  = .42f;
        static constexpr float period = 2.4f;

        static constexpr std::array<fra::UiKeyframe, 5> track {
            { { 0.f, { { 0, 18 }, .82f, -.16f, .55f }, fra::UiEase::OutCubic },
              { .32f, { { 0, -6 }, 1.06f, .05f, 1 } },
              { .64f, {} },
              { 1.8f, { { 0, -10 }, 1.f, -.04f, 1 } },
              { period, { { 0, 18 }, .82f, -.16f, .55f } } }
        };

        static void choices(fra::UiContext& ui, std::string_view id,
                            std::span<const char* const> labels, int& index)
        {
            int       n = static_cast<int>(labels.size());
            fra::Vec2 size { (650.f - 8.f * (n - 1)) / n, 56 };
            ui.BeginGrid(id, n, size, 8);
            for (int i = 0; i < n; ++i)
            {
                ui.SetNextVariant("theme");
                if (ui.Selectable(labels[i], index == i, size))
                    index = i;
            }
            ui.EndGrid();
        }

      public:
        void init(fra::TexturePool& pool)
        {
            // Eight-lobed seal. The material reads alpha independently of
            // the sprite's atlas region.
            constexpr int             side = 256;
            std::vector<std::uint8_t> pixels(side * side * 4, 255);
            for (int y = 0; y < side; ++y)
                for (int x = 0; x < side; ++x)
                {
                    fra::Vec2 v =
                        fra::Vec2(x + .5f, y + .5f) * (2.f / side) - 1.f;
                    float edge =
                        .9f + .09f * std::cos(8 * std::atan2(v.y, v.x));
                    pixels[4 * (y * side + x) + 3] = static_cast<std::uint8_t>(
                        255 *
                        std::clamp((edge - fra::Length(v)) * side * .5f + .5f,
                                   0.f, 1.f));
                }
            seal =
                pool.CreateTextureFromMemory(pixels.data(), side, side, 4, 1);
        }

        void open(bool motion)
        {
            focus   = true;
            playing = motion;
        }

        void step(int frames)
        {
            playing = false;
            clock   = std::clamp(clock + frames / 60.f, 0.f, period);
        }

        bool draw(fra::UiContext& ui, float dt,
                  const std::array<fra::UiSprite, 4>& sprites)
        {
            using Col   = fra::UiCol;
            auto& style = ui.Style();
            if (!ui.GetDraw() || !style.font)
                return true;
            auto&             d      = *ui.GetDraw();
            auto              center = ui.LogicalSize() * .5f;
            auto              p      = center + fra::Vec2(-364, 0);
            auto              gold   = style.Color(Col::FocusRing);
            auto              line   = style.Color(Col::Border);
            auto              dark   = style.Color(Col::WindowBg);
            const fra::UiRect bounds { center.x - 650, center.y - 343, 1300,
                                       686 };
            d.Rect({ 0, 0, center.x * 2, center.y * 2 },
                   style.Color(Col::ModalDim));
            d.Shadow(bounds, 16, 72, { 0, 0, 0, .8f });
            d.Fill(bounds, { style.Color(Col::PanelBg), dark,
                             fra::UiGradient::Horizontal, 16 });
            d.Rect(bounds, fra::Vec4(0), 16, 2, line);
            d.Line(center + fra::Vec2 { -80, -284 },
                   center + fra::Vec2 { -80, 284 }, 1, line);
            if (playing)
                clock = std::fmod(clock + dt, period);
            auto at = [&](float y) {
                ui.BeginAnchor(fra::UiAnchor::Center, { -48, y });
            };
            at(-286);
            ui.Label("Material preview", 46);
            ui.EndAnchor();
            ui.PushStyleVar(fra::UiVar::FontSizeSmall, 23);
            static constexpr std::array icons { "Firebolt", "Frost", "Shield",
                                                "Sapphire" };
            static constexpr std::array shapes { "Square", "Circle", "Diamond",
                                                 "Hexagon", "Seal" };
            static constexpr std::array effects {
                "Original", "Shimmer", "Dissolve", "Scanlines", "Ripple"
            };
            at(-204);
            ui.LabelColored("Illustration", gold, 22);
            if (focus)
                ui.FocusNextItem();
            focus = false;
            choices(ui, "icons", icons, icon);
            ui.EndAnchor();
            at(-84);
            ui.LabelColored("Mask", gold, 22);
            choices(ui, "masks", shapes, mask);
            ui.EndAnchor();
            at(36);
            ui.LabelColored("Effect", gold, 22);
            choices(ui, "effects", effects, effect);
            ui.EndAnchor();
            at(163);
            ui.SetNextVariant("timeline");
            if (ui.SliderFloat("Timeline", &clock, 0, period, { 650, 14 }))
                playing = false;
            ui.EndAnchor();
            at(235);
            ui.BeginGrid("playback", 3, { 210, 52 }, 10);
            // Keep the ID stable when toggling playback.
            ui.SetNextVariant("setting");
            ui.Checkbox("Play", &playing, { 210, 52 });
            if (ui.Button("Restart", { 210, 52 }))
            {
                clock   = 0;
                playing = true;
            }
            const bool close = ui.Button("Back", { 210, 52 });
            ui.EndGrid();
            ui.EndAnchor();
            ui.PopStyleVar();
            d.Text({ center.x + 144, center.y + 163, 420, 25 },
                   std::format("Left / Right    Step       {:.3f} / {:.3f} s",
                               clock, period),
                   *style.font, 22, gold);
            const float t = clock / period;
            for (float radius : { 176.f, 192.f, 236.f })
                d.Rect({ p.x - radius, p.y - radius, 2 * radius, 2 * radius },
                       fra::Vec4(0), radius, 1, line);
            for (int i = 0; i < 64; ++i)
            {
                float     a = (i + t * 4.f) * .09817477f;
                fra::Vec2 v { std::cos(a), std::sin(a) };
                d.Line(p + v * 196.f, p + v * (i % 4 ? 202.f : 220.f),
                       i % 4 ? 1 : 2, i % 4 ? line : gold);
                if (i % 8 == 0)
                {
                    auto q = p + v * 236.f;
                    d.Rect({ q.x - 6, q.y - 6, 12, 12 }, gold, 6);
                }
            }
            fra::UiMaterial material {};
            if (mask == 4)
                material.alphaMask = seal;
            else
                material.mask = static_cast<fra::UiMask>(mask);
            material.effect = effect == 4 ? fra::UiEffect::Custom
                                          : static_cast<fra::UiEffect>(effect);
            material.accent = gold;
            material.strength = effect == 1 ? .55f : 1.f;
            material.phase    = effect == 2 ? 1.f - std::abs(2 * t - 1) : t;
            d.Sprite({ p.x - 132, p.y - 132, 264, 264 }, sprites[icon],
                     material, fra::SampleUiAnimation(track, clock));
            d.Burst(p, clock,
                    { .color    = gold,
                      .duration = 1.35f,
                      .speed    = 390,
                      .gravity  = 32,
                      .size     = 8,
                      .count    = 100 });

            return close;
        }
    };
} // namespace
