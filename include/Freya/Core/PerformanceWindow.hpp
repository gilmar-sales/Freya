#pragma once

#include "Freya/Export.hpp"

#include "Freya/Config.hpp"

namespace FREYA_NAMESPACE
{
    class Renderer;
    class UiContext;

    /**
     * @brief "Performance" game-UI window: FPS, frame and GPU time, and the
     * GPU time of each frame stage.
     *
     * Draws into the caller's UiContext, between Begin() and End(), with the
     * context's font (`UiStyle::font`); the rest of the style is its own and
     * is restored afterwards. Keep one instance alive: it remembers the
     * "Show all" checkbox.
     */
    class FRA_API PerformanceWindow
    {
      public:
        /**
         * @param frameMs Wall time between frames (Window::GetDeltaTime() *
         * 1000). It includes waiting on the GPU and on VSync.
         * @param updateMs Time spent in the app's update; negative hides it.
         */
        void Draw(UiContext& ui, Renderer& renderer, float frameMs,
                  float updateMs = -1.f);

      private:
        bool mShowAllStages = false;
    };
} // namespace FREYA_NAMESPACE
