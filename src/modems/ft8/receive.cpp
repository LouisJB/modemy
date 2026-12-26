#include "rtty/modems/ft8/receive.hpp"

#include <ft8/decode.h>
#include <ft8/encode.h>
#include <ft8/message.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <string>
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

std::string formatSlotOutput(
        std::int64_t slot, const std::vector<std::string>& decodedLines,
        std::optional<std::size_t> previousCount) {
    const std::time_t slotTime = static_cast<std::time_t>(slot * 15);
    std::tm utc{};
    gmtime_r(&slotTime, &utc);
    char stamp[32]{};
    std::strftime(stamp, sizeof(stamp), "%H:%M:%S UTC FT8", &utc);
    std::string block = "[" + std::string(stamp);
    if (previousCount) block += " (last decodes: " + std::to_string(*previousCount) + ")";
    block += "]";
    for (const auto& line : decodedLines) {
        block.push_back('\n');
        block += line;
    }
    return block;
}

std::string SlotOutput::format(
        std::int64_t slot, const std::vector<std::string>& decodedLines) {
    const auto previousCount = previousSlot_ && slot - 1 == *previousSlot_
        ? std::optional<std::size_t>(previousCount_) : std::nullopt;
    previousSlot_ = slot;
    previousCount_ = decodedLines.size();
    return formatSlotOutput(slot, decodedLines, previousCount);
}

void SlotOutput::reset() {
    previousSlot_.reset();
    previousCount_ = 0;
}

double candidateFrequencyHz(const monitor_t& monitor, const ftx_candidate_t& candidate) {
    return (monitor.min_bin + candidate.freq_offset
            + static_cast<double>(candidate.freq_sub) / monitor.wf.freq_osr)
        / monitor.symbol_period;
}

std::optional<double> estimateSnrDb(const monitor_t& monitor,
                                    const ftx_candidate_t& candidate,
                                    const ftx_message_t& message) {
    const auto& wf = monitor.wf;
    if (wf.mag == nullptr || wf.time_osr <= 0 || wf.freq_osr <= 0
            || candidate.time_sub >= wf.time_osr || candidate.freq_sub >= wf.freq_osr
            || candidate.freq_offset < 0 || candidate.freq_offset + 7 >= wf.num_bins) {
        return std::nullopt;
    }

    std::array<std::uint8_t, FT8_NN> tones{};
    ft8_encode(message.payload, tones.data());
    const auto power = [&wf, &candidate](int block, int bin) {
        const auto offset = static_cast<std::size_t>(block) * wf.block_stride
            + (candidate.time_sub * wf.freq_osr + candidate.freq_sub) * wf.num_bins
            + bin;
        return std::pow(10.0, WF_ELEM_MAG(wf.mag[offset]) / 10.0);
    };

    double signalPower = 0.0;
    int symbolCount = 0;
    std::vector<double> noisePowers;
    for (int relativeBin = -15; relativeBin <= 22; ++relativeBin) {
        if (relativeBin > -4 && relativeBin < 11) continue;
        const int bin = candidate.freq_offset + relativeBin;
        if (bin < 0 || bin >= wf.num_bins) continue;
        double sum = 0.0;
        int count = 0;
        for (int symbol = 0; symbol < FT8_NN; ++symbol) {
            const int block = candidate.time_offset + symbol;
            if (block < 0 || block >= wf.num_blocks) continue;
            sum += power(block, bin);
            ++count;
        }
        if (count > 0) noisePowers.push_back(sum / count);
    }
    for (int symbol = 0; symbol < FT8_NN; ++symbol) {
        const int block = candidate.time_offset + symbol;
        if (block < 0 || block >= wf.num_blocks) continue;
        signalPower += power(block, candidate.freq_offset + tones[symbol]);
        ++symbolCount;
    }
    if (symbolCount == 0 || noisePowers.size() < 4) return std::nullopt;
    const auto middle = noisePowers.begin() + noisePowers.size() / 2;
    std::nth_element(noisePowers.begin(), middle, noisePowers.end());
    const double noisePower = *middle;
    const double excessPower = signalPower / symbolCount - noisePower;
    if (noisePower <= 1.0e-12 || excessPower <= 0.0) return std::nullopt;

    // Approximate tone gain for FT8 symbol transitions in the two-symbol Hann window.
    // The factor of two converts its complex FFT bin power to real-signal power.
    constexpr double tonePowerGain = 0.335;
    constexpr double noiseBinHz = 1.5 / (2.0 * FT8_SYMBOL_PERIOD);
    return 10.0 * std::log10(excessPower / noisePower
                              * noiseBinHz / (2.0 * 2500.0 * tonePowerGain));
}

std::string formatDecodedLine(double frequencyHz, std::optional<double> snrDb,
                              const std::string& text) {
    char snrText[24]{};
    if (snrDb) std::snprintf(snrText, sizeof(snrText), "%+3ld", std::lround(*snrDb));
    else std::snprintf(snrText, sizeof(snrText), " --");
    char prefix[64]{};
    std::snprintf(prefix, sizeof(prefix), "[%s dB] [%.0f Hz] ", snrText, frequencyHz);
    return std::string(prefix) + text;
}

std::optional<DecodedSpot> decodedSpot(const ftx_message_t& message,
                                       double frequencyHz, std::int64_t slot,
                                       std::optional<double> snrDb) {
    if (ftx_message_get_type(&message) != FTX_MESSAGE_TYPE_STANDARD) return std::nullopt;
    char recipient[14]{};
    char sender[14]{};
    char extra[7]{};
    ftx_field_t fields[FTX_MAX_MESSAGE_FIELDS]{};
    if (ftx_message_decode_std(&message, nullptr, recipient, sender, extra, fields)
            != FTX_MESSAGE_RC_OK || fields[1] != FTX_FIELD_CALL
            || sender[0] == '<') return std::nullopt;
    std::string locator;
    if (fields[2] == FTX_FIELD_GRID) {
        locator = extra;
        if (locator.compare(0, 2, "R ") == 0) locator.erase(0, 2);
    }
    return DecodedSpot{sender, locator, "FT8", frequencyHz, slot * 15, snrDb};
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
        currentSlot_ = slot;
        haveSlot_ = true;
    } else if (slot != currentSlot_) {
        if (currentSamples_.size() >= static_cast<std::size_t>(sampleRate_ * 8.0)) {
            std::lock_guard<std::mutex> lock(mutex_);
            if (slots_.size() == 2) slots_.pop_front();
            slots_.push_back({currentSlot_, generation_, std::move(currentSamples_)});
            ready_.notify_one();
        }
        currentSamples_.clear();
        currentSamples_.reserve(static_cast<std::size_t>(sampleRate_ * 15.0));
        currentSlot_ = slot;
    }
    const std::size_t maximum = static_cast<std::size_t>(sampleRate_ * 15.0);
    const std::size_t copied = std::min(count, maximum - currentSamples_.size());
    currentSamples_.insert(currentSamples_.end(), samples, samples + copied);
}

void ReceiveModem::reset() {
    currentSamples_.clear();
    haveSlot_ = false;
    std::lock_guard<std::mutex> lock(mutex_);
    ++generation_;
    slots_.clear();
}

void ReceiveModem::setCenterFrequency(double) {
    // FT8 monitoring searches the full 200-3000 Hz audio passband.
}

void ReceiveModem::setTextCallback(TextCallback callback) {
    std::lock_guard<std::mutex> lock(mutex_);
    callback_ = std::move(callback);
}

void ReceiveModem::setSpotCallback(std::function<void(const DecodedSpot&)> callback) {
    std::lock_guard<std::mutex> lock(mutex_);
    spotCallback_ = std::move(callback);
}

void ReceiveModem::setSlotCallback(std::function<void(std::int64_t)> callback) {
    std::lock_guard<std::mutex> lock(mutex_);
    slotCallback_ = std::move(callback);
}

void ReceiveModem::decodeLoop() {
    SlotOutput output;
    std::uint64_t outputGeneration = 0;
    for (;;) {
        SlotSamples samples{};
        {
            std::unique_lock<std::mutex> lock(mutex_);
            ready_.wait(lock, [this] { return stopping_ || !slots_.empty(); });
            if (stopping_) return;
            samples = std::move(slots_.front());
            slots_.pop_front();
        }
        if (samples.generation != outputGeneration) {
            output.reset();
            outputGeneration = samples.generation;
        }
        decodeSlot(samples.slot, samples.generation, samples.samples, output);
    }
}

void ReceiveModem::decodeSlot(
        std::int64_t slot, std::uint64_t generation,
        const std::vector<float>& samples, SlotOutput& output) {
    monitor_reset(&monitor_);
    const std::size_t frameSize = static_cast<std::size_t>(monitor_.block_size);
    for (std::size_t offset = 0; offset + frameSize <= samples.size(); offset += frameSize)
        monitor_process(&monitor_, samples.data() + offset);

    std::array<ftx_candidate_t, kMaximumCandidates> candidates{};
    const int count = ftx_find_candidates(
        &monitor_.wf, kMaximumCandidates, candidates.data(), kMinimumSyncScore);
    std::vector<std::array<std::uint8_t, FTX_PAYLOAD_LENGTH_BYTES>> decodedPayloads;
    std::vector<std::string> decodedLines;
    std::vector<DecodedSpot> spots;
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
        const double frequency = candidateFrequencyHz(monitor_, candidates[index]);
        const auto snr = estimateSnrDb(monitor_, candidates[index], message);
        decodedLines.push_back(formatDecodedLine(frequency, snr, text));
        if (auto spot = decodedSpot(message, frequency, slot, snr))
            spots.push_back(std::move(*spot));
    }
    std::string block;
    TextCallback callback;
    std::function<void(const DecodedSpot&)> spotCallback;
    std::function<void(std::int64_t)> slotCallback;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (stopping_ || generation != generation_) return;
        block = "\n" + output.format(slot, decodedLines);
        callback = callback_;
        spotCallback = spotCallback_;
        slotCallback = slotCallback_;
    }
    if (slotCallback) slotCallback(slot * 15);
    if (spotCallback) for (const auto& spot : spots) spotCallback(spot);
    if (callback) {
        for (const char character : block) callback(character);
    }
}

}  // namespace rtty::modems::ft8
