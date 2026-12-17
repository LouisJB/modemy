#include "rtty/modem_catalog.hpp"
#include "rtty/modems/dominoex/receive.hpp"
#include "rtty/modems/dominoex/wire.hpp"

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
constexpr double kPi = 3.14159265358979323846;
constexpr std::string_view kSecondaryNullCode = "6F9";

const rtty::ModemDescriptor* findDominoExModem() {
    const auto& modems = rtty::modemCatalog();
    const auto found = std::find_if(
        modems.begin(), modems.end(), [](const rtty::ModemDescriptor& modem) {
            return modem.family == rtty::ModemFamily::DominoEx;
        });
    return found == modems.end() ? nullptr : &*found;
}

bool testVaricode() {
    using namespace rtty::modems::dominoex;
    for (char character = 32; character <= 126; ++character) {
        std::string_view encoded;
        char decoded = '\0';
        if (!varicode(character, encoded)
                || !characterForVaricode(encoded, decoded)
                || decoded != character) {
            std::cerr << "DominoEX varicode failed for ASCII "
                      << static_cast<int>(character) << '\n';
            return false;
        }
    }

    for (const auto& entry : {
             std::pair<char, std::string_view>{' ', "0"},
             std::pair<char, std::string_view>{'e', "1"},
             std::pair<char, std::string_view>{'t', "2"},
             std::pair<char, std::string_view>{'\b', "2C"},
             std::pair<char, std::string_view>{'\n', "28A"},
             std::pair<char, std::string_view>{'\r', "2D"},
             std::pair<char, std::string_view>{'\x02', "1FB"},
             std::pair<char, std::string_view>{'\x04', "1FD"}}) {
        std::string_view encoded;
        char decoded = '\0';
        if (!varicode(entry.first, encoded) || encoded != entry.second
                || !characterForVaricode(encoded, decoded)
                || decoded != entry.first) {
            std::cerr << "DominoEX varicode differs from fldigi for ASCII "
                      << static_cast<int>(
                             static_cast<unsigned char>(entry.first))
                      << '\n';
            return false;
        }
    }

    if (kHeaderTones != std::array<unsigned int, kHeaderSymbols>{
            8, 7, 0, 4, 1, 4, 3, 16, 2, 17}) {
        std::cerr << "DominoEX startup tone sequence differs from fldigi\n";
        return false;
    }
    return true;
}

void appendCode(std::vector<unsigned int>& tones, unsigned int& previousTone,
                std::string_view symbols) {
    using namespace rtty::modems::dominoex;
    for (const char symbol : symbols) {
        previousTone = toneFromSymbol(previousTone, symbolValue(symbol));
        tones.push_back(previousTone);
    }
}

void appendCharacter(std::vector<unsigned int>& tones,
                     unsigned int& previousTone, char character) {
    std::string_view code;
    if (!rtty::modems::dominoex::varicode(character, code)) {
        return;
    }
    appendCode(tones, previousTone, code);
}

std::vector<float> makeFldigiStyleSignal(
        const std::string& text, double centerFrequency,
        double clockScale = 1.0, std::size_t leadingSilence = 1379,
        bool reverse = false, std::size_t missingHeaderSymbols = 0) {
    using namespace rtty::modems::dominoex;
    std::vector<unsigned int> tones(kHeaderTones.begin(), kHeaderTones.end());
    unsigned int previousTone = kHeaderTones.back();
    for (const char character : text) {
        appendCharacter(tones, previousTone, character);
    }
    appendCharacter(tones, previousTone, '\r');
    appendCharacter(tones, previousTone, '\x04');
    appendCharacter(tones, previousTone, '\r');
    for (unsigned int i = 0; i < 4; ++i) {
        appendCode(tones, previousTone, kSecondaryNullCode);
    }

    const double period = kSampleRate / (kBaudRate / clockScale);
    std::vector<float> samples(leadingSilence, 0.0F);
    double phase = 0.0;
    for (std::size_t symbol = 0; symbol < tones.size(); ++symbol) {
        const auto start = static_cast<std::size_t>(
            std::llround(static_cast<double>(symbol) * period));
        const auto end = static_cast<std::size_t>(
            std::llround(static_cast<double>(symbol + 1) * period));
        const unsigned int transmittedTone = reverse
            ? kToneCount - 1U - tones[symbol] : tones[symbol];
        const double frequency = centerFrequency
            + (static_cast<double>(transmittedTone) - 8.5) * kToneSpacing;
        const double phaseStep = 2.0 * kPi * frequency / kSampleRate;
        for (std::size_t sample = start; sample < end; ++sample) {
            samples.push_back(static_cast<float>(std::cos(phase)));
            phase += phaseStep;
            if (phase >= 2.0 * kPi) {
                phase -= 2.0 * kPi;
            }
        }
    }
    const std::size_t clippedSamples = static_cast<std::size_t>(
        std::llround(missingHeaderSymbols * period));
    std::fill_n(samples.begin() + static_cast<std::ptrdiff_t>(leadingSilence),
                clippedSamples, 0.0F);
    return samples;
}

bool testReceiveSignal(const rtty::ModemDescriptor& modem,
                       const std::string& expected, double clockScale,
                       double tuningOffset, bool reverse = false,
                       std::size_t missingHeaderSymbols = 0) {
    auto receiver = rtty::createReceiveModem(
        modem, {kSampleRate, modem.fixedBaudRate,
                kCenterFrequency, 0.0, false});
    std::string decoded;
    receiver->setTextCallback([&decoded](char character) {
        decoded.push_back(character);
    });

    const auto signal = makeFldigiStyleSignal(
        expected, kCenterFrequency + tuningOffset, clockScale, 1379, reverse,
        missingHeaderSymbols);
    for (std::size_t offset = 0; offset < signal.size(); offset += 257) {
        const std::size_t count = std::min<std::size_t>(
            257, signal.size() - offset);
        receiver->process(signal.data() + offset, count);
    }
    if (!static_cast<rtty::modems::dominoex::ReceiveModem&>(*receiver)
             .synchronized()) {
        std::cerr << "DominoEX receiver did not lock to the startup sequence\n";
        return false;
    }
    if (decoded != expected) {
        std::cerr << "DominoEX receive expected \"" << expected
                  << "\", got \"" << decoded << "\"\n";
        return false;
    }
    const std::vector<float> silence(
        static_cast<std::size_t>(kSampleRate * 0.35), 0.0F);
    receiver->process(silence.data(), silence.size());
    if (static_cast<rtty::modems::dominoex::ReceiveModem&>(*receiver)
            .synchronized()) {
        std::cerr << "DominoEX receiver stayed synchronized after signal loss\n";
        return false;
    }
    return true;
}

bool testSilenceDoesNotLock(const rtty::ModemDescriptor& modem) {
    auto receiver = rtty::createReceiveModem(
        modem, {kSampleRate, modem.fixedBaudRate,
                kCenterFrequency, 0.0, false});
    std::string decoded;
    receiver->setTextCallback([&decoded](char character) {
        decoded.push_back(character);
    });
    const std::vector<float> silence(
        static_cast<std::size_t>(kSampleRate * 2.0), 0.0F);
    receiver->process(silence.data(), silence.size());
    if (!decoded.empty()
            || static_cast<rtty::modems::dominoex::ReceiveModem&>(*receiver)
                   .synchronized()) {
        std::cerr << "DominoEX receiver decoded or locked on silence\n";
        return false;
    }
    return true;
}

bool testNoiseBeforeSignal(const rtty::ModemDescriptor& modem) {
    using Receiver = rtty::modems::dominoex::ReceiveModem;
    auto receiver = rtty::createReceiveModem(
        modem, {kSampleRate, modem.fixedBaudRate,
                kCenterFrequency, 0.0, false});
    std::string decoded;
    receiver->setTextCallback([&decoded](char character) {
        decoded.push_back(character);
    });

    std::vector<float> noise(static_cast<std::size_t>(kSampleRate * 5.0));
    std::uint32_t state = 0x12345678U;
    for (float& sample : noise) {
        state = state * 1664525U + 1013904223U;
        const auto value = static_cast<std::int32_t>(state >> 8U)
            - 0x800000;
        sample = static_cast<float>(value / 8388608.0 * 0.1);
    }
    for (std::size_t offset = 0; offset < noise.size(); offset += 257) {
        const std::size_t count = std::min<std::size_t>(
            257, noise.size() - offset);
        receiver->process(noise.data() + offset, count);
    }
    if (static_cast<Receiver&>(*receiver).synchronized()) {
        std::cerr << "DominoEX receiver locked on noise\n";
        return false;
    }

    const std::string expected = "Fresh transmission after noise";
    const auto signal = makeFldigiStyleSignal(
        expected, kCenterFrequency, 1.0, 1379);
    for (std::size_t offset = 0; offset < signal.size(); offset += 257) {
        const std::size_t count = std::min<std::size_t>(
            257, signal.size() - offset);
        receiver->process(signal.data() + offset, count);
    }
    if (!static_cast<Receiver&>(*receiver).synchronized()
            || decoded != expected) {
        std::cerr << "DominoEX receiver failed to acquire after noise; got \""
                  << decoded << "\"\n";
        return false;
    }
    return true;
}

bool testApplicationRoundTrip(const rtty::ModemDescriptor& modem,
                              const std::string& text,
                              bool queueDuringRender = false) {
    auto transmitter = rtty::createTransmitModem(
        modem, {kSampleRate, modem.fixedBaudRate,
                kCenterFrequency, 0.0, false});
    auto receiver = rtty::createReceiveModem(
        modem, {kSampleRate, modem.fixedBaudRate,
                kCenterFrequency + 2.0, 0.0, false});
    std::string decoded;
    receiver->setTextCallback([&decoded](char character) {
        decoded.push_back(character);
    });

    const std::vector<float> leadingSilence(1537, 0.0F);
    receiver->process(leadingSilence.data(), leadingSilence.size());
    std::vector<float> buffer(512);
    std::string expectedDecoded;
    for (const char character : text) {
        std::string error;
        const bool queued = character == '\n'
            ? (transmitter->enqueueCharacter('\r', error)
                && transmitter->enqueueCharacter('\n', error))
            : transmitter->enqueueCharacter(character, error);
        if (!queued) {
            std::cerr << "DominoEX encoder rejected text: " << error << '\n';
            return false;
        }
        if (character == '\n') {
            expectedDecoded += "\r\n";
        } else {
            expectedDecoded.push_back(character);
        }
        if (queueDuringRender) {
            for (int i = 0; i < 10; ++i) {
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
        std::cerr << "DominoEX transmitter did not finish its queue\n";
        return false;
    }
    if (decoded != expectedDecoded) {
        std::cerr << "DominoEX app round-trip expected \"" << expectedDecoded
                  << "\", got \"" << decoded << "\"\n";
        return false;
    }
    if (!static_cast<rtty::modems::dominoex::ReceiveModem&>(*receiver)
             .synchronized()) {
        std::cerr << "DominoEX app receiver did not synchronize\n";
        return false;
    }

    std::string error;
    if (transmitter->enqueueCharacter('\x7f', error) || error.empty()) {
        std::cerr << "DominoEX encoder accepted unsupported ASCII\n";
        return false;
    }
    return true;
}

}  // namespace

int main() {
    const rtty::ModemDescriptor* modem = findDominoExModem();
    std::string printableAscii;
    for (char character = 32; character <= 126; ++character) {
        printableAscii.push_back(character);
    }
    if (!testVaricode() || modem == nullptr
            || !testSilenceDoesNotLock(*modem)
            || !testNoiseBeforeSignal(*modem)
            || !testReceiveSignal(*modem, "e t", 1.005, 2.0)
            || !testReceiveSignal(*modem, "DominoEX 11\nRX/TX test!",
                                  0.995, -3.0)
            || !testReceiveSignal(*modem, "Reverse tone order test", 1.0,
                                  1.5, true)
            || !testReceiveSignal(
                *modem, "Acquisition after one clipped symbol", 1.0, 0.0,
                false, 1)
            || !testReceiveSignal(
                *modem, "Acquisition after clipped startup", 1.0, 0.0,
                false, 2)
            || !testApplicationRoundTrip(
                *modem, "DominoEX11: Aa Zz 0123!?.,\n")
            || !testApplicationRoundTrip(*modem, "\babc\b\bde", true)
            || !testApplicationRoundTrip(*modem, printableAscii)) {
        return 1;
    }
    return 0;
}
