#pragma once

#include <cstdint>
#include <optional>
#include <string>

namespace rtty {

struct DecodedSpot {
    std::string callsign;
    std::string locator;
    std::string mode;
    double audioFrequencyHz = 0;
    std::int64_t utcSeconds = 0;
    std::optional<double> snrDb = std::nullopt;
};

}  // namespace rtty
