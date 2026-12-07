#pragma once

#include "Freya/Core/Vulkan/ShaderModule.hpp"

namespace FREYA_NAMESPACE
{
    class Device;
    class ShaderLibrary;

    /**
     * @brief Builder for creating ShaderModule objects.
     *
     * The path may name a `.spv` binary or a GLSL source (`.vert`, `.frag`,
     * `.comp`, ...); ShaderLibrary resolves it, compiling GLSL at runtime
     * and serving cached SPIR-V for hot reload.
     *
     * @param device         Device reference
     * @param shaderLibrary  Process-wide SPIR-V provider
     * @param logger         Logger reference
     * @param serviceProvider Service provider
     */
    class ShaderModuleBuilder
    {
      public:
        ShaderModuleBuilder(
            const skr::Arc<Device>&                           device,
            const skr::Arc<ShaderLibrary>&                    shaderLibrary,
            const skr::Arc<skr::Logger<ShaderModuleBuilder>>& logger,
            const skr::Arc<skr::ServiceProvider>&             serviceProvider) :
            mDevice(device), mShaderLibrary(shaderLibrary), mLogger(logger),
            mServiceProvider(serviceProvider)
        {
        }

        /**
         * @brief Sets the shader file path.
         * @param filePath Path to a SPIR-V binary or GLSL source file
         * @return Reference to this for chaining
         */
        ShaderModuleBuilder& SetFilePath(const std::string& filePath)
        {
            mFilePath = filePath;
            return *this;
        }

        /**
         * @brief Builds and returns the ShaderModule object.
         * @return Shared pointer to created ShaderModule
         */
        skr::Arc<ShaderModule> Build() const;

      private:
        skr::Arc<Device>        mDevice;        ///< Device reference
        skr::Arc<ShaderLibrary> mShaderLibrary; ///< SPIR-V provider
        skr::Arc<skr::Logger<ShaderModuleBuilder>>
            mLogger; ///< Logger reference
        skr::Arc<skr::ServiceProvider>
                    mServiceProvider; ///< Service provider reference
        std::string mFilePath;        ///< Shader file path
    };

} // namespace FREYA_NAMESPACE