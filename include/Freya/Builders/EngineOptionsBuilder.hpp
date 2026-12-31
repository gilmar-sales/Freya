#pragma once

#include "Freya/Export.hpp"

#include "Freya/Builders/WindowOptionsBuilder.hpp"
#include "Freya/EngineOptions.hpp"

#include <Skirnir/Skirnir.hpp>

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>

namespace FREYA_NAMESPACE
{
    /**
     * @brief Fluent builder for EngineOptions (process-wide settings).
     *
     * Derives from WindowOptionsBuilder, so the window settings (title,
     * size, render flags, ...) are available on the same object. Chain the
     * engine setters before the window setters: a window setter returns
     * WindowOptionsBuilder&, which has no engine setters.
     *
     * CreateWindow takes a plain WindowOptionsBuilder, so engine settings
     * cannot be changed per window.
     */
    class FRA_API EngineOptionsBuilder : public WindowOptionsBuilder
    {
      public:
        EngineOptionsBuilder();

        /// Root of the compiled SPIR-V shaders, shared by every window (see
        /// EngineOptions::shaderRoot).
        EngineOptionsBuilder& SetShaderRoot(const std::string& shaderRoot);

        /// GLSL source tree compiled at runtime in place of the matching
        /// `.spv` under the shader root (see EngineOptions::shaderSourceRoot).
        EngineOptionsBuilder& SetShaderSourceRoot(
            const std::string& shaderSourceRoot);

        /// Rebuild pipelines when a loaded shader file changes (see
        /// EngineOptions::shaderHotReload).
        EngineOptionsBuilder& SetShaderHotReload(bool enabled = true);

        /// Seeds the pipeline cache with a blob from SavePipelineCache().
        EngineOptionsBuilder& SetPipelineCacheData(
            std::span<const std::byte> data);

        /// Seeds the pipeline cache from a binary file (see
        /// EngineOptions::pipelineCachePath).
        EngineOptionsBuilder& SetPipelineCachePath(const std::string& path);

        /// Debug: simulate device loss after @p frame frames (0 disables).
        EngineOptionsBuilder& SetDebugForceDeviceLostFrame(std::uint32_t frame);

        /// Anisotropic filtering of pool textures, 1 (off) to 16 (see
        /// EngineOptions::textureAnisotropy).
        EngineOptionsBuilder& SetTextureAnisotropy(float anisotropy);

        /// Builds the engine options. The window defaults are the options
        /// built so far by the WindowOptionsBuilder part.
        skr::Arc<EngineOptions> Build();

      private:
        skr::Arc<EngineOptions> mEngineOptions;
    };
} // namespace FREYA_NAMESPACE
