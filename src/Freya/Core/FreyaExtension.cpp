#include "Freya/Core/FreyaExtension.hpp"

#include <fstream>
#include <iterator>
#include <vector>

#include "Freya/Builders/BillboardPassBuilder.hpp"
#include "Freya/Builders/BloomPassBuilder.hpp"
#include "Freya/Builders/BoneMatrixResourcesBuilder.hpp"
#include "Freya/Builders/CommandPoolBuilder.hpp"
#include "Freya/Builders/CompositePassBuilder.hpp"
#include "Freya/Builders/DebugDrawPassBuilder.hpp"
#include "Freya/Builders/DeferredCompressedPassBuilder.hpp"
#include "Freya/Builders/DeviceBuilder.hpp"
#include "Freya/Builders/GpuAnimPassBuilder.hpp"
#include "Freya/Builders/ImageBuilder.hpp"
#include "Freya/Builders/IndirectDrawSystemBuilder.hpp"
#include "Freya/Builders/InstanceBuilder.hpp"
#include "Freya/Builders/MaterialDescriptorResourcesBuilder.hpp"
#include "Freya/Builders/PhysicalDeviceBuilder.hpp"
#include "Freya/Builders/PickPassBuilder.hpp"
#include "Freya/Builders/PostProcessBuilder.hpp"
#include "Freya/Builders/RenderTargetBuilder.hpp"
#include "Freya/Builders/RendererBuilder.hpp"
#include "Freya/Builders/ShaderModuleBuilder.hpp"
#include "Freya/Builders/ShadowPassBuilder.hpp"
#include "Freya/Builders/SsaoPassBuilder.hpp"
#include "Freya/Builders/SurfaceBuilder.hpp"
#include "Freya/Builders/SwapChainBuilder.hpp"
#include "Freya/Builders/TranslucentPassBuilder.hpp"
#include "Freya/Builders/UiPassBuilder.hpp"
#include "Freya/Builders/WindowBuilder.hpp"

#include "Freya/Asset/BoneMatrixResources.hpp"
#include "Freya/Asset/LightingTechniqueRegistry.hpp"
#include "Freya/Asset/MaterialDescriptorResources.hpp"
#include "Freya/Asset/MaterialPool.hpp"
#include "Freya/Asset/MaterialTechniqueRegistry.hpp"
#include "Freya/Asset/MeshPool.hpp"
#include "Freya/Asset/ShaderCompiler.hpp"
#include "Freya/Asset/ShaderLibrary.hpp"
#include "Freya/Asset/TexturePool.hpp"
#include "Freya/Core/Gpu/IndirectDrawSystem.hpp"
#include "Freya/Core/IPlatform.hpp"
#include "Freya/Core/LightService.hpp"
#include "Freya/Core/Lighting/IBLService.hpp"
#include "Freya/Core/Passes/PickPass.hpp"
#include "Freya/Core/Passes/ShadowPass.hpp"
#include "Freya/Core/Platform/SdlPlatform.hpp"
#include "Freya/Core/Platform/WindowConfigContext.hpp"
#include "Freya/Core/Vulkan/TransferCommandPool.hpp"

namespace FREYA_NAMESPACE
{

    FreyaExtension& FreyaExtension::WithOptions(
        const std::function<void(FreyaOptionsBuilder&)>&
            freyaOptionsBuilderFunc)
    {
        freyaOptionsBuilderFunc(mFreyaOptionsBuilder);
        return *this;
    }

    void FreyaExtension::ConfigureServices(skr::ServiceCollection& services)
    {
        const auto baseOptions = mFreyaOptionsBuilder.Build();

        services.AddSingleton<FreyaOptionsTemplate>(
            [baseOptions](skr::ServiceProvider&) {
                return skr::MakeArc<FreyaOptionsTemplate>(
                    FreyaOptionsTemplate { .options = baseOptions });
            });

        services.AddScoped<WindowConfigContext>();

        services.AddScoped<FreyaOptions>(
            [](skr::ServiceProvider& serviceProvider) {
                const auto ctx =
                    serviceProvider.GetService<WindowConfigContext>();
                if (!ctx->options)
                {
                    serviceProvider.GetService<skr::Logger<FreyaOptions>>()
                        ->LogFatal(
                            "WindowConfigContext must be seeded with "
                            "FreyaOptions before resolving FreyaOptions.");
                }
                return ctx->options;
            });

        services.AddSingleton<IPlatform, SdlPlatform>();

        // Runtime GLSL compiler (public) and the SPIR-V cache / hot-reload
        // watcher every ShaderModuleBuilder loads through.
        services.AddSingleton<ShaderCompiler>([](skr::ServiceProvider&) {
            return skr::MakeArc<ShaderCompiler>();
        });
        services.AddSingleton<ShaderLibrary>();

        services.AddTransient<WindowBuilder>();
        services.AddTransient<InstanceBuilder>();
        services.AddTransient<PhysicalDeviceBuilder>();
        services.AddTransient<DeviceBuilder>();
        services.AddTransient<SurfaceBuilder>();
        services.AddTransient<SwapChainBuilder>();
        services.AddTransient<ImageBuilder>();
        services.AddTransient<RenderTargetBuilder>();
        services.AddTransient<RendererBuilder>();
        services.AddTransient<ShaderModuleBuilder>();
        services.AddTransient<CommandPoolBuilder>();
        services.AddTransient<MaterialDescriptorResourcesBuilder>();
        services.AddTransient<BoneMatrixResourcesBuilder>();
        services.AddTransient<DeferredCompressedPassBuilder>();
        services.AddTransient<BloomPassBuilder>();
        services.AddTransient<SsaoPassBuilder>();
        services.AddTransient<CompositePassBuilder>();
        services.AddTransient<PostProcessBuilder>();
        services.AddTransient<DebugDrawPassBuilder>();
        services.AddTransient<BillboardPassBuilder>();
        services.AddTransient<UiPassBuilder>();
        services.AddTransient<GpuAnimPassBuilder>();
        services.AddTransient<TranslucentPassBuilder>();
        services.AddTransient<ShadowPassBuilder>();
        services.AddTransient<PickPassBuilder>();
        services.AddTransient<IndirectDrawSystemBuilder>();

        // Instance reads the process-wide template — never scoped FreyaOptions.
        services.AddSingleton<Instance>(
            [baseOptions](skr::ServiceProvider& serviceProvider) {
                auto instanceBuilder =
                    serviceProvider.GetService<InstanceBuilder>();

                instanceBuilder->SetApplicationName(baseOptions->title);

                return instanceBuilder->Build();
            });

        services.AddScoped<Surface>([](skr::ServiceProvider& serviceProvider) {
            return serviceProvider.GetService<SurfaceBuilder>()->Build();
        });

        // Device / PhysicalDevice are singletons but must be first resolved
        // from a window scope (DeviceBuilder needs Surface).
        services.AddSingleton<PhysicalDevice>(
            [](skr::ServiceProvider& serviceProvider) {
                return serviceProvider.GetService<PhysicalDeviceBuilder>()
                    ->Build();
            });

        services.AddSingleton<Device>(
            [](skr::ServiceProvider& serviceProvider) {
                const auto options = serviceProvider.GetService<FreyaOptions>();
                std::vector<std::byte> cacheBlob = options->pipelineCacheData;
                if (cacheBlob.empty() && !options->pipelineCachePath.empty())
                {
                    std::ifstream           file(options->pipelineCachePath,
                                                 std::ios::binary);
                    const std::vector<char> bytes(
                        (std::istreambuf_iterator<char>(file)),
                        std::istreambuf_iterator<char>());
                    for (const char c : bytes)
                        cacheBlob.push_back(static_cast<std::byte>(c));
                }

                auto builder = serviceProvider.GetService<DeviceBuilder>();
                builder->SetPipelineCache(std::move(cacheBlob));
                return builder->Build();
            });

        services.AddScoped<CommandPool>(
            [](skr::ServiceProvider serviceProvider) {
                auto freyaOptions = serviceProvider.GetService<FreyaOptions>();

                return serviceProvider.GetService<CommandPoolBuilder>()
                    ->SetCount(freyaOptions->frameCount)
                    .Build();
            });

        services.AddSingleton<TransferCommandPool>(
            [](skr::ServiceProvider& serviceProvider) {
                auto pool = serviceProvider.GetService<CommandPoolBuilder>()
                                ->SetCount(2)
                                .Build();
                return skr::MakeArc<TransferCommandPool>(std::move(pool));
            });

        services.AddTransient<SwapChain>(
            [](skr::ServiceProvider& serviceProvider) {
                return serviceProvider.GetService<SwapChainBuilder>()->Build();
            });

        services.AddScoped<EventManager>();

        services.AddSingleton<MaterialDescriptorResources>(
            [](skr::ServiceProvider& serviceProvider) {
                return serviceProvider
                    .GetService<MaterialDescriptorResourcesBuilder>()
                    ->Build();
            });

        services.AddScoped<BoneMatrixResources>(
            [](skr::ServiceProvider& serviceProvider) {
                return serviceProvider.GetService<BoneMatrixResourcesBuilder>()
                    ->Build();
            });

        services.AddSingleton<TexturePool>();
        services.AddSingleton<MaterialPool>();
        services.AddSingleton<MaterialTechniqueRegistry>();
        services.AddSingleton<LightingTechniqueRegistry>();
        services.AddSingleton<MeshPool>();

        services.AddScoped<LightService>();

        services.AddScoped<IBLService>();

        services.AddScoped<ShadowPass>(
            [](skr::ServiceProvider& serviceProvider) {
                return serviceProvider.GetService<ShadowPassBuilder>()->Build();
            });

        services.AddScoped<PickPass>([](skr::ServiceProvider& serviceProvider) {
            return serviceProvider.GetService<PickPassBuilder>()->Build();
        });

        services.AddScoped<IndirectDrawSystem>(
            [](skr::ServiceProvider& serviceProvider) {
                return serviceProvider.GetService<IndirectDrawSystemBuilder>()
                    ->Build();
            });

        services.AddScoped<Window>([](skr::ServiceProvider& serviceProvider) {
            return serviceProvider.GetService<WindowBuilder>()->Build();
        });

        services.AddScoped<Renderer>([](skr::ServiceProvider& serviceProvider) {
            return serviceProvider.GetService<RendererBuilder>()->Build();
        });
    }

} // namespace FREYA_NAMESPACE
