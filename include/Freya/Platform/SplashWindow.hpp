#pragma once

#include "Freya/Config.hpp"
#include "Freya/Export.hpp"

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>

namespace FREYA_NAMESPACE
{
    struct SplashDesc
    {
        std::string   title;
        std::uint32_t width  = 480; ///< At 100% display scale
        std::uint32_t height = 300;
    };

    struct SplashColor
    {
        std::uint8_t r = 0;
        std::uint8_t g = 0;
        std::uint8_t b = 0;
        std::uint8_t a = 255;
    };

    /**
     * @brief Small borderless window painted on the CPU, shown while the
     * renderer starts. Usable before the application is built.
     *
     * Coordinates are in units of 100% display scale. With FREYA_HEADLESS set
     * no window opens and every call does nothing.
     */
    class FRA_API SplashWindow
    {
      public:
        explicit SplashWindow(const SplashDesc& desc);
        ~SplashWindow();

        SplashWindow(const SplashWindow&)            = delete;
        SplashWindow& operator=(const SplashWindow&) = delete;

        [[nodiscard]] bool IsOpen() const;

        void Fill(float x, float y, float width, float height,
                  SplashColor color);
        /// Draws an image file (PNG, JPEG...) scaled into the rectangle.
        void Image(const std::string& path, float x, float y, float width,
                   float height);
        /// ASCII text centered horizontally, from a TrueType file.
        void CenteredText(const std::string& fontPath, std::string_view text,
                          float pixelHeight, float baseline, SplashColor color);
        /// Puts what was drawn on screen.
        void Present();
        void Close();

      private:
        struct Impl;

        std::unique_ptr<Impl> mImpl;
    };
} // namespace FREYA_NAMESPACE
