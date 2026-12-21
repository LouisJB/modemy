#pragma once

#include <functional>
#include <string>
#include <vector>

namespace rtty::modems::wspr {

struct Decode {
    double frequencyHz;
    std::string text;
};

// Audio starts at the UTC slot boundary and is sampled at 12 kHz.
std::vector<Decode> decodeSlot(
    const std::vector<float>& audio,
    const std::function<bool()>& cancelled = {});

}  // namespace rtty::modems::wspr
