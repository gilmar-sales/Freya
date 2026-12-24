#pragma once

#include "Freya/Config.hpp"
#include "Freya/Export.hpp"

#include <cstdint>
#include <filesystem>
#include <string>

namespace FREYA_NAMESPACE
{
    enum class UserFolderKind : std::uint8_t
    {
        Home,
        Desktop,
        Documents,
        Downloads,
        Music,
        Pictures,
        Videos,
    };

    /// OS directories. Usable before the application is built.
    class FRA_API Paths
    {
      public:
        /// Writable per-user directory of an application, created on demand.
        /// Empty on failure.
        [[nodiscard]] static std::filesystem::path PrefPath(
            const std::string& organization, const std::string& application);

        /// Empty when the OS has no such folder.
        [[nodiscard]] static std::filesystem::path UserFolder(
            UserFolderKind kind);
    };
} // namespace FREYA_NAMESPACE
