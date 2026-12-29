#pragma once

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>

namespace rtty {

enum class MeterLevel { Normal, Warning, Danger };

struct MeterReading {
    std::string label;
    int segments;  // 0-10
    MeterLevel level;
};

inline int meterSegments(int value) {
    return std::clamp((value + 5) / 10, 0, 10);
}

inline std::string meterBar(int segments) {
    return "[" + std::string(static_cast<std::size_t>(segments), '#')
        + std::string(static_cast<std::size_t>(10 - segments), '.') + "]";
}

// S units from flrig's 0-100 meter value; 50 is S9.
inline MeterReading sMeterReading(int value) {
    value = std::clamp(value, 0, 100);
    const std::string label = value > 50
        ? "S9+" + std::to_string(std::lround((value - 50) * 6.0 / 5.0)) + "dB"
        : "S" + std::to_string(std::lround(value * 9.0 / 50.0));
    return {label, meterSegments(value), MeterLevel::Normal};
}

// Follows flrig's SWR scale: 0, 12, 24 and 48 are 1.0, 1.5, 2 and 3 to 1.
inline MeterReading swrReading(int value) {
    value = std::clamp(value, 0, 100);
    char label[8] = ">3";
    if (value <= 48) {
        const double swr = value <= 24 ? 1.0 + value / 24.0 : 2.0 + (value - 24) / 24.0;
        std::snprintf(label, sizeof(label), "%.1f", swr);
    }
    return {label, meterSegments(value),
            value >= 48 ? MeterLevel::Danger
                        : value >= 24 ? MeterLevel::Warning : MeterLevel::Normal};
}

}  // namespace rtty
