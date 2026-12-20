#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>
#include <vector>

namespace rtty::rsid {

inline constexpr double kSymbolRate = 11025.0 / 1024.0;
inline constexpr double kToneSpacing = kSymbolRate;
inline constexpr std::size_t kSymbolCount = 15;
inline constexpr double kBurstSeconds = 20.0 / kSymbolRate;

struct Mode {
    int code;
    std::string_view name;
};

std::array<unsigned int, kSymbolCount> encode(int modeCode);
std::optional<Mode> modeForCode(int modeCode);
std::optional<int> codeForMode(std::string_view name, double baudRate);

struct Detection {
    Mode mode;
    double centerFrequency;
};

class Detector {
public:
    explicit Detector(double sampleRate, double centerFrequency);
    std::optional<Detection> process(const float* samples, std::size_t count);
    void setCenterFrequency(double centerFrequency);
    void reset();

private:
    std::array<double, 16> tonePowers(
        std::uint64_t start, double centerFrequency) const;
    void prune();
    double sampleRate_;
    double centerFrequency_;
    std::size_t symbolSamples_;
    std::size_t scanStep_;
    std::vector<float> samples_;
    std::uint64_t samplesBase_ = 0;
    std::uint64_t totalSamples_ = 0;
    std::uint64_t nextScanStart_ = 0;
};

}  // namespace rtty::rsid
