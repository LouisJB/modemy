#include "rtty/audio_playback.hpp"

#include <iostream>

int main() {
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
