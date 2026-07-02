#pragma once
#include <string>
#include <memory>
#include <vector>
#include <atomic>
#include <functional>
#include <unordered_map>
#include <mutex>
#include <cstdint>

namespace crc {

namespace transport { class WebRTCTransport; class DataChannelManager; struct TransportConfig; }

namespace session {

enum class SessionState {
    Created = 0,
    Connecting = 1,
    Connected = 2,
    Disconnected = 3,
    Failed = 4
};

using SdpSignalCallback = std::function<void(const std::string& sid, const std::string& sdp, bool is_offer)>;
using IceSignalCallback = std::function<void(const std::string& sid, const std::string& candidate, const std::string& mid)>;
using StateChangeCallback = std::function<void(const std::string& sid, int state)>;

class SessionImpl {
public:
    SessionImpl(const std::string& session_id, int target_type);
    ~SessionImpl();

    void initTransport(const transport::TransportConfig& cfg);
    void startSignaling();
    void startOffer();       // 主动生成 SDP offer（Guest/控制端 调用）
    bool send(int role, const uint8_t* data, size_t len);

    void setSignalingCallbacks(SdpSignalCallback on_sdp, IceSignalCallback on_ice);
    void setDataCallback(std::function<void(int channel_role, const uint8_t* data, size_t len)> cb);
    void setStateChangeCallback(StateChangeCallback cb);

    void onSdpGenerated(const std::string& sdp, bool is_offer);
    void onIceCandidate(const std::string& candidate, const std::string& mid);
    void onRemoteSdp(const std::string& sdp, bool is_offer);
    void onRemoteIce(const std::string& candidate, const std::string& mid);
    void onChannelData(int channel_role, const uint8_t* data, size_t len);
    void onStateChange(int state);

    std::string sessionId() const { return session_id_; }
    int targetType() const { return target_type_; }
    int state() const { return state_; }
    void setState(SessionState s) { state_ = static_cast<int>(s); }

    bool signalingStarted() const { return signaling_started_; }

    // Stats queries
    bool isRelayDetected() const;
    uint64_t getBytesSent() const;
    uint64_t getBytesReceived() const;

private:
    std::string session_id_;
    int target_type_;
    std::atomic<int> state_{0};
    bool signaling_started_ = false;
    bool channels_created_ = false;

    std::unique_ptr<transport::WebRTCTransport> transport_;
    std::unique_ptr<transport::DataChannelManager> channels_;

    SdpSignalCallback on_sdp_signal_;
    IceSignalCallback on_ice_signal_;
    std::function<void(int, const uint8_t*, size_t)> on_data_;
    StateChangeCallback on_state_change_;
    bool is_offerer_ = false;
};

class SessionManager {
public:
    static SessionManager& instance();

    SessionImpl* createSession(const std::string& id, int target_type);
    SessionImpl* getSession(const std::string& id);
    void destroySession(const std::string& id);

private:
    std::unordered_map<std::string, std::unique_ptr<SessionImpl>> sessions_;
    std::mutex mutex_;
};

} // namespace session
} // namespace crc
