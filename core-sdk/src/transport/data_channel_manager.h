#pragma once
#include <rtc/rtc.hpp>
#include <functional>
#include <memory>
#include <string>
#include <map>
#include <atomic>
#include <cstdint>

namespace crc {
namespace transport {

enum class ChannelRole {
    Video,
    Control,
    File,
    Shell,
    Audio
};

struct ChannelConfig {
    ChannelRole role;
    bool reliable;
    bool ordered;
    int max_retransmits;
};

using ChannelDataCallback = std::function<void(ChannelRole role, const uint8_t* data, size_t len)>;

class DataChannelManager {
public:
    explicit DataChannelManager(rtc::PeerConnection* pc);
    ~DataChannelManager() = default;

    void createAllChannels();
    void onChannelOpen(std::shared_ptr<rtc::DataChannel> dc);

    void setOnData(ChannelDataCallback cb) { on_data_ = std::move(cb); }

    bool send(ChannelRole role, const uint8_t* data, size_t len);
    bool sendString(ChannelRole role, const std::string& msg);

    std::shared_ptr<rtc::DataChannel> channel(ChannelRole role);

    static ChannelConfig configForRole(ChannelRole role);

    // Byte counters (cumulative, thread-safe)
    uint64_t getBytesSent() const { return bytes_sent_.load(); }
    uint64_t getBytesReceived() const { return bytes_recv_.load(); }
    uint64_t getBytesSent(ChannelRole role) const {
        return bytes_sent_per_channel_[static_cast<int>(role)].load();
    }
    uint64_t getBytesReceived(ChannelRole role) const {
        return bytes_recv_per_channel_[static_cast<int>(role)].load();
    }

private:
    std::shared_ptr<rtc::DataChannel> createChannel(ChannelRole role);
    std::shared_ptr<rtc::DataChannel> getReadyChannel(ChannelRole role);

    rtc::PeerConnection* pc_;
    std::map<ChannelRole, std::shared_ptr<rtc::DataChannel>> channels_;
    bool channel_ready_[5] = {};               // cached open state, set by onOpen callback
    ChannelDataCallback on_data_;

    // Cumulative byte counters (atomic for cross-thread safety)
    std::atomic<uint64_t> bytes_sent_{0};
    std::atomic<uint64_t> bytes_recv_{0};
    std::atomic<uint64_t> bytes_sent_per_channel_[5] = {};
    std::atomic<uint64_t> bytes_recv_per_channel_[5] = {};
};

} // namespace transport
} // namespace crc
