#include "rtty/audio_spectrum.hpp"
#include "rtty/squelch.hpp"
#include "rtty/waterfall.hpp"

#include <algorithm>
#include <cmath>
#include <iostream>
#include <random>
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

bool testSquelchBands() {
    std::mt19937 generator(42);
    std::normal_distribution<double> noise(0.0, 0.1);
    std::vector<float> idle(rtty::AudioSpectrum::kFftSize);
    std::vector<float> signal(idle.size());
    std::vector<float> attenuated(idle.size());
    double idlePower = 0.0;
    double signalPower = 0.0;
    for (std::size_t i = 0; i < idle.size(); ++i) {
        const double time = i / kRate;
        const double background = noise(generator)
            + 0.6 * std::sin(2 * kPi * 3000.0 * time);
        const double withSignal = background + 0.04 * std::sin(2 * kPi * 1500.0 * time);
        idle[i] = static_cast<float>(background);
        signal[i] = static_cast<float>(withSignal);
        idlePower += background * background;
        signalPower += withSignal * withSignal;
    }
    const double agcGain = std::sqrt(idlePower / signalPower);
    for (std::size_t i = 0; i < signal.size(); ++i) {
        signal[i] *= static_cast<float>(agcGain);
        attenuated[i] = signal[i] * 0.1F;
    }
    const auto measure = [](const std::vector<float>& samples, double center) {
        rtty::AudioSpectrum spectrum(kRate);
        spectrum.process(samples.data(), samples.size());
        return rtty::spectrumBandLevels(spectrum.snapshot().front(),
                                        kRate, center, 75.0);
    };
    const auto idleBand = measure(idle, 1500.0);
    const auto signalBand = measure(signal, 1500.0);
    const auto quietBand = measure(attenuated, 1500.0);
    const auto retunedBand = measure(signal, 2000.0);
    const auto ratio = [](const rtty::SpectrumBandLevels& levels) {
        return 20.0 * std::log10(levels.signalRms / levels.referenceRms);
    };
    if (!idleBand.referenceAvailable || !signalBand.referenceAvailable
            || std::abs(ratio(idleBand)) > 5.0
            || ratio(signalBand) < 6.0
            || std::abs(ratio(signalBand) - ratio(quietBand)) > 0.1
            || signalBand.signalRms < idleBand.signalRms * 2.0
            || retunedBand.signalRms >= signalBand.signalRms / 2.0) {
        std::cerr << "Squelch band did not separate the signal from noise, gain, or tuning\n";
        return false;
    }
    rtty::AudioSpectrum spectrum(kRate);
    std::vector<float> tone(rtty::AudioSpectrum::kFftSize);
    for (std::size_t i = 0; i < tone.size(); ++i) {
        tone[i] = static_cast<float>(0.25 * std::sin(2 * kPi * 1500.0 * i / kRate));
    }
    spectrum.process(tone.data(), tone.size());
    const auto calibrated = rtty::spectrumBandLevels(
        spectrum.snapshot().front(), kRate, 1500.0, 75.0);
    if (std::abs(calibrated.signalRms - 0.25 / std::sqrt(2.0)) > 0.002) {
        std::cerr << "Squelch band RMS is not calibrated\n";
        return false;
    }
    const auto noReference = rtty::spectrumBandLevels(
        spectrum.snapshot().front(), kRate, kRate / 4.0, kRate / 4.0);
    if (noReference.referenceAvailable) {
        std::cerr << "A full-width band unexpectedly has a noise reference\n";
        return false;
    }
    return true;
}

bool testAnalysisCadence() {
    rtty::AudioSpectrum spectrum(kRate);
    std::vector<float> silence(rtty::AudioSpectrum::kFftSize + 16000, 0.0F);
    std::vector<std::size_t> intervals;
    spectrum.process(silence.data(), silence.size(),
        [&](const rtty::AudioSpectrum::Frame&, std::size_t elapsed) {
            intervals.push_back(elapsed);
        });
    std::size_t total = 0;
    for (const auto interval : intervals) {
        total += interval;
    }
    if (intervals.size() < 15 || intervals.front() != rtty::AudioSpectrum::kFftSize
            || total != silence.size() || spectrum.snapshot().size() != 2) {
        std::cerr << "Fast squelch analysis changed waterfall timing or lost sample time\n";
        return false;
    }
    return true;
}

bool testNoiseGate(double halfWidth, double toneHz) {
    rtty::AudioSpectrum spectrum(kRate);
    rtty::Squelch squelch(true, -40, rtty::SquelchMode::Relative);
    std::mt19937 generator(31415);
    std::normal_distribution<double> noise(0.0, 0.1);
    std::vector<float> samples(static_cast<std::size_t>(kRate * 9.0));
    for (std::size_t i = 0; i < samples.size(); ++i) {
        const double time = i / kRate;
        const double tone = time >= 3.0 && time < 6.0
            ? 0.04 * std::sin(2 * kPi * toneHz * time) : 0.0;
        samples[i] = static_cast<float>(noise(generator) + tone
            + 0.3 * std::sin(2 * kPi * 3000.0 * time));
    }
    double measuredTime = 0.0;
    std::size_t idleFrames = 0;
    std::size_t falseOpenFrames = 0;
    std::size_t signalFrames = 0;
    std::size_t openFrames = 0;
    for (std::size_t offset = 0; offset < samples.size(); offset += 512) {
        const auto count = std::min<std::size_t>(512, samples.size() - offset);
        spectrum.process(samples.data() + offset, count,
            [&](const rtty::AudioSpectrum::Frame& frame, std::size_t elapsed) {
                measuredTime += elapsed / kRate;
                const auto levels = rtty::spectrumBandLevels(frame, kRate, 2210.0, halfWidth);
                squelch.processBand(levels.signalRms, levels.referenceRms,
                                    levels.referenceAvailable, elapsed, kRate);
                if ((measuredTime >= 0.5 && measuredTime < 3.0)
                        || measuredTime >= 6.7) {
                    ++idleFrames;
                    falseOpenFrames += squelch.allowsText();
                } else if (measuredTime >= 3.5 && measuredTime < 6.0) {
                    ++signalFrames;
                    openFrames += squelch.allowsText();
                }
            });
    }
    if (idleFrames == 0 || signalFrames == 0
            || falseOpenFrames * 10 > idleFrames
            || openFrames * 10 < signalFrames * 9) {
        std::cerr << "Noise gate performance failed for half-width " << halfWidth
                  << ": false opens " << falseOpenFrames << '/' << idleFrames
                  << ", signal opens " << openFrames << '/' << signalFrames << '\n';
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
    const auto adjustedFloor = rtty::tui::waterfallCell(-60.0F, -60.0F);
    const auto adjustedPeak = rtty::tui::waterfallCell(-15.0F, -60.0F);
    const auto peakColumns = rtty::tui::waterfallPeakColumns(
        {-80.0F, -40.0F, -75.0F, -78.0F, -79.0F, -20.0F}, -90.0F);
    if (floor.intensity != 0 || floor.glyph != ' '
            || !(floor.intensity < weak.intensity
                 && weak.intensity < medium.intensity
                 && medium.intensity < strong.intensity
                 && strong.intensity < peak.intensity)
            || peak.intensity != rtty::tui::kWaterfallPalette256.size() - 1
            || adjustedFloor.intensity != 0
            || adjustedPeak.intensity != rtty::tui::kWaterfallPalette256.size() - 1
            || peakColumns.size() != 6 || !peakColumns[1]
            || peakColumns[2] || peakColumns[4]
            || peak.glyph != '@' || weak.glyph == floor.glyph
            || medium.glyph == weak.glyph || strong.glyph == medium.glyph) {
        std::cerr << "Waterfall does not map levels to increasing intensity\n";
        return false;
    }
    if (rtty::tui::waterfallShadeGlyph(floor.intensity) != L' '
            || rtty::tui::waterfallShadeGlyph(weak.intensity) != L'\u2591'
            || rtty::tui::waterfallShadeGlyph(medium.intensity) != L'\u2592'
            || rtty::tui::waterfallShadeGlyph(strong.intensity) != L'\u2593'
            || rtty::tui::waterfallShadeGlyph(peak.intensity) != L'\u2588'
            || rtty::tui::waterfallAsciiShade(floor.intensity) != ' '
            || rtty::tui::waterfallAsciiShade(medium.intensity) != 'o'
            || rtty::tui::waterfallAsciiShade(100) != '#') {
        std::cerr << "Waterfall shade levels do not match intensity\n";
        return false;
    }
    return true;
}
}

int main() {
    return testFrequencyAndHistory() && testProjectionEdges()
        && testSquelchBands() && testAnalysisCadence()
        && testNoiseGate(108.0, 2295.0) && testNoiseGate(31.25, 2210.0)
        && testWaterfallLevels() ? 0 : 1;
}
