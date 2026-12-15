#pragma once

#include "Freya/Export.hpp"

#include "Freya/Config.hpp"

#include <string>

namespace FREYA_NAMESPACE
{
    /**
     * @brief Global override for the deferred lighting fragment shader.
     *
     * Default is `DeferredCompressed/lighting.frag.spv`. Call SetFragment
     * with a SPIR-V path relative to EngineOptions::shaderRoot, then
     * Renderer::RebuildSwapChain. The override must match the stock
     * lighting descriptor layout (bindings 0–15), push constant
     * `debugMode`, fullscreen vertex (`lighting.vert`), and additive HDR
     * output.
     */
    class FRA_API LightingTechniqueRegistry
    {
      public:
        static constexpr const char* kDefaultFragment =
            "DeferredCompressed/lighting.frag.spv";

        /**
         * @brief Select a custom lighting fragment (empty clears override).
         */
        void SetFragment(std::string fragmentRelativeSpv);

        void Clear();

        [[nodiscard]] bool HasOverride() const;

        /**
         * @brief Active relative path, or empty when using the stock default.
         */
        [[nodiscard]] const std::string& Fragment() const;

        /**
         * @brief Path loaded by DeferredCompressedPassBuilder.
         */
        [[nodiscard]] std::string FragmentOrDefault() const;

      private:
        std::string mFragment;
    };

} // namespace FREYA_NAMESPACE
