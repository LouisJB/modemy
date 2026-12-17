#pragma once

#include "rtty/modem.hpp"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <vector>

namespace rtty::modems::rtty {

enum class Tone {
    None,
    Mark,
    Space
};

struct SignalStatus {
    bool detected = false;
    Tone tone = Tone::None;
    double markPower = 0.0;
    double spacePower = 0.0;
    bool tuningValid = false;
    double frequencyOffsetHz = 0.0;
    double afcCorrectionHz = 0.0;
    bool afcTracking = false;
    bool afcLimited = false;
};

class RttyReceiveModem : public ::rtty::ReceiveModem {
public:
    using TextCallback = std::function<void(char)>;
    using SignalCallback = std::function<void(const SignalStatus&)>;

    RttyReceiveModem(double sampleRate, double baudRate, double markFrequency,
                     double shift, bool reversePolarity = false);

    void process(const float* samples, std::size_t count) override;
    void reset() override;
    void setCenterFrequency(double centerFrequency) override;
    void setBaudRate(double baudRate);
    bool setToneFrequencies(double markFrequency, double spaceFrequency);
    void setReversePolarity(bool reverse);
    void setAfcEnabled(bool enabled);
    double baudRate() const;
    double effectiveCenterFrequency() const;
    bool reversePolarity() const;
    void setTextCallback(TextCallback callback) override;
    void setSignalCallback(SignalCallback callback);

private:
    enum class FrameState {
        Idle,
        Start,
        Data,
        Stop
    };

    SignalStatus analyzeWindow(std::size_t offset);
    void resetTuningState();
    void updateCoefficients();
    void consumeTone(Tone tone, double centerSample);
    void decodeCharacter(std::uint8_t code);
    void emitCharacter(char character);

    double sampleRate_;
    double shift_;
    std::size_t windowSize_;
    std::size_t hopSize_;
    std::vector<double> window_;
    mutable std::mutex toneMutex_;
    double markCoefficient_;
    double spaceCoefficient_;
    double markFrequency_;
    double spaceFrequency_;
    double afcCorrectionHz_ = 0.0;
    bool afcEnabled_ = false;
    Tone tuningTone_ = Tone::None;
    unsigned int stableTuningWindows_ = 0;
    double previousTuningOffset_ = 0.0;
    double smoothedTuningOffset_ = 0.0;
    bool haveTuningEstimate_ = false;
    std::uint64_t lastTuningSample_ = 0;
    std::uint64_t lastAfcSample_ = 0;
    std::uint64_t lastMarkSample_ = 0;
    std::uint64_t lastSpaceSample_ = 0;
    double markTuningOffset_ = 0.0;
    double spaceTuningOffset_ = 0.0;
    bool haveMarkEstimate_ = false;
    bool haveSpaceEstimate_ = false;
    bool haveAfcTracking_ = false;

    std::vector<float> samples_;
    std::uint64_t bufferStartSample_ = 0;
    std::uint64_t totalSamples_ = 0;
    std::uint64_t nextAnalysisCenter_ = 0;

    std::atomic<double> baudRate_;
    std::atomic<bool> reversePolarity_;
    FrameState frameState_ = FrameState::Idle;
    Tone previousTone_ = Tone::None;
    double frameStartSample_ = 0.0;
    double nextSymbolCenter_ = 0.0;
    double symbolPeriodSamples_ = 0.0;
    std::uint8_t dataCode_ = 0;
    unsigned int dataBit_ = 0;
    bool figuresMode_ = false;

    TextCallback textCallback_;
    SignalCallback signalCallback_;
};

}  // namespace rtty::modems::rtty
