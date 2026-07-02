#pragma once
#include "rtc_core_types.h"
#include <mutex>

namespace crc {
namespace core {

class CallbackBridge {
public:
    static CallbackBridge& instance();

    void set(const RTCCallbacks* cb);
    void clear();
    const RTCCallbacks* get() const;

private:
    mutable std::mutex mutex_;
    const RTCCallbacks* callbacks_ = nullptr;
};

} // namespace core
} // namespace crc
