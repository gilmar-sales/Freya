#pragma once

#include "Freya/Export.hpp"

#include "Freya/Asset/FontAtlas.hpp"
#include "Freya/Core/UiDraw.hpp"
#include "Freya/Core/UiTypes.hpp"

#include <array>
#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include <glm/glm.hpp>

namespace FREYA_NAMESPACE
{
    enum class UiWidget
    {
        Button,
        Checkbox,
        Selectable,
        Panel,
        Header,
        Slider,
        Progress,
        ItemSlot,
        AbilitySlot,
        Toggle,
        Radio,
        TextInput,
        Window,
        ComboBox,
        Menu
    };

    struct UiSlotPaint
    {
        UiSprite         icon {};
        int              stackCount = 0;
        bool             dragging   = false;
        std::string_view hotkey {};
    };

    struct UiPaintContext
    {
        UiDraw&               draw;
        const struct UiStyle& style;
        UiWidget              widget;
        UiRect                rect;
        std::string_view      label;
        bool                  hovered, focused, pressed, disabled, selected;
        float                 transition;
        float                 time;
        float                 progress;
        std::string_view      variant;
        UiSlotPaint           slot {};
    };

    /**
     * @brief Game UI theme tokens (ImGui-style).
     */
    struct FRA_API UiStyle
    {
        std::array<glm::vec4, static_cast<std::size_t>(UiCol::COUNT)> colors {};
        std::array<float, static_cast<std::size_t>(UiVar::COUNT)>     vars {};

        const FontAtlas* font = nullptr;

        TextureHandle panelSlice {};
        TextureHandle buttonSlice {};
        glm::vec4     sliceMargins { 8.f, 8.f, 8.f, 8.f };

        // Runtime resources are not serialized. Return false for default paint.
        std::function<bool(const UiPaintContext&)> painter;

        [[nodiscard]] static UiStyle Default();
        void                         ApplyHighContrast();

        [[nodiscard]] std::string SaveIni() const;
        bool                      LoadIni(std::string_view ini);

        [[nodiscard]] glm::vec4& Color(UiCol c)
        {
            return colors[static_cast<std::size_t>(c)];
        }
        [[nodiscard]] const glm::vec4& Color(UiCol c) const
        {
            return colors[static_cast<std::size_t>(c)];
        }
        [[nodiscard]] float& Var(UiVar v)
        {
            return vars[static_cast<std::size_t>(v)];
        }
        [[nodiscard]] float Var(UiVar v) const
        {
            return vars[static_cast<std::size_t>(v)];
        }
    };

} // namespace FREYA_NAMESPACE
