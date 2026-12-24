#pragma once

#include "Freya/Config.hpp"
#include "Freya/Export.hpp"

#include <Skirnir/Skirnir.hpp>

#include <cstdint>
#include <filesystem>
#include <functional>
#include <span>
#include <string>
#include <string_view>

namespace FREYA_NAMESPACE
{
    class Window;

    enum class FileDialogKind : std::uint8_t
    {
        OpenFile,
        SaveFile,
        OpenFolder,
    };

    struct FileDialogFilter
    {
        std::string_view name;    ///< "Images"
        std::string_view pattern; ///< "png;jpg", or "*"
    };

    /**
     * @brief Non-blocking native file dialog.
     *
     * The OS answers on another thread. The answer is stored and the callback
     * runs inside Poll(), on the thread that calls it: poll once per frame
     * from Update(). Destroying the object drops a pending answer.
     */
    class FRA_API FileDialog
    {
      public:
        /// @p path is empty when the user cancelled or the dialog failed.
        using Callback = std::function<void(const std::filesystem::path& path)>;

        FileDialog();
        ~FileDialog();

        FileDialog(const FileDialog&)            = delete;
        FileDialog& operator=(const FileDialog&) = delete;

        /// True between Show and the Poll that delivers the answer.
        [[nodiscard]] bool Busy() const;

        /**
         * @brief Opens a dialog. Does nothing while Busy().
         * @param window   Parent of the dialog, may be nullptr
         * @param filters  Copied; ignored for OpenFolder
         * @param location UTF-8 start directory or file, may be empty
         */
        void Show(FileDialogKind kind, const Window* window,
                  std::span<const FileDialogFilter> filters,
                  std::string_view location, Callback callback);

        void Poll();

      private:
        struct State;

        skr::Arc<State> mState;
    };
} // namespace FREYA_NAMESPACE
