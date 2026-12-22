#pragma once

#include "rtty/modem.hpp"
#include "rtty/modems/psk/robust.hpp"
#include "rtty/modems/psk/wire.hpp"

#include <cstddef>
#include <cstdint>
#include <deque>
#include <mutex>
#include <string>
#include <string_view>

namespace rtty::modems::psk {

class TransmitModem : public ::rtty::TransmitModem {
public:
    TransmitModem(double sampleRate, double centerFrequency,
                  double baudRate = kBaudRate, bool robust = false);

    bool enqueueCharacter(char character, std::string& error) override;
    void finishAfterQueue() override;
    void requestStop() override;
    bool render(float* samples, std::size_t count) override;

private:
    void encodeCode(std::string_view code);
    void encodeRobustBit(unsigned int bit);
    void encodeRobustCode(std::string_view code);
    void encodeRobustIdle();
    std::size_t samplesForSymbol();
    bool startNextSymbol();

    double sampleRate_;
    double baudRate_;
    double centerFrequency_;
    bool robust_;
    std::uint8_t encoderState_ = 0;
    RobustDelay<unsigned int> interleaver_;
    double phase_ = 0.0;
    double previousLevel_ = 1.0;
    double symbolStartLevel_ = 1.0;
    double symbolTargetLevel_ = 1.0;
    std::uint64_t totalSymbols_ = 0;
    std::deque<unsigned char> bits_;
    mutable std::mutex mutex_;
    bool finishRequested_ = false;
    bool stopRequested_ = false;
    bool finished_ = false;
    unsigned int tailBitsRemaining_ = 0;
    std::size_t symbolSamplesRemaining_ = 0;
    std::size_t symbolSamplesTotal_ = 0;
    std::size_t symbolSamplePosition_ = 0;
};

}  // namespace rtty::modems::psk
