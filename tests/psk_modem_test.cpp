#include "rtty/modem_catalog.hpp"
#include "rtty/modems/psk/receive.hpp"
#include "rtty/modems/psk/wire.hpp"
#include "rtty/text_edit.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

constexpr double kSampleRate = 48000.0;
constexpr double kCenterFrequency = 1500.0;

const rtty::ModemDescriptor* findPskModem(std::string_view name) {
    const auto& modems = rtty::modemCatalog();
    const auto found = std::find_if(
        modems.begin(), modems.end(), [name](const rtty::ModemDescriptor& modem) {
            return modem.family == rtty::ModemFamily::Psk && modem.name == name;
        });
    return found == modems.end() ? nullptr : &*found;
}

bool testVaricode() {
    using namespace rtty::modems::psk;
    for (const auto& entry : kVaricode) {
        std::string_view encoded;
        char decoded = '\0';
        if (!varicode(entry.character, encoded)
                || encoded != entry.bits
                || !characterForVaricode(encoded, decoded)
                || decoded != entry.character) {
            std::cerr << "PSK31 varicode failed for ASCII "
                      << static_cast<int>(
                             static_cast<unsigned char>(entry.character))
                      << '\n';
            return false;
        }
    }

    for (const auto& entry : {
             std::pair<char, std::string_view>{'\b', "1011111111"},
             std::pair<char, std::string_view>{'\r', "11111"},
             std::pair<char, std::string_view>{'\n', "11101"}}) {
        std::string_view encoded;
        char decoded = '\0';
        if (!varicode(entry.first, encoded) || encoded != entry.second
                || !characterForVaricode(encoded, decoded)
                || decoded != entry.first) {
            std::cerr << "PSK31 control-character varicode failed\n";
            return false;
        }
    }
    return true;
}

bool testBackspaceEditing() {
    std::string text;
    if (rtty::erasePreviousCharacter(text)) {
        std::cerr << "Backspace erased an empty buffer\n";
        return false;
    }
    text = "first\r\nabc";
    if (!rtty::erasePreviousCharacter(text) || text != "first\r\nab"
            || !rtty::erasePreviousCharacter(text)
            || !rtty::erasePreviousCharacter(text)
            || rtty::erasePreviousCharacter(text)
            || text != "first\r\n") {
        std::cerr << "Backspace crossed a line boundary\n";
        return false;
    }
    return true;
}

std::vector<unsigned int> encodeBits(const std::string& text) {
    using namespace rtty::modems::psk;
    std::vector<unsigned int> bits(kPreambleBits, 0);
    for (const char character : text) {
        std::string_view code;
        if (!varicode(character, code)) {
            return {};
        }
        for (const char bit : code) {
            bits.push_back(static_cast<unsigned int>(bit == '1'));
        }
        bits.push_back(0);
        bits.push_back(0);
    }
    bits.insert(bits.end(), kTailBits, 1);
    return bits;
}

std::vector<float> makePskSignal(const std::string& text, double centerFrequency,
                                 double nominalBaudRate,
                                 double clockScale = 1.0,
                                 double driftHzPerSecond = 0.0,
                                 double jumpAfterSeconds = 0.0,
                                 double jumpHz = 0.0) {
    const std::vector<unsigned int> bits = encodeBits(text);
    const double baudRate = nominalBaudRate / clockScale;
    const double symbolLength = kSampleRate / baudRate;
    std::vector<float> samples(1379, 0.0F);
    double phase = 0.0;
    double previousLevel = 1.0;

    for (std::size_t symbol = 0; symbol < bits.size(); ++symbol) {
        const auto start = static_cast<std::size_t>(
            std::llround(static_cast<double>(symbol) * symbolLength));
        const auto end = static_cast<std::size_t>(
            std::llround(static_cast<double>(symbol + 1) * symbolLength));
        const double targetLevel =
            bits[symbol] == 0 ? -previousLevel : previousLevel;
        const std::size_t count = end - start;
        for (std::size_t position = 0; position < count; ++position) {
            const double shapeA = 0.5 * std::cos(
                3.14159265358979323846 * position / count) + 0.5;
            const double level = shapeA * previousLevel
                + (1.0 - shapeA) * targetLevel;
            samples.push_back(static_cast<float>(level * std::cos(phase)));
            const double time = (samples.size() - 1379) / kSampleRate;
            const double frequency = centerFrequency + driftHzPerSecond * time
                + (time >= jumpAfterSeconds ? jumpHz : 0.0);
            phase += 2.0 * 3.14159265358979323846 * frequency / kSampleRate;
            if (phase >= 2.0 * 3.14159265358979323846) {
                phase -= 2.0 * 3.14159265358979323846;
            }
        }
        previousLevel = targetLevel;
    }
    return samples;
}

bool testReceiveSignal(const rtty::ModemDescriptor& modem,
                       const std::string& expected, double clockScale,
                       double tuningOffset = 2.0) {
    auto receiver = rtty::createReceiveModem(
        modem, {kSampleRate, rtty::modems::psk::kBaudRate,
                kCenterFrequency + tuningOffset, 0.0, false});
    std::string decoded;
    receiver->setTextCallback([&decoded](char character) {
        decoded.push_back(character);
    });

    const std::vector<float> signal =
        makePskSignal(expected, kCenterFrequency, modem.fixedBaudRate, clockScale);
    for (std::size_t offset = 0; offset < signal.size(); offset += 257) {
        const std::size_t count = std::min<std::size_t>(
            257, signal.size() - offset);
        receiver->process(signal.data() + offset, count);
    }
    if (decoded != expected) {
        std::cerr << modem.name << " receive expected \"" << expected
                  << "\", got \"" << decoded << "\"\n";
        return false;
    }
    return true;
}

bool testAfcReceive(const rtty::ModemDescriptor& modem, double offset,
                    bool noisy = false, double clockScale = 1.0) {
    rtty::modems::psk::ReceiveModem receiver(
        kSampleRate, kCenterFrequency, modem.fixedBaudRate);
    receiver.setAfcEnabled(true);
    std::string decoded;
    receiver.setTextCallback([&](char character) { decoded.push_back(character); });
    const std::string expected = "AFC TEST PSK 123. "
        "Tracking a signal above or below the tuned frequency. ";
    auto signal = makePskSignal(
        expected, kCenterFrequency + offset, modem.fixedBaudRate, clockScale);
    if (noisy) {
        std::uint32_t random = 17;
        for (auto& sample : signal) {
            random = random * 1664525U + 1013904223U;
            sample = 0.5F * sample + static_cast<float>(
                (static_cast<double>(random) / 4294967295.0 - 0.5) * 0.25);
        }
    }
    bool sawTracking = false;
    double firstTracking = -1.0;
    double firstSync = -1.0;
    for (std::size_t position = 0; position < signal.size(); position += 257) {
        receiver.process(signal.data() + position,
                         std::min<std::size_t>(257, signal.size() - position));
        if (receiver.afcStatus().tracking && !sawTracking) {
            firstTracking = position / kSampleRate;
            sawTracking = true;
        }
        if (receiver.synchronized() && firstSync < 0.0) {
            firstSync = position / kSampleRate;
        }
    }
    const auto status = receiver.afcStatus();
    if (decoded != expected || !sawTracking
            || std::abs(status.correctionHz - offset) > 3.0
            || std::abs(receiver.effectiveCenterFrequency()
                        - (kCenterFrequency + offset)) > 3.0) {
        std::cerr << modem.name << " AFC offset " << offset
                  << ": correction " << status.correctionHz
                  << ", error " << status.frequencyOffsetHz
                  << ", tracking " << status.tracking
                  << ", first tracking " << firstTracking
                  << ", first sync " << firstSync
                  << ", decoded \"" << decoded << "\"\n";
        return false;
    }
    std::vector<float> noise(static_cast<std::size_t>(kSampleRate * 2.0));
    std::uint32_t random = 53;
    for (auto& sample : noise) {
        random = random * 1664525U + 1013904223U;
        sample = static_cast<float>((static_cast<double>(random) / 4294967295.0
                                     - 0.5) * 0.3);
    }
    receiver.process(noise.data(), noise.size());
    const auto noiseStatus = receiver.afcStatus();
    if (std::abs(noiseStatus.correctionHz - status.correctionHz) > 1.0) {
        std::cerr << modem.name << " AFC moved on noise after a signal\n";
        return false;
    }
    const std::vector<float> silence(static_cast<std::size_t>(kSampleRate), 0.0F);
    receiver.process(silence.data(), silence.size());
    const auto held = receiver.afcStatus();
    if (held.tracking || std::abs(held.correctionHz - noiseStatus.correctionHz) > 1.0) {
        std::cerr << modem.name << " AFC did not hold after signal loss\n";
        return false;
    }
    const double center = receiver.effectiveCenterFrequency();
    receiver.setAfcEnabled(false);
    if (std::abs(receiver.effectiveCenterFrequency() - center) > 1.0e-6
            || receiver.afcStatus().correctionHz != 0.0) {
        std::cerr << modem.name << " AFC did not retain center when disabled\n";
        return false;
    }
    return true;
}

bool testAfcToggleAndDrift(const rtty::ModemDescriptor& modem) {
    rtty::modems::psk::ReceiveModem receiver(
        kSampleRate, kCenterFrequency, modem.fixedBaudRate);
    receiver.setAfcEnabled(true);
    std::string decoded;
    receiver.setTextCallback([&](char character) { decoded.push_back(character); });
    const std::string expected = "AFC toggle and steady drift during an ongoing PSK transmission. ";
    const auto signal = makePskSignal(
        expected, kCenterFrequency + 10.0, modem.fixedBaudRate, 1.0, 0.5);
    bool disabled = false;
    bool reenabled = false;
    for (std::size_t position = 0; position < signal.size(); position += 257) {
        receiver.process(signal.data() + position,
                         std::min<std::size_t>(257, signal.size() - position));
        if (!disabled && decoded.size() >= 5) {
            const double center = receiver.effectiveCenterFrequency();
            if (std::abs(center - kCenterFrequency) < 5.0) {
                std::cerr << modem.name << " AFC had not acquired before toggling\n";
                return false;
            }
            receiver.setAfcEnabled(false);
            if (std::abs(receiver.effectiveCenterFrequency() - center) > 1.0e-6) {
                std::cerr << modem.name << " changed frequency when AFC was disabled\n";
                return false;
            }
            disabled = true;
        } else if (disabled && !reenabled && decoded.size() >= 10) {
            receiver.setAfcEnabled(true);
            reenabled = true;
        }
    }
    const double finalOffset = 10.0 + 0.5 * (signal.size() - 1379) / kSampleRate;
    const double error = receiver.effectiveCenterFrequency() - kCenterFrequency - finalOffset;
    if (!disabled || !reenabled || decoded != expected || std::abs(error) > 3.0) {
        std::cerr << modem.name << " AFC toggle/drift error " << error
                  << ", decoded \"" << decoded << "\"\n";
        return false;
    }
    return true;
}

bool testAfcLimit(const rtty::ModemDescriptor& modem, double direction) {
    rtty::modems::psk::ReceiveModem receiver(
        kSampleRate, kCenterFrequency, modem.fixedBaudRate);
    receiver.setAfcEnabled(true);
    const std::string text =
        "A long transmission with enough phase changes for frequency tracking. "
        "The carrier drifts gradually while the modem remains within its limit. "
        "The correction must stop at the edge rather than chasing indefinitely.";
    const auto reference = makePskSignal(text, kCenterFrequency, modem.fixedBaudRate);
    const double duration = (reference.size() - 1379) / kSampleRate;
    const auto signal = makePskSignal(text, kCenterFrequency,
                                      modem.fixedBaudRate, 1.0, direction * 55.0 / duration);
    bool sawLimit = false;
    double maxCorrection = 0.0;
    for (std::size_t position = 0; position < signal.size(); position += 512) {
        receiver.process(signal.data() + position,
                         std::min<std::size_t>(512, signal.size() - position));
        const auto status = receiver.afcStatus();
        sawLimit = sawLimit || status.limited;
        maxCorrection = std::max(maxCorrection, std::abs(status.correctionHz));
    }
    if (!sawLimit || maxCorrection < 39.9 || maxCorrection > 40.001) {
        std::cerr << modem.name << " AFC did not respect its "
                  << direction * 40.0 << " Hz correction limit: " << maxCorrection << '\n';
        return false;
    }
    return true;
}

bool testAfcRejectsAliasedOffset(const rtty::ModemDescriptor& modem, double offset) {
    rtty::modems::psk::ReceiveModem receiver(
        kSampleRate, kCenterFrequency, modem.fixedBaudRate);
    receiver.setAfcEnabled(true);
    const std::string text =
        "Frequency jumps outside the tracking range must not appear as an offset "
        "on the other side of the tuned frequency. Repeat this signal to observe it.";
    const auto signal = makePskSignal(text, kCenterFrequency, modem.fixedBaudRate,
                                      1.0, 0.0, 3.0, offset);
    double maxCorrection = 0.0;
    for (std::size_t position = 0; position < signal.size(); position += 512) {
        receiver.process(signal.data() + position,
                         std::min<std::size_t>(512, signal.size() - position));
        if (position / kSampleRate >= 4.0) {
            maxCorrection = std::max(maxCorrection,
                                     std::abs(receiver.afcStatus().correctionHz));
        }
    }
    if (maxCorrection > 5.0) {
        std::cerr << modem.name << " followed aliased offset " << offset
                  << " Hz: correction " << maxCorrection << '\n';
        return false;
    }
    return true;
}

bool testAfcNoiseAndRetune(const rtty::ModemDescriptor& modem) {
    rtty::modems::psk::ReceiveModem receiver(
        kSampleRate, kCenterFrequency, modem.fixedBaudRate);
    receiver.setAfcEnabled(true);
    std::vector<float> samples(static_cast<std::size_t>(kSampleRate * 2.0));
    std::uint32_t random = 1;
    for (std::size_t i = 0; i < samples.size(); ++i) {
        random = random * 1664525U + 1013904223U;
        samples[i] = static_cast<float>((static_cast<double>(random)
                                        / 4294967295.0 - 0.5) * 0.4);
    }
    receiver.process(samples.data(), samples.size());
    auto status = receiver.afcStatus();
    if (status.tracking || status.correctionHz != 0.0) {
        std::cerr << modem.name << " AFC followed noise\n";
        return false;
    }
    for (std::size_t i = 0; i < samples.size(); ++i) {
        samples[i] = static_cast<float>(std::cos(
            2.0 * 3.14159265358979323846 * (kCenterFrequency + 20.0) * i / kSampleRate));
    }
    receiver.process(samples.data(), samples.size());
    status = receiver.afcStatus();
    if (status.tracking || status.correctionHz != 0.0) {
        std::cerr << modem.name << " AFC followed an unverified carrier: "
                  << status.correctionHz << ", tracking " << status.tracking
                  << ", synchronized " << receiver.synchronized() << '\n';
        return false;
    }
    receiver.setCenterFrequency(kCenterFrequency + 30.0);
    if (receiver.afcStatus().correctionHz != 0.0
            || receiver.effectiveCenterFrequency() != kCenterFrequency + 30.0) {
        std::cerr << modem.name << " manual retuning did not reset AFC\n";
        return false;
    }
    return true;
}

bool testApplicationRoundTrip(const rtty::ModemDescriptor& modem,
                              const std::string& expected,
                              bool queueDuringRender = false) {
    auto transmitter = rtty::createTransmitModem(
        modem, {kSampleRate, rtty::modems::psk::kBaudRate,
                kCenterFrequency, 0.0, false});
    auto receiver = rtty::createReceiveModem(
        modem, {kSampleRate, rtty::modems::psk::kBaudRate,
                kCenterFrequency + 2.0, 0.0, false});
    std::string decoded;
    receiver->setTextCallback([&decoded](char character) {
        decoded.push_back(character);
    });

    const std::vector<float> leadingSilence(1537, 0.0F);
    receiver->process(leadingSilence.data(), leadingSilence.size());
    std::vector<float> buffer(512);
    std::string expectedDecoded;
    for (const char character : expected) {
        std::string error;
        const bool queued = character == '\n'
            ? (transmitter->enqueueCharacter('\r', error)
                && transmitter->enqueueCharacter('\n', error))
            : transmitter->enqueueCharacter(character, error);
        if (!queued) {
            std::cerr << modem.name << " encoder rejected text: " << error << '\n';
            return false;
        }
        if (character == '\n') {
            expectedDecoded += "\r\n";
        } else {
            expectedDecoded.push_back(character);
        }
        if (queueDuringRender) {
            const int blocks = modem.name == "PSK125R" ? 100 : 10;
            for (int i = 0; i < blocks; ++i) {
                transmitter->render(buffer.data(), buffer.size());
                receiver->process(buffer.data(), buffer.size());
            }
        }
    }
    transmitter->finishAfterQueue();

    bool finished = false;
    std::size_t generatedSamples = 0;
    while (!finished && generatedSamples < 10000000) {
        finished = transmitter->render(buffer.data(), buffer.size());
        receiver->process(buffer.data(), buffer.size());
        generatedSamples += buffer.size();
    }
    if (!finished) {
        std::cerr << modem.name << " transmitter did not finish its queue\n";
        return false;
    }
    if (decoded != expectedDecoded) {
        std::cerr << modem.name << " app round-trip expected \"" << expectedDecoded
                  << "\", got \"" << decoded << "\"\n";
        return false;
    }

    const std::vector<float> idleSilence(48000, 0.0F);
    receiver->process(idleSilence.data(), idleSilence.size());
    if (decoded != expectedDecoded) {
        std::cerr << modem.name << " receiver decoded silence during idle\n";
        return false;
    }
    if (static_cast<rtty::modems::psk::ReceiveModem&>(*receiver)
            .synchronized()) {
        std::cerr << modem.name << " receiver stayed synchronized after signal loss\n";
        return false;
    }

    std::string error;
    if (transmitter->enqueueCharacter('\x7f', error) || error.empty()) {
        std::cerr << modem.name << " encoder accepted unsupported ASCII\n";
        return false;
    }
    return true;
}

bool testBpsk63TransmitWaveform(const rtty::ModemDescriptor& modem) {
    const std::string text = "BPSK63!\b";
    const auto reference = makePskSignal(text, kCenterFrequency, 62.5);
    constexpr std::size_t kLeadingSilence = 1379;
    auto transmitter = rtty::createTransmitModem(
        modem, {kSampleRate, 31.25, kCenterFrequency, 0.0, false});
    for (char character : text) {
        std::string error;
        if (!transmitter->enqueueCharacter(character, error)) {
            std::cerr << "BPSK63 waveform test: " << error << '\n';
            return false;
        }
    }
    transmitter->finishAfterQueue();
    std::vector<float> actual(reference.size() - kLeadingSilence);
    if (transmitter->render(actual.data(), actual.size())) {
        std::cerr << "BPSK63 transmission ended before expected duration\n";
        return false;
    }
    float trailingSample = 1.0F;
    if (!transmitter->render(&trailingSample, 1) || trailingSample != 0.0F) {
        std::cerr << "BPSK63 transmission exceeded expected duration\n";
        return false;
    }
    double squaredError = 0.0;
    for (std::size_t i = 0; i < actual.size(); ++i) {
        const double difference = actual[i] - reference[i + kLeadingSilence];
        squaredError += difference * difference;
    }
    if (std::sqrt(squaredError / actual.size()) > 0.003) {
        std::cerr << "BPSK63 waveform differs from 62.5 baud reference\n";
        return false;
    }
    return true;
}

bool testPsk125rFldigiVector(const rtty::ModemDescriptor& modem, double offset,
                             bool afc = false, std::size_t skipSymbols = 0,
                             bool dropout = false, bool noisy = false) {
    // Generated with fldigi's encoder, interleaver and MFSK varicode at
    // commit 61b97f4133c488063f3de1795c894d22d5032e8a.
    constexpr std::string_view bits =
        "01010000000001000100010001000100010001000100010001000100010001000100010001000100"
        "11000110010011001100110011001100110011001100110011001100110011001100110011001100"
        "11001100110011001100110011001100110011001100110011001100110011001100110011001100"
        "11001100110011001101100110001100100111001100100111011101110110001101110110001001"
        "10011101110110011110101100000000111111101101111011100010100110100001010011101100"
        "00001100011101010110100110100110110010111111000101111001110000101111010001010000"
        "00000111011000110010000011111100110111000000001110000011011110000111010111010101"
        "01111101011111011111011111011111111101011101011101011101110111011111111111111111"
        "11111111111111111111111111111111111111111111111111111111111111111111111111111111"
        "11111111111111111111111111111111111111111111111111111111111111111111";
    constexpr std::string_view text = "PSK125R fldigi 123";
    constexpr std::size_t symbolSamples = 384;
    constexpr double pi = 3.14159265358979323846;
    std::vector<float> signal;
    signal.reserve(bits.size() * symbolSamples);
    double phase = 0.0;
    double previousLevel = 1.0;
    for (char bit : bits) {
        const double target = bit == '0' ? -previousLevel : previousLevel;
        for (std::size_t position = 0; position < symbolSamples; ++position) {
            const double transition =
                0.5 - 0.5 * std::cos(pi * (position + 1) / symbolSamples);
            const double level = previousLevel + (target - previousLevel) * transition;
            signal.push_back(static_cast<float>(level * std::cos(phase)));
            phase += 2.0 * pi * (kCenterFrequency + offset) / kSampleRate;
            if (phase >= 2.0 * pi) phase -= 2.0 * pi;
        }
        previousLevel = target;
    }

    if (offset == 0.0 && !afc && skipSymbols == 0 && !dropout && !noisy) {
        auto transmitter = rtty::createTransmitModem(
            modem, {kSampleRate, 125.0, kCenterFrequency, 0.0, false});
        for (char character : text) {
            std::string error;
            if (!transmitter->enqueueCharacter(character, error)) {
                std::cerr << "PSK125R vector enqueue: " << error << '\n';
                return false;
            }
        }
        transmitter->finishAfterQueue();
        std::vector<float> actual(signal.size());
        transmitter->render(actual.data(), actual.size());
        double squaredError = 0.0;
        std::size_t firstDifference = signal.size();
        for (std::size_t i = 0; i < signal.size(); ++i) {
            const double difference = actual[i] - signal[i];
            squaredError += difference * difference;
            if (firstDifference == signal.size() && std::abs(difference) > 0.01)
                firstDifference = i;
        }
        float trailingSample = 1.0F;
        if (std::sqrt(squaredError / signal.size()) > 1.0e-5
                || !transmitter->render(&trailingSample, 1)
                || trailingSample != 0.0F) {
            std::cerr << "PSK125R TX differs from fldigi FEC vector: RMS "
                      << std::sqrt(squaredError / signal.size())
                      << ", first difference symbol " << firstDifference / symbolSamples
                      << '\n';
            return false;
        }
    }
    auto receiver = rtty::createReceiveModem(
        modem, {kSampleRate, 125.0, kCenterFrequency, 0.0, false});
    auto& pskReceiver = static_cast<rtty::modems::psk::ReceiveModem&>(*receiver);
    pskReceiver.setAfcEnabled(afc);
    std::string decoded;
    receiver->setTextCallback([&decoded](char character) { decoded += character; });
    const std::vector<float> silence(1379, 0.0F);
    receiver->process(silence.data(), silence.size());
    if (dropout) {
        std::fill(signal.begin() + 400 * symbolSamples,
                  signal.begin() + 402 * symbolSamples, 0.0F);
    }
    if (noisy) {
        std::uint32_t random = 17;
        for (auto& sample : signal) {
            random = random * 1664525U + 1013904223U;
            sample = 0.5F * sample + static_cast<float>(
                (static_cast<double>(random) / 4294967295.0 - 0.5) * 0.2);
        }
    }
    for (std::size_t position = skipSymbols * symbolSamples;
         position < signal.size(); position += 257) {
        receiver->process(signal.data() + position,
                          std::min<std::size_t>(257, signal.size() - position));
    }
    if (decoded != text) {
        std::cerr << "PSK125R fldigi vector at " << offset
                  << " Hz: expected \"" << text << "\", got \"" << decoded << "\"\n";
        return false;
    }
    if (afc && std::abs(pskReceiver.afcStatus().correctionHz - offset) > 4.0) {
        std::cerr << "PSK125R AFC offset " << offset << " corrected to "
                  << pskReceiver.afcStatus().correctionHz << '\n';
        return false;
    }
    return true;
}

bool testPsk125rProgress(const rtty::ModemDescriptor& modem) {
    auto transmitter = rtty::createTransmitModem(
        modem, {kSampleRate, 125.0, kCenterFrequency, 0.0, false});
    std::string error;
    if (!transmitter->enqueueCharacter('A', error)) return false;
    std::vector<float> audio(static_cast<std::size_t>(kSampleRate * 4.0));
    if (transmitter->render(audio.data(), audio.size())
            || transmitter->queuedCharacters() != 1
            || transmitter->renderedCharacters() != 1) {
        std::cerr << "PSK125R idle did not drain character progress\n";
        return false;
    }
    if (!transmitter->enqueueCharacter('B', error)) return false;
    transmitter->requestStop();
    transmitter->render(audio.data(), audio.size());
    if (transmitter->renderedCharacters() != 1) {
        std::cerr << "PSK125R stop marked unsent text as rendered\n";
        return false;
    }
    return true;
}

}  // namespace

int main() {
    const std::string text = "BPSK: Aa Zz 123!?.,\n";
    std::string printableAscii;
    for (char character = 32; character <= 126; ++character) {
        printableAscii.push_back(character);
    }
    std::string longText;
    for (unsigned int repetition = 0; repetition < 5; ++repetition) {
        longText += "Timing drift test, BPSK31 0123456789. ";
    }
    constexpr double kClockScale = 1.002;

    if (!testVaricode() || !testBackspaceEditing()) {
        return 1;
    }
    const auto* robust = findPskModem("PSK125R");
    if (robust == nullptr || robust->fixedBaudRate != 125.0
            || !testPsk125rFldigiVector(*robust, 0.0)
            || !testPsk125rFldigiVector(*robust, 5.0)
            || !testPsk125rFldigiVector(*robust, -5.0)
            || !testPsk125rFldigiVector(*robust, 0.0, false, 1)
            || !testPsk125rFldigiVector(*robust, 0.0, false, 0, true)
            || !testPsk125rFldigiVector(*robust, 5.0, false, 0, false, true)
            || !testPsk125rFldigiVector(*robust, 20.0, true)
            || !testPsk125rFldigiVector(*robust, -20.0, true)
            || !testPsk125rProgress(*robust)
            || !testApplicationRoundTrip(*robust, text)
            || !testApplicationRoundTrip(*robust, printableAscii)
            || !testApplicationRoundTrip(*robust, "Keyboard test 123.", true)) {
        std::cerr << "PSK125R catalog or round-trip failed\n";
        return 1;
    }
    for (const std::string_view name : {"BPSK31", "BPSK63"}) {
        const rtty::ModemDescriptor* modem = findPskModem(name);
        const double expectedBaud = name == "BPSK31" ? 31.25 : 62.5;
        if (modem == nullptr || modem->fixedBaudRate != expectedBaud
                || modem->fixedRangeValue != expectedBaud
                || rtty::modemHalfSpan(*modem, 170.0) != expectedBaud / 2.0) {
            std::cerr << name << " catalog settings are incorrect\n";
            return 1;
        }
        if (!testApplicationRoundTrip(*modem, text)
                || !testApplicationRoundTrip(*modem, "\babc\b\bde", true)
                || !testApplicationRoundTrip(*modem, printableAscii)
                || !testApplicationRoundTrip(*modem, longText)
                || !testReceiveSignal(*modem, text, 1.0)
                || !testReceiveSignal(*modem, longText, kClockScale)
                || !testReceiveSignal(*modem, longText, 1.005, 5.0)
                || !testReceiveSignal(*modem, longText, 0.995, -5.0)
                || !testAfcReceive(*modem, 20.0)
                || !testAfcReceive(*modem, -20.0)
                || !testAfcReceive(*modem, 30.0)
                || !testAfcReceive(*modem, -30.0)
                || !testAfcReceive(*modem, 20.0, true)
                || !testAfcReceive(*modem, -20.0, true)
                || !testAfcReceive(*modem, 30.0, true)
                || !testAfcReceive(*modem, -30.0, true)
                || !testAfcReceive(*modem, 20.0, true, 1.005)
                || !testAfcReceive(*modem, -20.0, true, 0.995)
                || !testAfcToggleAndDrift(*modem)
                || !testAfcLimit(*modem, 1.0)
                || !testAfcLimit(*modem, -1.0)
                || !testAfcRejectsAliasedOffset(*modem, 90.0)
                || !testAfcRejectsAliasedOffset(*modem, -90.0)
                || !testAfcNoiseAndRetune(*modem)
                || (name == "BPSK63" && !testBpsk63TransmitWaveform(*modem))) {
            return 1;
        }
    }
    return 0;
}
