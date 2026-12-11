#include "Freya/Asset/ShaderCompiler.hpp"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <iterator>
#include <system_error>

#if defined(FREYA_HAS_SHADERC)
    #include <shaderc/shaderc.hpp>
#endif

namespace FREYA_NAMESPACE
{
    namespace fs    = std::filesystem;
    using SpirvView = std::span<const std::uint32_t>;

    namespace
    {
        struct StageExtension
        {
            std::string_view extension;
            ShaderStage      stage;
        };

        constexpr StageExtension kStageExtensions[] = {
            { ".vert", ShaderStage::Vertex },
            { ".frag", ShaderStage::Fragment },
            { ".comp", ShaderStage::Compute },
            { ".geom", ShaderStage::Geometry },
            { ".tesc", ShaderStage::TessControl },
            { ".tese", ShaderStage::TessEvaluation },
        };

        std::string ToLower(std::string text)
        {
            std::ranges::transform(text, text.begin(), [](unsigned char c) {
                return static_cast<char>(std::tolower(c));
            });
            return text;
        }

        bool ReadTextFile(const fs::path& path, std::string& out)
        {
            std::ifstream file(path, std::ios::binary);
            if (!file)
                return false;
            out.assign(std::istreambuf_iterator<char>(file),
                       std::istreambuf_iterator<char>());
            return !file.bad();
        }

        fs::path NormalizePath(const fs::path& path)
        {
            std::error_code ec;
            auto            canonical = fs::weakly_canonical(path, ec);
            return ec ? path.lexically_normal() : canonical;
        }

        void AddDependency(std::vector<fs::path>& deps, const fs::path& path)
        {
            if (std::ranges::find(deps, path) == deps.end())
                deps.push_back(path);
        }

        ShaderCompileResult FailedResult(std::string message)
        {
            ShaderCompileResult result;
            result.diagnostics = std::move(message);
            result.errorCount  = 1;
            return result;
        }

#if defined(FREYA_HAS_SHADERC)
        shaderc_shader_kind ToShaderKind(ShaderStage stage)
        {
            switch (stage)
            {
                case ShaderStage::Vertex:
                    return shaderc_vertex_shader;
                case ShaderStage::Fragment:
                    return shaderc_fragment_shader;
                case ShaderStage::Compute:
                    return shaderc_compute_shader;
                case ShaderStage::Geometry:
                    return shaderc_geometry_shader;
                case ShaderStage::TessControl:
                    return shaderc_tess_control_shader;
                case ShaderStage::TessEvaluation:
                    return shaderc_tess_evaluation_shader;
                case ShaderStage::Infer:
                    break;
            }
            return shaderc_glsl_infer_from_source;
        }

        shaderc_optimization_level ToOptimizationLevel(ShaderOptimization level)
        {
            switch (level)
            {
                case ShaderOptimization::None:
                    return shaderc_optimization_level_zero;
                case ShaderOptimization::Size:
                    return shaderc_optimization_level_size;
                case ShaderOptimization::Performance:
                    break;
            }
            return shaderc_optimization_level_performance;
        }

        /**
         * Resolves `#include` against the including file's directory
         * (quoted form only) and then the configured include directories,
         * recording every resolved file in the result's dependency list.
         */
        class FileIncluder final
            : public shaderc::CompileOptions::IncluderInterface
        {
          public:
            FileIncluder(std::vector<fs::path>  includeDirs,
                         std::vector<fs::path>* dependencies) :
                mIncludeDirs(std::move(includeDirs)),
                mDependencies(dependencies)
            {
            }

            shaderc_include_result* GetInclude(const char* requestedSource,
                                               shaderc_include_type type,
                                               const char* requestingSource,
                                               size_t /*includeDepth*/) override
            {
                auto           data = std::make_unique<IncludeData>();
                const fs::path requested(requestedSource);

                std::vector<fs::path> candidates;
                if (requested.is_absolute())
                    candidates.push_back(requested);
                else
                {
                    if (type == shaderc_include_type_relative)
                        candidates.push_back(
                            fs::path(requestingSource).parent_path() /
                            requested);
                    for (const auto& dir : mIncludeDirs)
                        candidates.push_back(dir / requested);
                }

                for (const auto& candidate : candidates)
                {
                    std::error_code ec;
                    if (!fs::is_regular_file(candidate, ec))
                        continue;
                    if (!ReadTextFile(candidate, data->content))
                        continue;

                    const auto resolved = NormalizePath(candidate);
                    data->name          = resolved.generic_string();
                    AddDependency(*mDependencies, resolved);
                    return Own(std::move(data));
                }

                // Empty source_name signals failure; content is the message.
                data->content = "cannot find include file \"" +
                                std::string(requestedSource) + "\"";
                return Own(std::move(data));
            }

            void ReleaseInclude(shaderc_include_result* result) override
            {
                // Re-own the pointer handed out by Own(); freed on scope exit.
                std::unique_ptr<IncludeData> owned(
                    static_cast<IncludeData*>(result->user_data));
            }

          private:
            struct IncludeData
            {
                shaderc_include_result result {};
                std::string            name;
                std::string            content;

                shaderc_include_result* Fill()
                {
                    result.source_name        = name.c_str();
                    result.source_name_length = name.size();
                    result.content            = content.c_str();
                    result.content_length     = content.size();
                    result.user_data          = this;
                    return &result;
                }
            };

            // Ownership passes to shaderc until ReleaseInclude is called.
            static shaderc_include_result* Own(std::unique_ptr<IncludeData> d)
            {
                return d.release()->Fill();
            }

            std::vector<fs::path>  mIncludeDirs;
            std::vector<fs::path>* mDependencies;
        };
#endif
    } // namespace

    struct ShaderCompiler::Impl
    {
#if defined(FREYA_HAS_SHADERC)
        // shaderc compilers may be used from several threads at once.
        shaderc::Compiler compiler;
#endif

        ShaderCompileResult Compile(std::string_view            source,
                                    std::string_view            sourceName,
                                    const ShaderCompileOptions& options,
                                    ShaderCompileResult         result) const
        {
#if defined(FREYA_HAS_SHADERC)
            if (!compiler.IsValid())
                return FailedResult("shaderc compiler failed to initialize");

            auto stage = options.stage;
            if (stage == ShaderStage::Infer)
                stage = StageFromPath(fs::path(sourceName));

            shaderc::CompileOptions compileOptions;
            compileOptions.SetSourceLanguage(shaderc_source_language_glsl);
            compileOptions.SetTargetEnvironment(shaderc_target_env_vulkan,
                                                shaderc_env_version_vulkan_1_3);
            compileOptions.SetOptimizationLevel(
                ToOptimizationLevel(options.optimization));
            if (options.debugInfo)
                compileOptions.SetGenerateDebugInfo();
            if (options.warningsAsErrors)
                compileOptions.SetWarningsAsErrors();
            for (const auto& define : options.defines)
            {
                if (define.value.empty())
                    compileOptions.AddMacroDefinition(define.name);
                else
                    compileOptions.AddMacroDefinition(define.name,
                                                      define.value);
            }
            compileOptions.SetIncluder(std::make_unique<FileIncluder>(
                options.includeDirs, &result.dependencies));

            const std::string name(sourceName);
            const auto        compiled = compiler.CompileGlslToSpv(
                source.data(), source.size(), ToShaderKind(stage), name.c_str(),
                options.entryPoint.c_str(), compileOptions);

            result.diagnostics  = compiled.GetErrorMessage();
            result.warningCount = compiled.GetNumWarnings();
            result.errorCount   = compiled.GetNumErrors();

            if (compiled.GetCompilationStatus() ==
                shaderc_compilation_status_success)
                result.spirv.assign(compiled.cbegin(), compiled.cend());
            else if (result.errorCount == 0)
                result.errorCount = 1; // e.g. stage could not be inferred

            return result;
#else
            (void) source;
            (void) sourceName;
            (void) options;
            (void) result;
            return FailedResult(
                "Freya was built without shaderc "
                "(FREYA_ENABLE_SHADER_COMPILER=OFF); runtime shader "
                "compilation is unavailable");
#endif
        }
    };

    ShaderCompiler::ShaderCompiler() : mImpl(std::make_unique<Impl>())
    {
    }

    ShaderCompiler::~ShaderCompiler() = default;

    bool ShaderCompiler::IsAvailable() noexcept
    {
#if defined(FREYA_HAS_SHADERC)
        return true;
#else
        return false;
#endif
    }

    ShaderStage ShaderCompiler::StageFromPath(const fs::path& path)
    {
        auto name = path.filename();
        if (ToLower(name.extension().string()) == ".glsl")
            name = name.stem(); // "wave.frag.glsl" → "wave.frag"

        const auto extension = ToLower(name.extension().string());
        for (const auto& entry : kStageExtensions)
        {
            if (extension == entry.extension)
                return entry.stage;
        }
        return ShaderStage::Infer;
    }

    bool ShaderCompiler::IsSourcePath(const fs::path& path)
    {
        return StageFromPath(path) != ShaderStage::Infer;
    }

    ShaderCompileResult ShaderCompiler::Compile(
        std::string_view source, std::string_view sourceName,
        const ShaderCompileOptions& options) const
    {
        return mImpl->Compile(source, sourceName, options, {});
    }

    ShaderCompileResult ShaderCompiler::CompileFile(
        const fs::path& path, const ShaderCompileOptions& options) const
    {
        std::string source;
        if (!ReadTextFile(path, source))
            return FailedResult(
                "cannot read shader source \"" + path.generic_string() + "\"");

        const auto          resolved = NormalizePath(path);
        ShaderCompileResult seed;
        seed.dependencies.push_back(resolved);
        return mImpl->Compile(source, resolved.generic_string(), options,
                              std::move(seed));
    }

    bool ShaderCompiler::WriteSpirv(const fs::path& out, SpirvView spirv)
    {
        std::error_code ec;
        if (out.has_parent_path())
            fs::create_directories(out.parent_path(), ec);

        std::ofstream file(out, std::ios::binary | std::ios::trunc);
        if (!file)
            return false;
        file.write(reinterpret_cast<const char*>(spirv.data()),
                   static_cast<std::streamsize>(spirv.size_bytes()));
        return static_cast<bool>(file);
    }

} // namespace FREYA_NAMESPACE
