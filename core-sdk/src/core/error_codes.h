#pragma once
#include <cstring>
#include <ostream>

namespace crc {
namespace core {

enum class ErrorCode {
    OK           = 0,
    ERR_CONFIG   = -1001,
    ERR_NETWORK  = -2001,
    ERR_CODEC    = -3001,
    ERR_RENDER   = -4001,
    ERR_AUTH     = -5001,
    ERR_INTERNAL = -9001
};

inline bool isError(ErrorCode code) {
    return code != ErrorCode::OK;
}

inline const char* errorMessage(ErrorCode code) {
    switch (code) {
        case ErrorCode::OK:           return "OK";
        case ErrorCode::ERR_CONFIG:   return "Configuration error";
        case ErrorCode::ERR_NETWORK:  return "Network error";
        case ErrorCode::ERR_CODEC:    return "Codec error";
        case ErrorCode::ERR_RENDER:   return "Render error";
        case ErrorCode::ERR_AUTH:     return "Authentication error";
        case ErrorCode::ERR_INTERNAL: return "Internal error";
        default:                      return "Unknown error";
    }
}

inline ErrorCode toErrorCode(int raw) {
    if (raw == 0) return ErrorCode::OK;
    if (raw <= -1001 && raw > -2000) return ErrorCode::ERR_CONFIG;
    if (raw <= -2001 && raw > -3000) return ErrorCode::ERR_NETWORK;
    if (raw <= -3001 && raw > -4000) return ErrorCode::ERR_CODEC;
    if (raw <= -4001 && raw > -5000) return ErrorCode::ERR_RENDER;
    if (raw <= -5001 && raw > -6000) return ErrorCode::ERR_AUTH;
    return ErrorCode::ERR_INTERNAL;
}

inline std::ostream& operator<<(std::ostream& os, ErrorCode code) {
    return os << errorMessage(code);
}

} // namespace core
} // namespace crc
