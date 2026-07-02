#include "callback_bridge.h"

namespace crc {
namespace core {

CallbackBridge& CallbackBridge::instance() {
    static CallbackBridge bridge;
    return bridge;
}

void CallbackBridge::set(const RTCCallbacks* cb) {
    std::lock_guard<std::mutex> lock(mutex_);
    callbacks_ = cb;
}

void CallbackBridge::clear() {
    std::lock_guard<std::mutex> lock(mutex_);
    callbacks_ = nullptr;
}

const RTCCallbacks* CallbackBridge::get() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return callbacks_;
}

} // namespace core
} // namespace crc
