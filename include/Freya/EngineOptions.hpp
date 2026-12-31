#pragma once

#include "Freya/Builders/WindowOptionsBuilder.hpp"
#include "Freya/Config.hpp"
#include "Freya/WindowOptions.hpp"

#include <Skirnir/Skirnir.hpp>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace FREYA_NAMESPACE
{
    /**
     * @brief Process-wide engine options, registered as a root singleton.
     *
     * Holds the values that belong to the whole process: they are read by
     * singletons (Device, ShaderLibrary, the pass builders) or once at
     * start-up, so they must never come from a window scope. Window-specific
     * settings live in WindowOptions.
     *
     * Set them with EngineOptionsBuilder in FreyaExtension::WithOptions or
     * RunApp.
     */
    struct EngineOptions
    {
        /// Applies the default window settings to a new window's builder.
        /// Runs before the window's own configure callback, so every window
        /// starts from these defaults.
        std::function<void(WindowOptionsBuilder&)> windowDefaultConfigure;

        /// Directory of the compiled SPIR-V shaders, shared by every window.
        std::string shaderRoot = "./Resources/Shaders";

        /// GLSL source tree mirroring shaderRoot. When set, a request for
        /// `<shaderRoot>/X/y.frag.spv` compiles `<shaderSourceRoot>/X/y.frag`
        /// at runtime if that file exists. Empty = load SPIR-V as built.
        std::string shaderSourceRoot;

        /// Watch every loaded shader (GLSL sources, their includes and
        /// `.spv` files) and rebuild the renderers' pipelines when one
        /// changes and recompiles cleanly.
        bool shaderHotReload = false;

        /// Pipeline cache blob from SavePipelineCache() of an earlier run.
        /// Used when non-empty. A blob built for another GPU or driver is
        /// discarded and the cache starts empty (logged as a warning).
        std::vector<std::byte> pipelineCacheData;

        /// Binary file read at device creation when pipelineCacheData is
        /// empty. A missing or unreadable file starts an empty cache.
        std::string pipelineCachePath;

        /// Debug: the frame loop reports VK_ERROR_DEVICE_LOST after this many
        /// frames, to exercise device recreation on a healthy device. 0 = off.
        std::uint32_t debugForceDeviceLostFrame = 0;

        /// Anisotropic filtering of the textures the TexturePool creates,
        /// clamped to the device limit. 1 = off. Process-wide because the
        /// pool is shared by every window.
        float textureAnisotropy = 16.0f;

        /// The WindowOptions a new window starts from: the built-in defaults
        /// with windowDefaultConfigure applied.
        [[nodiscard]] skr::Arc<WindowOptions> MakeWindowOptions() const
        {
            WindowOptionsBuilder builder;
            if (windowDefaultConfigure)
                windowDefaultConfigure(builder);
            return builder.Build();
        }
    };

} // namespace FREYA_NAMESPACE
