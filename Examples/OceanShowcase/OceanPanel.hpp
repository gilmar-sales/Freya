#pragma once

#include "OceanStyle.hpp"

#include <Freya/Advanced.hpp>

#include <string>

namespace ocean
{
    /// Viewer settings shown in the panel but not part of the saved style.
    struct ViewSettings
    {
        float flySpeed      = 20.0f;
        float fieldOfView   = 60.0f;
        bool  bloom         = false;
        bool  hullExclusion = true;
    };

    /// The "Ocean" window, drawn with Freya's game UI.
    class OceanPanel
    {
      public:
        bool Init(fra::Renderer&                        renderer,
                  const skr::Arc<skr::ServiceProvider>& services);

        /// Call between BeginFrame and EndFrame.
        void Draw(fra::Renderer& renderer, fra::UVec2 framebuffer, float dt,
                  OceanStyle& style, ViewSettings& view);

        void Toggle() { mVisible = !mVisible; }

        [[nodiscard]] bool WantsMouse() const
        {
            return mVisible && mUi.WantCaptureMouse();
        }

      private:
        bool slider(const char* label, float& value, float min, float max,
                    const char* format = "%.2f");
        bool slider(const char* label, int& value, int min, int max);
        void valueText(const char* text);
        void tint(const char* label, const char* brightnessLabel, Tint& value,
                  float maxBrightness);

        fra::UiContext mUi;
        fra::FontAtlas mFont;
        std::string    mStatus;
        float          mContentHeight = 0.0f;
        bool           mVisible       = true;
    };
} // namespace ocean
