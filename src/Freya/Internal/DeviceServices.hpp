#pragma once

#include "Freya/Config.hpp"

#include <Skirnir/Skirnir.hpp>

namespace FREYA_NAMESPACE
{
    /// Registers the services that hold GPU state (device, pools, renderer
    /// and the scoped systems built on them). Used at startup and again
    /// after a device recreation.
    void RegisterDeviceServices(skr::ServiceProvider& root);

    /// Evicts those services from the root provider and from every live
    /// scope, so the next resolve builds them on the current device.
    void RemoveDeviceServices(skr::ServiceProvider& root);
} // namespace FREYA_NAMESPACE
