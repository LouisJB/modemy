#include "rtty/modems/rtty/receive.hpp"
#include "rtty/modems/rtty/transmit.hpp"
#include "rtty/audio_level.hpp"

#include <algorithm>
#include <array>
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
    rtty::modems::rtty::RttyReceiveModem decoder(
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
    rtty::modems::rtty::RttyReceiveModem decoder(
        kSampleRate, kBaudRate, kMarkFrequency, kShift);
    if (!decoder.setToneFrequencies(adjustedMark, adjustedSpace)) {
        std::cerr << "Could not update decoder tone frequencies\n";
        return false;
    }

    rtty::modems::rtty::SignalStatus latestSignal;
    decoder.setSignalCallback(
        [&latestSignal](
            const rtty::modems::rtty::SignalStatus& signal) {
            latestSignal = signal;
        });

    std::vector<float> samples;
    double phase = 0.0;
    appendTone(samples, adjustedMark, 12000, phase);
    decoder.process(samples.data(), samples.size());

    if (!latestSignal.detected
            || latestSignal.tone != rtty::modems::rtty::Tone::Mark) {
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

bool testEncoderRoundTrip(bool reverse) {
    constexpr double centerFrequency = 2210.0;
    const std::string expected = "CQ1B TEST 123\r\n";
    rtty::modems::rtty::RttyTransmitModem encoder(
        kSampleRate, kBaudRate, centerFrequency, kShift, reverse);
    for (const char character : expected) {
        std::string error;
        if (!encoder.enqueueCharacter(character, error)) {
            std::cerr << "Encoder rejected character: " << error << '\n';
            return false;
        }
    }

    std::vector<float> samples(200000);
    encoder.render(samples.data(), samples.size());
    const std::string decoded = decodeSamples(samples, reverse);
    if (decoded != expected) {
        std::cerr << "Encoder round trip expected \"" << expected
                  << "\", got \"" << decoded << "\" (reverse="
                  << reverse << ")\n";
        return false;
    }
    return true;
}

bool testEncoderErrorsAndStop() {
    rtty::modems::rtty::RttyTransmitModem encoder(
        kSampleRate, kBaudRate, 2210.0, kShift);
    std::string error;
    if (encoder.enqueueCharacter('@', error)
            || error.empty()) {
        std::cerr << "Encoder did not reject an unsupported character\n";
        return false;
    }

    error.clear();
    if (encoder.enqueueCharacter(static_cast<char>(0x80), error)
            || error.empty()) {
        std::cerr << "Encoder did not reject a non-ASCII character\n";
        return false;
    }

    error.clear();
    if (encoder.enqueueCharacter('\b', error) || error.empty()) {
        std::cerr << "ITA2 encoder accepted backspace\n";
        return false;
    }

    if (!encoder.enqueueCharacter('A', error)) {
        std::cerr << "Encoder rejected supported character: " << error << '\n';
        return false;
    }
    std::vector<float> preamble(512);
    encoder.render(preamble.data(), preamble.size());
    encoder.requestStop();

    std::vector<float> tail(4096);
    if (!encoder.render(tail.data(), tail.size())) {
        std::cerr << "Encoder did not finish after stop was requested\n";
        return false;
    }
    if (tail.back() != 0.0F
            || std::none_of(tail.begin(), tail.end(), [](float sample) {
                   return std::abs(sample) > 0.1F;
               })) {
        std::cerr << "Encoder did not render a mark tail followed by silence\n";
        return false;
    }
    return true;
}

bool testEncoderFinishAfterQueue() {
    rtty::modems::rtty::RttyTransmitModem encoder(
        kSampleRate, kBaudRate, 2210.0, kShift);
    std::string error;
    if (!encoder.enqueueCharacter('A', error)) {
        std::cerr << "Encoder rejected supported character: " << error << '\n';
        return false;
    }
    encoder.finishAfterQueue();
    if (encoder.enqueueCharacter('B', error)) {
        std::cerr << "Encoder accepted text after finish was requested\n";
        return false;
    }

    std::vector<float> samples(30000);
    if (!encoder.render(samples.data(), samples.size())) {
        std::cerr << "Encoder did not finish after draining queued text\n";
        return false;
    }
    const std::string decoded = decodeSamples(samples, false);
    if (decoded != "A") {
        std::cerr << "Expected queued text \"A\" before finish, got \""
                  << decoded << "\"\n";
        return false;
    }
    return true;
}

bool testOutputLevelRamp() {
    std::array<float, 4> samples = {1.0F, 1.0F, 1.0F, 1.0F};
    rtty::applyOutputLevel(samples.data(), samples.size(), 0.2F, 0.6F);
    const std::array<float, 4> expected = {0.3F, 0.4F, 0.5F, 0.6F};
    for (std::size_t i = 0; i < samples.size(); ++i) {
        if (std::abs(samples[i] - expected[i]) > 1.0e-6F) {
            std::cerr << "TX output-level ramp did not scale samples smoothly\n";
            return false;
        }
    }
    return true;
}

}  // namespace

int main() {
    if (!testText(false) || !testText(true) || !testRetunedToneDetection()
            || !testEncoderRoundTrip(false) || !testEncoderRoundTrip(true)
            || !testEncoderErrorsAndStop() || !testEncoderFinishAfterQueue()
            || !testOutputLevelRamp()) {
        return 1;
    }
    std::cout << "ITA2, TX level, and retuning tests passed\n";
    return 0;
}
