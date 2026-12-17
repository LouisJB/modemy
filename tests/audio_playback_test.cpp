#include "rtty/audio_playback.hpp"
#include "rtty/transmit_timer.hpp"

#include <chrono>
#include <iostream>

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

int main() {
    if (!testTransmitTimer()) {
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
