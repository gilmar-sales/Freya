#include "Freya/Core/AbstractApplication.hpp"

#include "Freya/Core/Vulkan/Device.hpp"

#include "Freya/Asset/ShaderLibrary.hpp"

#include "Freya/Core/IPlatform.hpp"
#include "Freya/Internal/DeviceEpoch.hpp"
#include "Freya/Internal/DeviceServices.hpp"
#include "Freya/Internal/RendererImpl.hpp"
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
        /// Closed windows whose Renderer the application still holds.
        std::vector<WindowSlot> retired;

        /// Takes closed windows (or all, at shutdown) out of the loop.
        void Retire(const bool all)
        {
            const auto leaving = [all](const WindowSlot& slot) {
                return all || !slot.window->IsRunning();
            };
            for (auto& slot : slots)
                if (leaving(slot))
                    retired.push_back(std::move(slot));
            const auto removed = std::erase_if(slots, [](const auto& slot) {
                return !slot.scope; // moved from
            });
            if (removed != 0)
                SyncWindows();
        }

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
        WindowSlot CreateWindowSlot(
            const skr::Arc<skr::ServiceProvider>&             root,
            const std::function<void(WindowOptionsBuilder&)>& configure)
        {
            auto scope = root->CreateServiceScope();
            auto sp    = scope->GetServiceProvider();

            if (configure)
                configure(*sp->GetService<WindowOptionsBuilder>());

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

        auto mainSlot = CreateWindowSlot(mRootServiceProvider, {});
        mMainScope    = mainSlot.scope;
        mWindow       = mainSlot.window;
        mRenderer     = mainSlot.renderer;
        mEventManager =
            mMainScope->GetServiceProvider()->GetService<EventManager>();
    }

    AbstractApplication::~AbstractApplication()
    {
        // The service caches keep services that keep their provider: without
        // evicting them neither the device nor anything on it is destroyed.
        releaseDeviceServices();
    }

    void AbstractApplication::releaseDeviceServices()
    {
        if (mRenderer)
        {
            // Objects must be idle before they are released. A device the
            // driver already lost cannot be waited on.
            const auto device =
                mMainScope->GetServiceProvider()->GetService<Device>();
            try
            {
                device->WaitIdle();
            }
            catch (const vk::DeviceLostError&)
            {
                device->MarkLost();
            }
        }

        // Renderers hold passes and swapchains built on the device.
        mRenderer.reset();
        for (auto& slot : mMultiWindow->slots)
            slot.renderer.reset();
        // Closed windows still waiting are not rebuilt; eviction below
        // breaks their scope's reference cycle.
        mMultiWindow->retired.clear();

        RemoveDeviceServices(*mRootServiceProvider);
    }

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
        const std::function<void(WindowOptionsBuilder&)>& configure)
    {
        auto slot   = CreateWindowSlot(mRootServiceProvider, configure);
        auto window = slot.window;
        mMultiWindow->slots.push_back(std::move(slot));
        mMultiWindow->SyncWindows();
        return window;
    }

    skr::Arc<ApplicationEvents> AbstractApplication::GetApplicationEvents()
        const
    {
        return mRootServiceProvider->GetService<ApplicationEvents>();
    }

    void AbstractApplication::releaseRetiredWindows()
    {
        std::erase_if(mMultiWindow->retired, [](WindowSlot& slot) {
            if (slot.renderer)
            {
                // Two owners: the slot and the scope's cache. A third means
                // the application still uses it, so try again later.
                if (slot.renderer.use_count() > 2)
                    return false;
                slot.renderer->ImplPtr()->ReleaseWindowScope();
            }
            return true;
        });
    }

    void AbstractApplication::rebuildAllRenderers()
    {
        if (mRenderer)
            mRenderer->RebuildSwapChain();
        for (auto& slot : mMultiWindow->slots)
        {
            if (!slot.renderer || !slot.window->IsRunning())
                continue;
            // A minimized surface is 0x0: no swapchain can be made for it.
            if (slot.window->IsMinimized())
                slot.pendingRebuild = true;
            else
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
        releaseDeviceServices();
        mRootServiceProvider->GetService<DeviceEpoch>()->value += 1;
        RegisterDeviceServices(*mRootServiceProvider);

        // Resolve from the window scope: DeviceBuilder needs its Surface.
        mainServices->GetService<Device>();
        mRenderer = mainServices->GetService<Renderer>();
        // Closed windows have no surface to build on. Minimized ones get
        // their renderer from the frame loop once restored.
        for (auto& slot : mMultiWindow->slots)
        {
            slot.pendingRebuild = false;
            if (slot.window->IsRunning() && !slot.window->IsMinimized())
                slot.renderer =
                    slot.scope->GetServiceProvider()->GetService<Renderer>();
        }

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
            mRootServiceProvider->GetService<EngineOptions>()
                ->debugForceDeviceLostFrame;
        std::uint32_t frame          = 0;
        bool          forcedLossSent = false;

        const auto eraseClosedWindows = [&] {
            mMultiWindow->Retire(false);
            releaseRetiredWindows();
        };

        // One frame, in this order: events, Update (main window), closed
        // windows released, then UpdateSecondaryWindow in creation order.
        // Returns early when the main window closed or is minimized.
        const auto runFrame = [&] {
            mPlatform->PumpEvents();
            if (!mWindow->IsRunning())
                return;

            // A minimized main window pauses the application. Events stay
            // queued, so closing windows meanwhile still works.
            if (mWindow->IsMinimized())
            {
                eraseClosedWindows();
                mPlatform->WaitEvents();
                return;
            }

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
                    "forced by EngineOptions::debugForceDeviceLostFrame");
            }

            eraseClosedWindows();

            // Index loop: UpdateSecondaryWindow may call CreateWindow, which
            // appends to slots. Take a copy of the Arc so the window stays
            // valid even if the vector reallocates during the callback.
            auto& multi = *mMultiWindow;
            for (std::size_t i = 0; i < multi.slots.size(); ++i)
            {
                const auto window = multi.slots[i].window;
                window->Update();
                if (!window->IsRunning() || window->IsMinimized())
                    continue;

                auto& slot = multi.slots[i];
                if (!slot.renderer)
                    slot.renderer = slot.scope->GetServiceProvider()
                                        ->GetService<Renderer>();
                else if (slot.pendingRebuild)
                    slot.renderer->RebuildSwapChain();
                slot.pendingRebuild = false;

                UpdateSecondaryWindow(window);
            }
        };

        // Released on every exit path, including an error that escapes a
        // frame or a failed device recreation.
        const auto shutDown = [&] {
            mMultiWindow->Retire(true);
            releaseRetiredWindows();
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
