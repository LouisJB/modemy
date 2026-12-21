#include "rtty/modem_catalog.hpp"
#include "rtty/modems/ft8/receive.hpp"

#include <common/monitor.h>
#include <ft8/encode.h>
#include <ft8/message.h>

#include <algorithm>
#include <array>
#include <iostream>
#include <cmath>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
bool decodesSyntheticMessage() {
    constexpr int sampleRate = 12000;
    constexpr int symbolSamples = static_cast<int>(sampleRate * FT8_SYMBOL_PERIOD);
    constexpr double pi = 3.14159265358979323846;
    ftx_message_t encoded{};
    if (ftx_message_encode(&encoded, nullptr, "CQ TA6CQ KN70") != FTX_MESSAGE_RC_OK)
        return false;
    std::array<std::uint8_t, FT8_NN> tones{};
    ft8_encode(encoded.payload, tones.data());

    std::vector<float> audio(static_cast<std::size_t>(sampleRate * 15));
    double phase = 0.0;
    for (std::size_t index = 0; index < audio.size(); ++index) {
        const auto symbol = std::min<std::size_t>(index / symbolSamples,
                                                  tones.size() - 1);
        const double frequency = 1000.0 + tones[symbol] * 6.25;
        phase += 2.0 * pi * frequency / sampleRate;
        if (phase > 2.0 * pi) phase -= 2.0 * pi;
        audio[index] = static_cast<float>(std::sin(phase));
    }

    monitor_t monitor{};
    const monitor_config_t config{
        200.0F, 3000.0F, sampleRate, 2, 2, FTX_PROTOCOL_FT8
    };
    monitor_init(&monitor, &config);
    const std::size_t frameSize = static_cast<std::size_t>(monitor.block_size);
    for (std::size_t offset = 0; offset + frameSize <= audio.size(); offset += frameSize)
        monitor_process(&monitor, audio.data() + offset);

    std::array<ftx_candidate_t, 140> candidates{};
    const int count = ftx_find_candidates(&monitor.wf, 140, candidates.data(), 10);
    bool found = false;
    double detectedFrequency = 0.0;
    for (int index = 0; index < count && !found; ++index) {
        ftx_message_t decoded{};
        ftx_decode_status_t status{};
        if (!ftx_decode_candidate(&monitor.wf, &candidates[index], 25,
                                  &decoded, &status))
            continue;
        char text[FTX_MAX_MESSAGE_LENGTH]{};
        ftx_message_offsets_t offsets{};
        found = ftx_message_decode(&decoded, nullptr, text, &offsets)
                == FTX_MESSAGE_RC_OK
            && std::string(text) == "CQ TA6CQ KN70";
        if (found) {
            detectedFrequency = rtty::modems::ft8::candidateFrequencyHz(
                monitor, candidates[index]);
        }
    }
    monitor_free(&monitor);
    return found && std::abs(detectedFrequency - 1000.0) <= 8.0;
}
}

int main() {
    ftx_message_t standard{};
    if (ftx_message_encode(&standard, nullptr, "CQ W1ABC FN42") != FTX_MESSAGE_RC_OK) {
        std::cerr << "Could not encode FT8 reporting fixture\n";
        return 1;
    }
    const auto spot = rtty::modems::ft8::decodedSpot(standard, 1000, 100);
    if (!spot || spot->callsign != "W1ABC" || spot->locator != "FN42"
            || spot->mode != "FT8" || spot->audioFrequencyHz != 1000
            || spot->utcSeconds != 1500) {
        std::cerr << "FT8 spot did not identify the transmitting station\n";
        return 1;
    }
    if (ftx_message_encode(&standard, nullptr, "W1ABC K1ABC -10") != FTX_MESSAGE_RC_OK) {
        std::cerr << "Could not encode directed FT8 reporting fixture\n";
        return 1;
    }
    const auto directed = rtty::modems::ft8::decodedSpot(standard, 1200, 100);
    if (!directed || directed->callsign != "K1ABC" || !directed->locator.empty()) {
        std::cerr << "FT8 spot confused the recipient with the sender\n";
        return 1;
    }
    ftx_message_t freeText{};
    if (ftx_message_encode_free(&freeText, "CQ W1ABC") != FTX_MESSAGE_RC_OK
            || rtty::modems::ft8::decodedSpot(freeText, 1000, 100)) {
        std::cerr << "FT8 free text must not produce a spot\n";
        return 1;
    }
    const std::string firstBlock = rtty::modems::ft8::formatSlotOutput(
        120000, {"[1000 Hz] CQ TA6CQ KN70", "[1200 Hz] K1ABC W9XYZ -10"});
    const std::string secondBlock = rtty::modems::ft8::formatSlotOutput(
        120001, {"[900 Hz] CQ W1ABC FN42"});
    if (firstBlock != "[20:00:00 UTC FT8]\n[1000 Hz] CQ TA6CQ KN70"
            "\n[1200 Hz] K1ABC W9XYZ -10"
            || firstBlock.find("\n\n") != std::string::npos
            || secondBlock.find("\n\n") != std::string::npos) {
        std::cerr << "FT8 slot output spacing or stamp was incorrect\n";
        return 1;
    }
    if (!decodesSyntheticMessage()) {
        std::cerr << "FT8 decoder missed a synthetic standard message\n";
        return 1;
    }
    const auto& catalog = rtty::modemCatalog();
    const auto modem = std::find_if(catalog.begin(), catalog.end(),
        [](const rtty::ModemDescriptor& entry) {
            return entry.name == "FT8 Monitor";
        });
    if (modem == catalog.end() || modem->transmitSupported
            || modem->family != rtty::ModemFamily::Ft8) {
        std::cerr << "FT8 monitor must be a receive-only modem\n";
        return 1;
    }

    try {
        auto receiver = rtty::createReceiveModem(
            *modem, {48000.0, 6.25, 1500.0, 0.0, false});
        std::string decoded;
        receiver->setTextCallback([&decoded](char character) {
            decoded.push_back(character);
        });
        std::array<float, 512> silence{};
        receiver->process(silence.data(), silence.size());
        receiver->reset();
        try {
            (void)rtty::createTransmitModem(
                *modem, {48000.0, 6.25, 1500.0, 0.0, false});
            std::cerr << "FT8 monitor unexpectedly constructed a transmitter\n";
            return 1;
        } catch (const std::invalid_argument&) {
        }
    } catch (const std::exception& error) {
        std::cerr << "Could not initialize FT8 monitor: " << error.what() << '\n';
        return 1;
    }

    std::cout << "FT8 receive-only monitor tests passed\n";
    return 0;
}
