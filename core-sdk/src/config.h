#pragma once
#include "rtc_core_types.h"
#include <string>

namespace crc {
namespace core {

struct InternalConfig {
    std::string stun_server;
    std::string turn_server;
    std::string turn_user;
    std::string turn_pass;

    static InternalConfig FromRTCConfig(const RTCConfig* cfg);
};

} // namespace core
} // namespace crc
