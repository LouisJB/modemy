#pragma once

#include <chrono>

namespace rtty::modems::wspr {

inline std::chrono::system_clock::time_point nextSlot(
        std::chrono::system_clock::time_point now) {
    using namespace std::chrono;
    const auto seconds = duration_cast<std::chrono::seconds>(now.time_since_epoch()).count();
    const auto slot = seconds >= 0 ? seconds / 120 : (seconds - 119) / 120;
    return system_clock::time_point(std::chrono::seconds((slot + 1) * 120));
}

enum class SlotAction { Wait, Start, Missed, Overdue };

inline SlotAction slotAction(std::chrono::system_clock::time_point now,
                             std::chrono::system_clock::time_point slot, bool sending) {
    using namespace std::chrono;
    if (sending) return now >= slot + seconds(118) ? SlotAction::Overdue : SlotAction::Wait;
    if (now < slot) return SlotAction::Wait;
    return now > slot + milliseconds(500) ? SlotAction::Missed : SlotAction::Start;
}

inline std::chrono::system_clock::time_point nextTransmitSlot(
        std::chrono::system_clock::time_point previous) {
    return previous + std::chrono::seconds(240);
}

}  // namespace rtty::modems::wspr
