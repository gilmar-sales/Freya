#pragma once

#include "Freya/Math/Math.hpp"
#include <Freya/Freya.hpp>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <string>

namespace ocean
{
    /// An HDR colour as an artist edits it: a display colour and a brightness.
    struct Tint
    {
        fra::Vec3 color;
        float     brightness = 1.0f;

        static Tint FromLinear(const float r, const float g, const float b)
        {
            const float     top = std::max({ 1.0f, r, g, b });
            constexpr float inv = 1.0f / 2.2f;
            return { fra::Vec3(std::pow(r / top, inv), std::pow(g / top, inv),
                               std::pow(b / top, inv)),
                     top };
        }

        [[nodiscard]] fra::Vec3 Linear() const
        {
            return fra::Vec3(std::pow(color.x, 2.2f), std::pow(color.y, 2.2f),
                             std::pow(color.z, 2.2f)) *
                   brightness;
        }
    };

    /// Everything about the look of the sea that the panel edits and saves.
    struct OceanStyle
    {
        // Swell (geometry, also what the boats float on).
        float seaLevel    = 0.0f;
        float waveHeight  = 0.65f;
        float swellLength = 30.0f;
        float speed       = 1.0f;
        float direction   = 34.0f; // degrees
        float spread      = 1.0f;
        float sharpness   = 1.0f;
        float drag        = 0.35f;
        float falloff     = 0.78f;
        float lengthRatio = 1.23f;
        int   waveCount   = 6;

        // Chop (shading only).
        float chopStrength = 0.21f;
        float chopSize     = 3.4f; // metres
        float chopFalloff  = 0.88f;
        float chopSpeed    = 1.0f;
        int   chopOctaves  = 6;

        // Water.
        Tint  water        = Tint::FromLinear(0.002f, 0.018f, 0.048f);
        Tint  crest        = Tint::FromLinear(0.008f, 0.075f, 0.115f);
        float crestGlow    = 0.6f;
        float reflectivity = 0.55f;
        float roughness    = 0.0018f;

        // Sun.
        float sunAzimuth   = -121.0f; // degrees, like the camera yaw
        float sunElevation = 22.6f;
        float sunLight     = 2.0f;
        float sunDisk      = 0.0f;
        float glint        = 2.2f;
        Tint  glintColor   = Tint::FromLinear(1.0f, 0.95f, 0.9f);
        Tint  lightColor   = Tint::FromLinear(1.0f, 0.95f, 0.85f);

        // Sky and atmosphere.
        Tint  zenith       = Tint::FromLinear(0.22f, 0.5f, 1.6f);
        Tint  horizon      = Tint::FromLinear(0.58f, 1.05f, 2.1f);
        Tint  ambient      = Tint::FromLinear(0.55f, 0.68f, 0.82f);
        float ambientLevel = 0.6f;
        float hazeStart    = 150.0f;
        float hazeEnd      = 2700.0f;
        float hazeCurve    = 0.8f;
        float roundness    = 0.14f;

        // Underwater.
        Tint  underwater  = Tint::FromLinear(0.008f, 0.075f, 0.115f);
        float absorbRed   = 0.2f;
        float absorbGreen = 0.05f;
        float absorbBlue  = 0.035f;
    };

    /// Calls @p f(name, field) for every field, for saving and loading.
    template <typename Style, typename F>
    void ForEachField(Style& s, F&& f)
    {
#define OCEAN_FIELD(name) f(#name, s.name)
        OCEAN_FIELD(seaLevel);
        OCEAN_FIELD(waveHeight);
        OCEAN_FIELD(swellLength);
        OCEAN_FIELD(speed);
        OCEAN_FIELD(direction);
        OCEAN_FIELD(spread);
        OCEAN_FIELD(sharpness);
        OCEAN_FIELD(drag);
        OCEAN_FIELD(falloff);
        OCEAN_FIELD(lengthRatio);
        OCEAN_FIELD(waveCount);
        OCEAN_FIELD(chopStrength);
        OCEAN_FIELD(chopSize);
        OCEAN_FIELD(chopFalloff);
        OCEAN_FIELD(chopSpeed);
        OCEAN_FIELD(chopOctaves);
        OCEAN_FIELD(water);
        OCEAN_FIELD(crest);
        OCEAN_FIELD(crestGlow);
        OCEAN_FIELD(reflectivity);
        OCEAN_FIELD(roughness);
        OCEAN_FIELD(sunAzimuth);
        OCEAN_FIELD(sunElevation);
        OCEAN_FIELD(sunLight);
        OCEAN_FIELD(sunDisk);
        OCEAN_FIELD(glint);
        OCEAN_FIELD(glintColor);
        OCEAN_FIELD(lightColor);
        OCEAN_FIELD(zenith);
        OCEAN_FIELD(horizon);
        OCEAN_FIELD(ambient);
        OCEAN_FIELD(ambientLevel);
        OCEAN_FIELD(hazeStart);
        OCEAN_FIELD(hazeEnd);
        OCEAN_FIELD(hazeCurve);
        OCEAN_FIELD(roundness);
        OCEAN_FIELD(underwater);
        OCEAN_FIELD(absorbRed);
        OCEAN_FIELD(absorbGreen);
        OCEAN_FIELD(absorbBlue);
#undef OCEAN_FIELD
    }

    inline bool Save(const OceanStyle& style, const std::string& path)
    {
        nlohmann::json json;
        ForEachField(style, [&](const char* name, const auto& value) {
            if constexpr (requires { value.brightness; })
                json[name] = { value.color.x, value.color.y, value.color.z,
                               value.brightness };
            else
                json[name] = value;
        });
        std::ofstream file(path);
        file << json.dump(2) << '\n';
        return static_cast<bool>(file);
    }

    /// Fields missing from the file, or of another type, keep their value.
    inline bool Load(OceanStyle& style, const std::string& path)
    {
        std::ifstream file(path);
        if (!file)
            return false;
        const auto json = nlohmann::json::parse(file, nullptr, false);
        if (!json.is_object())
            return false;
        ForEachField(style, [&](const char* name, auto& value) {
            const auto found = json.find(name);
            if (found == json.end())
                return;
            if constexpr (requires { value.brightness; })
            {
                if (found->is_array() && found->size() == 4 &&
                    std::all_of(found->begin(), found->end(),
                                [](const auto& v) { return v.is_number(); }))
                    value = { fra::Vec3((*found)[0].template get<float>(),
                                        (*found)[1].template get<float>(),
                                        (*found)[2].template get<float>()),
                              (*found)[3].template get<float>() };
            }
            else if (found->is_number())
                value = found->template get<
                    std::remove_reference_t<decltype(value)>>();
        });
        // The shaders loop over these.
        style.waveCount   = std::clamp(style.waveCount, 1, 10);
        style.chopOctaves = std::clamp(style.chopOctaves, 0, 8);
        return true;
    }

    enum class Preset
    {
        Default,
        Calm,
        Storm,
        Tropical,
        Sunset
    };

    inline OceanStyle MakePreset(const Preset preset)
    {
        OceanStyle s;
        switch (preset)
        {
            case Preset::Default:
                break;
            case Preset::Calm:
                s.waveHeight   = 0.18f;
                s.swellLength  = 24.0f;
                s.speed        = 0.8f;
                s.chopStrength = 0.09f;
                s.roughness    = 0.0009f;
                s.reflectivity = 0.8f;
                break;
            case Preset::Storm:
                s.waveHeight   = 1.8f;
                s.swellLength  = 55.0f;
                s.speed        = 1.3f;
                s.sharpness    = 1.6f;
                s.spread       = 0.5f;
                s.chopStrength = 0.3f;
                s.chopSize     = 5.0f;
                s.water        = Tint::FromLinear(0.008f, 0.018f, 0.022f);
                s.crest        = Tint::FromLinear(0.02f, 0.07f, 0.065f);
                s.zenith       = Tint::FromLinear(0.09f, 0.11f, 0.14f);
                s.horizon      = Tint::FromLinear(0.3f, 0.34f, 0.38f);
                s.underwater   = Tint::FromLinear(0.01f, 0.04f, 0.045f);
                s.glint        = 0.4f;
                s.sunLight     = 0.6f;
                s.ambientLevel = 0.4f;
                s.hazeStart    = 40.0f;
                s.hazeEnd      = 900.0f;
                break;
            case Preset::Tropical:
                s.waveHeight   = 0.35f;
                s.swellLength  = 20.0f;
                s.water        = Tint::FromLinear(0.004f, 0.1f, 0.13f);
                s.crest        = Tint::FromLinear(0.03f, 0.33f, 0.27f);
                s.crestGlow    = 1.0f;
                s.zenith       = Tint::FromLinear(0.1f, 0.42f, 1.8f);
                s.horizon      = Tint::FromLinear(0.7f, 1.3f, 2.0f);
                s.underwater   = Tint::FromLinear(0.01f, 0.22f, 0.24f);
                s.sunElevation = 48.0f;
                s.absorbRed    = 0.14f;
                s.absorbGreen  = 0.02f;
                s.absorbBlue   = 0.02f;
                break;
            case Preset::Sunset:
                s.sunElevation = 7.0f;
                s.glint        = 3.0f;
                s.glintColor   = Tint::FromLinear(1.0f, 0.5f, 0.18f);
                s.lightColor   = Tint::FromLinear(1.0f, 0.55f, 0.28f);
                s.sunDisk      = 6.0f;
                s.water        = Tint::FromLinear(0.012f, 0.012f, 0.035f);
                s.crest        = Tint::FromLinear(0.07f, 0.04f, 0.07f);
                s.zenith       = Tint::FromLinear(0.08f, 0.12f, 0.42f);
                s.horizon      = Tint::FromLinear(1.8f, 0.6f, 0.24f);
                s.ambient      = Tint::FromLinear(0.8f, 0.55f, 0.5f);
                break;
        }
        return s;
    }

    inline constexpr std::uint32_t kMaxHulls = 4;

    /// Mirror of struct Ocean in Resources/Shaders/Ocean/ocean.inc.
    struct OceanParams
    {
        float         seaLevel;
        float         amplitude;
        float         wavelength;
        float         speed;
        float         direction;
        float         spread;
        float         sharpness;
        float         waveMean;
        float         drag;
        float         falloff;
        float         lengthRatio;
        std::uint32_t waveCount;
        float         chopStrength;
        float         chopSize;
        float         chopFalloff;
        float         chopSpeed;
        std::uint32_t chopOctaves;
        fra::Vec3     sunDirection;
        fra::Vec3     glintColor; // times the glint strength
        fra::Vec3     waterColor;
        fra::Vec3     crestColor; // times the crest glow
        float         reflectivity;
        float         roughness;
        fra::Vec3     zenithColor;
        fra::Vec3     horizonColor;
        float         hazeStart;
        float         hazeEnd;
        float         hazeCurve;
        float         roundness;
        fra::Vec3     underwaterColor;
        fra::Vec3     absorption;
        std::uint32_t hullCount;
        float         hullHalfWidth;
        float         hullHalfLength;
        float         hullFloor;
        float         hullRim;
        fra::Mat4     worldToHull[kMaxHulls];
    };

    /// Mean of exp(k (sin x - 1)), which centres the waves on the sea level.
    inline float WaveMean(const float sharpness)
    {
        constexpr int kSamples = 64;
        float         sum      = 0.0f;
        for (int i = 0; i < kSamples; ++i)
            sum += std::exp(
                sharpness * (std::sin(6.2831853f * i / kSamples) - 1.0f));
        return sum / kSamples;
    }

    inline fra::Vec3 SunDirection(const OceanStyle& s)
    {
        const float azimuth   = fra::Radians(s.sunAzimuth);
        const float elevation = fra::Radians(s.sunElevation);
        return fra::Vec3(std::cos(elevation) * std::cos(azimuth),
                         std::sin(elevation),
                         std::cos(elevation) * std::sin(azimuth));
    }

    /// Fills everything but the hulls, which come from the simulation.
    inline void ApplyStyle(const OceanStyle& s, OceanParams& p)
    {
        p.seaLevel        = s.seaLevel;
        p.amplitude       = s.waveHeight;
        p.wavelength      = s.swellLength;
        p.speed           = s.speed;
        p.direction       = fra::Radians(s.direction);
        p.spread          = s.spread;
        p.sharpness       = s.sharpness;
        p.waveMean        = WaveMean(s.sharpness);
        p.drag            = s.drag;
        p.falloff         = s.falloff;
        p.lengthRatio     = s.lengthRatio;
        p.waveCount       = static_cast<std::uint32_t>(s.waveCount);
        p.chopStrength    = s.chopStrength;
        p.chopSize        = s.chopSize;
        p.chopFalloff     = s.chopFalloff;
        p.chopSpeed       = s.chopSpeed;
        p.chopOctaves     = static_cast<std::uint32_t>(s.chopOctaves);
        p.sunDirection    = SunDirection(s);
        p.glintColor      = s.glintColor.Linear() * s.glint;
        p.waterColor      = s.water.Linear();
        p.crestColor      = s.crest.Linear() * s.crestGlow;
        p.reflectivity    = s.reflectivity;
        p.roughness       = s.roughness;
        p.zenithColor     = s.zenith.Linear();
        p.horizonColor    = s.horizon.Linear();
        p.hazeStart       = s.hazeStart;
        p.hazeEnd         = s.hazeEnd;
        p.hazeCurve       = s.hazeCurve;
        p.roundness       = s.roundness;
        p.underwaterColor = s.underwater.Linear();
        p.absorption      = fra::Vec3(s.absorbRed, s.absorbGreen, s.absorbBlue);
    }
} // namespace ocean
