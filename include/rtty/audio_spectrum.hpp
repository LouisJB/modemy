#pragma once

#include <array>
#include <complex>
#include <cstddef>
#include <deque>
#include <functional>
#include <mutex>
#include <vector>

namespace rtty {

class AudioSpectrum {
public:
    static constexpr std::size_t kFftSize = 8192;
    static constexpr std::size_t kBinCount = kFftSize / 2 + 1;
    static constexpr std::size_t kHistorySize = 12;
    using Frame = std::array<float, kBinCount>;
    using History = std::vector<Frame>;

    explicit AudioSpectrum(double sampleRate);
    void process(const float* samples, std::size_t count,
                 const std::function<void(const Frame&, std::size_t)>& onAnalysis = {});
    void reset();
    History snapshot() const;

private:
    void calculateFrame(
        const std::function<void(const Frame&, std::size_t)>& onAnalysis,
        std::size_t elapsedSamples, bool saveHistory);

    double sampleRate_;
    std::array<float, kFftSize> samples_{};
    std::array<double, kFftSize> window_{};
    std::array<std::complex<double>, kFftSize> fft_{};
    double windowSum_ = 0.0;
    std::size_t nextSample_ = 0;
    std::size_t samplesSeen_ = 0;
    std::size_t sinceFrame_ = 0;
    std::size_t sinceHistory_ = 0;
    mutable std::mutex mutex_;
    std::deque<Frame> history_;
};

struct SpectrumBandLevels {
    double signalRms = 0.0;
    double referenceRms = 0.0;
    bool referenceAvailable = false;
};

SpectrumBandLevels spectrumBandLevels(const AudioSpectrum::Frame& frame,
                                      double sampleRate, double centerHz,
                                      double halfWidthHz);

std::vector<float> spectrumColumns(const AudioSpectrum::Frame& frame,
                                  double sampleRate, double lowHz,
                                  double highHz, std::size_t columns);

}  // namespace rtty
