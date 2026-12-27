#include "rtty/modem_catalog.hpp"
#include "rtty/modems/ft8/receive.hpp"

#include <common/monitor.h>
#include <ft8/encode.h>
#include <ft8/message.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <condition_variable>
#include <iostream>
#include <cmath>
#include <mutex>
#include <random>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
bool rejectsUnmeasurableSnr() {
    monitor_t monitor{};
    const monitor_config_t config{200.0F, 3000.0F, 12000, 2, 2, FTX_PROTOCOL_FT8};
    monitor_init(&monitor, &config);
    std::vector<float> silence(static_cast<std::size_t>(monitor.block_size));
    monitor_process(&monitor, silence.data());
    const ftx_candidate_t candidate{0, 0, 128, 0, 0};
    ftx_message_t message{};
    const auto snr = rtty::modems::ft8::estimateSnrDb(monitor, candidate, message);
    monitor_free(&monitor);
    return !snr;
}

bool checksSyntheticSignal(int sampleRate, double expectedSnr, double noiseAmplitude,
                           double frequency = 1000.0, bool requireDecode = true) {
    const int symbolSamples = static_cast<int>(sampleRate * FT8_SYMBOL_PERIOD);
    constexpr double pi = 3.14159265358979323846;
    ftx_message_t encoded{};
    if (ftx_message_encode(&encoded, nullptr, "CQ TA6CQ KN70") != FTX_MESSAGE_RC_OK)
        return false;
    std::array<std::uint8_t, FT8_NN> tones{};
    ft8_encode(encoded.payload, tones.data());

    std::vector<float> audio(static_cast<std::size_t>(sampleRate * 15));
    std::mt19937 generator(1582);
    std::normal_distribution<double> noise(0.0, noiseAmplitude);
    const double amplitude = noiseAmplitude * std::sqrt(
        2.0 * 2500.0 / (sampleRate / 2.0) * std::pow(10.0, expectedSnr / 10.0));
    double phase = 0.0;
    for (std::size_t index = 0; index < audio.size(); ++index) {
        const auto start = static_cast<std::size_t>(sampleRate / 2);
        const auto symbol = index >= start ? (index - start) / symbolSamples : tones.size();
        double signal = 0.0;
        if (symbol < tones.size()) {
            const double tone = frequency + tones[symbol] * 6.25;
            phase += 2.0 * pi * tone / sampleRate;
            if (phase > 2.0 * pi) phase -= 2.0 * pi;
            signal = amplitude * std::sin(phase);
        }
        audio[index] = static_cast<float>(signal + noise(generator));
    }

    monitor_t monitor{};
    const monitor_config_t config{
        200.0F, 3000.0F, sampleRate, 2, 2, FTX_PROTOCOL_FT8
    };
    monitor_init(&monitor, &config);
    const std::size_t frameSize = static_cast<std::size_t>(monitor.block_size);
    for (std::size_t offset = 0; offset + frameSize <= audio.size(); offset += frameSize)
        monitor_process(&monitor, audio.data() + offset);

    bool found = false;
    double detectedFrequency = 0.0;
    std::optional<double> detectedSnr;
    std::array<ftx_candidate_t, 140> candidates{};
    const int count = requireDecode
        ? ftx_find_candidates(&monitor.wf, 140, candidates.data(), 10) : 0;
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
            detectedSnr = rtty::modems::ft8::estimateSnrDb(
                monitor, candidates[index], decoded);
        }
    }
    if (!requireDecode) {
        const ftx_candidate_t knownCandidate{0, 4,
            static_cast<std::int16_t>(std::lround(1000.0 * monitor.symbol_period)
                                      - monitor.min_bin), 0, 0};
        detectedFrequency = rtty::modems::ft8::candidateFrequencyHz(monitor, knownCandidate);
        detectedSnr = rtty::modems::ft8::estimateSnrDb(monitor, knownCandidate, encoded);
        found = true;
    }
    monitor_free(&monitor);
    if (!found || std::abs(detectedFrequency - frequency) > 8.0 || !detectedSnr
            || std::abs(*detectedSnr - expectedSnr) > 3.0) {
        std::cerr << "FT8 estimate at " << sampleRate << " Hz, expected "
                  << expectedSnr << " dB, got ";
        if (detectedSnr) std::cerr << *detectedSnr;
        else std::cerr << "unavailable";
        std::cerr << '\n';
        return false;
    }
    return true;
}

bool checksFt4Slots(int sampleRate) {
    using namespace std::chrono;
    constexpr std::int64_t firstSlot = 240001;
    constexpr double pi = 3.14159265358979323846;
    ftx_message_t message{};
    if (ftx_message_encode(&message, nullptr, "CQ W1ABC FN42") != FTX_MESSAGE_RC_OK)
        return false;
    std::array<std::uint8_t, FT4_NN> tones{};
    ft4_encode(message.payload, tones.data());
    const auto slotSamples = static_cast<std::size_t>(sampleRate * 7.5);
    const auto symbolSamples = static_cast<std::size_t>(sampleRate * 0.048);
    std::vector<float> audio(slotSamples * 2);
    double phase = 0.0;
    for (std::size_t i = 0; i < audio.size(); ++i) {
        const auto relative = i % slotSamples;
        if (relative < static_cast<std::size_t>(sampleRate / 2)) continue;
        const auto symbol = (relative - sampleRate / 2) / symbolSamples;
        if (symbol >= tones.size()) continue;
        phase += 2.0 * pi * (1000.0 + tones[symbol] / 0.048) / sampleRate;
        audio[i] = static_cast<float>(0.5 * std::sin(phase));
    }

    std::mutex mutex;
    std::condition_variable ready;
    std::string text;
    std::vector<rtty::DecodedSpot> spots;
    std::vector<std::int64_t> slots;
    rtty::modems::ft8::ReceiveModem receiver(sampleRate, rtty::modems::ft8::Protocol::Ft4);
    receiver.setTextCallback([&](char c) {
        std::lock_guard<std::mutex> lock(mutex);
        text += c;
        ready.notify_one();
    });
    receiver.setSpotCallback([&](const rtty::DecodedSpot& spot) {
        std::lock_guard<std::mutex> lock(mutex);
        spots.push_back(spot);
    });
    receiver.setSlotCallback([&](std::int64_t start) {
        std::lock_guard<std::mutex> lock(mutex);
        slots.push_back(start);
    });
    const auto start = system_clock::time_point(milliseconds(firstSlot * 7500));
    const std::vector<float> partial(sampleRate, 0.0F);
    receiver.processAt(partial.data(), partial.size(), start);
    constexpr std::size_t block = 4093;
    for (std::size_t offset = 0; offset < audio.size();) {
        const auto count = std::min(block, audio.size() - offset);
        const auto elapsed = nanoseconds(static_cast<std::int64_t>(
            (offset + count) * 1000000000LL / sampleRate));
        receiver.processAt(audio.data() + offset, count,
                           start + duration_cast<system_clock::duration>(elapsed));
        offset += count;
    }
    std::unique_lock<std::mutex> lock(mutex);
    const bool received = ready.wait_for(lock, seconds(20), [&] {
        return text.find("[20:00:15 UTC FT4 (last decodes: 1)]") != std::string::npos
            && spots.size() >= 2 && text.find("CQ W1ABC FN42", text.find("CQ W1ABC FN42") + 1)
                != std::string::npos;
    });
    const bool correct = received && text.find("[20:00:07.5 UTC FT4]") != std::string::npos
        && text.find("[20:00:00 UTC FT4]") == std::string::npos
        && slots.size() == 2 && slots[0] == firstSlot * 7500 / 1000
        && slots[1] == (firstSlot + 1) * 7500 / 1000
        && spots[0].mode == "FT4" && spots[0].callsign == "W1ABC"
        && spots[0].locator == "FN42" && !spots[0].snrDb
        && spots[0].utcSeconds == slots[0]
        && std::abs(spots[0].audioFrequencyHz - 1000.0) < 12.0;
    if (!correct) std::cerr << "FT4 slot capture failed at " << sampleRate << " Hz: " << text << '\n';
    lock.unlock();
    return correct;
}
}

int main() {
    ftx_message_t standard{};
    if (ftx_message_encode(&standard, nullptr, "CQ W1ABC FN42") != FTX_MESSAGE_RC_OK) {
        std::cerr << "Could not encode FT8 reporting fixture\n";
        return 1;
    }
    const auto spot = rtty::modems::ft8::decodedSpot(standard, 1000, 100, -21.2);
    if (!spot || spot->callsign != "W1ABC" || spot->locator != "FN42"
            || spot->mode != "FT8" || spot->audioFrequencyHz != 1000
            || spot->utcSeconds != 1500 || spot->snrDb != -21.2) {
        std::cerr << "FT8 spot did not identify the transmitting station\n";
        return 1;
    }
    if (ftx_message_encode(&standard, nullptr, "W1ABC K1ABC -10") != FTX_MESSAGE_RC_OK) {
        std::cerr << "Could not encode directed FT8 reporting fixture\n";
        return 1;
    }
    const auto directed = rtty::modems::ft8::decodedSpot(standard, 1200, 100);
    if (!directed || directed->callsign != "K1ABC" || !directed->locator.empty()
            || directed->snrDb) {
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
        120000, {"[-21 dB] [1000 Hz] CQ TA6CQ KN70",
                 "[ -8 dB] [1200 Hz] K1ABC W9XYZ -10"});
    const std::string secondBlock = rtty::modems::ft8::formatSlotOutput(
        120001, {"[900 Hz] CQ W1ABC FN42"});
    if (firstBlock != "[20:00:00 UTC FT8]\n[-21 dB] [1000 Hz] CQ TA6CQ KN70"
            "\n[ -8 dB] [1200 Hz] K1ABC W9XYZ -10"
            || firstBlock.find("\n\n") != std::string::npos
            || secondBlock.find("\n\n") != std::string::npos) {
        std::cerr << "FT8 slot output spacing or stamp was incorrect\n";
        return 1;
    }
    rtty::modems::ft8::SlotOutput slotOutput;
    if (slotOutput.format(120000, {"one", "two"})
            != "[20:00:00 UTC FT8]\none\ntwo"
            || slotOutput.format(120001, {})
                != "[20:00:15 UTC FT8 (last decodes: 2)]"
            || slotOutput.format(120002, {"three"})
                != "[20:00:30 UTC FT8 (last decodes: 0)]\nthree"
            || slotOutput.format(120004, {"four"})
                != "[20:01:00 UTC FT8]\nfour") {
        std::cerr << "FT8 previous-slot decode count was incorrect\n";
        return 1;
    }
    slotOutput.reset();
    if (slotOutput.format(120005, {}) != "[20:01:15 UTC FT8]") {
        std::cerr << "FT8 decode count was not cleared on reset\n";
        return 1;
    }
    if (rtty::modems::ft8::formatDecodedLine(1000, -21.2, "CQ W1ABC FN42")
            != "[-21 dB] [1000 Hz] CQ W1ABC FN42"
            || rtty::modems::ft8::formatDecodedLine(1200, 3.4, "TEST")
                != "[ +3 dB] [1200 Hz] TEST"
            || rtty::modems::ft8::formatDecodedLine(1200, -0.1, "TEST")
                != "[ +0 dB] [1200 Hz] TEST"
            || rtty::modems::ft8::formatDecodedLine(900, std::nullopt, "TEST")
                != "[ -- dB] [900 Hz] TEST") {
        std::cerr << "FT8 SNR column formatting was incorrect\n";
        return 1;
    }
    if (!rejectsUnmeasurableSnr()
            || !checksSyntheticSignal(12000, -21.0, 0.05, 1000.0, false)
            || !checksSyntheticSignal(12000, -18.0, 0.05)
            || !checksSyntheticSignal(12000, -10.0, 0.05, 1001.5)
            || !checksSyntheticSignal(48000, -15.0, 0.10)
            || !checksSyntheticSignal(12000, -4.0, 0.02)) {
        return 1;
    }
    if (!checksFt4Slots(12000) || !checksFt4Slots(48000)) return 1;
    const auto& catalog = rtty::modemCatalog();
    const auto ft4 = std::find_if(catalog.begin(), catalog.end(),
        [](const rtty::ModemDescriptor& entry) { return entry.name == "FT4 Monitor"; });
    if (ft4 == catalog.end() || ft4->transmitSupported
            || ft4->family != rtty::ModemFamily::Ft4) {
        std::cerr << "FT4 monitor must be a receive-only modem\n";
        return 1;
    }
    auto ft4Receiver = rtty::createReceiveModem(*ft4, {48000.0, 0, 1500.0, 0, false});
    try {
        (void)rtty::createTransmitModem(*ft4, {48000.0, 0, 1500.0, 0, false});
        std::cerr << "FT4 monitor unexpectedly constructed a transmitter\n";
        return 1;
    } catch (const std::invalid_argument&) {
    }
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
