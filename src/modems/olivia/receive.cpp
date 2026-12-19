#include "rtty/modems/olivia/receive.hpp"
#include "rtty/modems/olivia/contestia.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <utility>

namespace rtty::modems::olivia {
namespace {
constexpr double kPi = 3.14159265358979323846;
constexpr double kAnalysisRate = 8000.0;
}

ReceiveModem::ReceiveModem(double sampleRate, double centerFrequency,
                           Parameters parameters)
    : sampleRate_(sampleRate), parameters_(parameters),
      windowSize_(parameters.baudRate == kOlivia8_250Parameters.baudRate ? 512 : 256),
      hopSize_(windowSize_ / 8), centerFrequency_(centerFrequency),
      activeCenter_(centerFrequency) {
    const double halfBandwidth = 4.0 * parameters_.baudRate;
    if (!validParameters(parameters_) || !std::isfinite(sampleRate)
            || sampleRate < kAnalysisRate || !std::isfinite(centerFrequency)
            || centerFrequency <= halfBandwidth
            || centerFrequency + halfBandwidth >= sampleRate / 2.0) {
        throw std::invalid_argument("Invalid Olivia audio parameters");
    }
    configureFilters();
}

void ReceiveModem::configureFilters() {
    for (std::size_t i = 0; i < windowSize_; ++i) {
        window_[i] = 0.5 - 0.5 * std::cos(2 * kPi * i / (windowSize_ - 1));
        for (std::size_t tone = 0; tone < cosine_.size(); ++tone) {
            const double hz = (static_cast<double>(tone) - 3.5) * parameters_.baudRate;
            const double phase = 2 * kPi * hz * i / kAnalysisRate;
            cosine_[tone][i] = window_[i] * std::cos(phase);
            sine_[tone][i] = window_[i] * std::sin(phase);
        }
    }
}

void ReceiveModem::process(const float* samples, std::size_t count) {
    if (samples == nullptr) {
        return;
    }
    const double requested = centerFrequency_.load();
    if (requested != activeCenter_) {
        activeCenter_ = requested;
        reset();
    }
    for (std::size_t i = 0; i < count; ++i) {
        resampleI_ += samples[i] * std::cos(mixerPhase_);
        resampleQ_ -= samples[i] * std::sin(mixerPhase_);
        mixerPhase_ += 2 * kPi * activeCenter_ / sampleRate_;
        if (mixerPhase_ >= 2 * kPi) {
            mixerPhase_ -= 2 * kPi;
        }
        ++resampleCount_;
        resamplePosition_ += kAnalysisRate;
        if (resamplePosition_ < sampleRate_) {
            continue;
        }
        resamplePosition_ -= sampleRate_;
        samplesI_[samplePosition_] = static_cast<float>(resampleI_ / resampleCount_);
        samplesQ_[samplePosition_] = static_cast<float>(resampleQ_ / resampleCount_);
        resampleI_ = 0.0;
        resampleQ_ = 0.0;
        resampleCount_ = 0;
        samplePosition_ = (samplePosition_ + 1) % windowSize_;
        ++sampleCount_;
        if (sampleCount_ >= windowSize_ && sampleCount_ % hopSize_ == 0) {
            analyzeWindow();
        }
    }
}

void ReceiveModem::reset() {
    samplesI_.fill(0.0F);
    samplesQ_.fill(0.0F);
    candidates_ = {};
    samplePosition_ = 0;
    sampleCount_ = 0;
    resamplePosition_ = 0.0;
    resampleI_ = 0.0;
    resampleQ_ = 0.0;
    resampleCount_ = 0;
    mixerPhase_ = 0.0;
    lockedCandidate_ = -1;
    sinceBlock_ = 0;
    silentWindows_ = 0;
    synchronized_.store(false);
}

void ReceiveModem::setCenterFrequency(double centerFrequency) {
    const double halfBandwidth = 4.0 * parameters_.baudRate;
    if (std::isfinite(centerFrequency) && centerFrequency > halfBandwidth
            && centerFrequency + halfBandwidth < sampleRate_ / 2.0) {
        centerFrequency_.store(centerFrequency);
    }
}

void ReceiveModem::setTextCallback(TextCallback callback) {
    callback_ = std::move(callback);
}

bool ReceiveModem::synchronized() const {
    return synchronized_.load();
}

void ReceiveModem::analyzeWindow() {
    double energy = 0.0;
    for (std::size_t i = 0; i < windowSize_; ++i) {
        energy += static_cast<double>(samplesI_[i]) * samplesI_[i]
            + static_cast<double>(samplesQ_[i]) * samplesQ_[i];
    }
    if (energy < 1.0e-7) {
        if (++silentWindows_ >= 125 * 64 / hopSize_) {
            candidates_ = {};
            lockedCandidate_ = -1;
            synchronized_.store(false);
        }
        return;
    }
    silentWindows_ = 0;
    unsigned int bestTone = 0;
    double bestPower = 0.0;
    for (std::size_t tone = 0; tone < 8; ++tone) {
        double re = 0.0;
        double im = 0.0;
        for (std::size_t i = 0; i < windowSize_; ++i) {
            const std::size_t position = (samplePosition_ + i) % windowSize_;
            const double inPhase = samplesI_[position];
            const double quadrature = samplesQ_[position];
            re += inPhase * cosine_[tone][i] + quadrature * sine_[tone][i];
            im += quadrature * cosine_[tone][i] - inPhase * sine_[tone][i];
        }
        const double power = re * re + im * im;
        if (power > bestPower) {
            bestPower = power;
            bestTone = static_cast<unsigned int>(tone);
        }
    }
    const int phase = static_cast<int>((sampleCount_ / hopSize_) % candidates_.size());
    if (lockedCandidate_ >= 0 && phase != lockedCandidate_) {
        return;
    }
    Candidate& candidate = candidates_[phase];
    candidate.tones[candidate.next] = bestTone;
    const std::size_t blockSymbols = parameters_.contestia
        ? contestia::kBlockSymbols : kBlockSymbols;
    candidate.next = (candidate.next + 1) % blockSymbols;
    candidate.count = std::min(candidate.count + 1, blockSymbols);
    if (candidate.count < blockSymbols) {
        return;
    }
    if (lockedCandidate_ >= 0 && ++sinceBlock_ < blockSymbols) {
        return;
    }
    acceptBlock(candidate);
}

void ReceiveModem::acceptBlock(const Candidate& candidate) {
    if (parameters_.contestia) {
        std::array<unsigned int, contestia::kBlockSymbols> tones{};
        for (std::size_t i = 0; i < tones.size(); ++i) {
            tones[i] = candidate.tones[(candidate.next + i) % tones.size()];
        }
        std::array<unsigned int, 3> strengths{};
        const auto characters = contestia::decodeBlock(tones, strengths);
        if (*std::min_element(strengths.begin(), strengths.end()) < 24) {
            if (lockedCandidate_ >= 0) {
                lockedCandidate_ = -1;
                candidates_ = {};
                synchronized_.store(false);
            }
            return;
        }
        lockedCandidate_ = static_cast<int>((sampleCount_ / hopSize_) % candidates_.size());
        sinceBlock_ = 0;
        synchronized_.store(true);
        for (const auto character : characters) {
            if (character != 0 && callback_) {
                callback_(static_cast<char>(character));
            }
        }
        return;
    }
    std::array<unsigned int, kBlockSymbols> tones{};
    for (std::size_t i = 0; i < tones.size(); ++i) {
        tones[i] = candidate.tones[(candidate.next + i) % tones.size()];
    }
    std::array<unsigned int, 3> strengths{};
    const auto characters = decodeBlock<3>(tones, &strengths);
    if (*std::min_element(strengths.begin(), strengths.end()) < 48) {
        if (lockedCandidate_ >= 0) {
            lockedCandidate_ = -1;
            candidates_ = {};
            synchronized_.store(false);
        }
        return;
    }
    lockedCandidate_ = static_cast<int>((sampleCount_ / hopSize_) % candidates_.size());
    sinceBlock_ = 0;
    synchronized_.store(true);
    for (const auto character : characters) {
        if ((character == '\r' || character == '\n'
                || (character >= 32 && character <= 126)) && callback_) {
            callback_(static_cast<char>(character));
        }
    }
}

}  // namespace rtty::modems::olivia
