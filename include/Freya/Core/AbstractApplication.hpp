#pragma once

#include "Freya/Export.hpp"

#include "Freya/Builders/WindowOptionsBuilder.hpp"
#include "Freya/Core/FreyaExtension.hpp"
#include "Freya/Core/Renderer.hpp"
#include "Freya/Core/Window.hpp"
#include "Freya/Events/ApplicationEvents.hpp"
#include "Freya/Events/EventManager.hpp"

#include <Skirnir/Skirnir.hpp>

#include <functional>
#include <memory>
#include <vector>

namespace FREYA_NAMESPACE
{
    class IPlatform;
    class ShaderLibrary;

    /**
     * @brief Base application class implementing the multi-window render loop.
     *
     * Creates an implicit main window scope on construction. Secondary windows
     * are opened via CreateWindow; close them with Window::Close().
     *
     * Device / PhysicalDevice singletons must be resolved for the first time
     * from a window scope (done here) because DeviceBuilder needs Surface.
     */
    class FRA_API AbstractApplication : public skr::IApplication
    {
      public:
        explicit AbstractApplication(
            const skr::Arc<skr::ServiceProvider>& serviceProvider);

        ~AbstractApplication() override;

        AbstractApplication(const AbstractApplication&)            = delete;
        AbstractApplication& operator=(const AbstractApplication&) = delete;

        virtual void StartUp() {};

        virtual void ShutDown() {};

        virtual void Update() = 0;

        /// Called after RecreateDevice with the new epoch. Recreate assets
        /// here and re-fetch renderer references.
        virtual void OnDeviceRecreated(std::uint32_t /*epoch*/) {}

        /**
         * @brief Optional per-frame hook for each live secondary window.
         *
         * Runs after Update, in window creation order. Not called for closed
         * or minimized windows. Drawing here is optional: a window that draws
         * nothing acquires and presents nothing.
         */
        virtual void UpdateSecondaryWindow(const skr::Arc<Window>& /*window*/)
        {
        }

        void Run() override;

        /**
         * @brief Opens a secondary window with its own scoped Renderer /
         * lights / cull state. Shared assets (MeshPool / TexturePool /
         * MaterialPool) remain process-wide singletons.
         *
         * Close with @c window->Close(); the app loop tears down the scope.
         */
        skr::Arc<Window> CreateWindow(
            const std::function<void(WindowOptionsBuilder&)>& configure = {});

        [[nodiscard]] const std::vector<skr::Arc<Window>>& SecondaryWindows()
            const;

        /**
         * @brief Service provider for the main window scope.
         *
         * Use this (not the root provider) to resolve scoped Freya services
         * such as LightService, WindowOptions, or EventManager.
         */
        [[nodiscard]] skr::Arc<skr::ServiceProvider> GetMainServiceProvider()
            const;

        /**
         * @brief Serialized Vulkan pipeline cache for the next run.
         *
         * Pass the result to EngineOptionsBuilder::SetPipelineCacheData (or
         * write it to a file for SetPipelineCachePath). Empty when the device
         * has no cache. Call from the main thread.
         */
        [[nodiscard]] std::vector<std::byte> SavePipelineCache();

        /**
         * @brief Recreates the Vulkan device and everything built on it.
         *
         * Runs automatically when a frame throws vk::DeviceLostError. Call it
         * directly to recover from loss detected some other way. Afterwards:
         * - every handle from before the call is stale (no longer valid);
         * - renderers are new: re-fetch GetRenderer() and any cached
         *   references, and recreate assets in OnDeviceRecreated.
         * Drop every Arc<Renderer> before calling: a renderer still held
         * keeps its swapchain on the window, and the new one fails to build.
         * Loss during StartUp is not recovered.
         */
        void RecreateDevice();

        /// Device recreations so far (0 for the first device).
        [[nodiscard]] std::uint32_t GetDeviceEpoch() const;

        /**
         * @brief Scoped service provider for @p window (main or secondary).
         */
        [[nodiscard]] skr::Arc<skr::ServiceProvider> GetWindowServices(
            const Window& window) const;

        /**
         * @brief Renderer bound to @p window (main or secondary).
         *
         * nullptr for an unknown window, and for a secondary window that was
         * minimized during RecreateDevice until it is restored.
         */
        [[nodiscard]] skr::Arc<Renderer> GetRenderer(
            const Window& window) const;

        /**
         * @brief Window and input events of all windows (a root singleton).
         */
        [[nodiscard]] skr::Arc<ApplicationEvents> GetApplicationEvents() const;

        /**
         * @brief Recompile (GLSL) / re-read (SPIR-V) every shader loaded so
         * far and rebuild all windows' pipelines.
         *
         * Call between frames (e.g. from Update before BeginFrame, or on a
         * key press). With EngineOptions::shaderHotReload this happens
         * automatically when a shader file changes. Shaders that fail to
         * compile are logged and keep their last good SPIR-V.
         *
         * @return false if any shader failed to compile or load.
         */
        bool ReloadShaders();

        [[nodiscard]] const skr::Arc<skr::ServiceScope>& GetMainScope() const
        {
            return mMainScope;
        }

      protected:
        float                  mDeltaTime = 0;
        skr::Arc<Window>       mWindow;
        skr::Arc<Renderer>     mRenderer;
        skr::Arc<EventManager> mEventManager;

        skr::Arc<skr::ServiceScope> mMainScope;
        skr::Arc<IPlatform>         mPlatform;

      private:
        struct MultiWindowState;

        void rebuildAllRenderers();
        void releaseRetiredWindows();
        /// Drops the renderers and evicts the services built on the device.
        void releaseDeviceServices();

        skr::Arc<ShaderLibrary> mShaderLibrary;

        std::unique_ptr<MultiWindowState> mMultiWindow;
    };
} // namespace FREYA_NAMESPACE
