#pragma once
#include <rtc/rtc.hpp>
#include <memory>
#include <functional>
#include <string>
#include <map>

namespace crc {
namespace transport {

using IceCallback = std::function<void(const std::string& candidate, const std::string& mid)>;
using SdpCallback = std::function<void(const std::string& sdp)>;
using StateCallback = std::function<void(int state)>;

struct TransportConfig {
    std::string stun_server;
    std::string turn_server;
    std::string turn_user;
    std::string turn_pass;
};

class WebRTCTransport {
public:
    explicit WebRTCTransport(const TransportConfig& cfg);
    ~WebRTCTransport();

    void setLocalCallbacks(SdpCallback on_sdp, IceCallback on_ice);
    void createOffer(SdpCallback on_sdp, IceCallback on_ice);
    void initiateOffer();  // Create bootstrap channel to trigger SDP generation
    void setRemoteOffer(const std::string& sdp, SdpCallback on_answer, IceCallback on_ice);
    void setRemoteAnswer(const std::string& sdp);
    void addRemoteCandidate(const std::string& candidate, const std::string& mid);

    void setupIncomingChannelHandler();
    void setOnStateChange(StateCallback cb);
    int state() const;

    rtc::PeerConnection* peerConnection() { return pc_.get(); }

    // Relay detection
    bool hasRelayCandidate() const { return relay_detected_; }
    const std::string& lastLocalSdp() const { return last_local_sdp_; }
    void checkRelayFromSdp(const std::string& sdp);

private:
    void setupIceServers(rtc::Configuration& rtc_cfg);
    void onLocalCandidateImpl(const std::string& candidate, const std::string& mid,
                              const IceCallback& user_cb);
    void onLocalDescriptionImpl(const std::string& sdp, const SdpCallback& user_cb);

    std::unique_ptr<rtc::PeerConnection> pc_;
    TransportConfig cfg_;

    // Relay detection state
    bool relay_detected_ = false;
    std::string last_local_sdp_;
};

} // namespace transport
} // namespace crc
