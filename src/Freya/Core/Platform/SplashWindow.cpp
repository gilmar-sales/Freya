#include "Freya/Platform/SplashWindow.hpp"

#include "Freya/Vendor/stb_image.h"
#include "Freya/Vendor/stb_truetype.h"

#include <SDL3/SDL.h>

#include <cmath>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <vector>

namespace FREYA_NAMESPACE
{
    struct SplashWindow::Impl
    {
        SDL_Window* window      = nullptr;
        bool        initialized = false;
        float       width       = 0.f; // design units

        SDL_Surface* Surface() const
        {
            return window ? SDL_GetWindowSurface(window) : nullptr;
        }

        float Unit(const SDL_Surface* surface) const
        {
            return static_cast<float>(surface->w) / width;
        }

        static int Round(const float value)
        {
            return static_cast<int>(std::lround(value));
        }

        static SDL_Rect Rect(const float x, const float y, const float w,
                             const float h, const float unit)
        {
            return { Round(x * unit), Round(y * unit), Round(w * unit),
                     Round(h * unit) };
        }
    };

    SplashWindow::SplashWindow(const SplashDesc& desc) :
        mImpl(std::make_unique<Impl>())
    {
        const char* headless = std::getenv("FREYA_HEADLESS");
        if ((headless && *headless && std::string_view(headless) != "0") ||
            desc.width == 0 || desc.height == 0)
            return;

        // Reference counted: balanced in Close, independent of the platform.
        if (!SDL_InitSubSystem(SDL_INIT_VIDEO))
            return;
        mImpl->initialized = true;
        mImpl->width       = static_cast<float>(desc.width);

        float scale = SDL_GetDisplayContentScale(SDL_GetPrimaryDisplay());
        if (scale <= 0.f)
            scale = 1.f;
        mImpl->window = SDL_CreateWindow(
            desc.title.c_str(),
            Impl::Round(static_cast<float>(desc.width) * scale),
            Impl::Round(static_cast<float>(desc.height) * scale),
            SDL_WINDOW_BORDERLESS | SDL_WINDOW_HIGH_PIXEL_DENSITY);
    }

    SplashWindow::~SplashWindow()
    {
        Close();
    }

    bool SplashWindow::IsOpen() const
    {
        return mImpl->window != nullptr;
    }

    void SplashWindow::Fill(const float x, const float y, const float width,
                            const float height, const SplashColor color)
    {
        if (auto* surface = mImpl->Surface())
        {
            const auto area =
                Impl::Rect(x, y, width, height, mImpl->Unit(surface));
            SDL_FillSurfaceRect(surface, &area,
                                SDL_MapSurfaceRGBA(surface, color.r, color.g,
                                                   color.b, color.a));
        }
    }

    void SplashWindow::Image(const std::string& path, const float x,
                             const float y, const float width,
                             const float height)
    {
        auto* target = mImpl->Surface();
        if (!target)
            return;

        int      w      = 0;
        int      h      = 0;
        stbi_uc* pixels = stbi_load(path.c_str(), &w, &h, nullptr, 4);
        if (!pixels)
            return;
        if (auto* image = SDL_CreateSurfaceFrom(w, h, SDL_PIXELFORMAT_RGBA32,
                                                pixels, w * 4))
        {
            const auto area =
                Impl::Rect(x, y, width, height, mImpl->Unit(target));
            SDL_BlitSurfaceScaled(image, nullptr, target, &area,
                                  SDL_SCALEMODE_LINEAR);
            SDL_DestroySurface(image);
        }
        stbi_image_free(pixels);
    }

    void SplashWindow::CenteredText(const std::string&     fontPath,
                                    const std::string_view text,
                                    const float            pixelHeight,
                                    const float            baseline,
                                    const SplashColor      color)
    {
        auto* target = mImpl->Surface();
        if (!target)
            return;

        std::ifstream                    file(fontPath, std::ios::binary);
        const std::vector<unsigned char> data {
            std::istreambuf_iterator<char>(file),
            std::istreambuf_iterator<char>()
        };
        stbtt_fontinfo font {};
        if (data.empty() || !stbtt_InitFont(&font, data.data(), 0))
            return;

        const float unit  = mImpl->Unit(target);
        const float scale = stbtt_ScaleForPixelHeight(&font, pixelHeight * unit);
        const auto  advanceOf = [&](const char character) {
            int advance = 0;
            stbtt_GetCodepointHMetrics(&font, character, &advance, nullptr);
            return static_cast<float>(advance) * scale;
        };

        float total = 0.f;
        for (const char character : text)
            total += advanceOf(character);

        float x = (static_cast<float>(target->w) - total) * 0.5f;
        for (const char character : text)
        {
            int            w = 0, h = 0, offsetX = 0, offsetY = 0;
            unsigned char* coverage = stbtt_GetCodepointBitmap(
                &font, 0.f, scale, character, &w, &h, &offsetX, &offsetY);
            if (coverage)
            {
                std::vector<SDL_Color> glyph(
                    static_cast<std::size_t>(w) * static_cast<std::size_t>(h),
                    SDL_Color { color.r, color.g, color.b, color.a });
                for (std::size_t i = 0; i < glyph.size(); ++i)
                    glyph[i].a =
                        static_cast<Uint8>(coverage[i] * color.a / 255);
                if (auto* image = SDL_CreateSurfaceFrom(
                        w, h, SDL_PIXELFORMAT_RGBA32, glyph.data(), w * 4))
                {
                    const SDL_Rect area { Impl::Round(x) + offsetX,
                                          Impl::Round(baseline * unit) +
                                              offsetY,
                                          w, h };
                    SDL_BlitSurface(image, nullptr, target, &area);
                    SDL_DestroySurface(image);
                }
                stbtt_FreeBitmap(coverage, nullptr);
            }
            x += advanceOf(character);
        }
    }

    void SplashWindow::Present()
    {
        if (!mImpl->window)
            return;
        SDL_UpdateWindowSurface(mImpl->window);
        SDL_PumpEvents();
    }

    void SplashWindow::Close()
    {
        // SDL_Quit, run by the platform, already destroys windows and
        // subsystems; touching them afterwards is an error.
        const bool alive =
            mImpl->initialized && SDL_WasInit(SDL_INIT_VIDEO) != 0;
        if (alive && mImpl->window)
            SDL_DestroyWindow(mImpl->window);
        if (alive)
            SDL_QuitSubSystem(SDL_INIT_VIDEO);
        mImpl->window      = nullptr;
        mImpl->initialized = false;
    }
} // namespace FREYA_NAMESPACE
