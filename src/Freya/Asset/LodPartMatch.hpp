#pragma once

#include "Freya/Config.hpp"

#include <algorithm>
#include <cstddef>
#include <expected>
#include <span>
#include <string>
#include <vector>

namespace FREYA_NAMESPACE::detail
{
    /**
     * @brief For each part of the base model, the part of a LOD file that
     * replaces it.
     *
     * Parts are matched by material name; parts sharing a name are matched in
     * file order. Two single-part models match whatever their names.
     */
    inline std::expected<std::vector<std::size_t>, std::string> MatchLodParts(
        const std::span<const std::string> base,
        const std::span<const std::string> lod)
    {
        if (base.size() == 1 && lod.size() == 1)
            return std::vector<std::size_t> { 0 };

        std::vector<std::size_t> match;
        for (std::size_t i = 0; i < base.size(); ++i)
        {
            const auto& name = base[i];
            if (std::ranges::count(base, name) != std::ranges::count(lod, name))
                return std::unexpected("parts with material '" + name +
                                       "' do not correspond");
            auto before =
                std::ranges::count(base.first(i), name);
            for (std::size_t j = 0; j < lod.size(); ++j)
            {
                if (lod[j] == name && before-- == 0)
                {
                    match.push_back(j);
                    break;
                }
            }
        }
        if (lod.size() != base.size())
            return std::unexpected("the LOD file has parts the model lacks");
        return match;
    }
} // namespace FREYA_NAMESPACE::detail
