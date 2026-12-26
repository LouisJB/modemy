#include "rtty/modems/wspr/receive.hpp"

#include "rtty/modems/wspr/decode.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>

namespace rtty::modems::wspr {
namespace {
constexpr double kPi = 3.14159265358979323846;

std::vector<float> downsample(const std::vector<float>& audio, int rate,
                              const std::function<bool()>& cancelled) {
    if (rate == 12000) return audio;
    constexpr int half = 32;
    constexpr double cutoff = 2800.0 / 48000.0;
    std::array<double, half + 1> taps{};
    double sum = 0;
    for (int i = 0; i <= half; ++i) {
        const double sinc = i == 0 ? 2 * cutoff : std::sin(2 * kPi * cutoff * i) / (kPi * i);
        taps[i] = sinc * (0.54 + 0.46 * std::cos(kPi * i / half));
        sum += taps[i] * (i == 0 ? 1 : 2);
    }
    for (auto& tap : taps) tap /= sum;
    std::vector<float> result(audio.size() / 4);
    for (std::size_t i = 0; i < result.size(); ++i) {
        if ((i & 16383) == 0 && cancelled()) return {};
        const std::size_t center = i * 4;
        double value = taps[0] * audio[center];
        for (int j = 1; j <= half; ++j) {
            if (center >= static_cast<std::size_t>(j)) value += taps[j] * audio[center - j];
            if (center + j < audio.size()) value += taps[j] * audio[center + j];
        }
        result[i] = static_cast<float>(value);
    }
    return result;
}

std::string slotOutput(std::int64_t slot, const std::vector<Decode>& decoded) {
    if (decoded.empty()) return {};
    const std::time_t time = static_cast<std::time_t>(slot * 120);
    std::tm utc{};
    gmtime_r(&time, &utc);
    char stamp[32]{};
    std::strftime(stamp, sizeof(stamp), "%H:%M:%S UTC WSPR-2", &utc);
    std::string text = "\n[" + std::string(stamp) + "]";
    for (const auto& result : decoded) {
        char frequency[32]{};
        std::snprintf(frequency, sizeof(frequency), "\n[%.0f Hz] ", result.frequencyHz);
        text += frequency;
        text += result.text;
    }
    return text;
}
}

std::optional<DecodedSpot> decodedSpot(const Decode& decode, std::int64_t slot) {
    std::istringstream input(decode.text);
    std::string call;
    std::string second;
    if (!(input >> call >> second) || call.empty() || call.front() == '<')
        return std::nullopt;
    const std::string locator = second.size() == 4 ? second : "";
    return DecodedSpot{call, locator, "WSPR", decode.frequencyHz, slot * 120};
}

ReceiveModem::ReceiveModem(double sampleRate)
    : sampleRate_(static_cast<int>(std::lround(sampleRate))),
      slotLength_(static_cast<std::int64_t>(sampleRate_) * 120) {
    if ((sampleRate_ != 48000 && sampleRate_ != 12000)
            || std::abs(sampleRate - sampleRate_) > 0.001) {
        throw std::invalid_argument("WSPR requires a 48000 or 12000 Hz audio rate");
    }
    worker_ = std::thread(&ReceiveModem::decodeLoop, this);
}

ReceiveModem::~ReceiveModem() {
    stopping_.store(true);
    ready_.notify_one();
    if (worker_.joinable()) worker_.join();
}

void ReceiveModem::clearCapture() {
    current_.clear();
    havePosition_ = false;
    captureSlot_ = false;
}

void ReceiveModem::reset() {
    ++generation_;
    clearCapture();
    std::lock_guard<std::mutex> lock(mutex_);
    slots_.clear();
    droppedSlots_ = 0;
}

void ReceiveModem::setCenterFrequency(double) {}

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

void ReceiveModem::process(const float* samples, std::size_t count) {
    processAt(samples, count, std::chrono::system_clock::now());
}

void ReceiveModem::processAt(const float* samples, std::size_t count,
                             std::chrono::system_clock::time_point endTime) {
    if (samples == nullptr || count == 0) return;
    const double seconds = std::chrono::duration<double>(endTime.time_since_epoch()).count();
    const auto blockStart = static_cast<std::int64_t>(std::llround(seconds * sampleRate_))
        - static_cast<std::int64_t>(count);
    if (havePosition_ && std::abs(blockStart - nextSample_) > sampleRate_ / 2) {
        reset();
    }
    if (!havePosition_) {
        nextSample_ = blockStart;
        havePosition_ = true;
        slotNumber_ = nextSample_ / slotLength_;
        const auto offset = nextSample_ - slotNumber_ * slotLength_;
        captureSlot_ = offset >= 0 && offset <= 8 * sampleRate_;
        if (captureSlot_) {
            current_.reserve(static_cast<std::size_t>(slotLength_));
            current_.resize(static_cast<std::size_t>(offset), 0.0F);
        }
    }
    while (count > 0) {
        const auto slotEnd = (slotNumber_ + 1) * slotLength_;
        const auto copied = std::min<std::size_t>(
            count, static_cast<std::size_t>(slotEnd - nextSample_));
        if (captureSlot_) current_.insert(current_.end(), samples, samples + copied);
        nextSample_ += static_cast<std::int64_t>(copied);
        samples += copied;
        count -= copied;
        if (nextSample_ == slotEnd) {
            if (captureSlot_) {
                std::lock_guard<std::mutex> lock(mutex_);
                if (slots_.size() == 2) {
                    slots_.pop_front();
                    ++droppedSlots_;
                }
                slots_.push_back({slotNumber_, generation_.load(), std::move(current_)});
                ready_.notify_one();
            }
            ++slotNumber_;
            captureSlot_ = true;
            current_.clear();
            if (count > 0) current_.reserve(static_cast<std::size_t>(slotLength_));
        }
    }
}

void ReceiveModem::decodeLoop() {
    for (;;) {
        Slot slot{};
        unsigned dropped = 0;
        {
            std::unique_lock<std::mutex> lock(mutex_);
            ready_.wait(lock, [this] { return stopping_.load() || !slots_.empty(); });
            if (stopping_.load()) return;
            slot = std::move(slots_.front());
            slots_.pop_front();
            dropped = std::exchange(droppedSlots_, 0);
        }
        const auto cancelled = [this, generation = slot.generation] {
            return stopping_.load() || generation_.load() != generation;
        };
        auto audio = downsample(slot.samples, sampleRate_, cancelled);
        if (cancelled()) continue;
        const auto decoded = decodeSlot(audio, cancelled);
        if (cancelled()) continue;
        std::string output;
        if (dropped) output = "\n[WSPR: skipped " + std::to_string(dropped) + " busy slot(s)]";
        output += slotOutput(slot.number, decoded);
        TextCallback callback;
        std::function<void(const DecodedSpot&)> spotCallback;
        std::function<void(std::int64_t)> slotCallback;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            callback = callback_;
            spotCallback = spotCallback_;
            slotCallback = slotCallback_;
        }
        if (slotCallback) slotCallback(slot.number * 120);
        if (spotCallback) {
            for (const auto& result : decoded) {
                if (cancelled()) break;
                if (auto spot = decodedSpot(result, slot.number)) spotCallback(*spot);
            }
        }
        if (callback) {
            for (const char ch : output) {
                if (cancelled()) break;
                callback(ch);
            }
        }
    }
}

}  // namespace rtty::modems::wspr
