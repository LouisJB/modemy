#include "rtty/modem_catalog.hpp"
#include "rtty/rsid.hpp"

#include <algorithm>
#include <cmath>
#include <iostream>
#include <string>
#include <vector>

namespace {
constexpr double kSampleRate = 48000.0;
constexpr double kCenter = 1500.0;

std::vector<float> makeSignal(int code, double offset) {
    const std::size_t symbolSamples = static_cast<std::size_t>(
        std::floor(kSampleRate / rtty::rsid::kSymbolRate));
    const auto symbols = rtty::rsid::encode(code);
    std::vector<float> signal(static_cast<std::size_t>(offset)
        + symbolSamples * (5 + symbols.size()), 0.0F);
    double phase = 0.0;
    for (std::size_t symbol = 0; symbol < symbols.size(); ++symbol) {
        const double frequency = kCenter
            + (static_cast<double>(symbols[symbol]) - 7.0)
                * rtty::rsid::kToneSpacing;
        const double step = 2.0 * 3.14159265358979323846
            * frequency / kSampleRate;
        const std::size_t start = static_cast<std::size_t>(offset)
            + symbolSamples * (5 + symbol);
        for (std::size_t index = 0; index < symbolSamples; ++index) {
            phase += step;
            if (phase > 2.0 * 3.14159265358979323846)
                phase -= 2.0 * 3.14159265358979323846;
            signal[start + index] = static_cast<float>(std::sin(phase));
        }
    }
    return signal;
}

bool testAssignments() {
    const std::array<unsigned int, 15> expected = {
        0, 1, 0, 14, 9, 15, 8, 1, 15, 7, 8, 14, 6, 6, 9
    };
    if (rtty::rsid::encode(57) != expected) {
        std::cerr << "MFSK16 RSID Reed-Solomon vector mismatch\n";
        return false;
    }
    if (rtty::rsid::codeForMode("MT63-1000L", 10.0) != 12
            || !rtty::rsid::modeForCode(12)
            || rtty::rsid::modeForCode(12)->name != "MT63-1000L") {
        std::cerr << "MT63-1000L RSID assignment mismatch\n";
        return false;
    }
    if (rtty::rsid::codeForMode("PSK125R", 125.0) != 183
            || !rtty::rsid::modeForCode(183)
            || rtty::rsid::modeForCode(183)->name != "PSK125R") {
        std::cerr << "PSK125R RSID assignment mismatch\n";
        return false;
    }
    if (rtty::rsid::codeForMode("THOR22", 11025.0 / 512.0) != 145
            || !rtty::rsid::modeForCode(145)
            || rtty::rsid::modeForCode(145)->name != "THOR22") {
        std::cerr << "THOR22 RSID assignment mismatch\n";
        return false;
    }
    if (rtty::rsid::codeForMode("SCAMPFSK", 100.0 / 3.0)
            || rtty::rsid::codeForMode("WSPR-2 TX", 12000.0 / 8192.0)) {
        std::cerr << "Unexpected RSID assignment\n";
        return false;
    }
    const auto& modems = rtty::modemCatalog();
    const auto scamp = std::find_if(modems.begin(), modems.end(),
        [](const auto& modem) { return modem.name == "SCAMPFSK"; });
    if (scamp == modems.end()) return false;
    auto scampWithRsid = rtty::createTransmitModem(
        *scamp, {kSampleRate, scamp->fixedBaudRate, kCenter, 0.0, false, true});
    auto scampWithoutRsid = rtty::createTransmitModem(
        *scamp, {kSampleRate, scamp->fixedBaudRate, kCenter, 0.0, false, false});
    std::vector<float> withRsid(48000), withoutRsid(48000);
    scampWithRsid->render(withRsid.data(), withRsid.size());
    scampWithoutRsid->render(withoutRsid.data(), withoutRsid.size());
    if (withRsid != withoutRsid
            || std::none_of(withRsid.begin(), withRsid.end(),
                            [](float sample) { return sample != 0.0F; })) {
        std::cerr << "SCAMPFSK did not transmit normally without an RSID\n";
        return false;
    }
    for (const auto& modem : modems) {
        if (!modem.transmitSupported || modem.family == rtty::ModemFamily::Scamp
                || modem.family == rtty::ModemFamily::Cw
                || modem.family == rtty::ModemFamily::Wspr) continue;
        const auto code = rtty::rsid::codeForMode(
            modem.name, modem.adjustableBaud ? 45.45 : modem.fixedBaudRate);
        if (!code || !rtty::rsid::modeForCode(*code)) {
            std::cerr << "Missing RSID assignment for " << modem.name << '\n';
            return false;
        }
    }
    return true;
}

bool testDetection() {
    rtty::rsid::Detector detector(kSampleRate, kCenter);
    const auto signal = makeSignal(57, 127.0);
    for (std::size_t offset = 0; offset < signal.size(); offset += 512) {
        const std::size_t count = std::min<std::size_t>(512, signal.size() - offset);
        if (const auto detection = detector.process(signal.data() + offset, count)) {
            return detection->mode.name == "MFSK16"
                && std::abs(detection->centerFrequency
                    - (kCenter + rtty::rsid::kToneSpacing / 2.0)) < 0.1;
        }
    }
    std::cerr << "RSID detector missed MFSK16\n";
    return false;
}

bool testCatalogTransmitPrefix() {
    const auto& modems = rtty::modemCatalog();
    const auto entry = std::find_if(modems.begin(), modems.end(),
        [](const auto& modem) { return modem.name == "MFSK16"; });
    if (entry == modems.end()) return false;
    auto transmitter = rtty::createTransmitModem(
        *entry, {kSampleRate, entry->fixedBaudRate, kCenter, 170.0, false, true});
    std::string error;
    if (!transmitter->enqueueCharacter('C', error)) return false;
    const std::size_t symbolSamples = static_cast<std::size_t>(
        std::floor(kSampleRate / rtty::rsid::kSymbolRate));
    std::vector<float> prefix(symbolSamples * 5 + symbolSamples * 15);
    transmitter->render(prefix.data(), prefix.size());
    if (!std::all_of(prefix.begin(), prefix.begin() + symbolSamples * 5,
                     [](float sample) { return sample == 0.0F; })) {
        std::cerr << "RSID did not start with the standard five-symbol gap\n";
        return false;
    }
    rtty::rsid::Detector detector(kSampleRate, kCenter);
    for (std::size_t offset = 0; offset < prefix.size(); offset += 512) {
        const auto count = std::min<std::size_t>(512, prefix.size() - offset);
        if (const auto detection = detector.process(prefix.data() + offset, count))
            return detection->mode.name == "MFSK16";
    }
    std::cerr << "Catalog TX RSID prefix did not decode\n";
    return false;
}
}

int main() {
    if (!testAssignments() || !testDetection() || !testCatalogTransmitPrefix())
        return 1;
    std::cout << "RSID tests passed\n";
    return 0;
}
