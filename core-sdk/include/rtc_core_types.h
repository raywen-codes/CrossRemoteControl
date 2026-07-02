#ifndef RTC_CORE_TYPES_H
#define RTC_CORE_TYPES_H

#include <stdint.h>

#ifdef _WIN32
#include <windows.h>
#else
typedef void* HWND;
#endif

#ifdef _WIN32
#define RC_EXPORT __declspec(dllexport)
#else
#define RC_EXPORT __attribute__((visibility("default")))
#endif

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    TARGET_WINDOWS_DESKTOP = 0,
    TARGET_LINUX_SHELL = 1
} TargetType;

typedef struct {
    const char* stun_server;
    const char* turn_server;
    const char* turn_user;
    const char* turn_pass;
} RTCConfig;

typedef struct {
    int connected;
    int is_p2p;
    int rtt_ms;
    float loss_rate;
    int bitrate_kbps;
    int fps;
    int width, height;
    const char* codec;
    uint64_t bytes_sent;    // cumulative bytes sent on all DataChannels
    uint64_t bytes_recv;    // cumulative bytes received on all DataChannels
} ConnectionInfo;

typedef struct {
    void (*on_connected)(const char* session_id, TargetType type, const ConnectionInfo* info);
    void (*on_disconnected)(const char* session_id, int reason);
    void (*on_signaling_sdp)(const char* session_id, const char* sdp, int is_offer);
    void (*on_signaling_ice)(const char* session_id, const char* candidate, const char* mid);
    void (*on_data)(const char* session_id, int channel_role, const uint8_t* data, size_t len);
    void (*on_error)(int code, const char* msg);
} RTCCallbacks;

#ifdef __cplusplus
}
#endif
#endif
