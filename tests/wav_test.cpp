#include "rtty/audio_capture.hpp"
#include "rtty/modems/rtty/receive.hpp"
#include "rtty/modems/rtty/transmit.hpp"
#include "rtty/wav.hpp"

#include <sndfile.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <string>
#include <thread>
#include <unistd.h>
#include <vector>

namespace {
constexpr double pi = 3.14159265358979323846;

class CountReceiver final : public rtty::ReceiveModem {
public:
    void process(const float*, std::size_t count) override { samples += count; }
    void reset() override { samples = 0; }
    void setCenterFrequency(double) override {}
    void setTextCallback(TextCallback) override {}
    std::atomic<std::size_t> samples{0};
};

bool createStereo(const std::filesystem::path& path) {
    SF_INFO info{};
    info.samplerate = 44100;
    info.channels = 2;
    info.format = SF_FORMAT_WAV | SF_FORMAT_PCM_16;
    SNDFILE* file = sf_open(path.c_str(), SFM_WRITE, &info);
    if (!file) return false;
    std::vector<float> audio(4410 * 2);
    for (std::size_t i = 0; i < 4410; ++i) {
        const auto tone = static_cast<float>(std::sin(2 * pi * 1000 * i / 44100));
        audio[2 * i] = 0.6F * tone;
        audio[2 * i + 1] = 0.2F * tone;
    }
    const auto written = sf_writef_float(file, audio.data(), 4410);
    return sf_close(file) == 0 && written == 4410;
}

bool readerAndCapture(const std::filesystem::path& path,
                      const std::filesystem::path& recorded) {
    if (!createStereo(path)) return false;
    rtty::WavReader reader(path.string(), 48000);
    std::vector<float> audio(5000);
    const auto count = reader.read(audio.data(), audio.size());
    float eofSample = 0;
    if (!reader.error().empty() || count < 4798 || count > 4801
            || reader.read(&eofSample, 1) != 0) {
        std::cerr << "Unexpected resampled length " << count << ": " << reader.error() << '\n';
        return false;
    }
    double amplitude = 0;
    for (std::size_t i = 300; i < 4500; ++i) amplitude = std::max(amplitude, std::abs(static_cast<double>(audio[i])));
    if (amplitude < 0.38 || amplitude > 0.42) {
        std::cerr << "Unexpected stereo downmix amplitude " << amplitude << '\n';
        return false;
    }

    CountReceiver receiver;
    rtty::Squelch squelch;
    rtty::WavRecorder recorder;
    std::string error;
    if (!recorder.start(recorded.string(), 48000, error)) return false;
    rtty::AudioCapture capture(receiver, 48000, squelch);
    capture.setRecorder(&recorder);
    if (!capture.startWav(path.string(), error)) return false;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (capture.requested() && std::chrono::steady_clock::now() < deadline)
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    capture.stop();
    recorder.stop();
    if (!capture.error().empty() || !recorder.error().empty()
            || receiver.samples < 4798 || receiver.samples > 4801) {
        std::cerr << "Capture failed, samples=" << receiver.samples
                  << " capture=" << capture.error() << " recording=" << recorder.error() << '\n';
        return false;
    }
    SF_INFO info{};
    SNDFILE* saved = sf_open(recorded.c_str(), SFM_READ, &info);
    if (!saved) return false;
    sf_close(saved);
    return info.channels == 1 && info.samplerate == 48000
        && info.frames == static_cast<sf_count_t>(receiver.samples.load());
}

bool recorderAndTransmit(const std::filesystem::path& path) {
    rtty::WavRecorder recorder;
    std::string error;
    if (!recorder.start(path.string(), 48000, error)) return false;
    std::vector<float> samples(2048, 0.25F);
    samples[0] = 2.0F;
    samples[1] = -2.0F;
    recorder.write(samples.data(), samples.size());
    recorder.stop();
    if (!recorder.error().empty() || recorder.start(path.string(), 48000, error)
            || error.empty()) return false;
    SF_INFO info{};
    SNDFILE* file = sf_open(path.c_str(), SFM_READ, &info);
    if (file == nullptr) return false;
    float clipped[2]{};
    const auto read = sf_readf_float(file, clipped, 2);
    sf_close(file);
    if (read != 2 || clipped[0] < 0.99F || clipped[1] > -0.99F) return false;
    rtty::WavTransmitModem modem(path.string(), 48000);
    std::vector<float> output(512);
    std::size_t blocks = 0;
    bool finished = false;
    while (!finished && blocks < 10) {
        finished = modem.render(output.data(), output.size());
        ++blocks;
    }
    const bool success = finished && blocks >= 4 && blocks <= 5 && modem.error().empty()
        && !modem.enqueueCharacter('A', error) && !error.empty();
    if (!success) std::cerr << "TX WAV playback blocks=" << blocks << " error=" << modem.error() << '\n';
    return success;
}

bool decodesRtty(const std::filesystem::path& path) {
    rtty::modems::rtty::RttyTransmitModem transmitter(48000, 45.45, 2210, 170);
    std::string error;
    if (!transmitter.enqueueCharacter('C', error)
            || !transmitter.enqueueCharacter('Q', error)) return false;
    std::vector<float> audio(72000);
    transmitter.render(audio.data(), audio.size());
    SF_INFO info{};
    info.samplerate = 48000;
    info.channels = 1;
    info.format = SF_FORMAT_WAV | SF_FORMAT_PCM_16;
    SNDFILE* file = sf_open(path.c_str(), SFM_WRITE, &info);
    if (file == nullptr) return false;
    const auto written = sf_writef_float(file, audio.data(), audio.size());
    if (sf_close(file) != 0 || written != static_cast<sf_count_t>(audio.size())) return false;
    std::string text;
    rtty::modems::rtty::RttyReceiveModem receiver(48000, 45.45, 2125, 170, false);
    receiver.setTextCallback([&text](char c) { text += c; });
    rtty::Squelch squelch;
    rtty::AudioCapture capture(receiver, 48000, squelch);
    if (!capture.startWav(path.string(), error)) return false;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (capture.requested() && std::chrono::steady_clock::now() < deadline)
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    capture.stop();
    if (text.find("CQ") == std::string::npos) {
        std::cerr << "WAV RTTY decode returned: " << text << '\n';
        return false;
    }
    return capture.error().empty();
}
}

int main() {
    auto directory = (std::filesystem::temp_directory_path() / "modemy-wav-test-XXXXXX").string();
    if (mkdtemp(directory.data()) == nullptr) return 1;
    const auto source = std::filesystem::path(directory) / "stereo.wav";
    const auto recorded = std::filesystem::path(directory) / "rx.wav";
    const auto tx = std::filesystem::path(directory) / "tx.wav";
    const auto rtty = std::filesystem::path(directory) / "rtty.wav";
    const bool success = readerAndCapture(source, recorded) && recorderAndTransmit(tx)
        && decodesRtty(rtty);
    std::filesystem::remove(source);
    std::filesystem::remove(recorded);
    std::filesystem::remove(tx);
    std::filesystem::remove(rtty);
    std::filesystem::remove(directory);
    if (!success) {
        std::cerr << "WAV recording, resampling, receive, or transmit test failed\n";
        return 1;
    }
    return 0;
}
