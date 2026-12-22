#include "Freya/Events/Event.hpp"

#include <mutex>
#include <string>
#include <unordered_map>

namespace FREYA_NAMESPACE
{
    EventId RegisterEventType(std::string_view typeKey)
    {
        static std::mutex                               mutex;
        static std::unordered_map<std::string, EventId> ids;

        std::lock_guard lock(mutex);
        const auto      next = static_cast<EventId>(ids.size());
        return ids.try_emplace(std::string(typeKey), next).first->second;
    }
} // namespace FREYA_NAMESPACE
