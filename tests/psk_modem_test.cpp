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

const rtty::ModemDescriptor* findPskModem() {
    const auto& modems = rtty::modemCatalog();
    const auto found = std::find_if(
        modems.begin(), modems.end(), [](const rtty::ModemDescriptor& modem) {
            return modem.family == rtty::ModemFamily::Psk;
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
                                 double clockScale = 1.0) {
    const std::vector<unsigned int> bits = encodeBits(text);
    const double baudRate = rtty::modems::psk::kBaudRate / clockScale;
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
            phase += 2.0 * 3.14159265358979323846 * centerFrequency
                / kSampleRate;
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
        makePskSignal(expected, kCenterFrequency, clockScale);
    for (std::size_t offset = 0; offset < signal.size(); offset += 257) {
        const std::size_t count = std::min<std::size_t>(
            257, signal.size() - offset);
        receiver->process(signal.data() + offset, count);
    }
    if (decoded != expected) {
        std::cerr << "PSK31 receive expected \"" << expected
                  << "\", got \"" << decoded << "\"\n";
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
            std::cerr << "PSK31 encoder rejected text: " << error << '\n';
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
        std::cerr << "PSK31 transmitter did not finish its queue\n";
        return false;
    }
    if (decoded != expectedDecoded) {
        std::cerr << "PSK31 app round-trip expected \"" << expectedDecoded
                  << "\", got \"" << decoded << "\"\n";
        return false;
    }

    const std::vector<float> idleSilence(48000, 0.0F);
    receiver->process(idleSilence.data(), idleSilence.size());
    if (decoded != expectedDecoded) {
        std::cerr << "PSK31 receiver decoded silence during idle\n";
        return false;
    }
    if (static_cast<rtty::modems::psk::ReceiveModem&>(*receiver)
            .synchronized()) {
        std::cerr << "PSK31 receiver stayed synchronized after signal loss\n";
        return false;
    }

    std::string error;
    if (transmitter->enqueueCharacter('\x7f', error) || error.empty()) {
        std::cerr << "PSK31 encoder accepted unsupported ASCII\n";
        return false;
    }
    return true;
}

}  // namespace

int main() {
    const rtty::ModemDescriptor* modem = findPskModem();
    const std::string text = "BPSK31: Aa Zz 123!?.,\n";
    std::string printableAscii;
    for (char character = 32; character <= 126; ++character) {
        printableAscii.push_back(character);
    }
    std::string longText;
    for (unsigned int repetition = 0; repetition < 5; ++repetition) {
        longText += "Timing drift test, BPSK31 0123456789. ";
    }
    constexpr double kClockScale = 1.002;

    if (!testVaricode() || !testBackspaceEditing() || modem == nullptr
            || !testApplicationRoundTrip(*modem, text)
            || !testApplicationRoundTrip(*modem, "\babc\b\bde", true)
            || !testApplicationRoundTrip(*modem, printableAscii)
            || !testApplicationRoundTrip(*modem, longText)
            || !testReceiveSignal(*modem, text, 1.0)
            || !testReceiveSignal(*modem, longText, kClockScale)
            || !testReceiveSignal(*modem, longText, 1.005, 5.0)
            || !testReceiveSignal(*modem, longText, 0.995, -5.0)) {
        return 1;
    }
    return 0;
}
