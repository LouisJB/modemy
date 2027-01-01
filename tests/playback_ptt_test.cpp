#include "rtty/audio_playback.hpp"
#include "rtty/wav.hpp"

#include <portaudio.h>
#include <sndfile.h>

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <filesystem>
#include <iostream>
#include <mutex>
#include <string>
#include <thread>
#include <unistd.h>
#include <vector>

namespace {
using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;

struct Event {
    std::string name;
    Clock::time_point time;
};

std::mutex eventMutex;
std::condition_variable eventCondition;
std::vector<Event> events;
bool failOpen = false;
bool failStart = false;
bool failWrite = false;
int underflowWriteNumber = 0;
int writeCount = 0;
bool failStop = false;
bool failClose = false;
bool waitForCancelInStart = false;
int startDelayMs = 0;
double deviceLowLatency = 0.0;
double outputLatency = 0.0;
double reportedLatency = 0.1;
std::vector<std::size_t> renderFrames;
std::vector<unsigned long> writeFrames;

void record(const char* name) {
    {
        std::lock_guard<std::mutex> lock(eventMutex);
        events.push_back({name, Clock::now()});
    }
    eventCondition.notify_all();
}

void resetEvents() {
    std::lock_guard<std::mutex> lock(eventMutex);
    events.clear();
    failOpen = false;
    failStart = false;
    failWrite = false;
    underflowWriteNumber = 0;
    writeCount = 0;
    failStop = false;
    failClose = false;
    waitForCancelInStart = false;
    startDelayMs = 0;
    deviceLowLatency = 0.0;
    outputLatency = 0.0;
    reportedLatency = 0.1;
    renderFrames.clear();
    writeFrames.clear();
}

std::vector<std::string> eventNames() {
    std::lock_guard<std::mutex> lock(eventMutex);
    std::vector<std::string> names;
    for (const auto& event : events) {
        names.push_back(event.name);
    }
    return names;
}

bool waitFor(const char* name) {
    std::unique_lock<std::mutex> lock(eventMutex);
    return eventCondition.wait_for(lock, 3s, [&] {
        return std::any_of(events.begin(), events.end(), [&](const Event& event) {
            return event.name == name;
        });
    });
}

bool waitDone(rtty::AudioPlayback& playback) {
    const auto deadline = Clock::now() + 3s;
    while (playback.requested() && Clock::now() < deadline) {
        std::this_thread::sleep_for(1ms);
    }
    return !playback.requested();
}

class FakePtt : public rtty::Ptt {
public:
    bool failKey = false;
    bool failRelease = false;
    bool waitForCancel = false;

    bool key(std::string& error) override {
        record("key");
        if (waitForCancel && !waitFor("cancel")) {
            error = "test cancellation was not requested";
            return false;
        }
        if (failKey) {
            error = "key failed";
            return false;
        }
        return true;
    }
    bool unkey(std::string& error) override {
        record("unkey");
        if (failRelease) {
            error = "release failed; radio may still be keyed";
            return false;
        }
        return true;
    }
};

class FakeModem : public rtty::TransmitModem {
public:
    bool recordCancel = false;
    bool waitForCancelInRender = false;
    int rendersRemaining = 1;
    bool enqueueCharacter(char, std::string&) override { return true; }
    void finishAfterQueue() override {}
    void requestStop() override {
        if (recordCancel) {
            record("cancel");
        }
    }
    bool render(float* samples, std::size_t count) override {
        record("render");
        renderFrames.push_back(count);
        if (waitForCancelInRender) {
            waitFor("cancel");
        }
        std::fill(samples, samples + count, 0.0F);
        progress_.completeDeferredCharacters(1);
        return --rendersRemaining == 0;
    }
};

bool checkEvents(const std::vector<std::string>& expected, const char* name) {
    if (eventNames() != expected) {
        std::cerr << name << ": incorrect audio/PTT event order\n";
        return false;
    }
    return true;
}

bool testNormal() {
    resetEvents();
    FakePtt ptt;
    FakeModem modem;
    rtty::AudioPlayback playback(48000);
    playback.start(0, modem, &ptt);
    if (!waitDone(playback)) {
        std::cerr << "Normal PTT playback did not finish\n";
        return false;
    }
    playback.stop();
    if (!playback.error().empty() || playback.pttKeyed()
            || playback.writtenCharacters() != 1
            || outputLatency < 0.1
            || renderFrames != std::vector<std::size_t>{4096}
            || writeFrames != std::vector<unsigned long>{4096}
            || !checkEvents({"open", "key", "render", "start", "write",
                             "stop", "close", "unkey"}, "Normal PTT")) {
        return false;
    }
    std::lock_guard<std::mutex> lock(eventMutex);
    if (events[3].time - events[1].time < 200ms) {
        std::cerr << "PTT key-up delay was less than 200 ms\n";
        return false;
    }
    return true;
}

bool testWithoutPtt() {
    resetEvents();
    FakeModem modem;
    rtty::AudioPlayback playback(48000);
    playback.start(0, modem);
    return waitDone(playback) && playback.error().empty()
        && checkEvents({"open", "render", "start", "write", "stop", "close"},
                       "Audio without PTT");
}

bool testScheduledStart() {
    resetEvents();
    FakePtt ptt;
    FakeModem modem;
    rtty::AudioPlayback playback(48000);
    const auto target = std::chrono::system_clock::now() + 700ms;
    const auto expected = Clock::now() + 600ms;
    playback.start(0, modem, &ptt, target);
    if (!waitDone(playback) || !playback.error().empty()
            || !checkEvents({"open", "key", "render", "start", "write",
                             "stop", "close", "unkey"}, "Scheduled PTT")) return false;
    {
        std::lock_guard<std::mutex> lock(eventMutex);
        if (events[3].time < expected - 30ms || events[3].time > expected + 100ms)
            return false;
    }
    resetEvents();
    FakeModem late;
    playback.start(0, late, &ptt, std::chrono::system_clock::now() - 1s);
    const bool success = waitDone(playback) && !playback.error().empty() && !playback.pttKeyed()
        && checkEvents({"open", "key", "render", "close", "unkey"},
                       "Late scheduled PTT");
    playback.stop();
    return success;
}

bool testScheduledCancel() {
    resetEvents();
    FakePtt ptt;
    FakeModem modem;
    rtty::AudioPlayback playback(48000);
    playback.start(0, modem, &ptt, std::chrono::system_clock::now() + 2s);
    if (!waitFor("render")) return false;
    playback.stop();
    return !playback.pttKeyed() && playback.error().empty()
        && checkEvents({"open", "key", "render", "close", "unkey"},
                       "Cancelled scheduled PTT");
}

bool testScheduledSlowStart() {
    resetEvents();
    startDelayMs = 200;
    FakePtt ptt;
    FakeModem modem;
    rtty::AudioPlayback playback(48000);
    playback.start(0, modem, &ptt, std::chrono::system_clock::now() + 700ms);
    const bool success = waitDone(playback)
        && playback.error().find("audio stream started late") != std::string::npos
        && !playback.pttKeyed()
        && checkEvents({"open", "key", "render", "start", "stop", "close", "unkey"},
                       "Slow scheduled start");
    playback.stop();
    return success;
}

bool testDeviceLatency() {
    resetEvents();
    deviceLowLatency = 0.25;
    FakeModem modem;
    rtty::AudioPlayback playback(48000);
    playback.start(0, modem);
    if (!waitDone(playback)) return false;
    playback.stop();
    if (outputLatency != deviceLowLatency || !playback.error().empty()) {
        std::cerr << "Device's higher output latency was not preserved\n";
        return false;
    }
    return true;
}

bool testOutputUnderflow(int writeNumber) {
    resetEvents();
    underflowWriteNumber = writeNumber;
    FakePtt ptt;
    FakeModem modem;
    FakeModem retry;
    modem.rendersRemaining = 3;
    rtty::AudioPlayback playback(48000);
    playback.start(0, modem, &ptt);
    if (!waitDone(playback) || !playback.underflowed() || !playback.error().empty()
            || playback.pttKeyed()
            || renderFrames != std::vector<std::size_t>({4096, 512, 512})
            || writeFrames != std::vector<unsigned long>({4096, 512, 512})
            || !checkEvents({"open", "key", "render", "start", "write",
                             "render", "write", "render", "write", "stop",
                             "close", "unkey"},
                            "Output underflow")) {
        std::cerr << "Output underflow did not continue with a warning\n";
        return false;
    }
    playback.stop();
    if (!playback.underflowed()) {
        std::cerr << "Output underflow warning did not persist after stopping\n";
        return false;
    }
    resetEvents();
    playback.start(0, retry);
    if (!waitDone(playback) || playback.underflowed() || !playback.error().empty()) {
        std::cerr << "Output underflow warning was not reset on restart\n";
        return false;
    }
    return true;
}

bool testFailureAfterUnderflow() {
    resetEvents();
    underflowWriteNumber = 1;
    failWrite = true;
    FakePtt ptt;
    FakeModem modem;
    modem.rendersRemaining = 2;
    rtty::AudioPlayback playback(48000);
    playback.start(0, modem, &ptt);
    if (!waitDone(playback) || !playback.underflowed() || playback.pttKeyed()
            || playback.error().find("Audio playback failed") == std::string::npos
            || !checkEvents({"open", "key", "render", "start", "write",
                             "render", "write", "stop", "close", "unkey"},
                            "Failure after underflow")) {
        std::cerr << "Fatal error after underflow did not stop playback\n";
        return false;
    }
    return true;
}

bool testFailurePaths() {
    {
        resetEvents();
        failOpen = true;
        FakePtt ptt;
        FakeModem modem;
        rtty::AudioPlayback playback(48000);
        playback.start(0, modem, &ptt);
        if (!waitDone(playback) || playback.error().empty()
                || !checkEvents({"open"}, "Audio open failure")) {
            return false;
        }
    }
    {
        resetEvents();
        FakePtt ptt;
        ptt.failKey = true;
        FakeModem modem;
        rtty::AudioPlayback playback(48000);
        playback.start(0, modem, &ptt);
        if (!waitDone(playback) || playback.error().find("key failed") == std::string::npos
                || !checkEvents({"open", "key", "close", "unkey"},
                                "PTT key failure")) {
            return false;
        }
    }
    {
        resetEvents();
        FakePtt ptt;
        ptt.failKey = true;
        ptt.failRelease = true;
        FakeModem modem;
        rtty::AudioPlayback playback(48000);
        playback.start(0, modem, &ptt);
        if (!waitDone(playback) || !playback.pttFault()
                || playback.error().find("key failed") == std::string::npos
                || playback.error().find("release failed") == std::string::npos
                || !checkEvents({"open", "key", "close", "unkey"},
                                "PTT key and release failure")) {
            return false;
        }
    }
    {
        resetEvents();
        failStart = true;
        FakePtt ptt;
        FakeModem modem;
        rtty::AudioPlayback playback(48000);
        playback.start(0, modem, &ptt);
        if (!waitDone(playback)
                || playback.writtenCharacters() != 0
                || playback.error().find("Could not start audio") == std::string::npos
                || !checkEvents({"open", "key", "render", "start", "close", "unkey"},
                                "Audio start failure")) {
            return false;
        }
    }
    {
        resetEvents();
        failWrite = true;
        failStop = true;
        failClose = true;
        FakePtt ptt;
        FakeModem modem;
        rtty::AudioPlayback playback(48000);
        playback.start(0, modem, &ptt);
        if (!waitDone(playback)
                || playback.error().find("Audio playback failed") == std::string::npos
                || playback.error().find("Could not stop audio") == std::string::npos
                || playback.error().find("Could not close audio") == std::string::npos
                || !checkEvents({"open", "key", "render", "start", "write",
                                 "stop", "abort", "close", "unkey"},
                                "Audio failure")) {
            return false;
        }
    }
    return true;
}

bool testCancelAndReleaseFailure() {
    {
        resetEvents();
        FakePtt ptt;
        ptt.waitForCancel = true;
        FakeModem modem;
        modem.recordCancel = true;
        rtty::AudioPlayback playback(48000);
        playback.start(0, modem, &ptt);
        if (!waitFor("key")) {
            std::cerr << "PTT was never keyed\n";
            return false;
        }
        playback.stop();
        if (!playback.error().empty() || playback.pttKeyed()
                || !checkEvents({"open", "key", "cancel", "close", "unkey"},
                                "Stop during key-up")) {
            return false;
        }
    }
    {
        resetEvents();
        FakePtt ptt;
        FakeModem modem;
        modem.recordCancel = true;
        modem.waitForCancelInRender = true;
        rtty::AudioPlayback playback(48000);
        playback.start(0, modem, &ptt);
        if (!waitFor("render")) return false;
        playback.stop();
        if (!playback.error().empty() || playback.pttKeyed()
                || playback.writtenCharacters() != 0
                || !checkEvents({"open", "key", "render", "cancel", "close", "unkey"},
                                "Stop during initial render")) {
            return false;
        }
    }
    {
        resetEvents();
        waitForCancelInStart = true;
        FakePtt ptt;
        FakeModem modem;
        modem.recordCancel = true;
        rtty::AudioPlayback playback(48000);
        playback.start(0, modem, &ptt);
        if (!waitFor("start")) return false;
        playback.stop();
        if (!playback.error().empty() || playback.pttKeyed()
                || playback.writtenCharacters() != 0
                || !checkEvents({"open", "key", "render", "start", "cancel",
                                 "stop", "close", "unkey"}, "Stop during audio startup")) {
            return false;
        }
    }
    {
        resetEvents();
        FakePtt ptt;
        ptt.failRelease = true;
        FakeModem modem;
        rtty::AudioPlayback playback(48000);
        playback.start(0, modem, &ptt);
        if (!waitDone(playback) || !playback.pttFault() || !playback.pttKeyed()
                || playback.error().find("release failed") == std::string::npos) {
            std::cerr << "PTT release failure was not reported\n";
            return false;
        }
        playback.stop();
        const auto before = eventNames();
        playback.start(0, modem, &ptt);
        if (playback.requested() || eventNames() != before || playback.error().empty()) {
            std::cerr << "Transmission restarted after a PTT release failure\n";
            return false;
        }
    }
    return true;
}

bool testWavPttAndRecording() {
    auto directory = (std::filesystem::temp_directory_path() / "modemy-ptt-wav-XXXXXX").string();
    if (mkdtemp(directory.data()) == nullptr) return false;
    const auto source = std::filesystem::path(directory) / "source.wav";
    const auto output = std::filesystem::path(directory) / "recorded.wav";
    bool success = false;
    {
        rtty::WavRecorder createSource;
        std::string error;
        if (createSource.start(source.string(), 48000, error)) {
            std::vector<float> signal(4600, 0.25F);
            createSource.write(signal.data(), signal.size());
            createSource.stop();
            rtty::WavRecorder recorder;
            if (createSource.error().empty() && recorder.start(output.string(), 48000, error)) {
                resetEvents();
                FakePtt ptt;
                rtty::WavTransmitModem modem(source.string(), 48000);
                rtty::AudioPlayback playback(48000);
                playback.setRecorder(&recorder);
                playback.start(0, modem, &ptt);
                const bool finished = waitDone(playback);
                playback.stop();
                recorder.stop();
                SF_INFO info{};
                SNDFILE* file = sf_open(output.c_str(), SFM_READ, &info);
                if (file != nullptr) sf_close(file);
                success = finished && playback.error().empty() && modem.error().empty()
                    && !playback.pttKeyed() && recorder.error().empty()
                    && file != nullptr && info.frames == 4608
                    && checkEvents({"open", "key", "start", "write", "write",
                                    "stop", "close", "unkey"}, "WAV PTT");
            }
        }
    }
    std::filesystem::remove(source);
    std::filesystem::remove(output);
    std::filesystem::remove(directory);
    return success;
}
}

extern "C" {
const PaDeviceInfo* Pa_GetDeviceInfo(PaDeviceIndex) {
    static PaDeviceInfo info{};
    info.maxOutputChannels = 1;
    info.defaultLowOutputLatency = deviceLowLatency;
    return &info;
}
PaError Pa_OpenStream(PaStream** stream, const PaStreamParameters*,
                      const PaStreamParameters* output, double, unsigned long,
                      PaStreamFlags, PaStreamCallback*, void*) {
    record("open");
    outputLatency = output->suggestedLatency;
    static int dummy;
    *stream = &dummy;
    return failOpen ? paInternalError : paNoError;
}
PaError Pa_StartStream(PaStream*) {
    record("start");
    if (startDelayMs != 0) std::this_thread::sleep_for(std::chrono::milliseconds(startDelayMs));
    if (waitForCancelInStart && !waitFor("cancel")) return paInternalError;
    return failStart ? paInternalError : paNoError;
}
const PaStreamInfo* Pa_GetStreamInfo(PaStream*) {
    static PaStreamInfo info{};
    info.outputLatency = reportedLatency;
    return &info;
}
PaError Pa_WriteStream(PaStream*, const void*, unsigned long frames) {
    record("write");
    writeFrames.push_back(frames);
    if (++writeCount == underflowWriteNumber) {
        return paOutputUnderflowed;
    }
    return failWrite ? paInternalError : paNoError;
}
PaError Pa_StopStream(PaStream*) {
    record("stop");
    return failStop ? paInternalError : paNoError;
}
PaError Pa_AbortStream(PaStream*) {
    record("abort");
    return paNoError;
}
PaError Pa_CloseStream(PaStream*) {
    record("close");
    return failClose ? paInternalError : paNoError;
}
const char* Pa_GetErrorText(PaError) {
    return "test error";
}
}

int main() {
    return testWithoutPtt() && testNormal() && testScheduledStart() && testScheduledCancel()
        && testScheduledSlowStart()
        && testDeviceLatency() && testOutputUnderflow(1)
        && testOutputUnderflow(2) && testFailureAfterUnderflow()
        && testFailurePaths() && testCancelAndReleaseFailure() && testWavPttAndRecording()
        ? 0 : 1;
}
