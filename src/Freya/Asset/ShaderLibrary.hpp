#pragma once

#include "Freya/Asset/ShaderCompiler.hpp"
#include "Freya/FreyaOptions.hpp"

#include <Skirnir/Skirnir.hpp>

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace FREYA_NAMESPACE
{
    struct FreyaOptionsTemplate;

    /**
     * @brief Process-wide SPIR-V provider behind ShaderModuleBuilder.
     *
     * Resolves a requested shader path to SPIR-V:
     *   1. `<shaderRoot>/rel.spv` with `<shaderSourceRoot>/rel` present →
     *      compile that GLSL source;
     *   2. a GLSL source path (`.vert`, `.frag`, ...) → compile it;
     *   3. otherwise read the `.spv` binary.
     *
     * Results are cached per file together with the modification time of
     * every file they came from (source + includes, or the `.spv`), so the
     * same shader used by several passes / windows compiles once, and
     * PollChanges can tell which ones changed on disk.
     */
    class ShaderLibrary
    {
      public:
        ShaderLibrary(const skr::Arc<ShaderCompiler>&             compiler,
                      const skr::Arc<FreyaOptionsTemplate>&       options,
                      const skr::Arc<skr::Logger<ShaderLibrary>>& logger);

        /**
         * @brief SPIR-V for @p requestedPath; empty on failure (logged).
         *
         * When a cached GLSL shader fails to recompile, its last good
         * SPIR-V is returned instead so a running app keeps working.
         */
        [[nodiscard]] std::vector<std::uint32_t> Load(
            const std::string& requestedPath);

        /**
         * @brief Throttled check for changed shader files (hot reload).
         *
         * Recompiles / re-reads every stale entry. Returns true when at
         * least one shader picked up new SPIR-V, i.e. pipelines should be
         * rebuilt. Shaders that fail keep their last good SPIR-V, so the
         * rebuild never sees a broken module. Always false when hot reload
         * is disabled.
         */
        [[nodiscard]] bool PollChanges();

        /**
         * @brief Recompile / re-read every cached shader regardless of
         * timestamps. Returns false if any failed (failures are logged).
         */
        [[nodiscard]] bool ReloadAll();

        [[nodiscard]] bool HotReloadEnabled() const { return mHotReload; }

      private:
        using FileStamps = std::vector<
            std::pair<std::filesystem::path, std::filesystem::file_time_type>>;

        struct Entry
        {
            std::filesystem::path      file;
            bool                       isSource = false;
            std::vector<std::uint32_t> spirv;
            FileStamps                 stamps;
            /// Stamps of the last failed attempt, so one broken save is
            /// reported once instead of on every poll.
            FileStamps failedStamps;
        };

        std::filesystem::path resolve(const std::string& requestedPath,
                                      bool&              isSource) const;
        bool                  refresh(Entry& entry, bool force);
        bool                  isStale(const Entry& entry) const;
        FileStamps            currentStamps(const Entry& entry) const;

        skr::Arc<ShaderCompiler>               mCompiler;
        skr::Arc<skr::Logger<ShaderLibrary>>   mLogger;
        std::filesystem::path                  mShaderRoot;
        std::filesystem::path                  mSourceRoot;
        ShaderCompileOptions                   mCompileOptions;
        bool                                   mHotReload = false;
        std::mutex                             mMutex;
        std::unordered_map<std::string, Entry> mEntries;
        std::chrono::steady_clock::time_point  mLastPoll;
    };

} // namespace FREYA_NAMESPACE
