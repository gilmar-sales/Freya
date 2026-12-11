#pragma once

#include <Freya/Freya.hpp>

#include <cstdlib>
#include <string_view>

namespace FreyaGpuTests
{
    /**
     * @brief Selects the upscaler for every GPU integration test.
     *
     * Reads the FREYA_TEST_UPSCALER environment variable:
     *   - unset or "none": no upscaling (the default);
     *   - "fsr3": FSR 3.1. Needs amd_fidelityfx_vk.dll next to the test
     *     executable; without it the renderer falls back to no upscaling.
     *
     * Any other value is treated as "none".
     */
    inline void ApplyTestUpscaler(fra::FreyaOptionsBuilder& options)
    {
        const char* value = std::getenv("FREYA_TEST_UPSCALER");
        if (value && std::string_view(value) == "fsr3")
            options.SetUpscaler(fra::UpscalerKind::Fsr3);
        else
            options.SetUpscaler(fra::UpscalerKind::None);
    }
} // namespace FreyaGpuTests
