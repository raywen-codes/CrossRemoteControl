#include "data_channel_manager.h"
#include <spdlog/spdlog.h>
#include <exception>

namespace crc {
namespace transport {

static const char* channelNames[] = {"video", "control", "file", "shell", "audio"};

ChannelConfig DataChannelManager::configForRole(ChannelRole role) {
    switch (role) {
        case ChannelRole::Video: return {role, false, false, 0};
        case ChannelRole::Control: return {role, true, true, -1};
        case ChannelRole::File: return {role, true, true, -1};
        case ChannelRole::Shell: return {role, true, true, -1};
        case ChannelRole::Audio: return {role, false, true, 0};
    }
    return {role, true, true, -1};
}

DataChannelManager::DataChannelManager(rtc::PeerConnection* pc) : pc_(pc) {}

void DataChannelManager::createAllChannels() {
    SPDLOG_INFO("[DCMgr] Creating all data channels (negotiated)...");
    createChannel(ChannelRole::Video);
    createChannel(ChannelRole::Control);
    createChannel(ChannelRole::File);
    createChannel(ChannelRole::Shell);
    SPDLOG_INFO("[DCMgr] All 4 channels created");
}

std::shared_ptr<rtc::DataChannel> DataChannelManager::createChannel(ChannelRole role) {
    auto cfg = configForRole(role);
    rtc::DataChannelInit init;
    init.reliability.unordered = !cfg.ordered;
    if (cfg.max_retransmits >= 0) {
        init.reliability.maxRetransmits = cfg.max_retransmits;
    }

    init.negotiated = true;
    init.id = static_cast<uint16_t>(role);  // Video=0, Control=1, File=2, Shell=3 — both sides pair by ID

    const char* label = channelNames[static_cast<int>(role)];
    SPDLOG_INFO("[DCMgr] Creating channel: label={} id={} unordered={} maxRetransmits={}",
                label, static_cast<int>(role), init.reliability.unordered, cfg.max_retransmits);

    auto dc = pc_->createDataChannel(label, init);
    dc->onOpen([role, label, this]() {
        channel_ready_[static_cast<int>(role)] = true;
        SPDLOG_INFO("[DCMgr] Channel OPEN: label={} id={}", label, static_cast<int>(role));
    });
    dc->onMessage([role, label, this](rtc::message_variant msg) {
        if (std::holds_alternative<rtc::binary>(msg)) {
            auto& message = std::get<rtc::binary>(msg);
            size_t sz = message.size();

            // Count received bytes (cumulative)
            bytes_recv_ += sz;
            bytes_recv_per_channel_[static_cast<int>(role)] += sz;

            // trace for high-frequency video, debug for control/file/shell
            if (role == ChannelRole::Video) {
                SPDLOG_TRACE("[DCMgr] RX video: {} bytes on channel '{}'", sz, label);
            } else {
                SPDLOG_DEBUG("[DCMgr] RX data: {} bytes on channel '{}' (role={})",
                             sz, label, static_cast<int>(role));
            }
            if (on_data_) {
                on_data_(role, reinterpret_cast<const uint8_t*>(message.data()), sz);
            }
        }
    });
    channels_[role] = dc;
    return dc;
}

void DataChannelManager::onChannelOpen(std::shared_ptr<rtc::DataChannel> dc) {
    (void)dc; // reserved for future channel-open tracking
}

std::shared_ptr<rtc::DataChannel> DataChannelManager::getReadyChannel(ChannelRole role) {
    auto it = channels_.find(role);
    if (it == channels_.end()) {
        SPDLOG_WARN("[DCMgr] getReadyChannel: role={} not found in channels_", static_cast<int>(role));
        return nullptr;
    }
    if (!it->second) {
        SPDLOG_WARN("[DCMgr] getReadyChannel: role={} channel pointer is null", static_cast<int>(role));
        return nullptr;
    }
    if (!channel_ready_[static_cast<int>(role)]) {
        SPDLOG_DEBUG("[DCMgr] getReadyChannel: role={} channel NOT open yet", static_cast<int>(role));
        return nullptr;  // cached by onOpen
    }
    return it->second;
}

bool DataChannelManager::send(ChannelRole role, const uint8_t* data, size_t len) {
    auto dc = getReadyChannel(role);
    if (!dc) {
        SPDLOG_WARN("[DCMgr] send FAILED: role={} len={} — channel not ready", static_cast<int>(role), len);
        return false;
    }
    try {
        bool ok = dc->send(reinterpret_cast<const std::byte*>(data), len);
        if (role == ChannelRole::Video) {
            SPDLOG_TRACE("[DCMgr] TX video: {} bytes → {}", len, ok ? "ok" : "FAIL");
        } else {
            SPDLOG_DEBUG("[DCMgr] TX data: {} bytes on role={} → {}", len, static_cast<int>(role), ok ? "ok" : "FAIL");
        }
        if (ok) {
            // Count sent bytes (cumulative, only on success)
            bytes_sent_ += len;
            bytes_sent_per_channel_[static_cast<int>(role)] += len;
        } else {
            SPDLOG_WARN("[DCMgr] dc->send returned false: role={} len={}", static_cast<int>(role), len);
        }
        return ok;
    } catch (const std::exception& e) {
        SPDLOG_ERROR("[DCMgr] dc->send THREW: role={} len={} err={}", static_cast<int>(role), len, e.what());
        return false;
    } catch (...) {
        SPDLOG_ERROR("[DCMgr] dc->send THREW unknown exception: role={} len={}", static_cast<int>(role), len);
        return false;
    }
}

bool DataChannelManager::sendString(ChannelRole role, const std::string& msg) {
    auto dc = getReadyChannel(role);
    if (!dc) return false;
    bool ok = dc->send(msg);
    if (ok) {
        bytes_sent_ += msg.size();
        bytes_sent_per_channel_[static_cast<int>(role)] += msg.size();
    }
    return ok;
}

std::shared_ptr<rtc::DataChannel> DataChannelManager::channel(ChannelRole role) {
    auto it = channels_.find(role);
    return it != channels_.end() ? it->second : nullptr;
}

} // namespace transport
} // namespace crc
