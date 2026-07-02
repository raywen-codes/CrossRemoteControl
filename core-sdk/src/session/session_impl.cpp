#include "session_impl.h"
#include "../transport/webrtc_transport.h"
#include "../transport/data_channel_manager.h"
#include <spdlog/spdlog.h>

namespace crc {
namespace session {

SessionImpl::SessionImpl(const std::string& id, int target_type)
    : session_id_(id), target_type_(target_type) {
    SPDLOG_INFO("[Session] Created: sid={} targetType={}", id, target_type);
}

SessionImpl::~SessionImpl() {
    SPDLOG_INFO("[Session] Destroyed: sid={}", session_id_);
}

void SessionImpl::initTransport(const transport::TransportConfig& cfg) {
    SPDLOG_INFO("[Session] initTransport: sid={}", session_id_);
    transport_ = std::make_unique<transport::WebRTCTransport>(cfg);
    channels_ = std::make_unique<transport::DataChannelManager>(transport_->peerConnection());
    transport_->setOnStateChange([this](int s) { onStateChange(s); });
    transport_->setupIncomingChannelHandler();
}

void SessionImpl::startSignaling() {
    if (!transport_ || !channels_ || signaling_started_) return;
    signaling_started_ = true;
    SPDLOG_INFO("[Session] startSignaling: sid={}", session_id_);

    // Set the data callback only. Channels are created later:
    //   - Guest: in startOffer() (after setting callbacks + bootstrap)
    //   - Host:  in onRemoteSdp() (after setRemoteOffer / generating answer)
    channels_->setOnData([this](transport::ChannelRole role, const uint8_t* data, size_t len) {
        if (on_data_) {
            on_data_(static_cast<int>(role), data, len);
        }
    });
}

void SessionImpl::setSignalingCallbacks(SdpSignalCallback on_sdp, IceSignalCallback on_ice) {
    on_sdp_signal_ = std::move(on_sdp);
    on_ice_signal_ = std::move(on_ice);
}

void SessionImpl::setDataCallback(std::function<void(int, const uint8_t*, size_t)> cb) {
    on_data_ = std::move(cb);
}

void SessionImpl::setStateChangeCallback(StateChangeCallback cb) {
    on_state_change_ = std::move(cb);
}

void SessionImpl::onSdpGenerated(const std::string& sdp, bool is_offer) {
    SPDLOG_INFO("[Session] SDP {} generated: sid={} sdpLen={}",
                is_offer ? "OFFER" : "ANSWER", session_id_, sdp.size());
    if (on_sdp_signal_) on_sdp_signal_(session_id_, sdp, is_offer);
}

void SessionImpl::onIceCandidate(const std::string& candidate, const std::string& mid) {
    if (on_ice_signal_) on_ice_signal_(session_id_, candidate, mid);
}

void SessionImpl::onRemoteSdp(const std::string& sdp, bool is_offer) {
    SPDLOG_INFO("[Session] Remote SDP received: sid={} type={} len={}",
                session_id_, is_offer ? "offer" : "answer", sdp.size());
    if (transport_) {
        if (is_offer) {
            transport_->setRemoteOffer(sdp,
                [this](const std::string& s) { onSdpGenerated(s, false); },
                [this](const std::string& c, const std::string& m) { onIceCandidate(c, m); });

            // Create negotiated channels now — the SCTP transport is being
            // established by setRemoteOffer, so channels will connect once
            // the ICE + DTLS handshake completes.
            if (!channels_created_) {
                channels_created_ = true;
                channels_->createAllChannels();
                SPDLOG_INFO("[Session] Host channels created after remote offer: sid={}", session_id_);
            }
        } else {
            transport_->setRemoteAnswer(sdp);
        }
    }
}

void SessionImpl::onRemoteIce(const std::string& candidate, const std::string& mid) {
    if (transport_) {
        transport_->addRemoteCandidate(candidate, mid);
    }
}

void SessionImpl::onStateChange(int state) {
    SPDLOG_INFO("[Session] PeerConnection state: sid={} state={}", session_id_, state);
    state_ = state;
    // When connected, perform SDP-based relay detection as a fallback
    if (state == 2 && transport_) {
        transport_->checkRelayFromSdp(transport_->lastLocalSdp());
    }
    if (on_state_change_) {
        on_state_change_(session_id_, state);
    }
}

bool SessionImpl::isRelayDetected() const {
    return transport_ ? transport_->hasRelayCandidate() : false;
}

uint64_t SessionImpl::getBytesSent() const {
    return channels_ ? channels_->getBytesSent() : 0;
}

uint64_t SessionImpl::getBytesReceived() const {
    return channels_ ? channels_->getBytesReceived() : 0;
}

void SessionImpl::startOffer() {
    if (!transport_ || !channels_) {
        SPDLOG_ERROR("[Session] startOffer: transport/channels not initialized sid={}", session_id_);
        return;
    }
    if (is_offerer_) {
        SPDLOG_WARN("[Session] startOffer: already initiated sid={}", session_id_);
        return;
    }
    is_offerer_ = true;

    // Step 1: Set local SDP/ICE callbacks for the OFFERER role.
    SPDLOG_INFO("[Session] startOffer: setting offer callbacks sid={}", session_id_);
    transport_->setLocalCallbacks(
        [this](const std::string& sdp) {
            SPDLOG_INFO("[Session] Local SDP OFFER generated: sid={} len={}", session_id_, sdp.size());
            onSdpGenerated(sdp, true);
        },
        [this](const std::string& candidate, const std::string& mid) {
            SPDLOG_DEBUG("[Session] Local ICE: sid={} mid={}", session_id_, mid);
            onIceCandidate(candidate, mid);
        });

    // Step 2: Create a non-negotiated bootstrap channel FIRST to trigger SDP.
    SPDLOG_INFO("[Session] startOffer: creating bootstrap channel sid={}", session_id_);
    transport_->initiateOffer();

    // Step 3: Create negotiated channels AFTER the bootstrap so they don't
    // interfere with SDP generation. The bootstrap already triggered the
    // SCTP setup, so these channels connect once the PeerConnection is ready.
    if (!channels_created_) {
        channels_created_ = true;
        channels_->createAllChannels();
        SPDLOG_INFO("[Session] Guest negotiated channels created after bootstrap: sid={}", session_id_);
    }
}

bool SessionImpl::send(int role, const uint8_t* data, size_t len) {
    if (!channels_) {
        SPDLOG_ERROR("[Session] send FAILED: sid={} role={} — channels_ is null", session_id_, role);
        return false;
    }
    bool ok = channels_->send(static_cast<transport::ChannelRole>(role), data, len);
    if (!ok) {
        SPDLOG_DEBUG("[Session] send FAILED: sid={} role={} len={}", session_id_, role, len);
    }
    return ok;
}

// SessionManager
SessionManager& SessionManager::instance() {
    static SessionManager mgr;
    return mgr;
}

SessionImpl* SessionManager::createSession(const std::string& id, int target_type) {
    std::lock_guard<std::mutex> lock(mutex_);
    auto session = std::make_unique<SessionImpl>(id, target_type);
    auto* ptr = session.get();
    sessions_[id] = std::move(session);
    return ptr;
}

SessionImpl* SessionManager::getSession(const std::string& id) {
    std::lock_guard<std::mutex> lock(mutex_);
    auto it = sessions_.find(id);
    return it != sessions_.end() ? it->second.get() : nullptr;
}

void SessionManager::destroySession(const std::string& id) {
    std::lock_guard<std::mutex> lock(mutex_);
    sessions_.erase(id);
}

} // namespace session
} // namespace crc
