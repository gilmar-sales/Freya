#pragma once

#include "Freya/Platform/Display.hpp"

#include <SDL3/SDL.h>

namespace FREYA_NAMESPACE
{
    /// Zeroed DisplayInfo (id 0) for an invalid id.
    DisplayInfo MakeDisplayInfo(SDL_DisplayID id);

    /// Framebuffer-pixel rect to SDL_SetTextInputArea's window units.
    void SetSdlTextInputArea(SDL_Window* window, const ScreenRect& area);
} // namespace FREYA_NAMESPACE
