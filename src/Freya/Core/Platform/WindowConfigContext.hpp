#pragma once

#include "Freya/WindowOptions.hpp"

#include <Skirnir/Skirnir.hpp>

namespace FREYA_NAMESPACE
{
    /**
     * @brief Per-window-scope seed for WindowOptions.
     *
     * Skirnir has no API to inject a ready instance into a scope, so
     * AbstractApplication resolves this scoped object, assigns @ref options,
     * then resolves WindowOptions (and everything that depends on it).
     */
    struct WindowConfigContext
    {
        skr::Arc<WindowOptions> options;
    };

} // namespace FREYA_NAMESPACE
