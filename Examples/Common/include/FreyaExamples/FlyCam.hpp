#pragma once

#include "Freya/Math/Math.hpp"
#include <Freya/Freya.hpp>

#include <cstdint>
#include <functional>
#include <unordered_set>

namespace FreyaExamples
{
    /**
     * @brief Shared freecam for Freya examples (RMB look, WASD move).
     *
     * WASD always moves (unless requireLookToMove and RMB is up). the overlay
     * should only gate mouse look via blockMouse — not keyboard — so the debug
     * panel does not steal freecam movement.
     */
    struct FlyCam
    {
        skr::Arc<fra::Window>             window;
        std::unordered_set<std::uint32_t> keysHeld;
        bool                              lookHeld  = false;
        fra::Vec3                         cameraPos = { 0.0f, 4.0f, 18.0f };
        float                             yaw       = -90.0f;
        float                             pitch     = -12.0f;

        float moveSpeed          = 12.0f;
        float mouseSensitivity   = 0.12f;
        bool  flattenForward     = true;
        bool  requireLookToMove  = false;
        bool  enableVerticalMove = true;

        void BindInput(fra::EventManager& events);
        void Update(float dt);

        [[nodiscard]] bool      IsHeld(fra::KeyCode key) const;
        [[nodiscard]] fra::Vec3 Forward() const;

        void Apply(fra::Renderer& renderer) const;

        /**
         * @brief When set and returns true, mouse look / grab are skipped
         * (e.g. overlay WantCaptureMouse). Does not affect WASD.
         */
        std::function<bool()> blockMouse;

        /**
         * @brief When set and returns true, WASD / vertical keys are ignored
         * (e.g. Freya UiContext WantTextInput).
         */
        std::function<bool()> blockKeyboard;

      private:
        void setLookHeld(bool held);
    };
} // namespace FreyaExamples
