#pragma once

#include "Freya/Core/IPlatform.hpp"

#include <Skirnir/Skirnir.hpp>

#include <cstdint>
#include <unordered_map>

struct SDL_Cursor;
struct SDL_Window;

namespace FREYA_NAMESPACE
{
    /**
     * @brief SDL3 implementation of IPlatform.
     *
     * Owns SDL_Init / SDL_Quit and the Vulkan loader for the process.
     */
    class SdlPlatform final : public IPlatform
    {
      public:
        explicit SdlPlatform(const skr::Arc<skr::Logger<SdlPlatform>>& logger);
        ~SdlPlatform() override;

        SdlPlatform(const SdlPlatform&)            = delete;
        SdlPlatform& operator=(const SdlPlatform&) = delete;

        void* CreateNativeWindow(const NativeWindowDesc& desc,
                                 WindowOptions&          options) override;

        void DestroyNativeWindow(void* nativeWindow) override;

        void AttachWindow(void* nativeWindow, void* windowToken) override;

        void DetachWindow(void* nativeWindow) override;

        void PumpEvents() override;
        void WaitEvents() override;

        void StartTextInput(void* nativeWindow) override;
        void StopTextInput(void* nativeWindow) override;
        void SetSystemCursor(SystemCursor cursor) override;

        void SetTextInputArea(void*             nativeWindow,
                              const ScreenRect& area) override;
        void SetCursorVisible(bool visible) override;
        bool SetCustomCursor(std::span<const std::uint8_t> rgba,
                             std::uint32_t width, std::uint32_t height,
                             std::int32_t hotX, std::int32_t hotY) override;
        void ClearCustomCursor() override;

        void SetNativeEventObserver(NativeEventObserver observer,
                                    void*               user) override;

        [[nodiscard]] float GetDisplayContentScale(
            void* nativeWindow) const override;

      private:
        SDL_Cursor* ensureCursor(SystemCursor cursor);

        skr::Arc<skr::Logger<SdlPlatform>>       mLogger;
        std::unordered_map<std::uint32_t, void*> mWindowsById;
        NativeEventObserver                      mEventObserver = nullptr;
        void*                                    mEventUser     = nullptr;
        SDL_Cursor*                              mCursors[7] {};
        SystemCursor mCurrentCursor = SystemCursor::Arrow;
        SDL_Cursor*  mCustomCursor  = nullptr;
    };

} // namespace FREYA_NAMESPACE
