#include "config.h"
#include <cstring>

namespace crc {
namespace core {

InternalConfig InternalConfig::FromRTCConfig(const RTCConfig* cfg) {
    InternalConfig ic;
    if (cfg->stun_server) ic.stun_server = cfg->stun_server;
    if (cfg->turn_server) ic.turn_server = cfg->turn_server;
    if (cfg->turn_user) ic.turn_user = cfg->turn_user;
    if (cfg->turn_pass) ic.turn_pass = cfg->turn_pass;
    return ic;
}

} // namespace core
} // namespace crc
