#include "Freya/Asset/ShaderLibrary.hpp"

#include "Freya/Core/Platform/WindowConfigContext.hpp"

#include <fstream>
#include <system_error>

namespace FREYA_NAMESPACE
{
    namespace fs = std::filesystem;

    namespace
    {
        constexpr std::uint32_t kSpirvMagic   = 0x07230203u;
        constexpr auto          kPollInterval = std::chrono::milliseconds(250);

        fs::path NormalizePath(const fs::path& path)
        {
            std::error_code ec;
            auto            canonical = fs::weakly_canonical(path, ec);
            return ec ? path.lexically_normal() : canonical;
        }

        bool IsRegularFile(const fs::path& path)
        {
            std::error_code ec;
            return fs::is_regular_file(path, ec);
        }

        bool ReadSpirvFile(const fs::path&             path,
                           std::vector<std::uint32_t>& out,
                           std::string&                error)
        {
            std::ifstream file(path, std::ios::binary | std::ios::ate);
            if (!file)
            {
                error = "cannot open shader file";
                return false;
            }

            const auto size = static_cast<std::size_t>(file.tellg());
            if (size == 0 || size % sizeof(std::uint32_t) != 0)
            {
                error = "file size is not a multiple of 4 bytes";
                return false;
            }

            out.resize(size / sizeof(std::uint32_t));
            file.seekg(0);
            file.read(reinterpret_cast<char*>(out.data()),
                      static_cast<std::streamsize>(size));
            if (!file || out.front() != kSpirvMagic)
            {
                error = "not a SPIR-V binary";
                out.clear();
                return false;
            }
            return true;
        }

        /// The logger escapes control characters, so multi-line compiler
        /// output is logged one line at a time.
        template <typename LogLine>
        void ForEachLine(const std::string& text, LogLine&& log)
        {
            std::size_t start = 0;
            while (start < text.size())
            {
                auto end = text.find('\n', start);
                if (end == std::string::npos)
                    end = text.size();
                if (end > start)
                    log(std::string_view(text).substr(start, end - start));
                start = end + 1;
            }
        }

        /// Path of @p path below @p root, or empty if it is not below it.
        fs::path RelativeTo(const fs::path& path, const fs::path& root)
        {
            if (root.empty())
                return {};
            const auto rel = NormalizePath(path).lexically_relative(root);
            if (rel.empty() || *rel.begin() == "..")
                return {};
            return rel;
        }
    } // namespace

    ShaderLibrary::ShaderLibrary(
        const skr::Arc<ShaderCompiler>&             compiler,
        const skr::Arc<FreyaOptionsTemplate>&       options,
        const skr::Arc<skr::Logger<ShaderLibrary>>& logger) :
        mCompiler(compiler), mLogger(logger)
    {
        const auto& opts = *options->options;
        mShaderRoot      = NormalizePath(opts.shaderRoot);
        if (!opts.shaderSourceRoot.empty())
            mSourceRoot = NormalizePath(opts.shaderSourceRoot);
        mHotReload = opts.shaderHotReload;

        // Mirrors cmake/CompileShaders.cmake: the including file's own
        // directory (implicit for quoted includes), the root, and the
        // shared Include/ directory, for both the source and SPIR-V roots
        // so GLSL dropped next to the .spv files resolves too.
        for (const auto& root : { mSourceRoot, mShaderRoot })
        {
            if (root.empty())
                continue;
            mCompileOptions.includeDirs.push_back(root);
            mCompileOptions.includeDirs.push_back(root / "Include");
        }
        mCompileOptions.optimization = ShaderOptimization::Performance;

        if (!mSourceRoot.empty() && !fs::is_directory(mSourceRoot))
            mLogger->LogWarning("Shader source root '{}' does not exist",
                                mSourceRoot.generic_string());

        if ((mHotReload || !mSourceRoot.empty()) &&
            !ShaderCompiler::IsAvailable())
            mLogger->LogWarning(
                "Shader source root / hot reload requested, but Freya was "
                "built without shaderc (FREYA_ENABLE_SHADER_COMPILER=OFF). "
                "Only .spv files will load.");
    }

    fs::path ShaderLibrary::resolve(const std::string& requestedPath,
                                    bool&              isSource) const
    {
        const fs::path requested(requestedPath);

        if (!mSourceRoot.empty() && ShaderCompiler::IsAvailable())
        {
            if (auto rel = RelativeTo(requested, mShaderRoot); !rel.empty())
            {
                auto candidate = mSourceRoot / rel;
                if (candidate.extension() == ".spv")
                    candidate.replace_extension(); // y.frag.spv → y.frag
                if (ShaderCompiler::IsSourcePath(candidate) &&
                    IsRegularFile(candidate))
                {
                    isSource = true;
                    return NormalizePath(candidate);
                }
            }
        }

        isSource = ShaderCompiler::IsSourcePath(requested);
        if (isSource && !IsRegularFile(requested) && !mSourceRoot.empty())
        {
            // A GLSL path given relative to shaderRoot that only exists in
            // the source tree.
            if (auto rel = RelativeTo(requested, mShaderRoot); !rel.empty())
            {
                if (auto candidate = mSourceRoot / rel;
                    IsRegularFile(candidate))
                    return NormalizePath(candidate);
            }
        }
        return NormalizePath(requested);
    }

    ShaderLibrary::FileStamps ShaderLibrary::currentStamps(
        const Entry& entry) const
    {
        FileStamps stamps;
        stamps.reserve(entry.stamps.size());
        for (const auto& [path, _] : entry.stamps)
        {
            std::error_code ec;
            const auto      time = fs::last_write_time(path, ec);
            stamps.emplace_back(path, ec ? fs::file_time_type::min() : time);
        }
        return stamps;
    }

    bool ShaderLibrary::isStale(const Entry& entry) const
    {
        if (entry.stamps.empty())
            return true;
        return currentStamps(entry) != entry.stamps;
    }

    bool ShaderLibrary::refresh(Entry& entry, bool force)
    {
        if (!force && !entry.spirv.empty() && !isStale(entry))
            return true;

        // Watch the files that produced the last good result; a failed
        // attempt is remembered by its stamps so it is reported once.
        const auto attemptStamps =
            entry.stamps.empty() ? FileStamps {} : currentStamps(entry);
        if (!force && !attemptStamps.empty() &&
            attemptStamps == entry.failedStamps)
            return false;

        const auto name = entry.file.generic_string();

        if (entry.isSource)
        {
            auto result = mCompiler->CompileFile(entry.file, mCompileOptions);
            if (!result)
            {
                entry.failedStamps = attemptStamps;
                mLogger->LogError("Shader compilation failed: {}", name);
                ForEachLine(result.diagnostics, [&](std::string_view line) {
                    mLogger->LogError("  {}", line);
                });
                return false;
            }
            if (result.warningCount > 0)
            {
                mLogger->LogWarning("Shader compiled with warnings: {}", name);
                ForEachLine(result.diagnostics, [&](std::string_view line) {
                    mLogger->LogWarning("  {}", line);
                });
            }

            entry.spirv = std::move(result.spirv);
            entry.stamps.clear();
            for (const auto& dep : result.dependencies)
                entry.stamps.emplace_back(dep, fs::file_time_type {});
        }
        else
        {
            std::vector<std::uint32_t> words;
            std::string                error;
            if (!ReadSpirvFile(entry.file, words, error))
            {
                entry.failedStamps = attemptStamps;
                mLogger->LogError("Failed to load shader {}: {}", name, error);
                return false;
            }
            entry.spirv  = std::move(words);
            entry.stamps = { { entry.file, fs::file_time_type {} } };
        }

        entry.stamps = currentStamps(entry);
        entry.failedStamps.clear();
        return true;
    }

    std::vector<std::uint32_t> ShaderLibrary::Load(
        const std::string& requestedPath)
    {
        bool       isSource = false;
        const auto file     = resolve(requestedPath, isSource);

        std::scoped_lock lock(mMutex);

        auto [it, inserted] = mEntries.try_emplace(file.generic_string());
        auto& entry         = it->second;
        if (inserted)
        {
            entry.file     = file;
            entry.isSource = isSource;
            mLogger->LogTrace("Loading shader {} ({})", file.generic_string(),
                              isSource ? "GLSL, runtime compile" : "SPIR-V");
        }

        if (!refresh(entry, false) && !entry.spirv.empty())
            mLogger->LogWarning("Keeping the last good SPIR-V for {}",
                                file.generic_string());

        if (entry.spirv.empty() && inserted)
            mEntries.erase(it); // retry from scratch on the next request

        auto found = mEntries.find(file.generic_string());
        return found != mEntries.end() ? found->second.spirv
                                       : std::vector<std::uint32_t> {};
    }

    bool ShaderLibrary::PollChanges()
    {
        if (!mHotReload)
            return false;

        const auto now = std::chrono::steady_clock::now();
        if (now - mLastPoll < kPollInterval)
            return false;
        mLastPoll = now;

        std::scoped_lock lock(mMutex);

        // A shader that fails keeps serving its last good SPIR-V (see
        // Load), so a rebuild is safe whenever anything recompiled.
        bool changed = false;
        for (auto& [key, entry] : mEntries)
        {
            if (!isStale(entry) || currentStamps(entry) == entry.failedStamps)
                continue; // unchanged, or still broken and already reported
            if (refresh(entry, false))
            {
                changed = true;
                mLogger->LogInformation("Shader reloaded: {}", key);
            }
        }
        return changed;
    }

    bool ShaderLibrary::ReloadAll()
    {
        std::scoped_lock lock(mMutex);

        bool ok = true;
        for (auto& [key, entry] : mEntries)
            ok = refresh(entry, true) && ok;
        return ok;
    }

} // namespace FREYA_NAMESPACE
