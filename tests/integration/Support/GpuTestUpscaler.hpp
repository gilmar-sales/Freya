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
     *   - "xess": Intel XeSS. Needs libxess.dll next to the test executable
     *     and Freya built with FREYA_XESS_SDK_DIR; otherwise no upscaling.
     *
     * Any other value is treated as "none".
     */
    inline void ApplyTestUpscaler(fra::WindowOptionsBuilder& options)
    {
        const char*            value = std::getenv("FREYA_TEST_UPSCALER");
        const std::string_view name  = value ? value : "";
        if (name == "fsr3")
            options.SetUpscaler(fra::UpscalerKind::Fsr3);
        else if (name == "xess")
            options.SetUpscaler(fra::UpscalerKind::Xess);
        else
            options.SetUpscaler(fra::UpscalerKind::None);
    }
} // namespace FreyaGpuTests
