#include "rtty/modem_catalog.hpp"
#include "rtty/modems/wspr/decode.hpp"
#include "rtty/modems/wspr/receive.hpp"
#include "rtty/modems/wspr/transmit.hpp"
#include "rtty/modems/wspr/schedule.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <chrono>
#include <condition_variable>
#include <iostream>
#include <mutex>
#include <random>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
// Published WsprSharp example: AJ4VD EL89 3.
// Copyright 2021 Scott W Harden; see third_party/WsprSharp-MIT-LICENSE.
constexpr std::array<int, 162> kTones{{
    1,3,2,0,2,2,2,2,3,0,2,0,3,1,3,2,0,0,1,2,2,3,0,1,1,3,3,0,0,0,2,0,2,
    0,1,0,0,3,0,3,0,2,0,0,0,2,1,2,1,3,2,2,3,3,2,1,2,0,2,3,1,0,1,2,2,0,
    2,1,1,0,1,0,1,0,1,0,1,2,2,1,0,2,1,2,1,3,0,0,0,3,1,2,3,0,1,0,2,2,1,
    0,2,0,2,2,1,2,0,3,2,2,3,1,1,2,3,3,2,0,1,3,2,1,0,2,2,3,1,3,0,0,2,0,
    2,1,0,3,2,0,1,3,0,2,2,0,2,0,2,3,1,2,3,0,1,3,0,2,2,3,3,0,0,0
}};
constexpr int kRate = 12000;
constexpr double kPi = 3.14159265358979323846;

std::vector<float> makeAudio(double frequency, float amplitude, float noiseLevel) {
    std::vector<float> samples(120 * kRate);
    std::mt19937 generator(1234);
    std::normal_distribution<float> noise(0, noiseLevel);
    double phase = 0;
    for (std::size_t i = 0; i < samples.size(); ++i) {
        const auto relative = static_cast<long>(i) - kRate;
        if (relative >= 0 && relative < static_cast<long>(kTones.size() * 8192)) {
            const auto symbol = static_cast<std::size_t>(relative) / 8192;
            const double tone = frequency + kTones[symbol] * kRate / 8192.0;
            phase += 2 * kPi * tone / kRate;
            if (phase > 2 * kPi) phase -= 2 * kPi;
            samples[i] = amplitude * static_cast<float>(std::sin(phase));
        }
        samples[i] += noise(generator);
    }
    return samples;
}

bool detects(double frequency, float amplitude, float noise) {
    const auto decoded = rtty::modems::wspr::decodeSlot(makeAudio(frequency, amplitude, noise));
    for (const auto& result : decoded) {
        if (result.text == "AJ4VD EL89 3 dBm"
                && std::abs(result.frequencyHz - frequency) < 1.0) return true;
    }
    for (const auto& result : decoded)
        std::cerr << "Unexpected decode: " << result.frequencyHz << ' ' << result.text << '\n';
    return false;
}

bool capturesSlot() {
    using namespace std::chrono;
    constexpr int rate = 48000;
    constexpr std::int64_t slot = 720;
    const auto source = makeAudio(1450, 0.5F, 0.0F);
    std::vector<float> audio(source.size() * 4);
    for (std::size_t i = 0; i < audio.size(); ++i) audio[i] = source[i / 4];

    std::mutex mutex;
    std::condition_variable ready;
    std::string text;
    std::vector<rtty::DecodedSpot> spots;
    rtty::modems::wspr::ReceiveModem receiver(rate);
    receiver.setSpotCallback([&](const rtty::DecodedSpot& spot) {
        std::lock_guard<std::mutex> lock(mutex);
        spots.push_back(spot);
    });
    receiver.setTextCallback([&](char c) {
        std::lock_guard<std::mutex> lock(mutex);
        text += c;
        ready.notify_one();
    });
    const auto slotStart = system_clock::time_point(seconds(slot * 120));
    const std::vector<float> partial(4 * rate, 0.0F);
    receiver.processAt(partial.data(), partial.size(), slotStart);
    constexpr std::size_t block = 4093;
    for (std::size_t offset = 0; offset < audio.size();) {
        const auto count = std::min(block, audio.size() - offset);
        const auto elapsed = nanoseconds(static_cast<std::int64_t>(
            (offset + count) * 1000000000LL / rate));
        receiver.processAt(audio.data() + offset, count,
                           slotStart + duration_cast<system_clock::duration>(elapsed));
        offset += count;
    }
    std::unique_lock<std::mutex> lock(mutex);
    const bool received = ready.wait_for(lock, seconds(90), [&] {
        return text.find("AJ4VD EL89 3 dBm") != std::string::npos;
    });
    const bool correct = received && text.find("[00:00:00 UTC WSPR-2]") != std::string::npos
        && text.find("[23:58:00 UTC WSPR-2]") == std::string::npos
        && !spots.empty() && spots[0].callsign == "AJ4VD" && spots[0].locator == "EL89"
        && spots[0].mode == "WSPR" && spots[0].utcSeconds == slot * 120
        && std::abs(spots[0].audioFrequencyHz - 1450.0) < 1;
    lock.unlock();
    return correct;
}

bool resetDiscardsPending() {
    using namespace std::chrono;
    constexpr int rate = 12000;
    constexpr std::int64_t slot = 720;
    const auto audio = makeAudio(1450, 0.5F, 0.0F);
    std::mutex mutex;
    std::condition_variable ready;
    std::string text;
    rtty::modems::wspr::ReceiveModem receiver(rate);
    receiver.setTextCallback([&](char c) {
        std::lock_guard<std::mutex> lock(mutex);
        text += c;
        ready.notify_one();
    });
    const auto start = system_clock::time_point(seconds(slot * 120));
    receiver.processAt(audio.data(), audio.size(), start + seconds(120));
    receiver.reset();
    receiver.processAt(audio.data(), audio.size(), start + seconds(240));
    std::unique_lock<std::mutex> lock(mutex);
    const bool received = ready.wait_for(lock, seconds(90), [&] {
        return text.find("AJ4VD EL89 3 dBm") != std::string::npos;
    });
    const bool correct = received && text.find("[00:02:00 UTC WSPR-2]") != std::string::npos
        && text.find("[00:00:00 UTC WSPR-2]") == std::string::npos;
    lock.unlock();
    return correct;
}

bool receiveOnly() {
    const auto& catalog = rtty::modemCatalog();
    const auto entry = std::find_if(catalog.begin(), catalog.end(),
        [](const rtty::ModemDescriptor& modem) { return modem.name == "WSPR-2 Monitor"; });
    if (entry == catalog.end() || entry->transmitSupported
            || entry->family != rtty::ModemFamily::Wspr) return false;
    const rtty::ModemSettings settings{48000, 0, 1500, 0, false};
    auto receiver = rtty::createReceiveModem(*entry, settings);
    receiver->reset();
    try {
        (void)rtty::createTransmitModem(*entry, settings);
    } catch (const std::invalid_argument&) {
        return true;
    }
    return false;
}

bool encodeVector() {
    std::array<std::uint8_t, rtty::modems::wspr::kSymbolCount> tones{};
    std::string error;
    if (!rtty::modems::wspr::encode("AJ4VD", "EL89", 3, tones, error)
            || !std::equal(tones.begin(), tones.end(), kTones.begin())) {
        std::cerr << "WSPR independent encoding vector failed: " << error << '\n';
        return false;
    }
    return !rtty::modems::wspr::encode("AJ4VD/P", "EL89", 3, tones, error)
        && !rtty::modems::wspr::encode("3D0ABC", "EL89", 3, tones, error)
        && !rtty::modems::wspr::encode("AJ4VD", "EL8", 3, tones, error)
        && !rtty::modems::wspr::encode("AJ4VD", "EL89", 5, tones, error);
}

bool transmitAudio() {
    using namespace rtty::modems::wspr;
    std::array<std::uint8_t, kSymbolCount> tones{};
    std::string error;
    if (!encode("AJ4VD", "EL89", 3, tones, error)) return false;
    TransmitModem modem(48000, 1500, tones);
    std::vector<float> audio(120 * kRate, 0.0F);
    std::array<float, 4093> block{};
    constexpr std::size_t count = 162 * 32768;
    bool finished = false;
    for (std::size_t offset = 0; offset < count;) {
        const auto frames = std::min(block.size(), count - offset);
        finished = modem.render(block.data(), frames);
        if (finished != (offset + frames == count)) return false;
        for (std::size_t i = 0; i < frames; ++i) {
            if ((offset + i) % 4 == 0) audio[kRate + (offset + i) / 4] = block[i];
        }
        offset += frames;
    }
    const auto decoded = decodeSlot(audio);
    const bool found = std::any_of(decoded.begin(), decoded.end(), [](const Decode& result) {
        return result.text == "AJ4VD EL89 3 dBm"
            && std::abs(result.frequencyHz - (1500 - 1.5 * kToneSpacing)) < 1;
    });
    TransmitModem stopped(48000, 1500, tones);
    stopped.requestStop();
    return found && stopped.render(block.data(), block.size())
        && std::all_of(block.begin(), block.end(), [](float value) { return value == 0.0F; });
}

bool scheduledSlots() {
    using namespace std::chrono;
    using namespace rtty::modems::wspr;
    const auto start = system_clock::time_point(seconds(720));
    const auto first = nextSlot(start + seconds(1));
    const auto second = nextTransmitSlot(first);
    return first == start + seconds(120) && second == first + seconds(240)
        && slotAction(first - milliseconds(1), first, false) == SlotAction::Wait
        && slotAction(first, first, false) == SlotAction::Start
        && slotAction(first + milliseconds(501), first, false) == SlotAction::Missed
        && slotAction(first + seconds(117), first, true) == SlotAction::Wait
        && slotAction(first + seconds(118), first, true) == SlotAction::Overdue
        && slotAction(first + seconds(120), second, false) == SlotAction::Wait
        && slotAction(second, second, false) == SlotAction::Start;
}
}

int main() {
    if (!encodeVector() || !transmitAudio() || !scheduledSlots()) {
        std::cerr << "WSPR transmit or scheduling test failed\n";
        return 1;
    }
    if (rtty::modems::wspr::decodedSpot({1500, "<...> FN42AB 10 dBm"}, 1)) {
        std::cerr << "WSPR unresolved callsign must not produce a spot\n";
        return 1;
    }
    if (!detects(1450.0, 1.0F, 0.0F) || !detects(1600.2, 0.14F, 1.0F)) {
        std::cerr << "WSPR independent-vector audio decode failed\n";
        return 1;
    }
    const auto noise = rtty::modems::wspr::decodeSlot(makeAudio(1500.0, 0.0F, 1.0F));
    if (!noise.empty()) {
        std::cerr << "WSPR receiver decoded noise\n";
        return 1;
    }
    auto mixed = makeAudio(1250.2, 0.4F, 0.0F);
    const auto second = makeAudio(1749.5, 0.4F, 0.0F);
    for (std::size_t i = 0; i < mixed.size(); ++i) mixed[i] += second[i];
    const auto multi = rtty::modems::wspr::decodeSlot(mixed);
    const auto foundFrequency = [&](double frequency) {
        return std::any_of(multi.begin(), multi.end(), [&](const auto& result) {
            return result.text == "AJ4VD EL89 3 dBm"
                && std::abs(result.frequencyHz - frequency) < 1;
        });
    };
    if (multi.size() != 2 || !foundFrequency(1250.2) || !foundFrequency(1749.5)
            || !capturesSlot() || !resetDiscardsPending() || !receiveOnly()) {
        std::cerr << "WSPR multi-signal, slot, reset, or receive-only test failed\n";
        return 1;
    }
    std::cout << "WSPR decoder tests passed\n";
    return 0;
}
