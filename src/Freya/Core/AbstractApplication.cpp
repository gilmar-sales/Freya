#include "Freya/Core/AbstractApplication.hpp"

#include "Freya/Core/Vulkan/Device.hpp"

#include "Freya/Asset/ShaderLibrary.hpp"

#include "Freya/Core/IPlatform.hpp"
#include "Freya/Core/Platform/WindowConfigContext.hpp"
#include "Freya/Internal/DeviceEpoch.hpp"
#include "Freya/Internal/DeviceServices.hpp"
#include "Freya/Internal/WindowSlot.hpp"

namespace FREYA_NAMESPACE
{
    struct AbstractApplication::MultiWindowState
    {
        // Single source of truth. `windows` only mirrors slots[i].window for
        // SecondaryWindows(); it is rebuilt by SyncWindows() and never edited
        // on its own, so the two cannot drift apart.
        std::vector<WindowSlot>       slots;
        std::vector<skr::Arc<Window>> windows;

        void SyncWindows()
        {
            windows.clear();
            windows.reserve(slots.size());
            for (const auto& slot : slots)
                windows.push_back(slot.window);
        }
    };

    namespace
    {
        WindowSlot CreateWindowSlot(const skr::Arc<skr::ServiceProvider>& root,
                                    const skr::Arc<FreyaOptions>& options)
        {
            auto scope = root->CreateServiceScope();
            auto sp    = scope->GetServiceProvider();

            auto ctx     = sp->GetService<WindowConfigContext>();
            ctx->options = options;

            auto window   = sp->GetService<Window>();
            auto renderer = sp->GetService<Renderer>();

            return WindowSlot { .scope    = std::move(scope),
                                .window   = std::move(window),
                                .renderer = std::move(renderer) };
        }
    } // namespace

    AbstractApplication::AbstractApplication(
        const skr::Arc<skr::ServiceProvider>& serviceProvider) :
        IApplication(serviceProvider), mDeltaTime(0),
        mMultiWindow(std::make_unique<MultiWindowState>())
    {
        mPlatform      = mRootServiceProvider->GetService<IPlatform>();
        mShaderLibrary = mRootServiceProvider->GetService<ShaderLibrary>();

        const auto defaults =
            mRootServiceProvider->GetService<FreyaOptionsTemplate>();

        // Main window seeds the shared template Arc so PhysicalDevice /
        // Surface clamps (sampleCount / frameCount) update the template for
        // later CreateWindow clones.
        auto mainSlot =
            CreateWindowSlot(mRootServiceProvider, defaults->options);
        mMainScope = mainSlot.scope;
        mWindow    = mainSlot.window;
        mRenderer  = mainSlot.renderer;
        mEventManager =
            mMainScope->GetServiceProvider()->GetService<EventManager>();
    }

    AbstractApplication::~AbstractApplication() = default;

    skr::Arc<skr::ServiceProvider> AbstractApplication::GetMainServiceProvider()
        const
    {
        return mMainScope->GetServiceProvider();
    }

    std::vector<std::byte> AbstractApplication::SavePipelineCache()
    {
        return GetMainServiceProvider()
            ->GetService<Device>()
            ->SavePipelineCache();
    }

    const std::vector<skr::Arc<Window>>& AbstractApplication::SecondaryWindows()
        const
    {
        return mMultiWindow->windows;
    }

    skr::Arc<skr::ServiceProvider> AbstractApplication::GetWindowServices(
        const Window& window) const
    {
        if (mWindow.get() == &window)
            return GetMainServiceProvider();

        for (const auto& slot : mMultiWindow->slots)
        {
            if (slot.window.get() == &window)
                return slot.scope->GetServiceProvider();
        }

        return nullptr;
    }

    skr::Arc<Renderer> AbstractApplication::GetRenderer(
        const Window& window) const
    {
        if (mWindow.get() == &window)
            return mRenderer;

        for (const auto& slot : mMultiWindow->slots)
        {
            if (slot.window.get() == &window)
                return slot.renderer;
        }

        return nullptr;
    }

    skr::Arc<Window> AbstractApplication::CreateWindow(
        const std::function<void(FreyaOptionsBuilder&)>& configure)
    {
        const auto defaults =
            mRootServiceProvider->GetService<FreyaOptionsTemplate>();

        FreyaOptionsBuilder builder;
        *builder.Build() = *defaults->options;
        if (configure)
            configure(builder);

        auto slot   = CreateWindowSlot(mRootServiceProvider, builder.Build());
        auto window = slot.window;
        mMultiWindow->slots.push_back(std::move(slot));
        mMultiWindow->SyncWindows();
        return window;
    }

    void AbstractApplication::rebuildAllRenderers()
    {
        if (mRenderer)
            mRenderer->RebuildSwapChain();
        for (const auto& slot : mMultiWindow->slots)
        {
            if (slot.renderer && slot.window->IsRunning())
                slot.renderer->RebuildSwapChain();
        }
    }

    bool AbstractApplication::ReloadShaders()
    {
        const bool ok = mShaderLibrary->ReloadAll();
        rebuildAllRenderers();
        return ok;
    }

    void AbstractApplication::RecreateDevice()
    {
        auto mainServices = mMainScope->GetServiceProvider();
        {
            // The old device must be idle before its objects are released.
            // A device the driver already lost cannot be waited on.
            const auto device = mainServices->GetService<Device>();
            try
            {
                device->WaitIdle();
            }
            catch (const vk::DeviceLostError&)
            {
                device->MarkLost();
            }
        }

        // Renderers hold passes and swapchains built on the old device.
        mRenderer.reset();
        for (auto& slot : mMultiWindow->slots)
            slot.renderer.reset();

        RemoveDeviceServices(*mRootServiceProvider);
        mRootServiceProvider->GetService<DeviceEpoch>()->value += 1;
        RegisterDeviceServices(*mRootServiceProvider);

        // Resolve from the window scope: DeviceBuilder needs its Surface.
        mainServices->GetService<Device>();
        mRenderer = mainServices->GetService<Renderer>();
        for (auto& slot : mMultiWindow->slots)
            slot.renderer =
                slot.scope->GetServiceProvider()->GetService<Renderer>();

        const auto epoch = GetDeviceEpoch();
        mRootServiceProvider->GetService<skr::Logger<AbstractApplication>>()
            ->LogWarning("Device recreated (epoch {}); assets must be "
                         "recreated",
                         epoch);
        OnDeviceRecreated(epoch);
    }

    std::uint32_t AbstractApplication::GetDeviceEpoch() const
    {
        return mRootServiceProvider->GetService<DeviceEpoch>()->value;
    }

    void AbstractApplication::Run()
    {
        StartUp();

        const auto forcedLossFrame =
            mMainScope->GetServiceProvider()
                ->GetService<FreyaOptions>()
                ->debugForceDeviceLostFrame;
        std::uint32_t frame          = 0;
        bool          forcedLossSent = false;

        // One frame. Returns early when the window closed mid-frame.
        const auto runFrame = [&] {
            mPlatform->PumpEvents();
            if (!mWindow->IsRunning())
                return;

            // Between frames: swap in pipelines for shaders edited on disk.
            if (mShaderLibrary->PollChanges())
                rebuildAllRenderers();

            mWindow->Update();
            Update();

            ++frame;
            if (forcedLossFrame != 0 && frame == forcedLossFrame &&
                !forcedLossSent)
            {
                forcedLossSent = true;
                throw vk::DeviceLostError(
                    "forced by FreyaOptions::debugForceDeviceLostFrame");
            }

            auto&      multi = *mMultiWindow;
            const auto closed =
                std::erase_if(multi.slots, [](const WindowSlot& slot) {
                    return !slot.window->IsRunning();
                });
            if (closed != 0)
                multi.SyncWindows();

            // Index loop: UpdateSecondaryWindow may call CreateWindow, which
            // appends to slots. Take a copy of the Arc so the window stays
            // valid even if the vector reallocates during the callback.
            for (std::size_t i = 0; i < multi.slots.size(); ++i)
            {
                const auto window = multi.slots[i].window;
                window->Update();
                UpdateSecondaryWindow(window);
            }
        };

        // Released on every exit path, including an error that escapes a
        // frame or a failed device recreation.
        const auto shutDown = [&] {
            mMultiWindow->slots.clear();
            mMultiWindow->SyncWindows();
            ShutDown();
        };

        try
        {
            while (mWindow->IsRunning())
            {
                try
                {
                    runFrame();
                }
                catch (const vk::DeviceLostError&)
                {
                    // A second loss during recreation propagates to the
                    // outer handler, which still shuts the app down.
                    RecreateDevice();
                }
            }
        }
        catch (...)
        {
            shutDown();
            throw;
        }
        shutDown();
    }

} // namespace FREYA_NAMESPACE
