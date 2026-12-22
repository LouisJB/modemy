#pragma once

#include <array>
#include <cstddef>

namespace rtty::modems::psk {

inline constexpr double kPsk125rBaudRate = 125.0;
inline constexpr std::size_t kPsk125rInterleaverDepth = 40;
inline constexpr std::size_t kPsk125rPreambleBits = 128;
inline constexpr std::size_t kPsk125rFlushBits = 128;

template <typename T>
class RobustDelay {
public:
    T process(T value) {
        const T delayed = values_[position_];
        values_[position_] = value;
        position_ = (position_ + 1) % values_.size();
        return delayed;
    }

private:
    std::array<T, kPsk125rInterleaverDepth> values_{};
    std::size_t position_ = 0;
};

}  // namespace rtty::modems::psk
