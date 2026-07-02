#include "rtc_core_api.h"
#include "config.h"
#include "session/session_impl.h"
#include "transport/webrtc_transport.h"
#include "core/callback_bridge.h"
#include <spdlog/spdlog.h>
#include <cstdio>
#include <cstring>
#include <atomic>
#include <string>
#include <unordered_map>
#include <mutex>
#include <memory>

using namespace crc::session;
using namespace crc::core;
using namespace crc::transport;

static std::atomic<int> g_state{0};
static std::atomic<int> g_session_seq{0};

// Track which sessions have already fired on_disconnected to prevent duplicates
static std::mutex g_disconnected_mutex;
static std::unordered_map<std::string, bool> g_disconnected_fired;

static TransportConfig g_transport_cfg;

// ---------------------------------------------------------------------------
// Lifecycle
// ---------------------------------------------------------------------------

int rc_init(const RTCConfig* cfg) {
    if (!cfg) return -1001;

    auto internal_cfg = InternalConfig::FromRTCConfig(cfg);
    g_transport_cfg.stun_server = internal_cfg.stun_server;
    g_transport_cfg.turn_server = internal_cfg.turn_server;
    g_transport_cfg.turn_user = internal_cfg.turn_user;
    g_transport_cfg.turn_pass = internal_cfg.turn_pass;

    g_state = 1;
    SPDLOG_INFO("[RTC] rc_init: stun='{}' turn='{}'",
                g_transport_cfg.stun_server, g_transport_cfg.turn_server);
    return 0;
}

int rc_set_ice_servers(const char* stun_url, const char* turn_url,
                        const char* turn_user, const char* turn_pass) {
    if (stun_url && stun_url[0]) {
        g_transport_cfg.stun_server = stun_url;
        SPDLOG_INFO("[RTC] ICE STUN server updated: {}", stun_url);
    }
    if (turn_url && turn_url[0]) {
        g_transport_cfg.turn_server = turn_url;
        SPDLOG_INFO("[RTC] ICE TURN server updated: {}", turn_url);
    }
    if (turn_user && turn_user[0]) {
        g_transport_cfg.turn_user = turn_user;
    }
    if (turn_pass && turn_pass[0]) {
        g_transport_cfg.turn_pass = turn_pass;
    }
    return 0;
}

int rc_shutdown(void) {
    g_state = 0;
    return 0;
}

int rc_get_version(char* buf, int len) {
    if (!buf || len < 8) return -1001;
    std::snprintf(buf, len, "1.0.0");
    return 0;
}

int rc_get_state(void) {
    return g_state;
}

// ---------------------------------------------------------------------------
// Connection management
// ---------------------------------------------------------------------------

static TargetType detectTargetType(const char* peer_id) {
    if (!peer_id) return TARGET_WINDOWS_DESKTOP;
    std::string pid(peer_id);
    if (pid.find("linux") != std::string::npos ||
        pid.find("shell") != std::string::npos) {
        return TARGET_LINUX_SHELL;
    }
    return TARGET_WINDOWS_DESKTOP;
}

int rc_connect(const char* server_url, const char* peer_id,
               const char* credential, TargetType* out_target_type,
               char* out_session_id) {
    if (!server_url || !out_target_type || !out_session_id) return -1001;

    TargetType target = detectTargetType(peer_id);
    *out_target_type = target;

    int seq = ++g_session_seq;
    std::string sid = "sess_" + std::to_string(seq);
    std::snprintf(out_session_id, 64, "%s", sid.c_str());

    auto* session = SessionManager::instance().createSession(sid, target);
    if (session) {
        SPDLOG_INFO("[RTC] rc_connect: session created sid={} targetType={}", sid, static_cast<int>(target));
        session->initTransport(g_transport_cfg);

        // Set up data callback — forward all channel data to the upper layer
        session->setDataCallback(
            [sid](int channel_role, const uint8_t* data, size_t len) {
                auto* cb = CallbackBridge::instance().get();
                if (cb && cb->on_data) {
                    if (channel_role == 0) {
                        SPDLOG_TRACE("[RTC] Fwd video data to app: sid={} len={}", sid, len);
                    } else {
                        SPDLOG_DEBUG("[RTC] Fwd data to app: sid={} channel={} len={}", sid, channel_role, len);
                    }
                    cb->on_data(sid.c_str(), channel_role, data, len);
                } else {
                    SPDLOG_WARN("[RTC] No on_data callback registered! sid={} channel={} len={}", sid, channel_role, len);
                }
            });

        // Note: startSignaling() is deferred to rc_session_set_signaling_callbacks()
        // so that SDP/ICE callbacks are wired before the offer is generated.
        //
        // on_connected is NOT fired here — it fires when PeerConnection state
        // reaches "Connected" (state=2), which happens after SDP/ICE exchange.
        session->setStateChangeCallback(
            [sid, target](const std::string&, int state) {
                auto* cb = CallbackBridge::instance().get();
                if (state == 2) {  // rtc::PeerConnection::State::Connected
                    SPDLOG_INFO("[RTC] PeerConnection Connected, firing on_connected: sid={}", sid);
                    if (cb && cb->on_connected) {
                        cb->on_connected(sid.c_str(), target, nullptr);
                    }
                } else if (state == 3 || state == 4 || state == 5) {
                    // Disconnected(3), Failed(4), Closed(5)
                    // Guard against duplicate on_disconnected (rc_disconnect may
                    // also fire it when destroying the session).
                    {
                        std::lock_guard<std::mutex> lk(g_disconnected_mutex);
                        if (g_disconnected_fired[sid]) {
                            SPDLOG_DEBUG("[RTC] on_disconnected already fired for {}, skip state={}", sid, state);
                            return;
                        }
                        g_disconnected_fired[sid] = true;
                    }
                    static const char* stateNames[] = {"New", "Connecting", "Connected", "Disconnected", "Failed", "Closed"};
                    const char* name = (state >= 0 && state <= 5) ? stateNames[state] : "?";
                    SPDLOG_INFO("[RTC] PeerConnection {} ({}), firing on_disconnected: sid={}", name, state, sid);
                    if (cb && cb->on_disconnected) {
                        cb->on_disconnected(sid.c_str(), state);
                    }
                }
            });

        SPDLOG_INFO("[RTC] rc_connect: session created, waiting for signaling + connection: sid={}", sid);
        return 0;
    }

    SPDLOG_ERROR("[RTC] rc_connect: FAILED to create session sid={}", sid);
    return -1;
}

int rc_disconnect(const char* session_id) {
    if (!session_id) return -1001;

    // Mark disconnected so the PeerConnection state callback won't fire a duplicate
    {
        std::lock_guard<std::mutex> lk(g_disconnected_mutex);
        g_disconnected_fired[session_id] = true;
    }

    auto* cb = CallbackBridge::instance().get();
    SessionManager::instance().destroySession(session_id);

    if (cb && cb->on_disconnected) {
        cb->on_disconnected(session_id, 0);
    }

    // Clean up the map entry (defer to avoid race with state callback)
    {
        std::lock_guard<std::mutex> lk(g_disconnected_mutex);
        g_disconnected_fired.erase(session_id);
    }
    return 0;
}

int rc_get_connection_info(const char* session_id, ConnectionInfo* out_info) {
    if (!session_id || !out_info) return -1001;
    auto* session = SessionManager::instance().getSession(session_id);
    if (!session) return -1;

    out_info->connected = (session->state() == 2) ? 1 : 0;  // Connected = 2
    out_info->is_p2p = session->isRelayDetected() ? 0 : 1;
    out_info->rtt_ms = 0;
    out_info->loss_rate = 0.0f;
    out_info->bitrate_kbps = 0;
    out_info->fps = 0;
    out_info->width = 0;
    out_info->height = 0;
    out_info->codec = "";
    out_info->bytes_sent = session->getBytesSent();
    out_info->bytes_recv = session->getBytesReceived();
    return 0;
}

// ---------------------------------------------------------------------------
// Signaling bridge
// ---------------------------------------------------------------------------

int rc_session_set_signaling_callbacks(
    const char* session_id,
    void (*on_sdp)(const char* sid, const char* sdp, int is_offer),
    void (*on_ice)(const char* sid, const char* candidate, const char* mid))
{
    auto* session = SessionManager::instance().getSession(session_id);
    if (!session) return -1;

    std::string sid(session_id);
    session->setSignalingCallbacks(
        [on_sdp, sid](const std::string& ssid, const std::string& sdp, bool is_offer) {
            if (on_sdp) on_sdp(ssid.c_str(), sdp.c_str(), is_offer ? 1 : 0);
        },
        [on_ice, sid](const std::string& ssid, const std::string& candidate, const std::string& mid) {
            if (on_ice) on_ice(ssid.c_str(), candidate.c_str(), mid.c_str());
        });

    // Deferred start: kick off signaling now that callbacks are wired
    SPDLOG_INFO("[RTC] rc_session_set_signaling_callbacks: starting signaling for sid={}", session_id);
    session->startSignaling();
    return 0;
}

int rc_session_feed_remote_sdp(const char* session_id, const char* sdp, int is_offer) {
    if (!session_id || !sdp) return -1001;
    auto* session = SessionManager::instance().getSession(session_id);
    if (!session) return -1;
    session->onRemoteSdp(sdp, is_offer != 0);
    return 0;
}

int rc_session_feed_remote_ice(const char* session_id, const char* candidate, const char* mid) {
    if (!session_id || !candidate) return -1001;
    auto* session = SessionManager::instance().getSession(session_id);
    if (!session) return -1;
    session->onRemoteIce(candidate, mid ? mid : "");
    return 0;
}

int rc_session_start_offer(const char* session_id) {
    if (!session_id) return -1001;
    auto* session = SessionManager::instance().getSession(session_id);
    if (!session) {
        SPDLOG_ERROR("[RTC] rc_session_start_offer: session NOT FOUND sid={}", session_id);
        return -1;
    }
    session->startOffer();
    return 0;
}

int rc_session_send(const char* session_id, int channel_role,
                     const uint8_t* data, size_t len) {
    if (!session_id || !data || len == 0) return -1001;
    auto* session = SessionManager::instance().getSession(session_id);
    if (!session) {
        SPDLOG_ERROR("[RTC] rc_session_send: session NOT FOUND sid={}", session_id);
        return -1;
    }
    int ret = session->send(channel_role, data, len) ? 0 : -1;
    if (ret != 0) {
        SPDLOG_WARN("[RTC] rc_session_send FAILED: sid={} channel={} len={} ret={}",
                    session_id, channel_role, len, ret);
    }
    return ret;
}

// ---------------------------------------------------------------------------
// Callback registration
// ---------------------------------------------------------------------------

int rc_register_callbacks(const RTCCallbacks* cb) {
    if (!cb) return -1001;
    CallbackBridge::instance().set(cb);
    return 0;
}
