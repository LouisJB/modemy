#include "rtty/modems/ft8/receive.hpp"

#include <ft8/decode.h>
#include <ft8/message.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <utility>

namespace rtty::modems::ft8 {
namespace {
constexpr int kTimeOversampling = 2;
constexpr int kFrequencyOversampling = 2;
constexpr int kMaximumCandidates = 140;
constexpr int kMinimumSyncScore = 10;
constexpr int kLdpcIterations = 25;

std::int64_t currentSlot() {
    const auto now = std::chrono::system_clock::now().time_since_epoch();
    return std::chrono::duration_cast<std::chrono::seconds>(now).count() / 15;
}
}

ReceiveModem::ReceiveModem(double sampleRate) : sampleRate_(sampleRate) {
    const monitor_config_t config{
        200.0F,
        static_cast<float>(std::min(3000.0, sampleRate_ / 2.0 - 100.0)),
        static_cast<int>(std::lround(sampleRate_)),
        kTimeOversampling,
        kFrequencyOversampling,
        FTX_PROTOCOL_FT8
    };
    monitor_init(&monitor_, &config);
    currentSamples_.reserve(static_cast<std::size_t>(sampleRate_ * 15.0));
    worker_ = std::thread(&ReceiveModem::decodeLoop, this);
}

ReceiveModem::~ReceiveModem() {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        stopping_ = true;
    }
    ready_.notify_one();
    if (worker_.joinable()) worker_.join();
    monitor_free(&monitor_);
}

void ReceiveModem::process(const float* samples, std::size_t count) {
    if (samples == nullptr || count == 0) return;
    const auto slot = currentSlot();
    if (!haveSlot_) {
        currentSlot_ = static_cast<int>(slot);
        haveSlot_ = true;
    } else if (slot != currentSlot_) {
        if (currentSamples_.size() >= static_cast<std::size_t>(sampleRate_ * 8.0)) {
            std::lock_guard<std::mutex> lock(mutex_);
            if (slots_.size() == 2) slots_.pop_front();
            slots_.push_back(std::move(currentSamples_));
            ready_.notify_one();
        }
        currentSamples_.clear();
        currentSamples_.reserve(static_cast<std::size_t>(sampleRate_ * 15.0));
        currentSlot_ = static_cast<int>(slot);
    }
    const std::size_t maximum = static_cast<std::size_t>(sampleRate_ * 15.0);
    const std::size_t copied = std::min(count, maximum - currentSamples_.size());
    currentSamples_.insert(currentSamples_.end(), samples, samples + copied);
}

void ReceiveModem::reset() {
    currentSamples_.clear();
    haveSlot_ = false;
    std::lock_guard<std::mutex> lock(mutex_);
    slots_.clear();
}

void ReceiveModem::setCenterFrequency(double) {
    // FT8 monitoring searches the full 200-3000 Hz audio passband.
}

void ReceiveModem::setTextCallback(TextCallback callback) {
    std::lock_guard<std::mutex> lock(mutex_);
    callback_ = std::move(callback);
}

void ReceiveModem::decodeLoop() {
    for (;;) {
        std::vector<float> samples;
        {
            std::unique_lock<std::mutex> lock(mutex_);
            ready_.wait(lock, [this] { return stopping_ || !slots_.empty(); });
            if (stopping_) return;
            samples = std::move(slots_.front());
            slots_.pop_front();
        }
        decodeSlot(samples);
    }
}

void ReceiveModem::decodeSlot(const std::vector<float>& samples) {
    monitor_reset(&monitor_);
    const std::size_t frameSize = static_cast<std::size_t>(monitor_.block_size);
    for (std::size_t offset = 0; offset + frameSize <= samples.size(); offset += frameSize)
        monitor_process(&monitor_, samples.data() + offset);

    std::array<ftx_candidate_t, kMaximumCandidates> candidates{};
    const int count = ftx_find_candidates(
        &monitor_.wf, kMaximumCandidates, candidates.data(), kMinimumSyncScore);
    std::vector<std::array<std::uint8_t, FTX_PAYLOAD_LENGTH_BYTES>> decodedPayloads;
    for (int index = 0; index < count; ++index) {
        ftx_message_t message{};
        ftx_decode_status_t status{};
        if (!ftx_decode_candidate(&monitor_.wf, &candidates[index],
                                  kLdpcIterations, &message, &status))
            continue;
        std::array<std::uint8_t, FTX_PAYLOAD_LENGTH_BYTES> payload{};
        std::copy(std::begin(message.payload), std::end(message.payload), payload.begin());
        if (std::find(decodedPayloads.begin(), decodedPayloads.end(), payload)
                != decodedPayloads.end())
            continue;
        decodedPayloads.push_back(payload);

        char text[FTX_MAX_MESSAGE_LENGTH]{};
        ftx_message_offsets_t offsets{};
        if (ftx_message_decode(&message, nullptr, text, &offsets) != FTX_MESSAGE_RC_OK)
            continue;
        const double frequency =
            (200.0 + candidates[index].freq_offset
             + static_cast<double>(candidates[index].freq_sub) / kFrequencyOversampling)
            / FT8_SYMBOL_PERIOD;
        char line[FTX_MAX_MESSAGE_LENGTH + 64]{};
        std::snprintf(line, sizeof(line), "\n[FT8 @ %.0f Hz] %s\n", frequency, text);
        TextCallback callback;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            callback = callback_;
        }
        if (callback) {
            for (const char* character = line; *character != '\0'; ++character)
                callback(*character);
        }
    }
}

}  // namespace rtty::modems::ft8
