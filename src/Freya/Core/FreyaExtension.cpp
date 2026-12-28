#include "Freya/Core/FreyaExtension.hpp"

#include "Freya/Internal/DeviceEpoch.hpp"
#include "Freya/Internal/DeviceServices.hpp"

#include <fstream>
#include <iterator>
#include <vector>

#include "Freya/Builders/AutoExposurePassBuilder.hpp"
#include "Freya/Builders/BillboardPassBuilder.hpp"
#include "Freya/Builders/BloomPassBuilder.hpp"
#include "Freya/Builders/BoneMatrixResourcesBuilder.hpp"
#include "Freya/Builders/CloudPassBuilder.hpp"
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
#include "Freya/Builders/MotionBlurPassBuilder.hpp"
#include "Freya/Builders/PhysicalDeviceBuilder.hpp"
#include "Freya/Builders/PickPassBuilder.hpp"
#include "Freya/Builders/PostProcessBuilder.hpp"
#include "Freya/Builders/RenderTargetBuilder.hpp"
#include "Freya/Builders/RendererBuilder.hpp"
#include "Freya/Builders/ShaderModuleBuilder.hpp"
#include "Freya/Builders/ShadowPassBuilder.hpp"
#include "Freya/Builders/SsaoPassBuilder.hpp"
#include "Freya/Builders/SsrPassBuilder.hpp"
#include "Freya/Builders/SurfaceBuilder.hpp"
#include "Freya/Builders/SwapChainBuilder.hpp"
#include "Freya/Builders/TranslucentPassBuilder.hpp"
#include "Freya/Builders/UiPassBuilder.hpp"
#include "Freya/Builders/VolumetricPassBuilder.hpp"
#include "Freya/Builders/WindowBuilder.hpp"

#include "Freya/Asset/BoneMatrixResources.hpp"
#include "Freya/Asset/LightingTechniqueRegistry.hpp"
#include "Freya/Asset/MaterialBuilder.hpp"
#include "Freya/Asset/MaterialDescriptorResources.hpp"
#include "Freya/Asset/MaterialPool.hpp"
#include "Freya/Asset/MaterialTechniqueRegistry.hpp"
#include "Freya/Asset/MeshPool.hpp"
#include "Freya/Asset/ShaderCompiler.hpp"
#include "Freya/Asset/ShaderLibrary.hpp"
#include "Freya/Asset/TexturePool.hpp"
#include "Freya/Core/Gpu/GpuAnimCache.hpp"
#include "Freya/Core/Gpu/IndirectDrawSystem.hpp"
#include "Freya/Core/IPlatform.hpp"
#include "Freya/Core/LightService.hpp"
#include "Freya/Core/Lighting/IBLService.hpp"
#include "Freya/Core/Passes/PickPass.hpp"
#include "Freya/Core/Passes/ShadowPass.hpp"
#include "Freya/Core/Platform/SdlPlatform.hpp"
#include "Freya/Core/Upscale/XessRuntime.hpp"
#include "Freya/Core/Vulkan/TransferCommandPool.hpp"
#include "Freya/Events/ApplicationEvents.hpp"
#include "Freya/Terrain/Terrain.hpp"

namespace FREYA_NAMESPACE
{

    FreyaExtension& FreyaExtension::WithOptions(
        const std::function<void(EngineOptionsBuilder&)>&
            engineOptionsBuilderFunc)
    {
        engineOptionsBuilderFunc(mEngineOptionsBuilder);
        return *this;
    }

    namespace
    {
        template <typename Services>
        void registerDeviceServices(Services& services)
        {
            services.template AddSingleton<Device>(
                [](skr::ServiceProvider& serviceProvider) {
                    // Singleton: reads process-wide EngineOptions, never a
                    // scoped WindowOptions of whichever window resolved it.
                    const auto engine =
                        serviceProvider.GetService<EngineOptions>();
                    std::vector<std::byte> cacheBlob =
                        engine->pipelineCacheData;
                    if (cacheBlob.empty() && !engine->pipelineCachePath.empty())
                    {
                        std::ifstream           file(engine->pipelineCachePath,
                                                     std::ios::binary);
                        const std::vector<char> bytes(
                            (std::istreambuf_iterator<char>(file)),
                            std::istreambuf_iterator<char>());
                        for (const char c : bytes)
                            cacheBlob.push_back(static_cast<std::byte>(c));
                    }

                    auto builder = serviceProvider.GetService<DeviceBuilder>();
                    builder->SetPipelineCache(std::move(cacheBlob));
                    builder->SetUpscaler(engine->MakeWindowOptions()->upscaler);
                    return builder->Build();
                });

            services.template AddScoped<CommandPool>(
                [](skr::ServiceProvider serviceProvider) {
                    auto freyaOptions =
                        serviceProvider.GetService<WindowOptions>();

                    return serviceProvider.GetService<CommandPoolBuilder>()
                        ->SetCount(freyaOptions->frameCount)
                        .Build();
                });

            services.template AddSingleton<TransferCommandPool>(
                [](skr::ServiceProvider& serviceProvider) {
                    auto pool =
                        serviceProvider.GetService<CommandPoolBuilder>()
                            ->SetCount(2)
                            .Build();
                    return skr::MakeArc<TransferCommandPool>(std::move(pool));
                });

            services.template AddTransient<SwapChain>(
                [](skr::ServiceProvider& serviceProvider) {
                    return serviceProvider.GetService<SwapChainBuilder>()
                        ->Build();
                });

            services.template AddSingleton<MaterialDescriptorResources>(
                [](skr::ServiceProvider& serviceProvider) {
                    return serviceProvider
                        .GetService<MaterialDescriptorResourcesBuilder>()
                        ->Build();
                });

            services.template AddScoped<BoneMatrixResources>(
                [](skr::ServiceProvider& serviceProvider) {
                    return serviceProvider
                        .GetService<BoneMatrixResourcesBuilder>()
                        ->Build();
                });

            services.template AddSingleton<GpuAnimCacheRegistry>();
            services.template AddSingleton<TexturePool>();
            services.template AddSingleton<MaterialPool>();
            // Transient: each GetService call returns a fresh builder.
            services.template AddTransient<MaterialBuilder>(
                [](skr::ServiceProvider& serviceProvider) {
                    return skr::MakeArc<MaterialBuilder>(
                        serviceProvider.GetService<MaterialPool>());
                });
            services.template AddSingleton<MeshPool>();
            services.template AddSingleton<TerrainPool>();

            services.template AddScoped<LightService>();

            services.template AddScoped<IBLService>();

            services.template AddScoped<ShadowPass>(
                [](skr::ServiceProvider& serviceProvider) {
                    return serviceProvider.GetService<ShadowPassBuilder>()
                        ->Build();
                });

            services.template AddScoped<PickPass>(
                [](skr::ServiceProvider& serviceProvider) {
                    return serviceProvider.GetService<PickPassBuilder>()
                        ->Build();
                });

            services.template AddScoped<IndirectDrawSystem>(
                [](skr::ServiceProvider& serviceProvider) {
                    return serviceProvider
                        .GetService<IndirectDrawSystemBuilder>()
                        ->Build();
                });

            services.template AddScoped<Renderer>(
                [](skr::ServiceProvider& serviceProvider) {
                    return serviceProvider.GetService<RendererBuilder>()
                        ->Build();
                });
        }
    } // namespace

    void FreyaExtension::ConfigureServices(skr::ServiceCollection& services)
    {
        const auto engineOptions = mEngineOptionsBuilder.Build();
        const auto baseOptions   = engineOptions->MakeWindowOptions();

        services.AddSingleton<EngineOptions>(
            [engineOptions](skr::ServiceProvider&) { return engineOptions; });
        services.AddScoped<WindowOptionsBuilder>(
            [](skr::ServiceProvider& serviceProvider) {
                auto       builder = skr::MakeArc<WindowOptionsBuilder>();
                const auto engine = serviceProvider.GetService<EngineOptions>();
                if (engine->windowDefaultConfigure)
                    engine->windowDefaultConfigure(*builder);
                return builder;
            });
        services.AddScoped<WindowOptions>(
            [](skr::ServiceProvider& serviceProvider) {
                const auto builder =
                    serviceProvider.GetService<WindowOptionsBuilder>();
                return builder->Build();
            });

        services.AddSingleton<IPlatform, SdlPlatform>();

        // Runtime GLSL compiler (public) and the SPIR-V cache / hot-reload
        // watcher every ShaderModuleBuilder loads through.
        services.AddSingleton<ShaderCompiler>([](skr::ServiceProvider&) {
            return skr::MakeArc<ShaderCompiler>();
        });
        services.AddSingleton<ShaderLibrary>();
        services.AddSingleton<DeviceEpoch>();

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
        services.AddTransient<AutoExposurePassBuilder>();
        services.AddTransient<VolumetricPassBuilder>();
        services.AddTransient<CloudPassBuilder>();
        services.AddTransient<SsrPassBuilder>();
        services.AddTransient<BloomPassBuilder>();
        services.AddTransient<SsaoPassBuilder>();
        services.AddTransient<CompositePassBuilder>();
        services.AddTransient<MotionBlurPassBuilder>();
        services.AddTransient<PostProcessBuilder>();
        services.AddTransient<DebugDrawPassBuilder>();
        services.AddTransient<BillboardPassBuilder>();
        services.AddTransient<UiPassBuilder>();
        services.AddTransient<GpuAnimPassBuilder>();
        services.AddTransient<TranslucentPassBuilder>();
        services.AddTransient<ShadowPassBuilder>();
        services.AddTransient<PickPassBuilder>();
        services.AddTransient<IndirectDrawSystemBuilder>();

        services.AddSingleton<Instance>(
            [baseOptions](skr::ServiceProvider& serviceProvider) {
                auto instanceBuilder =
                    serviceProvider.GetService<InstanceBuilder>();

                instanceBuilder->SetApplicationName(baseOptions->title);
                // Same rule as DeviceBuilder: XeSS can be selected at run
                // time, so its instance extensions go in when the runtime is
                // present.
                if (baseOptions->upscaler == UpscalerKind::Xess ||
                    XessRuntime::Available())
                    instanceBuilder->AddExtensions(
                        XessRuntime::RequiredInstanceExtensions());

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

        services.AddScoped<EventManager>();
        services.AddSingleton<ApplicationEvents>();
        services.AddSingleton<MaterialTechniqueRegistry>();
        services.AddSingleton<LightingTechniqueRegistry>();

        services.AddScoped<Window>([](skr::ServiceProvider& serviceProvider) {
            return serviceProvider.GetService<WindowBuilder>()->Build();
        });

        registerDeviceServices(services);
    }

    void RegisterDeviceServices(skr::ServiceProvider& root)
    {
        registerDeviceServices(root);
    }

    void RemoveDeviceServices(skr::ServiceProvider& root)
    {
        root.Remove<BoneMatrixResources>();
        root.Remove<CommandPool>();
        root.Remove<Device>();
        root.Remove<GpuAnimCacheRegistry>();
        root.Remove<IBLService>();
        root.Remove<IndirectDrawSystem>();
        root.Remove<LightService>();
        root.Remove<TerrainPool>();
        root.Remove<MaterialDescriptorResources>();
        root.Remove<MaterialBuilder>();
        root.Remove<MaterialPool>();
        root.Remove<MeshPool>();
        root.Remove<PickPass>();
        root.Remove<Renderer>();
        root.Remove<ShadowPass>();
        root.Remove<SwapChain>();
        root.Remove<TexturePool>();
        root.Remove<TransferCommandPool>();
    }

} // namespace FREYA_NAMESPACE
