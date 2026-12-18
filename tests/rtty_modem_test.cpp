#include "rtty/modems/rtty/receive.hpp"
#include "rtty/modems/rtty/transmit.hpp"
#include "rtty/audio_level.hpp"
#include "rtty/modem_catalog.hpp"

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

bool testTuningAid(double shift, double offset, bool reverse) {
    rtty::modems::rtty::RttyReceiveModem decoder(
        kSampleRate, 50.0, kMarkFrequency, shift, reverse);
    rtty::modems::rtty::SignalStatus status;
    decoder.setSignalCallback([&status](const auto& next) { status = next; });
    double phase = 0.0;
    std::vector<float> signal;
    appendTone(signal, kMarkFrequency + offset, 24000, phase);
    decoder.process(signal.data(), signal.size());
    if (!status.tuningValid || std::abs(status.frequencyOffsetHz - offset) > 3.0
            || status.afcCorrectionHz != 0.0 || status.afcTracking) {
        std::cerr << "Incorrect manual tuning estimate for offset " << offset
                  << ": " << status.frequencyOffsetHz << '\n';
        return false;
    }
    decoder.setAfcEnabled(true);
    signal.clear();
    for (int bit = 0; bit < 250; ++bit) {
        const bool upper = (bit % 2 == 0) != reverse;
        appendTone(signal, kMarkFrequency + offset + (upper ? shift : 0.0),
                   960, phase);
    }
    decoder.process(signal.data(), signal.size());
    if (!status.tuningValid || !status.afcTracking
            || std::abs(status.afcCorrectionHz - offset) > 5.0
            || std::abs(status.frequencyOffsetHz) > 5.0
            || std::abs(decoder.effectiveCenterFrequency()
                        - (kMarkFrequency + shift / 2.0
                           + status.afcCorrectionHz)) > 0.01) {
        std::cerr << "AFC failed to follow offset " << offset << " shift "
                  << shift << ": correction " << status.afcCorrectionHz
                  << ", error " << status.frequencyOffsetHz
                  << ", tracking " << status.afcTracking << '\n';
        return false;
    }
    if (shift == 170.0 && offset == 30.0 && !reverse) {
        signal.clear();
        for (int bit = 0; bit < 250; ++bit) {
            appendTone(signal, kMarkFrequency + 60.0 + (bit % 2 ? shift : 0.0),
                       960, phase);
        }
        decoder.process(signal.data(), signal.size());
        if (!status.afcLimited || status.afcCorrectionHz > 40.001
                || status.afcCorrectionHz < 39.0 || status.frequencyOffsetHz < 15.0) {
            std::cerr << "AFC did not stop at its correction limit\n";
            return false;
        }
    }
    signal.assign(12000, 0.0F);
    decoder.process(signal.data(), signal.size());
    const double correction = status.afcCorrectionHz;
    decoder.process(signal.data(), signal.size());
    if (status.tuningValid || status.afcTracking
            || std::abs(status.afcCorrectionHz - correction) > 0.01) {
        std::cerr << "AFC moved or retained a tuning estimate on silence\n";
        return false;
    }
    decoder.setAfcEnabled(false);
    signal.clear();
    appendTone(signal, kMarkFrequency + offset, 24000, phase);
    decoder.process(signal.data(), signal.size());
    if (!status.tuningValid || status.afcCorrectionHz != 0.0
            || std::abs(status.frequencyOffsetHz - offset) > 3.0) {
        std::cerr << "Disabling AFC did not restore manual center\n";
        return false;
    }
    return true;
}

bool testAfcNoiseAndRetune() {
    rtty::modems::rtty::RttyReceiveModem decoder(
        kSampleRate, kBaudRate, kMarkFrequency, kShift);
    rtty::modems::rtty::SignalStatus status;
    decoder.setSignalCallback([&status](const auto& next) { status = next; });
    decoder.setAfcEnabled(true);
    std::vector<float> signal;
    double phase = 0.0;
    appendTone(signal, kMarkFrequency + 25.0, 96000, phase);
    decoder.process(signal.data(), signal.size());
    if (status.afcTracking || status.afcCorrectionHz != 0.0) {
        std::cerr << "AFC followed an unverified single tone\n";
        return false;
    }
    std::uint32_t random = 1;
    signal.resize(96000);
    for (float& sample : signal) {
        random = random * 1664525U + 1013904223U;
        sample = static_cast<float>((static_cast<double>(random) / 4294967295.0
                                     - 0.5) * 0.4);
    }
    decoder.process(signal.data(), signal.size());
    if (status.tuningValid || status.afcTracking || status.afcCorrectionHz != 0.0) {
        std::cerr << "AFC followed broadband noise\n";
        return false;
    }
    signal.clear();
    for (int bit = 0; bit < 150; ++bit) {
        const bool upper = bit % 2 != 0;
        appendTone(signal, kMarkFrequency + (upper ? kShift - 20.0 : 20.0),
                   960, phase);
    }
    decoder.process(signal.data(), signal.size());
    if (status.afcTracking || status.afcCorrectionHz != 0.0) {
        std::cerr << "AFC followed inconsistent mark and space frequencies\n";
        return false;
    }
    decoder.setCenterFrequency(2230.0);
    signal.clear();
    appendTone(signal, kMarkFrequency + 20.0, 24000, phase);
    decoder.process(signal.data(), signal.size());
    if (!status.tuningValid || std::abs(status.frequencyOffsetHz) > 3.0
            || status.afcCorrectionHz != 0.0) {
        std::cerr << "Manual retuning did not reset the tuning estimate\n";
        return false;
    }
    return true;
}

bool testAfcFrequencyDrift() {
    rtty::modems::rtty::RttyReceiveModem decoder(
        kSampleRate, 50.0, kMarkFrequency, kShift);
    decoder.setAfcEnabled(true);
    rtty::modems::rtty::SignalStatus status;
    decoder.setSignalCallback([&status](const auto& next) { status = next; });
    std::vector<float> signal;
    double phase = 0.0;
    for (int step = 0; step < 5; ++step) {
        const double offset = 10.0 + step * 5.0;
        signal.clear();
        for (int bit = 0; bit < 50; ++bit) {
            appendTone(signal, kMarkFrequency + offset + (bit % 2 ? kShift : 0.0),
                       960, phase);
        }
        decoder.process(signal.data(), signal.size());
        if (!status.afcTracking || std::abs(status.afcCorrectionHz - offset) > 5.0) {
            std::cerr << "AFC did not follow frequency drift to " << offset
                      << " Hz: correction " << status.afcCorrectionHz << '\n';
            return false;
        }
    }
    return true;
}

bool testAfcDecodedText(bool reverse) {
    constexpr double center = 2210.0;
    constexpr double offset = 30.0;
    const std::string expected = "CQ CQ TEST 123 THE QUICK BROWN FOX\r\n";
    rtty::modems::rtty::RttyTransmitModem transmitter(
        kSampleRate, 50.0, center + offset, 450.0, reverse);
    for (char character : expected) {
        std::string error;
        if (!transmitter.enqueueCharacter(character, error)) {
            std::cerr << "AFC test TX rejected text: " << error << '\n';
            return false;
        }
    }
    transmitter.finishAfterQueue();
    rtty::modems::rtty::RttyReceiveModem decoder(
        kSampleRate, 50.0, center - 225.0, 450.0, reverse);
    decoder.setAfcEnabled(true);
    std::string decoded;
    decoder.setTextCallback([&decoded](char character) { decoded += character; });
    rtty::modems::rtty::SignalStatus status;
    decoder.setSignalCallback([&status](const auto& next) { status = next; });
    std::vector<float> samples(512);
    std::uint32_t random = 42;
    bool finished = false;
    for (int block = 0; block < 5000 && !finished; ++block) {
        finished = transmitter.render(samples.data(), samples.size());
        for (float& sample : samples) {
            random = random * 1664525U + 1013904223U;
            sample = 0.4F * sample + static_cast<float>(
                (static_cast<double>(random) / 4294967295.0 - 0.5) * 0.2);
        }
        decoder.process(samples.data(), samples.size());
    }
    if (!finished || decoded != expected
            || std::abs(status.afcCorrectionHz - offset) > 5.0) {
        std::cerr << "AFC noisy RTTY round-trip failed: decoded \"" << decoded
                  << "\", correction " << status.afcCorrectionHz
                  << ", reverse=" << reverse << '\n';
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

bool testWeatherRtty(bool reverse) {
    const auto& catalog = rtty::modemCatalog();
    const auto modem = std::find_if(
        catalog.begin(), catalog.end(),
        [](const rtty::ModemDescriptor& entry) {
            return entry.name == "RTTY WX";
        });
    if (modem == catalog.end()
            || rtty::modemRangeValue(*modem, 170.0) != 450.0
            || rtty::modemHalfSpan(*modem, 170.0) != 225.0) {
        std::cerr << "RTTY WX preset is missing or has the wrong shift\n";
        return false;
    }

    constexpr double center = 2210.0;
    constexpr double lowerTone = center - 225.0;
    constexpr double upperTone = center + 225.0;
    constexpr std::size_t bitSamples = 960;
    const rtty::ModemSettings settings{
        kSampleRate, 45.45, center, 170.0, reverse
    };
    auto receiver = rtty::createReceiveModem(*modem, settings);
    if (static_cast<rtty::modems::rtty::RttyReceiveModem&>(*receiver)
            .baudRate() != 50.0) {
        std::cerr << "RTTY WX receiver did not use 50 baud\n";
        return false;
    }
    std::string decoded;
    receiver->setTextCallback([&decoded](char character) {
        decoded.push_back(character);
    });

    std::vector<float> incoming;
    double phase = 0.0;
    const auto appendWeatherTone = [&](bool mark, std::size_t count) {
        const bool lower = mark != reverse;
        appendTone(incoming, lower ? lowerTone : upperTone, count, phase);
    };
    appendWeatherTone(true, bitSamples * 5);
    for (const std::uint8_t code : {14, 23, 27, 23, 31, 25}) {
        appendWeatherTone(false, bitSamples);
        for (unsigned int bit = 0; bit < 5; ++bit) {
            appendWeatherTone(((code >> bit) & 1U) != 0, bitSamples);
        }
        appendWeatherTone(true, bitSamples * 3 / 2);
    }
    appendWeatherTone(true, bitSamples * 2);
    for (std::size_t offset = 0; offset < incoming.size(); offset += 256) {
        receiver->process(incoming.data() + offset,
                          std::min<std::size_t>(256, incoming.size() - offset));
    }
    if (decoded != "CQ1B") {
        std::cerr << "RTTY WX independent audio decoded as \"" << decoded
                  << "\" (reverse=" << reverse << ")\n";
        return false;
    }

    auto transmitter = rtty::createTransmitModem(*modem, settings);
    std::string error;
    if (!transmitter->enqueueCharacter('E', error)
            || !transmitter->enqueueCharacter('E', error)) {
        std::cerr << "RTTY WX encoder rejected text: " << error << '\n';
        return false;
    }
    std::vector<float> outgoing(12000 + bitSamples * 15);
    transmitter->render(outgoing.data(), outgoing.size());
    const auto tonePower = [&](std::size_t middle, double frequency) {
        double inPhase = 0.0;
        double quadrature = 0.0;
        for (std::size_t i = middle - 240; i < middle + 240; ++i) {
            const double angle = 2.0 * kPi * frequency * i / kSampleRate;
            inPhase += outgoing[i] * std::cos(angle);
            quadrature += outgoing[i] * std::sin(angle);
        }
        return inPhase * inPhase + quadrature * quadrature;
    };
    const auto matchesTone = [&](double bitPosition, bool mark) {
        const auto middle = 12000 + static_cast<std::size_t>(
            std::lround(bitPosition * bitSamples));
        const bool lower = mark != reverse;
        return tonePower(middle, lower ? lowerTone : upperTone)
            > 10.0 * tonePower(middle, lower ? upperTone : lowerTone);
    };
    if (!matchesTone(0.5, false) || !matchesTone(1.5, true)
            || !matchesTone(5.5, false) || !matchesTone(6.5, true)
            || !matchesTone(7.25, true) || !matchesTone(7.75, false)) {
        std::cerr << "RTTY WX TX did not produce 50 baud, 450 Hz shift, "
                     "and 1.5 stop bits (reverse=" << reverse << ")\n";
        return false;
    }

    decoded.clear();
    receiver->reset();
    receiver->process(outgoing.data(), outgoing.size());
    if (decoded != "EE") {
        std::cerr << "RTTY WX app loopback decoded as \"" << decoded << "\"\n";
        return false;
    }
    return true;
}

bool testRegularRttyCatalog() {
    const auto& catalog = rtty::modemCatalog();
    const auto modem = std::find_if(
        catalog.begin(), catalog.end(),
        [](const rtty::ModemDescriptor& entry) {
            return entry.name == "RTTY";
        });
    if (modem == catalog.end() || !modem->adjustableBaud
            || rtty::modemRangeValue(*modem, 170.0) != 170.0
            || rtty::modemHalfSpan(*modem, 170.0) != 85.0) {
        std::cerr << "Regular RTTY settings changed\n";
        return false;
    }
    auto receiver = rtty::createReceiveModem(
        *modem, {kSampleRate, 75.0, 2210.0, 170.0, false});
    if (static_cast<rtty::modems::rtty::RttyReceiveModem&>(*receiver)
            .baudRate() != 75.0) {
        std::cerr << "Regular RTTY did not retain the configured baud rate\n";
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

bool testIdleAndLiveText(bool reverse) {
    constexpr double baud = 50.0;
    constexpr std::size_t bitSamples = 960;
    constexpr std::size_t preamble = 12000;
    rtty::modems::rtty::RttyTransmitModem encoder(
        kSampleRate, baud, 2210.0, kShift, reverse);
    std::vector<float> audio;
    const auto render = [&](std::size_t count) {
        const auto start = audio.size();
        audio.resize(start + count);
        return encoder.render(audio.data() + start, count);
    };
    if (render(preamble + 15 * bitSamples + bitSamples / 2)
            || encoder.queuedCharacters() != 0 || encoder.renderedCharacters() != 0) {
        std::cerr << "Idle frames changed TX progress or stopped transmission\n";
        return false;
    }

    const auto tonePower = [&](std::size_t middle, double frequency) {
        double re = 0.0;
        double im = 0.0;
        for (std::size_t i = middle - 240; i < middle + 240; ++i) {
            const double phase = 2.0 * kPi * frequency * i / kSampleRate;
            re += audio[i] * std::cos(phase);
            im += audio[i] * std::sin(phase);
        }
        return re * re + im * im;
    };
    const auto matchesTone = [&](double bit, bool mark) {
        const auto middle = preamble + static_cast<std::size_t>(bit * bitSamples);
        const double markHz = reverse ? kMarkFrequency + kShift : kMarkFrequency;
        const double spaceHz = reverse ? kMarkFrequency : kMarkFrequency + kShift;
        return tonePower(middle, mark ? markHz : spaceHz)
            > 10.0 * tonePower(middle, mark ? spaceHz : markHz);
    };
    if (!matchesTone(0.5, false) || !matchesTone(1.5, true)
            || !matchesTone(5.5, true) || !matchesTone(6.5, true)
            || !matchesTone(7.25, true) || !matchesTone(7.75, false)
            || !matchesTone(9.0, true)) {
        std::cerr << "Idle is not a repeating ITA2 letters-shift frame\n";
        return false;
    }

    std::string error;
    if (!encoder.enqueueCharacter('1', error) || render(7 * bitSamples)
            || encoder.renderedCharacters() != 0
            || render(15 * bitSamples - 1) || encoder.renderedCharacters() != 0
            || render(1) || encoder.renderedCharacters() != 1) {
        std::cerr << "Idle interrupted text framing or advanced TX progress early\n";
        return false;
    }

    if (render(bitSamples / 2) || !encoder.enqueueCharacter('2', error)) {
        std::cerr << "Could not queue figures during idle: " << error << '\n';
        return false;
    }
    encoder.finishAfterQueue();
    if (!render(7 * bitSamples + 15 * bitSamples + 2 * bitSamples + 512)
            || encoder.queuedCharacters() != 2 || encoder.renderedCharacters() != 2) {
        std::cerr << "Idle-to-text finish or TX progress failed\n";
        return false;
    }
    rtty::modems::rtty::RttyReceiveModem decoder(
        kSampleRate, baud, kMarkFrequency, kShift, reverse);
    std::string decoded;
    decoder.setTextCallback([&](char c) { decoded += c; });
    for (std::size_t offset = 0; offset < audio.size(); offset += 256) {
        decoder.process(audio.data() + offset,
                        std::min<std::size_t>(256, audio.size() - offset));
    }
    if (decoded != "12") {
        std::cerr << "Idle or figures shift decoded incorrectly: \"" << decoded << "\"\n";
        return false;
    }
    return true;
}

bool testFinishDuringIdle() {
    constexpr std::size_t bitSamples = 960;
    rtty::modems::rtty::RttyTransmitModem encoder(kSampleRate, 50.0, 2210.0, kShift);
    std::vector<float> samples(12000 + bitSamples / 2);
    if (encoder.render(samples.data(), samples.size())) {
        return false;
    }
    encoder.finishAfterQueue();
    samples.resize(7 * bitSamples + 2 * bitSamples + 1);
    if (!encoder.render(samples.data(), samples.size())
            || encoder.renderedCharacters() != 0 || samples.back() != 0.0F) {
        std::cerr << "Finishing during idle did not drain the frame and mark tail\n";
        return false;
    }
    return true;
}

bool testStopDuringIdle() {
    constexpr std::size_t bitSamples = 960;
    rtty::modems::rtty::RttyTransmitModem encoder(kSampleRate, 50.0, 2210.0, kShift);
    std::vector<float> samples(12000 + bitSamples / 2);
    std::string error;
    if (encoder.render(samples.data(), samples.size())
            || !encoder.enqueueCharacter('1', error)) {
        std::cerr << "Could not queue text during idle: " << error << '\n';
        return false;
    }
    encoder.requestStop();
    samples.resize(2 * bitSamples + 1);
    if (!encoder.render(samples.data(), samples.size())
            || encoder.renderedCharacters() != 0 || samples.back() != 0.0F) {
        std::cerr << "Immediate stop during idle did not discard queued text\n";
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
            || !testTuningAid(170.0, 30.0, false)
            || !testTuningAid(170.0, -30.0, true)
            || !testTuningAid(450.0, 30.0, true)
            || !testTuningAid(450.0, -30.0, false)
            || !testAfcNoiseAndRetune()
            || !testAfcFrequencyDrift()
            || !testAfcDecodedText(false) || !testAfcDecodedText(true)
            || !testEncoderRoundTrip(false) || !testEncoderRoundTrip(true)
            || !testRegularRttyCatalog()
            || !testWeatherRtty(false) || !testWeatherRtty(true)
            || !testEncoderErrorsAndStop() || !testEncoderFinishAfterQueue()
            || !testIdleAndLiveText(false) || !testIdleAndLiveText(true)
            || !testFinishDuringIdle() || !testStopDuringIdle()
            || !testOutputLevelRamp()) {
        return 1;
    }
    std::cout << "ITA2, TX level, and retuning tests passed\n";
    return 0;
}
