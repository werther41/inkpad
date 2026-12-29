#include "core/buttons.h"

namespace {
constexpr uint32_t kDebounceMs = 25, kRepeatDelayMs = 500, kRepeatMs = 350;
bool reached(uint32_t now, uint32_t at) { return static_cast<int32_t>(now - at) >= 0; }  // safe across wrap-around
}  // namespace

bool ButtonTracker::update(bool down, uint32_t now, ButtonEvent* out) {
    if (!started_ || down != raw_) {
        started_ = true;
        raw_ = down;
        rawSince_ = now;
    }
    if (!armed_) {
        if (!raw_ && now - rawSince_ >= kDebounceMs) armed_ = true;
        return false;
    }
    if (raw_ != stable_ && now - rawSince_ >= kDebounceMs) {
        stable_ = raw_;
        if (stable_) {
            downSince_ = now;
            held_ = false;
            nextRepeat_ = now + kRepeatDelayMs;
            if (repeats_) {
                *out = {button_, Press::Tap};
                return true;
            }
        } else if (!repeats_) {
            *out = {button_, held_ ? Press::Release : Press::Tap};
            return true;
        }
        return false;
    }
    if (!stable_) return false;
    if (repeats_) {
        if (!reached(now, nextRepeat_)) return false;
        nextRepeat_ = now + kRepeatMs;
        *out = {button_, Press::Repeat};
        return true;
    }
    if (!held_ && now - downSince_ >= holdMs_) {
        held_ = true;
        *out = {button_, Press::Hold};
        return true;
    }
    return false;
}
