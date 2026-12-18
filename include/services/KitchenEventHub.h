#pragma once

#include "models/Kitchen.h"

#include <drogon/WebSocketConnection.h>
#include <json/json.h>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <unordered_map>
#include <unordered_set>

namespace restaurant::services {

/**
 * Thread-safe, tenant-scoped in-memory pub/sub hub for Kitchen Display System WebSockets.
 * Mutex protects only the room map; socket writes happen after releasing the lock.
 */
class KitchenEventHub {
public:
    using EventSink = std::function<void(const models::RealtimeOrderEvent&, const std::string&)>;

    void subscribe(std::uint64_t restaurantId, const drogon::WebSocketConnectionPtr& conn);
    void unsubscribe(std::uint64_t restaurantId, const drogon::WebSocketConnectionPtr& conn);

    void broadcastOrderEvent(const models::RealtimeOrderEvent& event) const;

    void publishOrderLifecycleEvent(
        const std::string& eventType,
        const models::OrderRecord& order,
        const std::optional<models::KitchenTicketRecord>& ticket = std::nullopt) const;

    std::size_t subscriberCount(std::uint64_t restaurantId) const;

    void setTestEventSink(EventSink sink);

    static Json::Value ticketToJson(const models::KitchenTicketRecord& ticket);
    static Json::Value eventToJson(const models::RealtimeOrderEvent& event);
    static std::string serializeCompactJson(const Json::Value& value);

private:
    mutable std::mutex mutex_;
    std::unordered_map<std::uint64_t, std::unordered_set<drogon::WebSocketConnectionPtr>> rooms_;
    EventSink testSink_;
};

}  // namespace restaurant::services
