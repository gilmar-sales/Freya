#pragma once

#include "Freya/Export.hpp"

#include "Freya/Config.hpp"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace FREYA_NAMESPACE
{
    /**
     * @brief Pipeline stage a GLSL source is compiled for.
     *
     * `Infer` picks the stage from the file extension (`.vert`, `.frag`,
     * `.comp`, `.geom`, `.tesc`, `.tese`, also with a trailing `.glsl`) or,
     * for in-memory sources, from a `#pragma shader_stage(...)` line.
     */
    enum class ShaderStage : std::uint8_t
    {
        Infer,
        Vertex,
        Fragment,
        Compute,
        Geometry,
        TessControl,
        TessEvaluation,
    };

    enum class ShaderOptimization : std::uint8_t
    {
        None,
        Size,
        Performance,
    };

    /// `#define name value` injected before the source (value may be empty).
    struct ShaderMacro
    {
        std::string name;
        std::string value;
    };

    struct ShaderCompileOptions
    {
        ShaderStage        stage        = ShaderStage::Infer;
        ShaderOptimization optimization = ShaderOptimization::Performance;
        /// Searched, in order, for `#include <...>` and, after the
        /// including file's own directory, for `#include "..."`.
        std::vector<std::filesystem::path> includeDirs;
        std::vector<ShaderMacro>           defines;
        std::string                        entryPoint = "main";
        /// Emit OpDebug* / OpName (for RenderDoc etc.).
        bool debugInfo        = false;
        bool warningsAsErrors = false;
    };

    struct ShaderCompileResult
    {
        /// SPIR-V words; empty on failure.
        std::vector<std::uint32_t> spirv;
        /// Compiler warnings and errors as reported by glslang.
        std::string diagnostics;
        /// Main source file (when compiled from a file) followed by every
        /// file pulled in through `#include`, de-duplicated.
        std::vector<std::filesystem::path> dependencies;
        std::size_t                        warningCount = 0;
        std::size_t                        errorCount   = 0;

        [[nodiscard]] bool Succeeded() const
        {
            return errorCount == 0 && !spirv.empty();
        }

        explicit operator bool() const { return Succeeded(); }
    };

    /**
     * @brief Runtime GLSL → SPIR-V compiler (shaderc), Vulkan 1.3 target.
     *
     * Usable standalone (`fra::ShaderCompiler compiler;`) or resolved from
     * the root service provider, where Freya registers one singleton.
     * Compile calls are thread-safe.
     *
     * When Freya is configured with `-DFREYA_ENABLE_SHADER_COMPILER=OFF`,
     * IsAvailable() returns false and every compile fails with a diagnostic.
     *
     * @code
     * fra::ShaderCompiler compiler;
     * auto result = compiler.CompileFile("Shaders/MyPost/wave.frag",
     *                                    { .includeDirs = { "Shaders" } });
     * if (!result)
     *     std::println(stderr, "{}", result.diagnostics);
     * @endcode
     *
     * Most applications do not need to call this directly: any shader path
     * handed to Freya (post-process, material / lighting techniques) may
     * name a GLSL source instead of a `.spv`, and Freya compiles it on load.
     * See EngineOptionsBuilder::SetShaderSourceRoot and SetShaderHotReload.
     */
    class FRA_API ShaderCompiler
    {
      public:
        ShaderCompiler();
        ~ShaderCompiler();

        ShaderCompiler(const ShaderCompiler&)            = delete;
        ShaderCompiler& operator=(const ShaderCompiler&) = delete;

        /// False when Freya was built without shaderc.
        [[nodiscard]] static bool IsAvailable() noexcept;

        /// Stage implied by @p path's extension, or Infer if unknown.
        [[nodiscard]] static ShaderStage StageFromPath(
            const std::filesystem::path& path);

        /// True when @p path names a GLSL source Freya can compile
        /// (known stage extension), false for `.spv` and anything else.
        [[nodiscard]] static bool IsSourcePath(
            const std::filesystem::path& path);

        /**
         * @brief Compile GLSL held in memory.
         * @param source     GLSL text.
         * @param sourceName Name used in diagnostics and as the base for
         *                   relative `#include "..."` lookups (a file path
         *                   gives includes next to it).
         */
        [[nodiscard]] ShaderCompileResult Compile(
            std::string_view source, std::string_view sourceName,
            const ShaderCompileOptions& options = {}) const;

        /// Read @p path and compile it. The file's directory is searched
        /// first for quoted includes.
        [[nodiscard]] ShaderCompileResult CompileFile(
            const std::filesystem::path& path,
            const ShaderCompileOptions&  options = {}) const;

        /// Write @p spirv to @p path as a binary `.spv` file.
        static bool WriteSpirv(const std::filesystem::path& path,
                               std::span<const std::uint32_t>
                                   spirv);

      private:
        struct Impl;
        std::unique_ptr<Impl> mImpl;
    };

} // namespace FREYA_NAMESPACE
