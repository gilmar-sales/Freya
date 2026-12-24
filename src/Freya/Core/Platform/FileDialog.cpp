#include "Freya/Platform/FileDialog.hpp"

#include "Freya/Core/Window.hpp"

#include <SDL3/SDL.h>

#include <atomic>
#include <memory>
#include <string>
#include <vector>

namespace FREYA_NAMESPACE
{
    // Shared with the OS callback, which may outlive the FileDialog. The
    // callback thread writes only `path` and `ready`.
    struct FileDialog::State
    {
        // SDL reads the filters and location until it answers.
        std::vector<std::string>          names;
        std::vector<std::string>          patterns;
        std::vector<SDL_DialogFileFilter> filters;
        std::string                       location;

        std::u8string     path;
        std::atomic<bool> ready { false };
        Callback          callback;

        static void SDLCALL Complete(void*              userdata,
                                     const char* const* files, int) noexcept
        {
            const std::unique_ptr<skr::Arc<State>> request(
                static_cast<skr::Arc<State>*>(userdata));
            State& state = **request;
            if (files && files[0])
            {
                try
                {
                    const std::string_view source(files[0]);
                    state.path.assign(source.begin(), source.end());
                }
                catch (const std::bad_alloc&)
                {
                    // Deliver a cancellation instead.
                }
            }
            state.ready.store(true, std::memory_order_release);
        }
    };

    FileDialog::FileDialog() = default;

    FileDialog::~FileDialog()
    {
        // Release the captures on this thread, not on the OS callback's.
        if (mState)
            mState->callback = nullptr;
    }

    bool FileDialog::Busy() const
    {
        return static_cast<bool>(mState);
    }

    void FileDialog::Show(const FileDialogKind kind, const Window* window,
                          const std::span<const FileDialogFilter> filters,
                          const std::string_view location, Callback callback)
    {
        if (Busy())
            return;

        auto state      = skr::MakeArc<State>();
        state->location = location;
        state->callback = std::move(callback);
        for (const auto& filter : filters)
        {
            state->names.emplace_back(filter.name);
            state->patterns.emplace_back(filter.pattern);
        }
        for (std::size_t i = 0; i < state->names.size(); ++i)
            state->filters.push_back(
                { state->names[i].c_str(), state->patterns[i].c_str() });

        auto* parent =
            window ? static_cast<SDL_Window*>(window->NativeWindow()) : nullptr;
        const char* initial =
            state->location.empty() ? nullptr : state->location.c_str();
        const auto* list =
            state->filters.empty() ? nullptr : state->filters.data();
        const auto count    = static_cast<int>(state->filters.size());
        auto*      userdata = new skr::Arc<State>(state);
        mState              = std::move(state);

        switch (kind)
        {
            case FileDialogKind::OpenFile:
                SDL_ShowOpenFileDialog(State::Complete, userdata, parent, list,
                                       count, initial, false);
                break;
            case FileDialogKind::SaveFile:
                SDL_ShowSaveFileDialog(State::Complete, userdata, parent, list,
                                       count, initial);
                break;
            case FileDialogKind::OpenFolder:
                SDL_ShowOpenFolderDialog(State::Complete, userdata, parent,
                                         initial, false);
                break;
        }
    }

    void FileDialog::Poll()
    {
        if (!mState || !mState->ready.load(std::memory_order_acquire))
            return;
        // Released first: the callback may open another dialog.
        const auto state = std::move(mState);
        mState           = nullptr;
        if (state->callback)
            state->callback(std::filesystem::path(state->path));
    }
} // namespace FREYA_NAMESPACE
