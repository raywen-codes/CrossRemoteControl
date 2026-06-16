#ifndef RTC_CORE_API_H
#define RTC_CORE_API_H

#include "rtc_core_types.h"

#ifdef __cplusplus
extern "C" {
#endif

// 生命周期 (4)
RC_EXPORT int rc_init(const RTCConfig* cfg);
RC_EXPORT int rc_set_ice_servers(const char* stun_url, const char* turn_url,
                                  const char* turn_user, const char* turn_pass);
RC_EXPORT int rc_shutdown(void);
RC_EXPORT int rc_get_version(char* buf, int len);
RC_EXPORT int rc_get_state(void);

// 连接管理 (3)
RC_EXPORT int rc_connect(const char* server_url, const char* peer_id,
                          const char* credential, TargetType* out_target_type,
                          char* out_session_id);
RC_EXPORT int rc_disconnect(const char* session_id);
RC_EXPORT int rc_get_connection_info(const char* session_id, ConnectionInfo* out_info);

// 信令桥 (4)
RC_EXPORT int rc_session_set_signaling_callbacks(
    const char* session_id,
    void (*on_sdp)(const char* sid, const char* sdp, int is_offer),
    void (*on_ice)(const char* sid, const char* candidate, const char* mid));
RC_EXPORT int rc_session_feed_remote_sdp(const char* session_id, const char* sdp, int is_offer);
RC_EXPORT int rc_session_feed_remote_ice(const char* session_id, const char* candidate, const char* mid);
RC_EXPORT int rc_session_start_offer(const char* session_id);
RC_EXPORT int rc_session_send(const char* session_id, int channel_role,
                               const uint8_t* data, size_t len);

// 回调注册 (1)
RC_EXPORT int rc_register_callbacks(const RTCCallbacks* cb);

#ifdef __cplusplus
}
#endif
#endif
