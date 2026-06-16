#pragma once
#include <cstdint>

namespace crc {
namespace session {

struct ConnectionStats {
    int rtt_ms = 0;
    float loss_rate = 0.0f;
    int bitrate_kbps = 0;
    int fps = 0;
    int width = 0;
    int height = 0;
};

} // namespace session
} // namespace crc
