#include "rtty/audio_playback.hpp"
#include "rtty/transmit_buffer.hpp"
#include "rtty/transmit_timer.hpp"

#include <chrono>
#include <iostream>
#include <limits>
#include <string>

namespace {

class RecordingModem : public rtty::TransmitModem {
public:
    explicit RecordingModem(std::size_t limit = std::numeric_limits<std::size_t>::max())
        : limit_(limit) {}

    bool enqueueCharacter(char character, std::string& error) override {
        if (queued.size() >= limit_) {
            error = "test queue full";
            return false;
        }
        queued.push_back(character);
        progress_.appendCharacter();
        return true;
    }
    void finishAfterQueue() override {}
    void requestStop() override {}
    bool render(float*, std::size_t) override { return true; }

    std::string queued;

private:
    std::size_t limit_;
};

bool testResumeBuffer() {
    rtty::TransmitBuffer buffer;
    for (char character : std::string("HELLO WORLD")) {
        buffer.append(character);
    }
    RecordingModem first;
    std::string error;
    if (!buffer.queuePending(first, error) || first.queued != "HELLO WORLD") {
        std::cerr << "Initial TX buffer queue failed\n";
        return false;
    }
    buffer.endTransmission(6);
    auto view = buffer.view(6);
    if (view.text != "HELLO WORLD" || !view.written[5] || view.written[6]) {
        std::cerr << "TX buffer lost its send position\n";
        return false;
    }
    RecordingModem second;
    if (!buffer.queuePending(second, error) || second.queued != "WORLD") {
        std::cerr << "TX buffer replayed already written text\n";
        return false;
    }
    buffer.endTransmission(2);
    RecordingModem third;
    if (!buffer.queuePending(third, error) || third.queued != "RLD") {
        std::cerr << "A second stop lost the updated send position\n";
        return false;
    }
    buffer.endTransmission(3);
    buffer.append('!');
    RecordingModem fourth;
    if (!buffer.queuePending(fourth, error) || fourth.queued != "!"
            || buffer.view(0).text != "HELLO WORLD!") {
        std::cerr << "TX buffer did not preserve completed text on restart\n";
        return false;
    }
    buffer.clear();
    return buffer.view(0).text.empty();
}

bool testResumeBackspace() {
    rtty::TransmitBuffer buffer;
    for (char character : std::string("ABC")) {
        buffer.append(character);
    }
    RecordingModem first;
    std::string error;
    if (!buffer.queuePending(first, error)
            || !first.enqueueCharacter('\b', error)) {
        return false;
    }
    buffer.append('\b', first.queuedCharacters());
    if (!first.enqueueCharacter('D', error)) {
        return false;
    }
    buffer.append('D', first.queuedCharacters());
    buffer.compactWritten(3);
    buffer.endTransmission(3);
    if (buffer.view(3).text != "ABD" || !buffer.erasePendingTail()
            || buffer.view(3).text != "AB") {
        std::cerr << "Pending TX edits were not retained\n";
        return false;
    }
    buffer.append('E');
    RecordingModem second;
    if (!buffer.queuePending(second, error) || second.queued != "\bE") {
        std::cerr << "TX restart lost an unsent backspace\n";
        return false;
    }
    buffer.endTransmission(2);
    auto view = buffer.view(2);
    if (view.text != "ABE" || !view.written.back()
            || buffer.erasePendingTail()) {
        std::cerr << "Completed TX edits were not preserved\n";
        return false;
    }
    buffer.append('\b');
    RecordingModem third;
    if (!buffer.queuePending(third, error) || third.queued != "\b"
            || buffer.view(0).text != "AB") {
        std::cerr << "Paused edit of transmitted text was lost\n";
        return false;
    }
    buffer.compactWritten(0);
    return buffer.view(0).text == "AB";
}

bool testResumeNewlineAndQueueError() {
    rtty::TransmitBuffer buffer;
    for (char character : std::string("A\nB")) {
        buffer.append(character);
    }
    RecordingModem failed(2);
    std::string error;
    if (buffer.queuePending(failed, error) || error.empty()) {
        std::cerr << "TX buffer did not report a queue failure\n";
        return false;
    }
    RecordingModem first;
    if (!buffer.queuePending(first, error) || first.queued != "A\r\nB") {
        std::cerr << "TX queue failure lost pending text\n";
        return false;
    }
    buffer.endTransmission(2);
    const auto view = buffer.view(2);
    if (view.text != "A\nB" || !view.written[0] || view.written[1]) {
        std::cerr << "Partial newline was reported as fully sent\n";
        return false;
    }
    RecordingModem second;
    if (!buffer.queuePending(second, error) || second.queued != "\r\nB") {
        std::cerr << "Partial newline was not retried on restart\n";
        return false;
    }
    return true;
}

}  // namespace

bool testTransmitTimer() {
    using namespace std::chrono_literals;
    rtty::TransmitTimer timer;
    const rtty::TransmitTimer::Clock::time_point start{};
    if (timer.update(false, false, start)
            || timer.update(false, true, start)
            || timer.update(true, true, start + 1s) != 0s
            || timer.update(true, true, start + 3500ms) != 2s
            || timer.update(false, true, start + 4s) != 3s
            || timer.update(false, false, start + 5s) != 4s
            || timer.update(false, false, start + 7999ms) != 4s
            || timer.update(false, false, start + 8s)
            || timer.update(true, true, start + 9s) != 0s
            || timer.update(false, false, start + 10s) != 1s
            || timer.update(true, true, start + 11s) != 0s) {
        std::cerr << "TX timer lifecycle failed\n";
        return false;
    }
    return true;
}

bool testSecondsUntil() {
    using namespace std::chrono_literals;
    const rtty::TransmitTimer::Clock::time_point now{};
    if (rtty::secondsUntil(now + 3s, now) != 3s
            || rtty::secondsUntil(now + 3s, now + 1ms) != 3s
            || rtty::secondsUntil(now + 3s, now + 1001ms) != 2s
            || rtty::secondsUntil(now + 3s, now + 2999ms) != 1s
            || rtty::secondsUntil(now + 3s, now + 3s) != 0s
            || rtty::secondsUntil(now + 3s, now + 4s) != 0s) {
        std::cerr << "Beacon countdown rounding or expiry failed\n";
        return false;
    }
    return true;
}

int main() {
    if (!testTransmitTimer() || !testSecondsUntil() || !testResumeBuffer() || !testResumeBackspace()
            || !testResumeNewlineAndQueueError()) {
        return 1;
    }
    rtty::AudioPlayback playback(48000.0);
    if (playback.outputLevel() != 0.35F) {
        std::cerr << "Unexpected default TX output level\n";
        return 1;
    }
    if (!playback.setOutputLevel(1.0F)
            || playback.outputLevel() != 1.0F) {
        std::cerr << "Could not set TX output level to 100%\n";
        return 1;
    }
    if (playback.setOutputLevel(1.01F)
            || playback.outputLevel() != 1.0F) {
        std::cerr << "TX output level exceeded 100%\n";
        return 1;
    }
    std::cout << "TX output-level bounds passed\n";
    return 0;
}
