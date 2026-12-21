#pragma once

#include "Freya/Config.hpp"

#ifdef NDEBUG
constexpr bool enableValidationLayers = false;
#else
constexpr bool enableValidationLayers = true;
#endif

#include "Freya/Math/Math.hpp"
