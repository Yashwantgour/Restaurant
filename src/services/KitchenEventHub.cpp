#include "services/KitchenEventHub.h"

#include <chrono>
#include <iomanip>
#include <sstream>
#include <utility>
#include <vector>

namespace restaurant::services {

void KitchenEventHub::subscribe(std::uint64_t restaurantId,
                                const drogon::WebSocketConnectionPtr& conn) {
    if (restaurantId == 0 || !conn) {
        return;
    }
    std::lock_guard<std::mutex> lock(mutex_);
    rooms_[restaurantId].insert(conn);
}

void KitchenEventHub::unsubscribe(std::uint64_t restaurantId,
                                  const drogon::WebSocketConnectionPtr& conn) {
    if (restaurantId == 0 || !conn) {
        return;
    }
    std::lock_guard<std::mutex> lock(mutex_);
    const auto it = rooms_.find(restaurantId);
    if (it == rooms_.end()) {
        return;
    }
    it->second.erase(conn);
    if (it->second.empty()) {
        rooms_.erase(it);
    }
}

void KitchenEventHub::broadcastOrderEvent(const models::RealtimeOrderEvent& event) const {
    if (event.restaurantId == 0) {
        return;
    }

    const std::string payload = serializeCompactJson(eventToJson(event));

    std::vector<drogon::WebSocketConnectionPtr> targets;
    EventSink sinkCopy;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        sinkCopy = testSink_;
        const auto it = rooms_.find(event.restaurantId);
        if (it != rooms_.end()) {
            targets.reserve(it->second.size());
            for (const auto& conn : it->second) {
                if (conn && conn->connected()) {
                    targets.push_back(conn);
                }
            }
        }
    }

    if (sinkCopy) {
        sinkCopy(event, payload);
    }

    for (const auto& conn : targets) {
        try {
            if (conn->connected()) {
                conn->send(payload);
            }
        } catch (...) {
            // Ignore closed/broken socket during async teardown
        }
    }
}

void KitchenEventHub::publishOrderLifecycleEvent(
    const std::string& eventType,
    const models::OrderRecord& order,
    const std::optional<models::KitchenTicketRecord>& ticket) const {
    const auto now = std::chrono::system_clock::now();
    const auto t = std::chrono::system_clock::to_time_t(now);
    std::tm tmUtc{};
#ifdef _WIN32
    gmtime_s(&tmUtc, &t);
#else
    gmtime_r(&t, &tmUtc);
#endif
    std::ostringstream oss;
    oss << std::put_time(&tmUtc, "%Y-%m-%dT%H:%M:%SZ");

    models::RealtimeOrderEvent ev;
    ev.eventType = eventType;
    ev.restaurantId = order.restaurantId;
    ev.orderId = order.orderId;
    ev.orderNumber = order.orderNumber;
    ev.orderStatus = order.status;
    ev.tableId = order.tableId;
    ev.tableName = order.tableName;
    ev.occurredAt = oss.str();
    if (ticket.has_value()) {
        ev.ticketId = ticket->ticketId;
        ev.ticketStatus = ticket->status;
        ev.ticket = ticket;
    }
    broadcastOrderEvent(ev);
}

std::size_t KitchenEventHub::subscriberCount(std::uint64_t restaurantId) const {
    std::lock_guard<std::mutex> lock(mutex_);
    const auto it = rooms_.find(restaurantId);
    if (it == rooms_.end()) {
        return 0;
    }
    std::size_t active = 0;
    for (const auto& conn : it->second) {
        if (conn && conn->connected()) {
            ++active;
        }
    }
    return active;
}

void KitchenEventHub::setTestEventSink(EventSink sink) {
    std::lock_guard<std::mutex> lock(mutex_);
    testSink_ = std::move(sink);
}

Json::Value KitchenEventHub::ticketToJson(const models::KitchenTicketRecord& ticket) {
    Json::Value j;
    j["ticketId"] = static_cast<Json::UInt64>(ticket.ticketId);
    j["restaurantId"] = static_cast<Json::UInt64>(ticket.restaurantId);
    j["orderId"] = static_cast<Json::UInt64>(ticket.orderId);
    j["orderNumber"] = ticket.orderNumber;
    j["orderSource"] = ticket.orderSource;
    if (ticket.tableId.has_value()) {
        j["tableId"] = static_cast<Json::UInt64>(*ticket.tableId);
    }
    if (ticket.tableName.has_value()) {
        j["tableName"] = *ticket.tableName;
    }
    j["orderStatus"] = ticket.orderStatus;
    j["status"] = ticket.status;
    j["priority"] = ticket.priority;
    if (ticket.notes.has_value()) {
        j["notes"] = *ticket.notes;
    }
    j["createdAt"] = ticket.createdAt;
    if (ticket.startedAt.has_value()) {
        j["startedAt"] = *ticket.startedAt;
    }
    if (ticket.readyAt.has_value()) {
        j["readyAt"] = *ticket.readyAt;
    }

    Json::Value itemsJson(Json::arrayValue);
    for (const auto& it : ticket.items) {
        Json::Value ij;
        ij["ticketItemId"] = static_cast<Json::UInt64>(it.ticketItemId);
        ij["orderItemId"] = static_cast<Json::UInt64>(it.orderItemId);
        ij["itemId"] = static_cast<Json::UInt64>(it.itemId);
        ij["itemName"] = it.itemNameSnapshot;
        if (it.variantNameSnapshot.has_value()) {
            ij["variantName"] = *it.variantNameSnapshot;
        }
        ij["quantity"] = it.quantity;
        ij["status"] = it.status;
        if (it.notes.has_value()) {
            ij["notes"] = *it.notes;
        }
        Json::Value addonsJson(Json::arrayValue);
        for (const auto& ad : it.addons) {
            Json::Value aj;
            aj["orderItemAddonId"] = static_cast<Json::UInt64>(ad.orderItemAddonId);
            if (ad.addonId.has_value()) {
                aj["addonId"] = static_cast<Json::UInt64>(*ad.addonId);
            }
            aj["addonName"] = ad.addonNameSnapshot;
            aj["price"] = ad.priceSnapshot;
            addonsJson.append(aj);
        }
        ij["addons"] = std::move(addonsJson);
        itemsJson.append(std::move(ij));
    }
    j["items"] = std::move(itemsJson);
    return j;
}

Json::Value KitchenEventHub::eventToJson(const models::RealtimeOrderEvent& event) {
    Json::Value j;
    j["type"] = event.eventType;
    j["restaurantId"] = static_cast<Json::UInt64>(event.restaurantId);
    j["orderId"] = static_cast<Json::UInt64>(event.orderId);
    if (event.ticketId.has_value()) {
        j["ticketId"] = static_cast<Json::UInt64>(*event.ticketId);
    }
    j["orderNumber"] = event.orderNumber;
    j["orderStatus"] = event.orderStatus;
    if (event.ticketStatus.has_value()) {
        j["ticketStatus"] = *event.ticketStatus;
    }
    if (event.tableId.has_value()) {
        j["tableId"] = static_cast<Json::UInt64>(*event.tableId);
    }
    if (event.tableName.has_value()) {
        j["tableName"] = *event.tableName;
    }
    j["occurredAt"] = event.occurredAt;
    if (event.ticket.has_value()) {
        j["ticket"] = ticketToJson(*event.ticket);
    }
    return j;
}

std::string KitchenEventHub::serializeCompactJson(const Json::Value& value) {
    Json::StreamWriterBuilder builder;
    builder["indentation"] = "";
    return Json::writeString(builder, value);
}

}  // namespace restaurant::services
