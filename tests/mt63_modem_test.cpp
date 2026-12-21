#include "rtty/modem_catalog.hpp"
#include "rtty/modems/mt63/receive.hpp"
#include "rtty/modems/mt63/transmit.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
using rtty::modems::mt63::ReceiveModem;
using rtty::modems::mt63::TransmitModem;

bool referenceReceive(const char* path, double center, const std::string& expected,
                      std::size_t prefix, double tuning, int upsample,
                      bool retune = false, bool noiseFirst = false) {
    // Generated with fldigi 4.1.23 via sigtool; 8 kHz mono s16le.
    std::ifstream input(path, std::ios::binary);
    if (!input) {
        std::cerr << "Cannot open MT63 reference audio\n";
        return false;
    }
    const std::vector<unsigned char> bytes(
        (std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());
    if (bytes.size() % 2 != 0 || bytes.empty()) return false;
    const double rate = 8000.0 * upsample;
    ReceiveModem rx(rate, center + tuning + (retune ? 10.0 : 0.0));
    std::string text;
    rx.setTextCallback([&](char c) { text += c; });
    if (noiseFirst) {
        std::array<float, 800> noise{};
        std::uint32_t state = 0x12345678;
        for (int n = 0; n < 200; ++n) {
            for (auto& sample : noise) {
                state = state * 1664525U + 1013904223U;
                sample = (static_cast<float>(state >> 16) / 32768.0F - 1.0F) * 0.1F;
            }
            rx.process(noise.data(), noise.size());
        }
    }
    std::vector<float> silence(prefix, 0);
    rx.process(silence.data(), silence.size());
    if (retune) rx.setCenterFrequency(center + tuning);
    std::vector<float> audio;
    audio.reserve(bytes.size() / 2 * upsample);
    for (std::size_t i = 0; i < bytes.size(); i += 2) {
        const unsigned int word = bytes[i] | (static_cast<unsigned int>(bytes[i + 1]) << 8);
        const int signedValue = word < 32768 ? static_cast<int>(word)
                                             : static_cast<int>(word) - 65536;
        audio.insert(audio.end(), upsample, static_cast<float>(signedValue / 32768.0));
    }
    const auto feed = [&] {
        for (std::size_t i = 0; i < audio.size(); i += 371) {
            rx.process(audio.data() + i, std::min<std::size_t>(371, audio.size() - i));
        }
    };
    feed();
    if (text.find(expected) == std::string::npos) {
        std::cerr << "Reference RX at offset " << prefix << ", tuning " << tuning
                  << ", rate " << rate << ": \"" << text << "\"\n";
        return false;
    }
    if (retune) {
        text.clear();
        rx.reset();
        feed();
        if (text.find(expected) == std::string::npos) {
            std::cerr << "MT63 did not reacquire after reset\n";
            return false;
        }
    }
    return true;
}

bool loopback(double rate, std::size_t prefix, const std::string& message) {
    TransmitModem tx(rate, 1500);
    ReceiveModem rx(rate, 1500);
    std::string text;
    rx.setTextCallback([&](char c) { text += c; });
    std::vector<float> silence(prefix, 0);
    rx.process(silence.data(), silence.size());
    std::string error;
    for (char c : message) {
        if (!tx.enqueueCharacter(c, error)) {
            std::cerr << error << '\n';
            return false;
        }
    }
    tx.finishAfterQueue();
    std::array<float, 509> buffer{};
    bool done = false;
    for (int n = 0; n < 30000 && !done; ++n) {
        done = tx.render(buffer.data(), buffer.size());
        for (const float sample : buffer) {
            if (!std::isfinite(sample) || std::abs(sample) > 1.0F) {
                std::cerr << "MT63 output outside safe range\n";
                return false;
            }
        }
        rx.process(buffer.data(), buffer.size());
    }
    if (!done || tx.renderedCharacters() != message.size()
            || text.find(message) == std::string::npos) {
        std::cerr << "MT63 loopback failed: \"" << text << "\", completed "
                  << tx.renderedCharacters() << '\n';
        return false;
    }
    return true;
}

bool stopAndReset() {
    TransmitModem empty(8000, 1500);
    std::array<float, 1> emptyAudio{};
    empty.finishAfterQueue();
    if (!empty.render(emptyAudio.data(), emptyAudio.size())) return false;
    TransmitModem tx(8000, 1500);
    std::string error;
    if (tx.enqueueCharacter('\b', error) || !tx.enqueueCharacter('A', error)) return false;
    std::vector<float> audio(148 * 800);
    tx.render(audio.data(), audio.size() - 1);
    if (tx.renderedCharacters() != 0) return false;
    tx.render(audio.data(), 1);
    if (tx.renderedCharacters() != 1 || !tx.enqueueCharacter('B', error)) return false;
    tx.requestStop();
    if (!tx.render(audio.data(), audio.size()) || tx.renderedCharacters() != 1
            || !std::all_of(audio.begin(), audio.end(), [](float v) { return v == 0; })
            || tx.enqueueCharacter('C', error)) return false;

    ReceiveModem rx(8000, 1500);
    std::string text;
    rx.setTextCallback([&](char c) { text += c; });
    std::uint32_t state = 0x12345678;
    for (int n = 0; n < 200; ++n) {
        for (std::size_t i = 0; i < 800; ++i) {
            state = state * 1664525U + 1013904223U;
            audio[i] = (static_cast<float>(state >> 16) / 32768.0F - 1.0F) * 0.1F;
        }
        rx.process(audio.data(), 800);
    }
    if (!text.empty() || rx.synchronized()) {
        std::cerr << "MT63 falsely synchronized on noise\n";
        return false;
    }
    rx.reset();
    return !rx.synchronized();
}

bool invalidParameters() {
    try {
        TransmitModem tx(8000, 500);
        return false;
    } catch (const std::invalid_argument&) {}
    try {
        ReceiveModem rx(8000, 3500);
        return false;
    } catch (const std::invalid_argument&) {}
    return true;
}
}

int main() {
    const auto& catalog = rtty::modemCatalog();
    const auto mode = std::find_if(catalog.begin(), catalog.end(),
        [](const rtty::ModemDescriptor& entry) { return entry.name == "MT63-1000L"; });
    if (mode == catalog.end() || mode->family != rtty::ModemFamily::Mt63
            || mode->fixedRangeValue != 1000 || mode->fixedBaudRate != 10) return 1;
    const std::string first = "CQ DE MODEMY MT63 TEST 123";
    const std::string second = "ANOTHER MT63 CHECK 789";
    return referenceReceive(MT63_REFERENCE_FILE, 1500, first, 0, 0, 1)
        && referenceReceive(MT63_REFERENCE_FILE, 1500, first, 347, 1, 1)
        && referenceReceive(MT63_REFERENCE_FILE, 1500, first, 400, -1, 1)
        && referenceReceive(MT63_REFERENCE_FILE, 1500, first, 123, 2, 1)
        && referenceReceive(MT63_REFERENCE_FILE, 1500, first, 657, -2, 1)
        && referenceReceive(MT63_REFERENCE_FILE, 1500, first, 3127, 0, 6, true)
        && referenceReceive(MT63_REFERENCE_FILE, 1500, first, 0, 0, 1, false, true)
        && referenceReceive(MT63_REFERENCE_1630_FILE, 1630, second, 347, 0, 1)
        && referenceReceive(MT63_REFERENCE_1630_FILE, 1630, second, 400, -1, 1)
        && loopback(8000, 347, first)
        && loopback(48000, 3127, first)
        && loopback(8000, 0, std::string(90, 'A'))
        && stopAndReset()
        && invalidParameters() ? 0 : 1;
}
