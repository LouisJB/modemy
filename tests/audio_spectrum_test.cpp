#include "rtty/audio_spectrum.hpp"
#include "rtty/waterfall.hpp"

#include <algorithm>
#include <cmath>
#include <iostream>
#include <vector>

namespace {
constexpr double kRate = 48000.0;
constexpr double kPi = 3.14159265358979323846;

bool testFrequencyAndHistory() {
    rtty::AudioSpectrum spectrum(kRate);
    std::vector<float> samples(8192 + 16000);
    for (std::size_t i = 0; i < samples.size(); ++i) {
        samples[i] = static_cast<float>(
            0.5 * std::sin(2 * kPi * 1500.0 * i / kRate)
            + 0.1 * std::sin(2 * kPi * 2109.375 * i / kRate));
    }
    spectrum.process(samples.data(), 8191);
    if (!spectrum.snapshot().empty()) {
        std::cerr << "Spectrum produced a frame before its FFT window was full\n";
        return false;
    }
    spectrum.process(samples.data() + 8191, 1);
    auto history = spectrum.snapshot();
    if (history.size() != 1) {
        std::cerr << "Spectrum did not produce its first frame\n";
        return false;
    }
    const auto& frame = history.front();
    const auto peak = std::max_element(frame.begin(), frame.end());
    if (peak - frame.begin() != 256 || std::abs(*peak - (-6.02F)) > 0.1F
            || std::abs(frame[360] - (-20.0F)) > 0.1F
            || frame[100] > -70.0F) {
        std::cerr << "Spectrum tone frequencies or calibrated amplitudes are wrong\n";
        return false;
    }
    const auto overview = rtty::spectrumColumns(frame, kRate, 0, 3000, 60);
    const auto zoom = rtty::spectrumColumns(frame, kRate, 1250, 1750, 50);
    if (std::max_element(overview.begin(), overview.end()) - overview.begin() != 29
            || std::max_element(zoom.begin(), zoom.end()) - zoom.begin() != 24) {
        std::cerr << "Spectrum frequency projection misplaced the tone\n";
        return false;
    }
    spectrum.process(samples.data() + 8192, 16000);
    if (spectrum.snapshot().size() != 2) {
        std::cerr << "Spectrum history did not advance\n";
        return false;
    }
    spectrum.reset();
    if (!spectrum.snapshot().empty()) {
        std::cerr << "Spectrum history survived reset\n";
        return false;
    }
    std::vector<float> silence(8192, 0.0F);
    spectrum.process(silence.data(), silence.size());
    const auto silentHistory = spectrum.snapshot();
    if (silentHistory.size() != 1
            || *std::max_element(silentHistory[0].begin(), silentHistory[0].end()) > -99.0F) {
        std::cerr << "Spectrum reported a signal in silence\n";
        return false;
    }
    return true;
}

bool testProjectionEdges() {
    rtty::AudioSpectrum::Frame frame{};
    frame.fill(-100.0F);
    frame[0] = -3.0F;
    frame.back() = -6.0F;
    const auto full = rtty::spectrumColumns(frame, kRate, 0, kRate / 2, 80);
    if (full.front() != -3.0F || full.back() != -6.0F
            || !rtty::spectrumColumns(frame, kRate, 0, 3000, 0).empty()) {
        std::cerr << "Spectrum projection mishandled its edges\n";
        return false;
    }
    return true;
}

bool testWaterfallLevels() {
    const auto floor = rtty::tui::waterfallCell(-100.0F);
    const auto weak = rtty::tui::waterfallCell(-75.0F);
    const auto medium = rtty::tui::waterfallCell(-50.0F);
    const auto strong = rtty::tui::waterfallCell(-25.0F);
    const auto peak = rtty::tui::waterfallCell(0.0F);
    if (floor.intensity != 0 || floor.glyph != ' '
            || !(floor.intensity < weak.intensity
                 && weak.intensity < medium.intensity
                 && medium.intensity < strong.intensity
                 && strong.intensity < peak.intensity)
            || peak.intensity != rtty::tui::kWaterfallPalette256.size() - 1
            || peak.glyph != '@' || weak.glyph == floor.glyph
            || medium.glyph == weak.glyph || strong.glyph == medium.glyph) {
        std::cerr << "Waterfall does not map levels to increasing intensity\n";
        return false;
    }
    return true;
}
}

int main() {
    return testFrequencyAndHistory() && testProjectionEdges()
        && testWaterfallLevels() ? 0 : 1;
}
