#pragma once

#include "Freya/Export.hpp"

#include "Freya/Builders/EngineOptionsBuilder.hpp"
#include "Freya/Config.hpp"

#include <Skirnir/Skirnir.hpp>

#include <functional>

namespace FREYA_NAMESPACE
{
    /**
     * @brief Extension interface for Freya engine service registration.
     *
     * Implements skr::IExtension to register all Freya services
     * in the service provider. Use WithOptions() to configure
     * EngineOptions and the default WindowOptions before ConfigureServices()
     * runs.
     */
    class FRA_API FreyaExtension : public skr::IExtension
    {
      public:
        /**
         * @brief Fluent API to configure EngineOptions (and, through the
         * builder's base class, the default WindowOptions).
         */
        FreyaExtension& WithOptions(
            const std::function<void(EngineOptionsBuilder&)>&
                engineOptionsBuilderFunc);

      protected:
        void ConfigureServices(skr::ServiceCollection& services) override;

      private:
        EngineOptionsBuilder mEngineOptionsBuilder;
    };
} // namespace FREYA_NAMESPACE
