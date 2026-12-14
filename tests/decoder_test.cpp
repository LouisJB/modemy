#include "rtty/decoder.hpp"

#include <algorithm>
#include <cmath>
#include <iostream>
#include <string>
#include <vector>

namespace {

constexpr double kSampleRate = 48000.0;
constexpr double kBaudRate = 45.45;
constexpr double kMarkFrequency = 2125.0;
constexpr double kShift = 170.0;
constexpr double kPi = 3.14159265358979323846;

void appendTone(std::vector<float>& samples, double frequency,
                std::size_t count, double& phase) {
    const double phaseStep = 2.0 * kPi * frequency / kSampleRate;
    for (std::size_t i = 0; i < count; ++i) {
        samples.push_back(static_cast<float>(0.5 * std::sin(phase)));
        phase += phaseStep;
        if (phase >= 2.0 * kPi) {
            phase -= 2.0 * kPi;
        }
    }
}

void appendBit(std::vector<float>& samples, bool mark, double& phase,
               bool reverse = false) {
    const bool physicalMark = reverse ? !mark : mark;
    const double frequency = physicalMark
        ? kMarkFrequency : kMarkFrequency + kShift;
    const auto bitSamples = static_cast<std::size_t>(
        std::round(kSampleRate / kBaudRate));
    appendTone(samples, frequency, bitSamples, phase);
}

void appendCharacter(std::vector<float>& samples, std::uint8_t code,
                     double& phase, bool reverse = false) {
    appendBit(samples, false, phase, reverse);
    for (unsigned int bit = 0; bit < 5; ++bit) {
        appendBit(samples, ((code >> bit) & 1U) != 0, phase, reverse);
    }
    appendBit(samples, true, phase, reverse);
    appendBit(samples, true, phase, reverse);
}

std::string decodeSamples(const std::vector<float>& samples, bool reverse) {
    rtty::RttyDecoder decoder(
        kSampleRate, kBaudRate, kMarkFrequency, kShift, reverse);
    std::string output;
    decoder.setTextCallback([&output](char character) {
        output.push_back(character);
    });

    constexpr std::size_t chunkSize = 256;
    for (std::size_t offset = 0; offset < samples.size(); offset += chunkSize) {
        const std::size_t count = std::min(
            chunkSize, samples.size() - offset);
        decoder.process(samples.data() + offset, count);
    }
    return output;
}

bool testText(bool reverse) {
    std::vector<float> samples;
    double phase = 0.0;
    appendTone(samples, reverse ? kMarkFrequency + kShift : kMarkFrequency,
               static_cast<std::size_t>(kSampleRate * 0.1), phase);
    appendCharacter(samples, 14, phase, reverse);  // C
    appendCharacter(samples, 23, phase, reverse);  // Q
    appendCharacter(samples, 31, phase, reverse);  // Letters shift
    appendCharacter(samples, 27, phase, reverse);  // Figures shift
    appendCharacter(samples, 23, phase, reverse);  // 1
    appendCharacter(samples, 31, phase, reverse);  // Letters shift
    appendCharacter(samples, 25, phase, reverse);  // B
    appendTone(samples, kMarkFrequency,
               static_cast<std::size_t>(kSampleRate * 0.1), phase);

    const std::string expected = "CQ1B";
    const std::string decoded = decodeSamples(samples, reverse);
    if (decoded != expected) {
        std::cerr << "Expected \"" << expected << "\", got \""
                  << decoded << "\" (reverse=" << reverse << ")\n";
        return false;
    }
    return true;
}

bool testRetunedToneDetection() {
    constexpr double adjustedMark = 2135.0;
    constexpr double adjustedSpace = 2305.0;
    rtty::RttyDecoder decoder(
        kSampleRate, kBaudRate, kMarkFrequency, kShift);
    if (!decoder.setToneFrequencies(adjustedMark, adjustedSpace)) {
        std::cerr << "Could not update decoder tone frequencies\n";
        return false;
    }

    rtty::SignalStatus latestSignal;
    decoder.setSignalCallback([&latestSignal](const rtty::SignalStatus& signal) {
        latestSignal = signal;
    });

    std::vector<float> samples;
    double phase = 0.0;
    appendTone(samples, adjustedMark, 12000, phase);
    decoder.process(samples.data(), samples.size());

    if (!latestSignal.detected || latestSignal.tone != rtty::Tone::Mark) {
        std::cerr << "Decoder did not detect the adjusted mark tone\n";
        return false;
    }
    if (decoder.setToneFrequencies(0.0, adjustedSpace)
            || decoder.setToneFrequencies(adjustedMark, kSampleRate / 2.0)) {
        std::cerr << "Decoder accepted out-of-range tone frequencies\n";
        return false;
    }
    return true;
}

}  // namespace

int main() {
    if (!testText(false) || !testText(true) || !testRetunedToneDetection()) {
        return 1;
    }
    std::cout << "ITA2 decoding and retuned-tone tests passed\n";
    return 0;
}
