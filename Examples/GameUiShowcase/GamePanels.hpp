#pragma once

#include "Freya/Math/Math.hpp"
#include <Freya/Freya.hpp>

#include <array>
#include <chrono>
#include <deque>
#include <format>
#include <fstream>
#include <sstream>

namespace
{
    class GamePanels
    {
        using Col   = fra::UiCol;
        using Point = fra::Vec2;
        std::deque<std::string>                          history;
        std::array<bool, 6>                              learned { true };
        int                                              selected = 0;
        std::string                                      baseline;
        std::string                                      status;
        int                                              property = 0;
        bool                                             contrast = false;
        std::string                                      normal;
        std::string                                      saved;
        static constexpr std::array<std::string_view, 6> names {
            "Firebolt", "Frost Nova", "Mend", "Bulwark", "Dash", "Shockwave"
        };

        void log(std::string message)
        {
            history.push_front(std::move(message));
            if (history.size() > 8)
                history.pop_back();
        }

      public:
        void record(const fra::UiInteractionEvent& e)
        {
            static constexpr std::array types {
                "Enter", "Leave",  "Focus",    "Blur",    "Press",  "Release",
                "Click", "Change", "Select",   "Confirm", "Cancel", "Open",
                "Close", "Drag",   "End drag", "Drop",    "Error",  "Marker"
            };
            log(std::format("{}   {}", types[static_cast<unsigned>(e.type)],
                            (e.tag.empty() ? e.label : e.tag).substr(0, 30)));
        }

        void record(const fra::UiAnimationEvent& e)
        {
            log(e.animation + "   " + e.marker);
        }

        void monitor(fra::UiContext& ui)
        {
            ui.BeginAnchor(fra::UiAnchor::Left, { 24, -208 });
            ui.BeginPanel("events", { 420, 416 });
            ui.PushStyleVar(fra::UiVar::FontSizeSmall, 18);
            ui.LabelColored("Interaction events",
                            ui.Style().Color(Col::FocusRing), 30);
            ui.Label("F12   Hide monitor", 19);
            ui.Separator();
            for (auto& message : history)
                ui.Label(message, 19);
            ui.PopStyleVar();
            ui.EndPanel();
            ui.EndAnchor();
        }

        void skills(fra::UiContext& ui, const auto& abilities)
        {
            ui.BeginModal("talents", { 1050, 704 });
            auto&      d    = *ui.GetDraw();
            const auto c    = ui.LogicalSize() * .5f;
            auto       gold = ui.Style().Color(Col::FocusRing);
            ui.BeginAnchor(fra::UiAnchor::TopLeft, { 40, 26 });
            ui.Label("Skill tree", 42);
            ui.Label("Learn the preceding skill to unlock a branch.", 22);
            ui.EndAnchor();
            constexpr std::array<Point, 6> pos {
                { { -344, 0 },
                  { -86, -103 },
                  { -86, 103 },
                  { 212, -160 },
                  { 212, 0 },
                  { 212, 160 } }
            };
            constexpr std::array<int, 6> parent { 0, 0, 0, 1, 1, 2 };
            for (int i = 1; i < 6; ++i)
                d.Line(c + pos[parent[i]], c + pos[i], 3,
                       learned[i] ? gold : ui.Style().Color(Col::Border));
            for (int i = 0; i < 6; ++i)
            {
                ui.BeginAnchor(fra::UiAnchor::Center,
                               pos[i] - Point { 45, 45 });
                ui.SetNextEventTag(std::string("talent.") + abilities[i].name);
                if (ui.ItemSlot(names[i], abilities[i].icon, 0, learned[i],
                                { 90, 90 }))
                {
                    if (learned[parent[i]])
                    {
                        if (!learned[i])
                            ui.Notify(fra::UiEventType::Confirmed,
                                      "talent.learned");
                        learned[i] = true;
                    }
                    else
                    {
                        ui.Notify(fra::UiEventType::Error, "talent.locked");
                        ui.ShowToast("Learn " + std::string(names[parent[i]]) +
                                         " first.",
                                     1.6f);
                    }
                }
                ui.LabelColored(
                    std::string(names[i]) + (learned[i] ? "  +" : ""),
                    learned[i] ? gold : ui.Style().Color(Col::Text), 21);
                ui.EndAnchor();
            }
            ui.BeginAnchor(fra::UiAnchor::BottomLeft, { 36, -76 });
            if (ui.Button("Reset tree", { 190, 48 }))
                learned = { true };
            ui.EndAnchor();
            ui.EndModal();
        }

        int wheel(fra::UiContext& ui, const auto& abilities)
        {
            const auto c    = ui.LogicalSize() * .5f;
            auto&      d    = *ui.GetDraw();
            auto       gold = ui.Style().Color(Col::FocusRing);
            d.Rect({ c.x - 320, c.y - 320, 640, 640 },
                   ui.Style().Color(Col::PanelBg), 320, 2, gold);
            d.Rect({ c.x - 184, c.y - 184, 368, 368 },
                   ui.Style().Color(Col::WindowBg), 184, 1, gold);
            int action = ui.RadialMenu(names, c, 255, selected, { 148, 52 });
            if (action >= 0)
                selected = action;
            for (int i = 0; i < 6; ++i)
            {
                float angle = i * 1.04719755f;
                Point p =
                    c + Point { std::sin(angle), -std::cos(angle) } * 136.f;
                d.Sprite({ p.x - 30, p.y - 30, 60, 60 }, abilities[i].icon,
                         { .mask = fra::UiMask::Ellipse });
            }
            d.Sprite({ c.x - 75, c.y - 75, 150, 150 }, abilities[selected].icon,
                     { .mask = fra::UiMask::Hexagon });
            return action;
        }

        void beginEdit(fra::UiStyle& s)
        {
            baseline = s.SaveIni();
            contrast = false;
            status   = "Changes apply immediately.";
        }

        void editor(fra::UiContext& ui, fra::UiSprite icon)
        {
            auto& s = ui.Style();
            ui.BeginModal("editor", { 1120, 720 });
            ui.BeginAnchor(fra::UiAnchor::TopLeft, { 36, 20 });
            ui.Label("Theme editor", 42);
            ui.Label("Colors and dimensions", 23);
            ui.EndAnchor();
            static constexpr std::array cols { Col::FocusRing, Col::PanelBg,
                                               Col::ListSelected, Col::Text };
            static constexpr std::array labels { "Accent", "Panel", "Selection",
                                                 "Text" };
            ui.BeginAnchor(fra::UiAnchor::TopLeft, { 36, 120 });
            ui.BeginResponsiveGrid("palette", 215, 46, 10, 4);
            for (int i = 0; i < 4; ++i)
            {
                ui.SetNextVariant("theme");
                if (ui.Selectable(labels[i], property == i))
                    property = i;
            }
            ui.EndGrid();
            ui.EndAnchor();
            ui.BeginAnchor(fra::UiAnchor::TopLeft, { 36, 198 });
            auto&     color = s.Color(cols[property]);
            fra::Vec3 rgb   = fra::Vec3(color);
            if (ui.ColorEdit("rgb", &rgb))
                color = { rgb, 1 };
            ui.SliderFloat("Corner radius", &s.Var(fra::UiVar::Rounding), 0, 30,
                           { 310, 18 });
            if (ui.Checkbox("High contrast", &contrast, { 286, 36 }))
            {
                if (contrast)
                {
                    normal = s.SaveIni();
                    s.ApplyHighContrast();
                }
                else
                    s.LoadIni(normal);
            }
            ui.EndAnchor();
            ui.BeginAnchor(fra::UiAnchor::TopLeft, { 450, 205 });
            ui.BeginPanel("sample", { 560, 335 });
            ui.Label("Live preview", 30);
            ui.Separator();
            ui.ItemSlot("preview_item", icon, 3, true, { 92, 92 });
            ui.SegmentedBar(.72f, 8, { 490, 24 });
            ui.SetNextEventTag("preview.action");
            if (ui.Button("Test feedback", { 230, 54 }))
                ui.ShowToast("Preview activated", 1);
            ui.EndPanel();
            ui.EndAnchor();
            ui.BeginAnchor(fra::UiAnchor::BottomLeft, { 36, -132 });
            ui.Label(status, 20);
            ui.BeginGrid("editor_actions", 4, { 230, 52 }, 12);
            if (ui.Button("Reset edits", { 230, 52 }))
            {
                s.LoadIni(baseline);
                contrast = false;
                status   = "Restored initial values.";
            }
            if (ui.Button("Save copy", { 230, 52 }))
            {
                std::string file =
                    std::format("Theme-{}.ini", std::chrono::steady_clock::now()
                                                    .time_since_epoch()
                                                    .count());
                std::ofstream out(file, std::ios::noreplace);
                auto          data = s.SaveIni();
                out << data;
                out.close();
                if (out)
                {
                    saved  = file;
                    status = "Saved " + file;
                }
                else
                    status = "Cannot save theme.";
            }
            if (ui.Button("Load last copy", { 230, 52 }))
            {
                if (saved.empty())
                    status = "Save a copy in this session first.";
                else
                {
                    std::ifstream      input(saved);
                    std::ostringstream data;
                    data << input.rdbuf();
                    auto restored = s;
                    if (input && data && restored.LoadIni(data.str()))
                    {
                        s        = std::move(restored);
                        contrast = false;
                        status   = "Loaded saved colors and dimensions.";
                    }
                    else
                        status = "Cannot load " + saved;
                }
            }
            if (ui.Button("Apply", { 230, 52 }))
            {
                baseline = s.SaveIni();
                status   = "Applied to the current theme.";
            }
            ui.EndGrid();
            ui.EndAnchor();
            ui.EndModal();
        }
    };
} // namespace
