#pragma once

#include "rtty/modem.hpp"
#include "rtty/modems/scamp/wire.hpp"

#include <array>
#include <atomic>
#include <complex>
#include <deque>
#include <mutex>
#include <utility>
#include <vector>

namespace rtty::modems::scamp {

class TransmitModem final : public ::rtty::TransmitModem {
public:
    TransmitModem(double sampleRate, double centerFrequency);
    bool enqueueCharacter(char character, std::string& error) override;
    void finishAfterQueue() override;
    void requestStop() override;
    bool render(float* samples, std::size_t count) override;
    std::uint64_t queuedCharacters() const override { return queued_.load(); }
    std::uint64_t renderedCharacters() const override { return completed_.load(); }

private:
    bool nextFrame();
    double sampleRate_;
    double centerFrequency_;
    double phase_ = 0.0;
    std::mutex mutex_;
    std::deque<unsigned char> characters_;
    std::atomic<std::uint64_t> queued_{0};
    std::atomic<std::uint64_t> completed_{0};
    std::uint32_t frame_ = 0;
    std::uint16_t lastCode_ = 0xffff;
    unsigned int startup_ = 0;
    unsigned int frameBit_ = 30;
    unsigned int frameCharacters_ = 0;
    std::size_t symbolRemaining_ = 0;
    std::uint64_t symbols_ = 0;
    bool finish_ = false;
    bool stop_ = false;
    bool endSent_ = false;
    bool finished_ = false;
    bool previousQueuedCarriageReturn_ = false;
};

class ReceiveModem final : public ::rtty::ReceiveModem {
public:
    ReceiveModem(double sampleRate, double centerFrequency);
    void process(const float* samples, std::size_t count) override;
    void reset() override;
    void setCenterFrequency(double centerFrequency) override;
    void setTextCallback(TextCallback callback) override { callback_ = std::move(callback); }
    bool synchronized() const { return synchronized_.load(); }

private:
    void consume(bool bit);
    void decodeFrame(std::uint32_t frame);
    double sampleRate_;
    double centerFrequency_;
    double activeCenterFrequency_;
    double phases_[2]{};
    std::vector<std::array<std::complex<double>, 2>> history_;
    std::array<std::complex<double>, 2> sums_{};
    std::array<std::uint32_t, 8> candidates_{};
    std::size_t position_ = 0;
    std::uint64_t samples_ = 0;
    std::uint64_t ticks_ = 0;
    std::uint64_t lowSignalTicks_ = 0;
    unsigned int phase_ = 0;
    unsigned int frameBits_ = 0;
    std::uint32_t frame_ = 0;
    std::uint16_t lastCode_ = 0xffff;
    std::atomic<bool> synchronized_{false};
    bool inverted_ = false;
    bool skipFirstSample_ = false;
    bool haveTickBit_ = false;
    bool lastTickBit_ = false;
    int timingError_ = 0;
    std::mutex tuningMutex_;
    bool retuned_ = false;
    TextCallback callback_;
};

}  // namespace rtty::modems::scamp
