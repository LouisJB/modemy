#include "rtty/modem_catalog.hpp"
#include "rtty/modems/thor/receive.hpp"
#include "rtty/modems/thor/transmit.hpp"
#include "rtty/modems/thor/wire.hpp"

#include <algorithm>
#include <cmath>
#include <iostream>
#include <string>
#include <vector>

namespace {
constexpr double kRate = 48000.0;
constexpr double kCenter = 1500.0;

bool testCatalog() {
    const auto& catalog = rtty::modemCatalog();
    const auto found = std::find_if(catalog.begin(), catalog.end(),
        [](const auto& modem) { return modem.name == "THOR16"; });
    return found != catalog.end() && found->family == rtty::ModemFamily::Thor
        && found->fixedBaudRate == 15.625 && found->fixedRangeValue > 280.0;
}

bool testToneMapping() {
    unsigned int tone = 0;
    for (unsigned int symbol = 0; symbol < 16; ++symbol) {
        const unsigned int next = rtty::modems::thor::toneFromSymbol(tone, symbol);
        if (rtty::modems::thor::symbolFromTone(tone, next) != symbol) return false;
        tone = next;
    }
    return rtty::modems::thor::toneFromSymbol(0, 0) == 2
        && rtty::modems::thor::toneFromSymbol(16, 0) == 0;
}

bool testLoopback() {
    rtty::modems::thor::TransmitModem transmitter(kRate, kCenter);
    std::string error;
    constexpr std::string_view expected = "THOR16 test 123!";
    for (const char character : expected) {
        if (!transmitter.enqueueCharacter(character, error)) return false;
    }
    transmitter.finishAfterQueue();
    std::vector<float> audio;
    std::vector<float> block(1024);
    for (unsigned int count = 0; count < 20000; ++count) {
        if (transmitter.render(block.data(), block.size())) break;
        audio.insert(audio.end(), block.begin(), block.end());
        if (count == 19999) return false;
    }

    rtty::modems::thor::ReceiveModem receiver(kRate, kCenter);
    std::string decoded;
    receiver.setTextCallback([&decoded](char character) { decoded += character; });
    std::vector<float> leadingSilence(511, 0.0F);
    receiver.process(leadingSilence.data(), leadingSilence.size());
    for (std::size_t offset = 0; offset < audio.size(); offset += 777) {
        const auto count = std::min<std::size_t>(777, audio.size() - offset);
        receiver.process(audio.data() + offset, count);
    }
    if (!receiver.synchronized() || decoded.find(expected) == std::string::npos) {
        std::cerr << "sync=" << receiver.synchronized() << " decoded=["
                  << decoded << "] audio samples=" << audio.size() << '\n';
        return false;
    }
    return true;
}
}

int main() {
    if (!testCatalog() || !testToneMapping() || !testLoopback()) {
        std::cerr << "THOR16 modem test failed\n";
        return 1;
    }
    std::cout << "THOR16 modem test passed\n";
    return 0;
}
