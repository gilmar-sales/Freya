#pragma once

/**
 * @file UiGpu.hpp
 * @brief Internal std430 UI instance layout (UiPass).
 */

#include "Freya/Core/UiDraw.hpp"

#include <cstdint>

#include "Freya/Math/Math.hpp"
namespace FREYA_NAMESPACE
{
    /**
     * @brief GPU instance (std430). Keep in sync with ui.vert.
     */
    struct UiGpuInstance
    {
        Vec4          rect { 0.f }; ///< xywh framebuffer / logical pixels
        Vec4          uvRect { 0.f, 0.f, 1.f, 1.f };
        Vec4          color { 1.f };
        std::uint32_t textureIndex = 0;
        UiFlags       flags        = UiFlags::None;
        float         rounding     = 0.f;
        float         borderWidth  = 0.f;
        float         clipMax      = 1.f;
        float         outlineWidth = 0.f;
        float         z            = 0.f;
        std::uint32_t maskIndex    = 0;
        Vec4          outlineColor { 0.f, 0.f, 0.f, 1.f };
        Vec4          materialParams {};
    };

    static_assert(sizeof(UiGpuInstance) == 112,
                  "UiGpuInstance must match GLSL std430");

    [[nodiscard]] inline UiGpuInstance ToUiGpu(const UiQuad& q)
    {
        UiGpuInstance g {};
        g.rect           = q.rect;
        g.uvRect         = q.uvRect;
        g.color          = q.color;
        g.textureIndex   = q.textureIndex;
        g.flags          = q.flags;
        g.rounding       = q.rounding;
        g.borderWidth    = q.borderWidth;
        g.clipMax        = q.clipMax;
        g.outlineWidth   = q.outlineWidth;
        g.z              = q.z;
        g.outlineColor   = q.outlineColor;
        g.maskIndex      = q.maskIndex;
        g.materialParams = q.materialParams;
        return g;
    }

} // namespace FREYA_NAMESPACE
