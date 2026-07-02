#include "webrtc_transport.h"
#include <spdlog/spdlog.h>
#include <exception>

namespace crc {
namespace transport {

WebRTCTransport::WebRTCTransport(const TransportConfig& cfg) : cfg_(cfg) {
    rtc::Configuration rtc_cfg;
    setupIceServers(rtc_cfg);
    pc_ = std::make_unique<rtc::PeerConnection>(rtc_cfg);
    SPDLOG_INFO("[Transport] PeerConnection created: stun={} turn={}",
                cfg_.stun_server.empty() ? "none" : cfg_.stun_server,
                cfg_.turn_server.empty() ? "none" : cfg_.turn_server);

    // Register a permanent onLocalCandidate to inspect all gathered ICE candidates
    // for relay detection. This fires for every candidate (host/srflx/relay).
    pc_->onLocalCandidate([this](rtc::Candidate cand) {
        std::string c = std::string(cand.candidate());
        if (c.find(" typ relay ") != std::string::npos) {
            relay_detected_ = true;
            SPDLOG_INFO("[Transport] Relay candidate detected: {}",
                        c.substr(0, 80));
        }
    });
}

WebRTCTransport::~WebRTCTransport() {
    if (pc_) pc_->close();
}

void WebRTCTransport::setupIceServers(rtc::Configuration& rtc_cfg) {
    if (!cfg_.stun_server.empty()) {
        rtc::IceServer stun(cfg_.stun_server);
        rtc_cfg.iceServers.push_back(stun);
    }
    if (!cfg_.turn_server.empty()) {
        rtc::IceServer turn(cfg_.turn_server);
        turn.username = cfg_.turn_user;
        turn.password = cfg_.turn_pass;
        turn.relayType = rtc::IceServer::RelayType::TurnUdp;
        rtc_cfg.iceServers.push_back(turn);
    }
}

void WebRTCTransport::setLocalCallbacks(SdpCallback on_sdp, IceCallback on_ice) {
    pc_->onLocalDescription([this, on_sdp](rtc::Description desc) {
        onLocalDescriptionImpl(std::string(desc), on_sdp);
    });
    pc_->onLocalCandidate([this, on_ice](rtc::Candidate cand) {
        onLocalCandidateImpl(std::string(cand.candidate()),
                             std::string(cand.mid()), on_ice);
    });
}

void WebRTCTransport::createOffer(SdpCallback on_sdp, IceCallback on_ice) {
    pc_->onLocalDescription([this, on_sdp](rtc::Description desc) {
        onLocalDescriptionImpl(std::string(desc), on_sdp);
    });
    pc_->onLocalCandidate([this, on_ice](rtc::Candidate cand) {
        onLocalCandidateImpl(std::string(cand.candidate()),
                             std::string(cand.mid()), on_ice);
    });
    pc_->createDataChannel("__init__");
}

void WebRTCTransport::initiateOffer() {
    // 创建一个非协商（negotiated=false）的 bootstrap 通道
    // 这会触发 libdatachannel 生成 SDP offer，从而启动 SDP/ICE 交换
    SPDLOG_INFO("[Transport] initiateOffer: creating bootstrap channel to trigger SDP generation");
    pc_->createDataChannel("__init__");
}

void WebRTCTransport::setupIncomingChannelHandler() {
    // Accept incoming non-negotiated data channels from the remote peer.
    // The bootstrap "__init__" channel triggers SCTP setup — this handler
    // just accepts it so the SCTP association stays alive for our negotiated channels.
    pc_->onDataChannel([](std::shared_ptr<rtc::DataChannel> dc) {
        auto stream = dc->stream();
        SPDLOG_INFO("[Transport] Incoming remote DataChannel accepted: label={} stream={}",
                    dc->label(), stream.has_value() ? static_cast<int>(stream.value()) : -1);
        dc->onOpen([label = dc->label()]() {
            SPDLOG_INFO("[Transport] Incoming channel opened: label={}", label);
        });
        dc->onMessage([](rtc::message_variant) {
            // Bootstrap channel carries no application data
            SPDLOG_TRACE("[Transport] Data on incoming bootstrap channel, ignored");
        });
    });
    SPDLOG_INFO("[Transport] Incoming DataChannel handler installed");
}

void WebRTCTransport::setRemoteOffer(const std::string& sdp, SdpCallback on_answer, IceCallback on_ice) {
    SPDLOG_INFO("[Transport] setRemoteOffer: sdpLen={}", sdp.size());
    pc_->onLocalDescription([this, on_answer](rtc::Description desc) {
        onLocalDescriptionImpl(std::string(desc), on_answer);
    });
    pc_->onLocalCandidate([this, on_ice](rtc::Candidate cand) {
        onLocalCandidateImpl(std::string(cand.candidate()),
                             std::string(cand.mid()), on_ice);
    });
    try {
        pc_->setRemoteDescription(rtc::Description(sdp, "offer"));
    } catch (const std::exception& e) {
        SPDLOG_ERROR("[Transport] setRemoteOffer FAILED: {}", e.what());
    }
}

void WebRTCTransport::setRemoteAnswer(const std::string& sdp) {
    SPDLOG_INFO("[Transport] setRemoteAnswer: sdpLen={}", sdp.size());
    try {
        pc_->setRemoteDescription(rtc::Description(sdp, "answer"));
    } catch (const std::exception& e) {
        SPDLOG_ERROR("[Transport] setRemoteAnswer FAILED: {}", e.what());
    }
}

void WebRTCTransport::addRemoteCandidate(const std::string& candidate, const std::string& mid) {
    // Guard: libdatachannel may crash on malformed or mDNS ICE candidates
    if (candidate.empty()) {
        SPDLOG_WARN("[Transport] addRemoteCandidate: skipping empty candidate");
        return;
    }
    if (candidate.find(".local") != std::string::npos) {
        SPDLOG_INFO("[Transport] addRemoteCandidate: skipping mDNS candidate (unsupported by libdatachannel)");
        return;
    }
    try {
        rtc::Candidate cand(candidate, mid);
        pc_->addRemoteCandidate(cand);
    } catch (const std::exception& e) {
        SPDLOG_ERROR("[Transport] addRemoteCandidate FAILED: {}", e.what());
    }
}

void WebRTCTransport::setOnStateChange(StateCallback cb) {
    pc_->onStateChange([cb](rtc::PeerConnection::State s) {
        static const char* stateNames[] = {"New", "Connecting", "Connected", "Disconnected", "Failed", "Closed"};
        int idx = static_cast<int>(s);
        SPDLOG_INFO("[Transport] PeerConnection state → {} ({})",
                    (idx >= 0 && idx < 6) ? stateNames[idx] : "?", idx);
        cb(idx);
    });
}

int WebRTCTransport::state() const {
    return static_cast<int>(pc_->state());
}

void WebRTCTransport::onLocalCandidateImpl(const std::string& candidate,
                                            const std::string& mid,
                                            const IceCallback& user_cb) {
    // Relay detection: check candidate type string
    if (!relay_detected_ && candidate.find(" typ relay ") != std::string::npos) {
        relay_detected_ = true;
        SPDLOG_INFO("[Transport] Relay candidate detected in callback: {}",
                    candidate.substr(0, 80));
    }
    if (user_cb) {
        user_cb(candidate, mid);
    }
}

void WebRTCTransport::onLocalDescriptionImpl(const std::string& sdp,
                                              const SdpCallback& user_cb) {
    last_local_sdp_ = sdp;
    if (user_cb) {
        user_cb(sdp);
    }
}

void WebRTCTransport::checkRelayFromSdp(const std::string& sdp) {
    if (relay_detected_) return; // already known
    if (sdp.find(" typ relay ") != std::string::npos) {
        relay_detected_ = true;
        SPDLOG_INFO("[Transport] Relay confirmed via SDP");
    }
}

} // namespace transport
} // namespace crc
