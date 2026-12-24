#pragma once

#include "Freya/Config.hpp"
#include "Freya/Export.hpp"

#include <optional>
#include <string>
#include <string_view>

namespace FREYA_NAMESPACE
{
    /**
     * @brief System clipboard. Call from the main thread.
     *
     * Needs a live window system: without one every call fails.
     */
    class FRA_API Clipboard
    {
      public:
        /// UTF-8 text, empty when there is none; nullopt when unavailable.
        [[nodiscard]] static std::optional<std::string> GetText();
        static bool               SetText(std::string_view text);
        [[nodiscard]] static bool HasText();
    };
} // namespace FREYA_NAMESPACE
