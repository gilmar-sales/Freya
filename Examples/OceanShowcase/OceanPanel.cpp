#include "OceanPanel.hpp"

#include <array>
#include <cstdio>

namespace ocean
{
    namespace
    {
        constexpr const char* kStylePath = "ocean_style.json";
        constexpr float       kSmallText = 15.0f;
    } // namespace

    bool OceanPanel::Init(fra::Renderer&                        renderer,
                          const skr::Arc<skr::ServiceProvider>& services)
    {
        auto events   = services->GetService<fra::EventManager>();
        auto textures = services->GetService<fra::TexturePool>();
        if (!events || !textures)
            return false;
        mFont = fra::FontAtlas::Create(
            *textures, "./Resources/Fonts/NotoSans-Regular.ttf");
        if (!mFont.Valid())
            return false;

        mUi.SetDraw(renderer.GetUiContext().GetDraw());
        mUi.BindEvents(*events);
        mUi.SetEventsEnabled(false);

        auto& style                            = mUi.Style();
        style.Var(fra::UiVar::WindowPadding)   = 10;
        style.Var(fra::UiVar::ItemSpacing)     = 5;
        style.Var(fra::UiVar::Rounding)        = 5;
        style.Var(fra::UiVar::FontSize)        = 16;
        style.Var(fra::UiVar::FontSizeSmall)   = kSmallText;
        style.Color(fra::UiCol::PanelBg)       = { .05f, .07f, .11f, .94f };
        style.Color(fra::UiCol::HeaderBg)      = { .10f, .16f, .24f, 1 };
        style.Color(fra::UiCol::FrameBg)       = { .09f, .13f, .20f, 1 };
        style.Color(fra::UiCol::Button)        = { .12f, .20f, .30f, 1 };
        style.Color(fra::UiCol::ButtonHovered) = { .16f, .34f, .46f, 1 };
        style.Color(fra::UiCol::Text)          = { .92f, .96f, 1, 1 };
        return true;
    }

    void OceanPanel::valueText(const char* text)
    {
        // Right side of the label row, above the slider just drawn.
        const auto rect = mUi.LastItemRect();
        if (auto* draw = mUi.GetDraw())
            draw->Text({ rect.x + rect.w - 56,
                         rect.y - kSmallText -
                             mUi.Style().Var(fra::UiVar::ItemSpacing),
                         56, kSmallText },
                       text, mFont, kSmallText, { .55f, .85f, .95f, 1 });
    }

    bool OceanPanel::slider(const char* label, float& value, const float min,
                            const float max, const char* format)
    {
        const float width = mUi.CurrentParent().w;
        const bool  changed =
            mUi.SliderFloat(label, &value, min, max, { width, 14 });
        char text[32];
        std::snprintf(text, sizeof(text), format, value);
        valueText(text);
        return changed;
    }

    bool OceanPanel::slider(const char* label, int& value, const int min,
                            const int max)
    {
        const float width = mUi.CurrentParent().w;
        const bool  changed =
            mUi.SliderInt(label, &value, min, max, { width, 14 });
        char text[32];
        std::snprintf(text, sizeof(text), "%d", value);
        valueText(text);
        return changed;
    }

    void OceanPanel::tint(const char* label, const char* brightnessLabel,
                          Tint& value, const float maxBrightness)
    {
        if (!mUi.CollapsingHeader(label, label, false))
            return;
        mUi.ColorEdit(label, &value.color);
        slider(brightnessLabel, value.brightness, 0.0f, maxBrightness);
    }

    void OceanPanel::Draw(fra::Renderer& renderer, const fra::UVec2 framebuffer,
                          const float dt, OceanStyle& s, ViewSettings& view)
    {
        if (!mVisible)
            return;

        mUi.SetDraw(renderer.GetUiContext().GetDraw());
        mUi.SetReferenceSize(renderer.GetUiContext().ReferenceSize());
        mUi.Style().font = &mFont;
        mUi.Begin(dt, framebuffer);

        fra::UiWindowOpts opts {};
        opts.defaultPos = { 12, 12 };
        if (mUi.BeginWindow("ocean_style", "Ocean    /    F1", { 340, 760 },
                            opts))
        {
            const auto  area  = mUi.CurrentParent();
            const float width = area.w;

            // Keyboard focus stays on a slider, so that Space (fly up) never
            // presses whatever was focused with the arrows (boat).
            mUi.FocusNextItem();
            slider("Fly speed", view.flySpeed, 2.0f, 300.0f, "%.0f m/s");

            constexpr std::array<std::pair<const char*, Preset>, 5> presets { {
                { "Default", Preset::Default },
                { "Calm", Preset::Calm },
                { "Storm", Preset::Storm },
                { "Tropical", Preset::Tropical },
                { "Sunset", Preset::Sunset },
            } };
            mUi.Label("Presets", kSmallText);
            mUi.BeginGrid("presets", 3, { (width - 8) / 3, 28 }, 4);
            for (const auto& [name, preset] : presets)
                if (mUi.Button(name))
                {
                    s       = MakePreset(preset);
                    mStatus = std::string("Preset: ") + name;
                }
            mUi.EndGrid();
            mUi.BeginGrid("files", 2, { (width - 4) / 2, 28 }, 4);
            if (mUi.Button("Save"))
                mStatus = Save(s, kStylePath) ? "Saved ocean_style.json"
                                              : "Could not save";
            if (mUi.Button("Load"))
                mStatus = Load(s, kStylePath) ? "Loaded ocean_style.json"
                                              : "Nothing to load";
            mUi.EndGrid();
            mUi.Label(mStatus.empty() ? " " : mStatus, kSmallText);

            const auto  last     = mUi.LastItemRect();
            const float used     = last.y + last.h - area.y + 8;
            const float viewport = std::max(1.0f, area.h - used);
            mUi.BeginScrollView("sections", { width, viewport },
                                mContentHeight);

            if (mUi.CollapsingHeader("h_swell", "Waves", true))
            {
                slider("Wave height", s.waveHeight, 0.0f, 3.0f, "%.2f m");
                slider("Wave length", s.swellLength, 6.0f, 120.0f, "%.0f m");
                slider("Wave speed", s.speed, 0.0f, 3.0f);
                slider("Wind direction", s.direction, -180.0f, 180.0f, "%.0f");
                slider("Direction spread", s.spread, 0.0f, 1.0f);
                slider("Crest sharpness", s.sharpness, 0.3f, 4.0f);
                slider("Crest drag", s.drag, 0.0f, 1.0f);
                slider("Height falloff", s.falloff, 0.4f, 0.95f);
                slider("Length ratio", s.lengthRatio, 1.05f, 1.8f);
                slider("Wave count", s.waveCount, 1, 10);
                slider("Sea level", s.seaLevel, -5.0f, 5.0f, "%.1f m");
            }
            if (mUi.CollapsingHeader("h_chop", "Small waves", false))
            {
                slider("Chop strength", s.chopStrength, 0.0f, 0.6f);
                slider("Chop size", s.chopSize, 0.5f, 15.0f, "%.1f m");
                slider("Chop falloff", s.chopFalloff, 0.4f, 1.0f);
                slider("Chop speed", s.chopSpeed, 0.0f, 3.0f);
                slider("Chop detail", s.chopOctaves, 0, 8);
            }
            if (mUi.CollapsingHeader("h_water", "Water", true))
            {
                tint("Deep water color", "Deep brightness", s.water, 2.0f);
                tint("Crest color", "Crest brightness", s.crest, 2.0f);
                slider("Crest glow", s.crestGlow, 0.0f, 3.0f);
                slider("Reflectivity", s.reflectivity, 0.0f, 1.0f);
                slider("Glint spread", s.roughness, 0.0002f, 0.03f, "%.4f");
            }
            if (mUi.CollapsingHeader("h_sun", "Sun", false))
            {
                slider("Sun azimuth", s.sunAzimuth, -180.0f, 180.0f, "%.0f");
                slider("Sun elevation", s.sunElevation, 1.0f, 90.0f, "%.0f");
                slider("Sun light", s.sunLight, 0.0f, 8.0f);
                slider("Sun disk", s.sunDisk, 0.0f, 20.0f);
                slider("Glint strength", s.glint, 0.0f, 10.0f);
                tint("Glint color", "Glint brightness", s.glintColor, 4.0f);
                tint("Light color", "Light brightness", s.lightColor, 4.0f);
            }
            if (mUi.CollapsingHeader("h_sky", "Sky and haze", false))
            {
                tint("Zenith color", "Zenith brightness", s.zenith, 8.0f);
                tint("Horizon color", "Horizon brightness", s.horizon, 8.0f);
                tint("Ambient color", "Ambient brightness", s.ambient, 4.0f);
                slider("Ambient light", s.ambientLevel, 0.0f, 3.0f);
                slider("Haze start", s.hazeStart, 0.0f, 1000.0f, "%.0f m");
                slider("Haze end", s.hazeEnd, 100.0f, 3000.0f, "%.0f m");
                slider("Haze curve", s.hazeCurve, 0.2f, 3.0f);
                slider("Round horizon", s.roundness, 0.0f, 0.4f);
            }
            if (mUi.CollapsingHeader("h_under", "Underwater", false))
            {
                tint("Underwater color", "Underwater brightness", s.underwater,
                     3.0f);
                slider("Red absorption", s.absorbRed, 0.0f, 1.0f, "%.3f");
                slider("Green absorption", s.absorbGreen, 0.0f, 0.5f, "%.3f");
                slider("Blue absorption", s.absorbBlue, 0.0f, 0.5f, "%.3f");
            }
            if (mUi.CollapsingHeader("h_view", "View and boats", false))
            {
                slider("Field of view", view.fieldOfView, 30.0f, 100.0f,
                       "%.0f");
                mUi.Checkbox("Bloom", &view.bloom);
                mUi.Checkbox("Dry hulls", &view.hullExclusion);
            }

            const auto end = mUi.LastItemRect();
            mContentHeight = end.y + end.h - mUi.CurrentParent().y + 8;
            mUi.EndScrollView();
        }
        mUi.EndWindow();
        mUi.End();
    }
} // namespace ocean
