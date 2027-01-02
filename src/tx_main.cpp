#include "rtty/audio_playback.hpp"
#include "rtty/adif_log.hpp"
#include "rtty/modem_catalog.hpp"
#include "rtty/modems/cw/transmit.hpp"
#include "rtty/modems/wspr/schedule.hpp"
#include "rtty/modems/wspr/transmit.hpp"
#include "rtty/rsid.hpp"
#include "rtty/modem_menu.hpp"
#include "rtty/path_prompt.hpp"
#include "rtty/qso_template.hpp"
#include "rtty/rx_tuning.hpp"
#include "rtty/settings.hpp"
#include "rtty/flrig.hpp"
#include "rtty/meter.hpp"
#include "rtty/transmit_buffer.hpp"
#include "rtty/transmit_timer.hpp"
#include "rtty/wav.hpp"
#include "rtty/version.hpp"

#include <curses.h>
#include <portaudio.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <csignal>
#include <ctime>
#include <exception>
#include <iomanip>
#include <iostream>
#include <memory>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

namespace {

constexpr double kSampleRate = 48000.0;

class PortAudioSession {
public:
    ~PortAudioSession() { Pa_Terminate(); }
};

class CursesSession {
public:
    ~CursesSession() { endwin(); }
};
constexpr int kCtrlR = 18;
constexpr int kCtrlT = 20;
constexpr int kCtrlG = 7;
constexpr int kCtrlN = 14;
constexpr int kCtrlL = 12;
constexpr int kCtrlE = 5;
constexpr int kCtrlK = 11;
constexpr int kCtrlU = 21;
constexpr int kCtrlP = 16;
constexpr int kCtrlB = 2;
constexpr int kCtrlA = 1;
constexpr int kCtrlD = 4;
constexpr int kCtrlX = 24;
constexpr short kPairTitle = 1;
constexpr short kPairInfo = 2;
constexpr short kPairActive = 3;
constexpr short kPairWarning = 4;
constexpr short kPairError = 5;
constexpr short kPairControls = 6;
constexpr std::size_t kMaximumTextLength = 8192;
constexpr std::size_t kMaximumContactCallsignLength = 32;

class TuneToneModem final : public rtty::TransmitModem {
public:
    TuneToneModem(double sampleRate, double frequency)
        : sampleRate_(sampleRate), frequency_(frequency) {}

    bool enqueueCharacter(char, std::string& error) override {
        error = "Text cannot be queued during tune mode";
        return false;
    }

    void finishAfterQueue() override {
        requestStop();
    }

    void requestStop() override {
        stopRequested_.store(true);
    }

    bool render(float* samples, std::size_t count) override {
        constexpr double amplitude = 0.5;
        constexpr double fadeStep = amplitude / 480.0;
        const bool stopping = stopRequested_.load();
        const double frequency = frequency_.load();
        const double phaseStep = 2.0 * 3.14159265358979323846
            * frequency / sampleRate_;
        for (std::size_t i = 0; i < count; ++i) {
            gain_ = stopping ? std::max(0.0, gain_ - fadeStep)
                             : std::min(amplitude, gain_ + fadeStep);
            samples[i] = static_cast<float>(gain_ * std::sin(phase_));
            phase_ += phaseStep;
            if (phase_ >= 2.0 * 3.14159265358979323846) {
                phase_ -= 2.0 * 3.14159265358979323846;
            }
        }
        return stopping && gain_ == 0.0;
    }

    void setFrequency(double frequency) {
        frequency_.store(frequency);
    }

private:
    double sampleRate_;
    std::atomic<double> frequency_;
    std::atomic<bool> stopRequested_{false};
    double phase_ = 0.0;
    double gain_ = 0.0;
};

struct Options {
    double baudRate = 45.45;
    double centerFrequency = 2210.0;
    double shift = 170.0;
    double outputLevelPercent = 35.0;
    double totMinutes = 4.0;
    double cwWordsPerMinute = 20.0;
    int beaconSeconds = 300;
    int wsprDbm = -1;
    std::string wsprCall;
    std::string wsprGrid;
    bool reversePolarity = false;
    bool listDevices = false;
    bool help = false;
    bool deviceSpecified = false;
    int deviceIndex = -1;
    std::string wavPath;
    std::string recordPath;
    bool sendImmediately = false;
    bool testAudio = false;
    bool audioTestOptionsSpecified = false;
    int audioTestCycles = 20;
    int audioTestInterval = 0;
};

struct OutputDevice {
    int index;
    std::string name;
};

bool initializeColors() {
    if (!has_colors() || start_color() == ERR) {
        return false;
    }
    const short background = use_default_colors() == OK ? -1 : COLOR_BLACK;
    return init_pair(kPairTitle, COLOR_CYAN, background) == OK
        && init_pair(kPairInfo, COLOR_YELLOW, background) == OK
        && init_pair(kPairActive, COLOR_GREEN, background) == OK
        && init_pair(kPairWarning, COLOR_YELLOW, background) == OK
        && init_pair(kPairError, COLOR_RED, background) == OK
        && init_pair(kPairControls, COLOR_YELLOW, background) == OK;
}

void printUsage(const char* executable) {
    std::cout
        << "Usage: " << executable << " [options]\n"
        << "  --list-devices       List available audio output devices\n"
        << "  --device INDEX       Select a PortAudio output device\n"
        << "  --test-audio         Test silent CW audio without PTT\n"
        << "  --test-audio-cycles N    Audio test repetitions (default 20; 1-1000)\n"
        << "  --test-audio-interval SEC  Pause between tests (default 0; 0-3600)\n"
        << "  --baud RATE          Baud rate (default 45.45)\n"
        << "  --center HZ          Audio center (default 2210)\n"
        << "  --shift HZ           Tone separation (default 170)\n"
        << "  --output-level PCT   Output level from 0 to 100 (default 35)\n"
        << "  --tot-minutes MIN    TX time limit (default 4; 0 disables)\n"
        << "  --cw-wpm WPM         CW speed from 5 to 60 WPM (default 20)\n"
        << "  --beacon-seconds SEC Beacon interval after TX (default 300; 1-86400)\n"
        << "  --wspr-call CALL     WSPR standard callsign (default configured callsign)\n"
        << "  --wspr-grid GRID     WSPR four-character grid (default configured grid)\n"
        << "  --wspr-dbm DBM       WSPR advertised power (required for WSPR TX)\n"
        << "  --play-wav PATH      Load WAV for transmission (F2 starts)\n"
        << "  --send-immediately   Start the loaded WAV immediately\n"
        << "  --record-wav PATH    Record TX audio to a new WAV file\n"
        << "  --reverse            Start with reversed polarity\n"
        << "  --normal             Start with normal polarity\n"
        << "  --help               Show this help\n";
}

bool parseOptions(int argc, char** argv, Options& options, rtty::AppSettings& settings) {
    try {
        for (int i = 1; i < argc; ++i) {
            const std::string argument = argv[i];
            if (argument == "--help" || argument == "-h") {
                printUsage(argv[0]);
                options.help = true;
                return true;
            }
            if (argument == "--list-devices") {
                options.listDevices = true;
            } else if (argument == "--test-audio") {
                options.testAudio = true;
            } else if ((argument == "--test-audio-cycles"
                        || argument == "--test-audio-interval") && i + 1 < argc) {
                const std::string value = argv[++i];
                std::size_t parsed = 0;
                const int number = std::stoi(value, &parsed);
                if (parsed != value.size()) {
                    std::cerr << "Invalid audio test value: " << value << '\n';
                    return false;
                }
                options.audioTestOptionsSpecified = true;
                if (argument == "--test-audio-cycles") options.audioTestCycles = number;
                else options.audioTestInterval = number;
            } else if (argument == "--reverse") {
                options.reversePolarity = true;
                settings.overrides.insert("reverse_polarity");
            } else if (argument == "--normal") {
                options.reversePolarity = false;
                settings.overrides.insert("reverse_polarity");
            } else if (argument == "--device" && i + 1 < argc) {
                options.deviceIndex = std::stoi(argv[++i]);
                options.deviceSpecified = true;
            } else if (argument == "--baud" && i + 1 < argc) {
                options.baudRate = std::stod(argv[++i]);
                settings.overrides.insert("baud_rate");
            } else if (argument == "--center" && i + 1 < argc) {
                options.centerFrequency = std::stod(argv[++i]);
                settings.overrides.insert("center_frequency");
            } else if (argument == "--shift" && i + 1 < argc) {
                options.shift = std::stod(argv[++i]);
                settings.overrides.insert("shift");
            } else if (argument == "--output-level" && i + 1 < argc) {
                options.outputLevelPercent = std::stod(argv[++i]);
            } else if (argument == "--tot-minutes" && i + 1 < argc) {
                options.totMinutes = std::stod(argv[++i]);
            } else if (argument == "--cw-wpm" && i + 1 < argc) {
                const std::string value = argv[++i];
                std::size_t parsed = 0;
                options.cwWordsPerMinute = std::stod(value, &parsed);
                if (parsed != value.size()) {
                    std::cerr << "Invalid CW speed: " << value << '\n';
                    return false;
                }
            } else if (argument == "--beacon-seconds" && i + 1 < argc) {
                const std::string value = argv[++i];
                std::size_t parsed = 0;
                options.beaconSeconds = std::stoi(value, &parsed);
                if (parsed != value.size()) {
                    std::cerr << "Invalid beacon interval: " << value << '\n';
                    return false;
                }
            } else if (argument == "--wspr-call" && i + 1 < argc) {
                options.wsprCall = argv[++i];
            } else if (argument == "--wspr-grid" && i + 1 < argc) {
                options.wsprGrid = argv[++i];
            } else if (argument == "--wspr-dbm" && i + 1 < argc) {
                const std::string value = argv[++i];
                std::size_t parsed = 0;
                options.wsprDbm = std::stoi(value, &parsed);
                if (parsed != value.size() || options.wsprDbm < 0 || options.wsprDbm > 60
                        || (options.wsprDbm % 10 != 0 && options.wsprDbm % 10 != 3
                            && options.wsprDbm % 10 != 7)) {
                    std::cerr << "WSPR dBm must be 0-60 ending in 0, 3 or 7\n";
                    return false;
                }
            } else if (argument == "--play-wav" && i + 1 < argc) {
                options.wavPath = argv[++i];
            } else if (argument == "--record-wav" && i + 1 < argc) {
                options.recordPath = argv[++i];
            } else if (argument == "--send-immediately") {
                options.sendImmediately = true;
            } else {
                std::cerr << "Unknown or incomplete option: " << argument << '\n';
                printUsage(argv[0]);
                return false;
            }
        }
    } catch (const std::exception& error) {
        std::cerr << "Invalid option value: " << error.what() << '\n';
        return false;
    }

    if ((!options.testAudio && options.audioTestOptionsSpecified)
            || (options.testAudio && (options.listDevices || options.sendImmediately
                                      || !options.wavPath.empty() || !options.recordPath.empty()))) {
        std::cerr << "Audio test options require --test-audio; "
                     "--test-audio cannot be combined with WAV or --list-devices.\n";
        return false;
    }
    if (options.audioTestCycles < 1 || options.audioTestCycles > 1000
            || options.audioTestInterval < 0 || options.audioTestInterval > 3600) {
        std::cerr << "Audio test cycles must be 1-1000 and interval 0-3600 seconds.\n";
        return false;
    }
    if (options.sendImmediately && options.wavPath.empty()) {
        std::cerr << "--send-immediately requires --play-wav.\n";
        return false;
    }
    if (options.beaconSeconds < 1 || options.beaconSeconds > 86400) {
        std::cerr << "Beacon interval must be between 1 and 86400 seconds.\n";
        return false;
    }
    if (!std::isfinite(options.cwWordsPerMinute)
            || options.cwWordsPerMinute < 5.0 || options.cwWordsPerMinute > 60.0) {
        std::cerr << "CW speed must be between 5 and 60 WPM.\n";
        return false;
    }
    if (!std::isfinite(options.baudRate)
            || !std::isfinite(options.centerFrequency)
            || !std::isfinite(options.shift)
            || !std::isfinite(options.outputLevelPercent)
            || !std::isfinite(options.totMinutes)
            || options.baudRate < 1.0 || options.baudRate > 1000.0
            || options.outputLevelPercent < 0.0
            || options.outputLevelPercent > 100.0
            || options.totMinutes < 0.0 || options.totMinutes > 1440.0
            || options.shift <= 0.0 || options.centerFrequency <= 0.0
            || options.centerFrequency >= kSampleRate / 2.0) {
        std::cerr << "Baud must be between 1 and 1000, output level between "
                     "0 and 100, TX time limit must be between 0 and 1440 minutes, "
                     "shift must be positive, and the center must be between 0 Hz and "
                     "the 24 kHz Nyquist limit.\n";
        return false;
    }
    return true;
}

std::vector<OutputDevice> outputDevices() {
    std::vector<OutputDevice> devices;
    const PaDeviceIndex count = Pa_GetDeviceCount();
    if (count < 0) {
        return devices;
    }
    for (PaDeviceIndex index = 0; index < count; ++index) {
        const PaDeviceInfo* info = Pa_GetDeviceInfo(index);
        if (info != nullptr && info->maxOutputChannels > 0) {
            devices.push_back({static_cast<int>(index), info->name});
        }
    }
    return devices;
}

void printDevices(const std::vector<OutputDevice>& devices) {
    for (const auto& device : devices) {
        const PaDeviceInfo* info =
            Pa_GetDeviceInfo(static_cast<PaDeviceIndex>(device.index));
        const PaHostApiInfo* host =
            info == nullptr ? nullptr : Pa_GetHostApiInfo(info->hostApi);
        std::cout << device.index << ": " << device.name;
        if (host != nullptr) {
            std::cout << " (" << host->name << ')';
        }
        std::cout << '\n';
    }
}

std::string deviceLabel(int index) {
    const PaDeviceInfo* info = Pa_GetDeviceInfo(static_cast<PaDeviceIndex>(index));
    if (info == nullptr) {
        return "Unavailable";
    }
    const PaHostApiInfo* host = Pa_GetHostApiInfo(info->hostApi);
    std::string label = info->name;
    if (host != nullptr) {
        label += " (" + std::string(host->name) + ")";
    }
    return label;
}

int testAudio(int device, int cycles, int interval) {
    using Clock = std::chrono::steady_clock;
    std::cout << "Silent audio test: " << device << ": " << deviceLabel(device)
              << "\nPortAudio: " << Pa_GetVersionText()
              << "\n48000 Hz, mono; output level 0%; PTT disabled\n"
              << "Cycles: " << cycles << "; interval: " << interval << " seconds\n"
              << std::flush;
    int underruns = 0;
    rtty::AudioPlayback playback(kSampleRate);
    if (!playback.setOutputLevel(0.0F)) {
        std::cerr << "Could not mute audio test output\n";
        return 1;
    }
    for (int cycle = 1; cycle <= cycles; ++cycle) {
        rtty::modems::cw::TransmitModem modem(kSampleRate, 1000.0, 60.0);
        std::string error;
        for (char character : std::string_view("EEEE")) {
            if (!modem.enqueueCharacter(character, error)) {
                std::cerr << "Could not prepare audio test: " << error << '\n';
                return 1;
            }
        }
        modem.finishAfterQueue();
        const auto started = Clock::now();
        playback.start(device, modem);
        std::optional<std::chrono::milliseconds> firstUnderrun;
        while (playback.requested()) {
            if (playback.underflowed() && !firstUnderrun) {
                firstUnderrun = std::chrono::duration_cast<std::chrono::milliseconds>(
                    Clock::now() - started);
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        playback.stop();
        if (playback.underflowed() && !firstUnderrun) {
            firstUnderrun = std::chrono::duration_cast<std::chrono::milliseconds>(
                Clock::now() - started);
        }
        std::cout << "Cycle " << cycle << '/' << cycles << ": ";
        if (!playback.error().empty()) {
            std::cout << "ERROR: " << playback.error() << '\n';
            return 1;
        }
        if (firstUnderrun) {
            ++underruns;
            std::cout << "underrun observed after approximately " << firstUnderrun->count()
                      << " ms\n";
        } else {
            std::cout << "no underrun reported\n";
        }
        std::cout << std::flush;
        if (cycle < cycles && interval > 0) {
            std::this_thread::sleep_for(std::chrono::seconds(interval));
        }
    }
    std::cout << "Result: " << underruns << " of " << cycles << " cycles reported an underrun\n";
    return underruns == 0 ? 0 : 1;
}

int chooseDevice(const std::vector<OutputDevice>& devices, int selected) {
    if (devices.empty()) {
        return selected;
    }
    std::size_t selectedPosition = 0;
    for (std::size_t i = 0; i < devices.size(); ++i) {
        if (devices[i].index == selected) {
            selectedPosition = i;
            break;
        }
    }

    keypad(stdscr, TRUE);
    timeout(-1);
    for (;;) {
        erase();
        mvaddstr(0, 2, "Select audio output");
        mvaddstr(1, 2, "Up/Down or j/k to move, Enter to select, Esc to cancel");
        int rows;
        int columns;
        getmaxyx(stdscr, rows, columns);
        const int visibleRows = std::max(1, rows - 4);
        const std::size_t first = selectedPosition >=
                static_cast<std::size_t>(visibleRows)
            ? selectedPosition - static_cast<std::size_t>(visibleRows) + 1
            : 0;
        for (int row = 0; row < visibleRows; ++row) {
            const std::size_t position = first + static_cast<std::size_t>(row);
            if (position >= devices.size()) {
                break;
            }
            if (position == selectedPosition) {
                attron(A_REVERSE);
            }
            const std::string label = std::to_string(devices[position].index)
                + ": " + devices[position].name;
            mvaddnstr(row + 3, 2, label.c_str(), std::max(0, columns - 4));
            if (position == selectedPosition) {
                attroff(A_REVERSE);
            }
        }
        refresh();

        const int key = getch();
        if (key == KEY_UP || key == 'k') {
            selectedPosition = selectedPosition == 0
                ? devices.size() - 1 : selectedPosition - 1;
        } else if (key == KEY_DOWN || key == 'j') {
            selectedPosition = (selectedPosition + 1) % devices.size();
        } else if (key == '\n' || key == '\r' || key == KEY_ENTER) {
            timeout(100);
            return devices[selectedPosition].index;
        } else if (key == 27) {
            timeout(100);
            return selected;
        }
    }
}

std::optional<rtty::AppSettings::PttMode> choosePttMode() {
    timeout(-1);
    for (;;) {
        erase();
        int rows;
        int columns;
        getmaxyx(stdscr, rows, columns);
        (void)rows;
        mvaddnstr(0, 2, "Select PTT mode", std::max(0, columns - 4));
        mvaddnstr(2, 2, "O Off   T Serial RTS   F flrig XML-RPC", std::max(0, columns - 4));
        mvaddnstr(3, 2, "C CAT (reserved, not implemented)   Esc Cancel",
                  std::max(0, columns - 4));
        refresh();
        const int key = getch();
        timeout(100);
        if (key == 27) return std::nullopt;
        if (key == 'o' || key == 'O') return rtty::AppSettings::PttMode::Off;
        if (key == 't' || key == 'T') return rtty::AppSettings::PttMode::Tty;
        if (key == 'f' || key == 'F') return rtty::AppSettings::PttMode::Flrig;
        if (key == 'c' || key == 'C') return rtty::AppSettings::PttMode::Cat;
    }
}

std::optional<std::string> choosePttPort(const std::string& current) {
    std::string path = current;
    std::string error;
    timeout(-1);
    curs_set(1);
    for (;;) {
        erase();
        int rows;
        int columns;
        getmaxyx(stdscr, rows, columns);
        (void)rows;
        mvaddnstr(0, 2, "RTS PTT serial device", std::max(0, columns - 4));
        mvaddnstr(1, 2, "Enter absolute device path; empty disables PTT",
                  std::max(0, columns - 4));
        mvaddnstr(2, 2, "Ctrl+U clears; Enter saves; Esc cancels",
                  std::max(0, columns - 4));
        const std::size_t width = static_cast<std::size_t>(std::max(1, columns - 5));
        const std::size_t first = path.size() > width ? path.size() - width : 0;
        mvaddnstr(4, 2, path.c_str() + first, static_cast<int>(width));
        mvaddnstr(6, 2, error.c_str(), std::max(0, columns - 4));
        move(4, std::min(columns - 2, 2 + static_cast<int>(path.size() - first)));
        refresh();

        const int key = getch();
        if (key == 27) {
            timeout(100);
            curs_set(0);
            return std::nullopt;
        }
        if (key == '\n' || key == '\r' || key == KEY_ENTER) {
            if (!path.empty() && !std::filesystem::path(path).is_absolute()) {
                error = "Use an absolute device path, such as /dev/cu.usbserial...";
                continue;
            }
            timeout(100);
            curs_set(0);
            return path;
        }
        if (key == 21) {
            path.clear();
        } else if (key == KEY_BACKSPACE || key == 127 || key == 8) {
            if (!path.empty()) {
                path.pop_back();
            }
        } else if (key >= 32 && key <= 126 && path.size() < 1024) {
            path.push_back(static_cast<char>(key));
        }
        error.clear();
    }
}

struct TextCell {
    char character;
    bool written;
};

std::vector<std::vector<TextCell>> wrappedLines(
        const rtty::TransmitBuffer::View& view, int width) {
    std::vector<std::vector<TextCell>> lines(1);
    if (width <= 0) {
        return lines;
    }
    for (std::size_t index = 0; index <= view.text.size(); ++index) {
        const char character = index == view.text.size() ? '_' : view.text[index];
        if (character == '\n') {
            lines.emplace_back();
        } else if (character != '\r') {
            if (static_cast<int>(lines.back().size()) >= width) {
                lines.emplace_back();
            }
            const bool written = index < view.written.size() && view.written[index];
            lines.back().push_back({character, written});
        }
    }
    return lines;
}

bool appendTemplate(rtty::TransmitBuffer& buffer, rtty::TransmitModem* modem,
                    std::string_view text, std::string& error) {
    for (char character : text) {
        if (modem != nullptr) {
            if (character == '\n') {
                if (!modem->enqueueCharacter('\r', error)) return false;
                const auto carriageReturnOrdinal = modem->queuedCharacters();
                if (!modem->enqueueCharacter('\n', error)) {
                    buffer.append('\r', carriageReturnOrdinal);
                    return false;
                }
            } else if (!modem->enqueueCharacter(character, error)) {
                return false;
            }
            buffer.append(character, modem->queuedCharacters());
        } else {
            buffer.append(character);
        }
    }
    return true;
}

void drawUi(const rtty::TransmitBuffer::View& view,
            const rtty::AudioPlayback& playback,
            int selectedDevice, const rtty::ModemDescriptor& modem,
            double baudRate,
            double centerFrequency, double rangeValue,
            bool reversePolarity, float outputLevel, rtty::AppSettings::PttMode pttMode,
            bool txRsidEnabled, bool rsidSkipped,
            bool colorsEnabled,
            std::optional<std::chrono::seconds> elapsed,
            const std::string& message, bool tuneMode, double totMinutes, bool beaconEnabled,
            bool showBeaconCountdown, std::chrono::seconds beaconRemaining,
            bool wsprEnabled, std::chrono::seconds wsprRemaining, const std::string& wsprMessage,
            const std::string& callSign, bool wavLoaded, bool wavActive,
            bool recording, const std::string& contactCallsign,
            bool editingContact, const std::string& contactDraft,
            const std::string& contactError, const std::string& templateError,
            const std::optional<rtty::AdifContact>& logPreview,
            const std::string& logError, const rtty::FlrigVfo* flrig,
            std::uint64_t manualDialHz) {
    erase();
    int rows;
    int columns;
    getmaxyx(stdscr, rows, columns);
    const auto style = [colorsEnabled](short pair, attr_t emphasis = 0) {
        return (colorsEnabled ? COLOR_PAIR(pair) : 0) | emphasis;
    };

    attron(style(kPairTitle, A_BOLD));
    const std::string title = std::string(modem.transmitTitle) + "  |  " + rtty::kAppVersion;
    std::string timer = elapsed
        ? "TX " + std::to_string(elapsed->count()) + "s" : "";
    if (elapsed && totMinutes > 0.0) {
        timer += "/" + std::to_string(static_cast<int>(std::ceil(totMinutes))) + "m";
    }
    const int timerColumn = columns - 2 - static_cast<int>(timer.size());
    const bool showTimer = !timer.empty() && timerColumn >= 2;
    const int titleWidth = showTimer
        ? std::max(0, timerColumn - 3) : std::max(0, columns - 4);
    mvaddnstr(0, 2, title.c_str(), titleWidth);
    attroff(style(kPairTitle, A_BOLD));
    if (showTimer) {
        attron(style(kPairActive, A_BOLD));
        mvaddnstr(0, timerColumn, timer.c_str(),
                  static_cast<int>(timer.size()));
        attroff(style(kPairActive, A_BOLD));
    }
    const std::time_t now = std::time(nullptr);
    std::tm utc{};
    gmtime_r(&now, &utc);
    char clockText[32]{};
    std::strftime(clockText, sizeof(clockText), "%Y-%m-%d %H:%M:%S", &utc);
    const std::string clockLabel = std::string(clockText)
        + (callSign.empty() ? "" : " - " + callSign);
    const int clockColumn = (columns - static_cast<int>(clockLabel.size())) / 2;
    if (clockColumn >= 2 && clockColumn + static_cast<int>(clockLabel.size()) < columns - 2
            && (!showTimer || clockColumn + static_cast<int>(clockLabel.size()) < timerColumn)) {
        attron(style(kPairInfo, A_BOLD));
        mvaddnstr(0, clockColumn, clockLabel.c_str(), static_cast<int>(clockLabel.size()));
        attroff(style(kPairInfo, A_BOLD));
    }

    const bool active = playback.active();
    const bool opening = playback.requested() && !active;
    std::string state = wsprEnabled
        ? (active ? "WSPR TX" : opening ? "WSPR OPENING"
            : "WSPR RX " + std::to_string(wsprRemaining.count()) + "s")
        : beaconEnabled
        ? (active ? "BEACON TX" : opening ? "BEACON OPENING" : "BEACON WAIT")
        : tuneMode ? (active ? "TUNING" : "OPENING TUNE")
        : active ? "TRANSMITTING"
        : (opening ? "OPENING" : "STOPPED");
    if (beaconEnabled && !active && !opening && showBeaconCountdown) {
        state += " " + std::to_string(beaconRemaining.count()) + "s";
    }
    const short statePair = active ? kPairActive
        : (opening ? kPairWarning : kPairError);
    attron(style(statePair, A_BOLD));
    mvprintw(1, 2, "[%s]", state.c_str());
    attroff(style(statePair, A_BOLD));
    attron(style(kPairInfo, A_BOLD));
    const std::string contactLabel = "Contact: "
        + (contactCallsign.empty() ? std::string("-") : contactCallsign);
    const auto hz = flrig ? flrig->frequency()
        : (manualDialHz != 0 ? std::optional<std::uint64_t>(manualDialHz) : std::nullopt);
    const auto lastHz = flrig && !hz ? flrig->lastFrequency() : std::nullopt;
    const auto rigMode = flrig ? flrig->mode() : std::nullopt;
    const std::string vfoLabel = flrig
        ? (hz ? std::string(flrig->vfo() == rtty::FlrigVfoId::A ? "VFO A " : "VFO B ")
                    + std::to_string(*hz) + " Hz  Rig: " + rigMode.value_or("N/A")
              : lastHz ? std::string(flrig->vfo() == rtty::FlrigVfoId::A
                    ? "VFO A " : "VFO B ") + std::to_string(*lastHz) + " Hz STALE"
                       : "FLRIG N/A")
        : (hz ? "VFO CFG " + std::to_string(*hz) + " Hz" : "VFO CFG N/A");
    const short vfoPair = flrig && !hz ? kPairError : kPairInfo;
    const bool vfoOnHeader = columns >= 54 + static_cast<int>(vfoLabel.size());
    mvaddnstr(1, 27, contactLabel.c_str(),
              std::max(0, (vfoOnHeader ? 51 : columns - 2) - 27));
    if (vfoOnHeader) {
        attroff(style(kPairInfo, A_BOLD));
        attron(style(vfoPair, A_BOLD));
        mvaddnstr(1, 52, vfoLabel.c_str(), std::max(0, columns - 54));
        attroff(style(vfoPair, A_BOLD));
        attron(style(kPairInfo, A_BOLD));
    }
    attroff(style(kPairInfo, A_BOLD));
    attron(style(kPairInfo, A_BOLD));
    mvaddstr(2, 2, "OUTPUT");
    mvaddstr(3, 2, "MODE");
    mvaddstr(4, 2, "BUFFER");
    attroff(style(kPairInfo, A_BOLD));
    attron(style(kPairActive, A_BOLD));
    const int vfoColumn = std::max(11, columns - 2 - static_cast<int>(vfoLabel.size()));
    mvaddnstr(2, 11, deviceLabel(selectedDevice).c_str(), std::max(0,
              (vfoOnHeader ? columns - 2 : vfoColumn - 1) - 11));
    if (!vfoOnHeader) {
        attroff(style(kPairActive, A_BOLD));
        attron(style(vfoPair, A_BOLD));
        mvaddnstr(2, vfoColumn, vfoLabel.c_str(), std::max(0, columns - vfoColumn - 2));
        attroff(style(vfoPair, A_BOLD));
        attron(style(kPairActive, A_BOLD));
    }
    attroff(style(kPairActive, A_BOLD));
    attron(style(kPairInfo, A_BOLD));
    mvaddstr(3, 11, modem.family == rtty::ModemFamily::Cw ? "WPM" : "Baud");
    mvaddstr(3, 23, "Center");
    mvaddnstr(3, 36, modem.rangeLabel.data(), 8);
    mvaddstr(3, 48, "Rev");
    mvaddstr(3, 57, "Out");
    attroff(style(kPairInfo, A_BOLD));
    attron(style(kPairActive, A_BOLD));
    mvprintw(3, 16, "%.2f", baudRate);
    mvprintw(3, 30, "%.0f", centerFrequency);
    mvprintw(3, 42, modem.family == rtty::ModemFamily::Psk
                      || modem.family == rtty::ModemFamily::DominoEx
                      || modem.family == rtty::ModemFamily::Thor
                      || modem.family == rtty::ModemFamily::Olivia
                      || modem.family == rtty::ModemFamily::Contestia
                      || modem.family == rtty::ModemFamily::Mt63
                      || modem.family == rtty::ModemFamily::Scamp
        ? "%.1f" : "%.0f", rangeValue);
    mvprintw(3, 52, "%s", modem.adjustablePolarity
        ? (reversePolarity ? "On" : "Off") : "N/A");
    attroff(style(kPairActive, A_BOLD));
    const short outputLevelPair = outputLevel >= 1.0F ? kPairError
        : (outputLevel >= 0.9F ? kPairWarning : kPairActive);
    attron(style(outputLevelPair, A_BOLD));
    mvprintw(3, 61, "%.0f%%", outputLevel * 100.0F);
    attroff(style(outputLevelPair, A_BOLD));
    bool highSwr = false;
    if (flrig && columns >= 78) {
        const auto meter = active ? flrig->meter() : std::nullopt;
        std::string text = "--";
        int segments = 0;
        short meterPair = kPairActive;
        if (meter) {
            const auto reading = rtty::swrReading(meter->value);
            text = reading.label;
            segments = reading.segments;
            highSwr = reading.level == rtty::MeterLevel::Danger;
            if (reading.level != rtty::MeterLevel::Normal)
                meterPair = highSwr ? kPairError : kPairWarning;
        }
        attron(style(kPairInfo, A_BOLD));
        mvaddstr(3, 68, "SWR");
        attroff(style(kPairInfo, A_BOLD));
        attron(style(meterPair, A_BOLD));
        const std::string line = columns >= 92 ? rtty::meterBar(segments) + " " + text : text;
        mvaddnstr(3, 72, line.c_str(), columns - 73);
        attroff(style(meterPair, A_BOLD));
    }
    mvprintw(4, 11, "%zu / %zu characters", view.text.size(), kMaximumTextLength);
    const bool pttFault = playback.pttFault();
    const bool pttKeyed = playback.pttKeyed();
    const attr_t pttStyle = pttFault || pttKeyed ? style(kPairError, A_BOLD) : 0;
    if (pttStyle) attron(pttStyle);
    const char* pttLabel = pttMode == rtty::AppSettings::PttMode::Tty ? "RTS"
        : pttMode == rtty::AppSettings::PttMode::Flrig ? "FLRIG"
        : pttMode == rtty::AppSettings::PttMode::Cat ? "CAT*" : "OFF";
    mvprintw(4, 40, "PTT %s", pttFault ? "ERROR"
             : (pttKeyed ? "KEYED" : pttLabel));
    if (pttStyle) attroff(pttStyle);
    if (flrig && columns >= 66) {
        const auto power = active ? flrig->powerWatts() : std::nullopt;
        std::string text = "--";
        if (power) {
            if (*power >= 10000.0) {
                text = ">9999W";
            } else {
                std::ostringstream value;
                value << std::fixed << std::setprecision(1) << *power << 'W';
                text = value.str();
            }
        }
        attron(style(kPairInfo, A_BOLD));
        mvaddstr(4, 53, "PWR");
        attroff(style(kPairInfo, A_BOLD));
        attron(style(kPairActive, A_BOLD));
        mvaddnstr(4, 57, text.c_str(), std::min(9, columns - 57));
        attroff(style(kPairActive, A_BOLD));
    }
    mvprintw(4, 66, "[Ctrl+N] RSID %s", txRsidEnabled ? "ON" : "OFF");
    if (txRsidEnabled && !rtty::rsid::codeForMode(modem.name, baudRate)) {
        attron(style(kPairWarning, A_BOLD));
        addstr(" (unavailable)");
        attroff(style(kPairWarning, A_BOLD));
    }

    mvhline(5, 0, ACS_HLINE, columns);
    attron(style(kPairActive, A_BOLD));
    mvaddstr(5, 2, wavActive ? "WAV PLAYBACK  |  F2 stops"
        : wavLoaded ? (modem.family == rtty::ModemFamily::Wspr
                           ? "WAV LOADED  |  Ctrl+L unloads"
                           : "WAV LOADED  |  F2 starts transmission")
        : modem.family == rtty::ModemFamily::Wspr ? "WSPR  |  F2 arms/stops"
        : tuneMode
        ? "TUNE MODE  |  steady tone; arrows adjust frequency"
        : "TX TEXT  |  bright: output  dim: pending");
    attroff(style(kPairActive, A_BOLD));
    if (editingContact) {
        const std::string prompt = "Call: " + contactDraft
            + "_  Enter saves  Esc cancels  Ctrl+U clears";
        attron(style(kPairControls, A_BOLD));
        mvaddnstr(6, 2, prompt.c_str(), std::max(0, columns - 4));
        attroff(style(kPairControls, A_BOLD));
    }
    if (logPreview) {
        std::tm utc{};
        gmtime_r(&logPreview->loggedAt, &utc);
        char timestamp[32]{};
        std::strftime(timestamp, sizeof(timestamp), "%Y-%m-%d %H:%M:%S UTC", &utc);
        std::ostringstream frequency;
        if (logPreview->dialHz != 0) {
            const auto rfHz = logPreview->dialHz + logPreview->audioHz;
            frequency << rfHz / 1000000 << '.'
                      << std::setfill('0') << std::setw(6)
                      << rfHz % 1000000 << " MHz (USB: dial "
                      << logPreview->dialHz << " + audio "
                      << logPreview->audioHz << " Hz)";
        } else {
            frequency << "not set (omitted)";
        }
        const std::string heading = "Log QSO: " + logPreview->callsign
            + "  Mode: " + logPreview->modem;
        const std::string details = std::string("Time: ") + timestamp + "  Station: "
            + (logPreview->stationCallsign.empty() ? "-" : logPreview->stationCallsign);
        const std::string frequencyLabel = "Frequency: " + frequency.str();
        attron(style(kPairControls, A_BOLD));
        mvaddnstr(6, 2, heading.c_str(), std::max(0, columns - 4));
        mvaddnstr(7, 2, details.c_str(), std::max(0, columns - 4));
        mvaddnstr(8, 2, frequencyLabel.c_str(), std::max(0, columns - 4));
        mvaddnstr(9, 2, "Enter saves to log.adi; Esc cancels",
                  std::max(0, columns - 4));
        attroff(style(kPairControls, A_BOLD));
    }
    const int textTop = 7;
    const int textBottom = std::max(textTop, rows - 4);
    const int textWidth = std::max(1, columns - 4);
    const auto lines = wrappedLines(view, textWidth);
    if (modem.family == rtty::ModemFamily::Wspr)
        mvaddnstr(7, 2, wsprMessage.c_str(), std::max(0, columns - 4));
    const std::size_t visibleCount = static_cast<std::size_t>(
        std::max(0, textBottom - textTop));
    const std::size_t firstLine = lines.size() > visibleCount
        ? lines.size() - visibleCount : 0;
    for (std::size_t i = firstLine; modem.family != rtty::ModemFamily::Wspr
            && i < lines.size(); ++i) {
        const int row = textTop + static_cast<int>(i - firstLine);
        if (row >= textBottom) {
            break;
        }
        if (logPreview && row <= 9) continue;
        for (std::size_t column = 0; column < lines[i].size(); ++column) {
            const auto& cell = lines[i][column];
            const attr_t cellStyle = cell.written
                ? style(kPairActive, A_BOLD) : style(kPairInfo, A_DIM);
            attron(cellStyle);
            mvaddch(row, 2 + static_cast<int>(column), cell.character);
            attroff(cellStyle);
        }
    }

    mvhline(rows - 4, 0, ACS_HLINE, columns);
    attron(style(kPairControls, A_BOLD));
    const std::string controls = modem.family == rtty::ModemFamily::Wspr
        ? "F1/9 Up/Dn Level F2 Arm/Stop F4 Dev F7/8 Tune F12 Mode"
        : std::string("F1/9 Up/Dn Level Ctrl+G Tune F2 Start/Stop F3 Clear F4 Dev ")
            + (modem.family == rtty::ModemFamily::Cw ? "F5 WPM "
                : modem.adjustableBaud ? "F5 Baud " : "")
            + (modem.adjustablePolarity ? "F6 Rev " : "")
            + "F7/8 Tune F12 Mode";
    mvaddnstr(rows - 3, 2, controls.c_str(),
              std::max(0, columns - 4));
    mvaddnstr(rows - 2, 2,
              modem.family == rtty::ModemFamily::Wspr
                  ? "F2 or Ctrl+X Arm/Stop WSPR  F3 Clear  Ctrl+L Unload WAV  F10 Quit  F11 PTT"
              : recording ? "Ctrl+X Beacon Ctrl+A CQ Ctrl+P BTU Ctrl+B 73 Ctrl+D Log Ctrl+K Contact Ctrl+E Stop recording F10 Quit"
                        : "Ctrl+X Beacon Ctrl+A CQ Ctrl+P BTU Ctrl+B 73 Ctrl+D Log Ctrl+K Contact Ctrl+L WAV Ctrl+E Record F10 Quit F11 PTT Ctrl+N RSID",
              std::max(0, columns - 4));
    attroff(style(kPairControls, A_BOLD));
    const std::string playbackError = playback.error();
    const bool audioUnderrun = playback.underflowed() && (!wsprEnabled || active);
    const std::string flrigError = flrig && !hz
        ? (lastHz ? "FLRIG STALE: " : "FLRIG N/A: ") + flrig->error()
        : flrig && !rigMode ? "Rig mode N/A: " + flrig->modeError() : "";
    const std::string status = highSwr ? "HIGH SWR (3:1 or more): check the antenna"
        : !playbackError.empty() ? playbackError
        : (!logError.empty() ? logError
        : (!templateError.empty() ? templateError
        : (audioUnderrun
            ? "Audio underrun: transmitted text may be corrupted"
            : (!contactError.empty() && editingContact ? contactError
            : (!flrigError.empty() ? flrigError
            : (playback.finishing()
                ? "Finishing queued text; TX audio will close"
                : (active
                    ? (wsprEnabled ? "WSPR transmitting; F2 stops"
                        : beaconEnabled
                            ? (rsidSkipped ? "Beacon transmitting; RSID unavailable"
                                           : "Beacon transmitting; Ctrl+X or F2 stops")
                        : wavActive ? "Audio output open - transmitting WAV"
                        : (rsidSkipped && !tuneMode)
                            ? "Audio output open - transmitting; RSID unavailable"
                        : "Audio output open - transmitting; typed text is sent live")
                    : message)))))));
    const short statusPair = !playbackError.empty() ? kPairError
        : (audioUnderrun || playback.finishing() ? kPairWarning
            : (active ? kPairActive : kPairWarning));
    attron(style(statusPair));
    mvaddnstr(rows - 1, 2, status.c_str(), std::max(0, columns - 4));
    attroff(style(statusPair));
    refresh();
}

}  // namespace

int main(int argc, char** argv) {
    Options options;
    rtty::AppSettings settings;
    std::filesystem::path directory;
    std::string settingsError;
    bool settingsFound = false;
    const bool informational = std::any_of(argv + 1, argv + argc,
        [](const char* arg) {
            return std::string(arg) == "--help" || std::string(arg) == "-h"
                || std::string(arg) == "--list-devices";
        });
    if (!informational) {
        if (!rtty::settingsDirectory(directory, settingsError)
                || !rtty::loadLayeredSettings(directory / "common.conf", directory / "tx.conf",
                                              settings, settingsFound, settingsError)) {
            std::cerr << settingsError << '\n';
            return 1;
        }
        options.deviceIndex = settings.deviceIndex;
        options.baudRate = settings.baudRate;
        options.centerFrequency = settings.centerFrequency;
        options.shift = settings.shift;
        options.reversePolarity = settings.reversePolarity;
        options.outputLevelPercent = settings.outputLevelPercent;
    }
    if (!parseOptions(argc, argv, options, settings)) {
        return 2;
    }
    if (options.help) {
        return 0;
    }

    std::signal(SIGPIPE, SIG_IGN);
    PaError error = Pa_Initialize();
    if (error != paNoError) {
        std::cerr << "Could not initialize PortAudio: "
                  << Pa_GetErrorText(error) << '\n';
        return 1;
    }
    PortAudioSession portAudioSession;

    const auto devices = outputDevices();
    if (options.listDevices) {
        printDevices(devices);
        return 0;
    }
    if (devices.empty()) {
        std::cerr << "No audio output devices were found.\n";
        return 1;
    }

    int selectedDevice = options.deviceIndex;
    if (settingsFound && !options.deviceSpecified) {
        std::vector<rtty::SettingsDevice> available;
        for (const auto& device : devices) {
            available.push_back({device.index, deviceLabel(device.index)});
        }
        if (!rtty::resolveSavedDevice(settings, available, selectedDevice, settingsError)) {
            std::cerr << settingsError << '\n';
            return 1;
        }
    }
    if (selectedDevice < 0) {
        const PaDeviceIndex defaultDevice = Pa_GetDefaultOutputDevice();
        selectedDevice = defaultDevice == paNoDevice
            ? devices.front().index : static_cast<int>(defaultDevice);
    }
    const bool deviceAvailable = std::any_of(
        devices.begin(), devices.end(),
        [selectedDevice](const OutputDevice& device) {
            return device.index == selectedDevice;
        });
    if (!deviceAvailable) {
        std::cerr << "Invalid audio output device index: "
                  << selectedDevice << '\n';
        return 1;
    }

    if (options.testAudio) {
        return testAudio(selectedDevice, options.audioTestCycles, options.audioTestInterval);
    }

    std::unique_ptr<rtty::FlrigVfo> flrig;
    if (!settings.flrigEndpoint.empty()) {
        try {
            flrig = std::make_unique<rtty::FlrigVfo>(settings.flrigEndpoint, settings.flrigVfo);
        } catch (const std::exception& failure) {
            std::cerr << "Cannot start flrig: " << failure.what() << '\n';
            return 1;
        }
    }
    if (settings.pttMode == rtty::AppSettings::PttMode::Flrig && !flrig) {
        std::cerr << "FLRIG PTT requires flrig_endpoint to be configured.\n";
        return 1;
    }
    if (settings.pttMode == rtty::AppSettings::PttMode::Cat) {
        std::cerr << "CAT PTT is reserved and not implemented.\n";
        return 1;
    }
    rtty::WavRecorder recorder;
    if (!options.recordPath.empty()) {
        std::string wavError;
        if (!recorder.start(options.recordPath, static_cast<int>(kSampleRate), wavError)) {
            std::cerr << wavError << '\n';
            return 1;
        }
    }
    rtty::AudioPlayback playback(kSampleRate);
    playback.setRecorder(&recorder);
    if (!playback.setOutputLevel(
            static_cast<float>(options.outputLevelPercent / 100.0))) {
        std::cerr << "Could not set TX output level\n";
        return 2;
    }
    std::unique_ptr<rtty::TransmitModem> encoder;
    std::unique_ptr<rtty::WavTransmitModem> loadedWav;
    std::string loadedWavPath;
    if (!options.wavPath.empty()) {
        try {
            loadedWav = std::make_unique<rtty::WavTransmitModem>(
                options.wavPath, static_cast<int>(kSampleRate));
            loadedWavPath = options.wavPath;
        } catch (const std::runtime_error& failure) {
            std::cerr << failure.what() << '\n';
            return 1;
        }
    }
    std::unique_ptr<rtty::SerialRtsPtt> serialPtt;
    std::string pttPort = settings.pttPort;
    auto pttMode = settings.pttMode;
    const auto preparePtt = [&]() -> rtty::Ptt* {
        serialPtt.reset();
        if (pttMode == rtty::AppSettings::PttMode::Tty) {
            if (!pttPort.empty()) serialPtt = std::make_unique<rtty::SerialRtsPtt>(pttPort);
            return serialPtt.get();
        }
        if (pttMode == rtty::AppSettings::PttMode::Flrig) return flrig.get();
        return nullptr;
    };
    rtty::TransmitBuffer textBuffer;
    std::string message =
        loadedWav ? "WAV loaded: " + loadedWavPath + " (F2 starts)"
                  : "Type a message; F12 selects a modem";
    const auto& modems = rtty::modemCatalog();
    int selectedModem = 0;
    if (settingsFound || settings.common.modem.has_value()) {
        const auto found = std::find_if(modems.begin(), modems.end(),
            [&settings](const rtty::ModemDescriptor& modem) {
                return modem.name == settings.modem;
            });
        if (found == modems.end()) {
            std::cerr << "Saved TX modem is unavailable: " << settings.modem << '\n';
            return 1;
        }
        selectedModem = static_cast<int>(found - modems.begin());
        if (!found->transmitSupported) {
            selectedModem = 0;
            message = std::string(found->name) + " is RX-only; TX uses RTTY";
        }
    }
    const double initialHalfSpan = rtty::modemHalfSpan(
        modems[static_cast<std::size_t>(selectedModem)], options.shift);
    if (options.centerFrequency - initialHalfSpan <= 0.0
            || options.centerFrequency + initialHalfSpan >= kSampleRate / 2.0) {
        std::cerr << "Selected TX modem tone range is outside audio limits.\n";
        return 2;
    }
    double baudRate = options.baudRate;
    double cwWordsPerMinute = options.cwWordsPerMinute;
    double centerFrequency = options.centerFrequency;
    bool reversePolarity = options.reversePolarity;
    const std::array<double, 3> baudRates = {45.45, 50.0, 75.0};
    std::size_t baudPosition = 0;
    for (std::size_t i = 0; i < baudRates.size(); ++i) {
        if (std::abs(baudRates[i] - baudRate) < 0.01) {
            baudPosition = i;
            break;
        }
    }

    initscr();
    CursesSession cursesSession;
    cbreak();
    noecho();
    keypad(stdscr, TRUE);
    bool tuningKeysAvailable = rtty::tui::defineModifiedTuningKeys();
    const std::array<std::pair<const char*, int>, 4> normalArrows = {{
        {"\033[D", KEY_LEFT}, {"\033[C", KEY_RIGHT},
        {"\033[B", KEY_DOWN}, {"\033[A", KEY_UP}
    }};
    for (const auto& binding : normalArrows) {
        if (define_key(binding.first, binding.second) == ERR) {
            tuningKeysAvailable = false;
        }
    }
    if (!tuningKeysAvailable) {
        message = "Some arrow keys are unavailable in this terminal";
    }
    timeout(100);
    const bool colorsEnabled = initializeColors();
    curs_set(0);

    bool quit = false;
    bool returnAfterQueue = false;
    bool tuneMode = false;
    bool wavActive = false;
    bool beaconEnabled = false;
    bool beaconSending = false;
    std::optional<rtty::TransmitTimer::Clock::time_point> beaconNext;
    bool wsprEnabled = false;
    bool wsprSending = false;
    std::chrono::system_clock::time_point wsprSlot{};
    std::chrono::system_clock::time_point wsprWall{};
    std::chrono::steady_clock::time_point wsprSteady{};
    std::array<std::uint8_t, rtty::modems::wspr::kSymbolCount> wsprTones{};
    std::string wsprMessage;
    bool rsidSkipped = false;
    std::string contactCallsign;
    std::string contactDraft;
    std::string contactError;
    std::string templateError;
    std::string logError;
    bool editingContact = false;
    bool contactForLog = false;
    std::optional<rtty::AdifContact> logPreview;
    std::unique_ptr<TuneToneModem> tuneTone;
    std::optional<rtty::TransmitTimer::Clock::time_point> totStarted;
    rtty::TransmitTimer transmitTimer;
    const auto prepareLog = [&]() {
        const auto flrigHz = flrig ? flrig->frequency() : std::nullopt;
        if (flrig && !flrigHz) {
            logError = std::string("Cannot log QSO: flrig VFO ")
                + (flrig->vfo() == rtty::FlrigVfoId::A ? "A" : "B") + " unavailable";
            const auto reason = flrig->error();
            if (!reason.empty()) logError += ": " + reason;
            return;
        }
        const std::time_t now = std::time(nullptr);
        if (now == static_cast<std::time_t>(-1)) {
            logError = "Cannot determine current UTC time";
            return;
        }
        rtty::AdifContact contact{contactCallsign, settings.callSign,
            std::string(modems[static_cast<std::size_t>(selectedModem)].name),
            flrig ? *flrigHz : settings.reporterDialHz,
            static_cast<std::uint64_t>(std::llround(centerFrequency)), now};
        std::string record;
        if (rtty::adifRecord(contact, record, logError)) {
            logPreview = std::move(contact);
        }
    };
    const auto settleFinishedPlayback = [&]() {
        if (tuneMode && !playback.requested() && !playback.active()) {
            const std::string playbackError = playback.error();
            playback.stop();
            tuneTone.reset();
            serialPtt.reset();
            tuneMode = false;
            returnAfterQueue = false;
            message = playbackError.empty() ? "Tune mode stopped" : playbackError;
        }
        if (encoder && !playback.requested() && !playback.active()) {
            playback.stop();
            textBuffer.endTransmission(playback.writtenCharacters());
            const auto* wav = dynamic_cast<const rtty::WavTransmitModem*>(encoder.get());
            const std::string wavError = wav != nullptr ? wav->error() : std::string{};
            encoder.reset();
            serialPtt.reset();
            if (wsprSending) {
                wsprSending = false;
                if (!playback.error().empty() || playback.underflowed()
                        || std::chrono::system_clock::now() >= wsprSlot + std::chrono::seconds(118)) {
                    wsprEnabled = false;
                    message = !playback.error().empty() ? "WSPR stopped: " + playback.error()
                        : playback.underflowed() ? "WSPR stopped: audio underrun"
                        : "WSPR stopped: transmission exceeded slot";
                } else {
                    wsprSlot = rtty::modems::wspr::nextTransmitSlot(wsprSlot);
                    message = "WSPR sent; receiving until next slot";
                }
            } else if (beaconSending) {
                beaconSending = false;
                if (!playback.error().empty() || playback.underflowed()) {
                    beaconEnabled = false;
                    beaconNext.reset();
                    message = playback.error().empty()
                        ? "Beacon disabled: audio underrun" : "Beacon disabled: " + playback.error();
                } else {
                    textBuffer.clear();
                    beaconNext = rtty::TransmitTimer::Clock::now()
                        + std::chrono::seconds(options.beaconSeconds);
                    message = "Beacon sent; waiting " + std::to_string(options.beaconSeconds) + " seconds";
                }
            } else if (!wavError.empty()) {
                message = "WAV input failed: " + wavError;
            } else if (wavActive && playback.error().empty()) {
                message = "WAV transmission finished";
            } else if (returnAfterQueue && playback.error().empty()) {
                textBuffer.clear();
                message = "Transmission finished; audio output closed";
            } else if (!playback.error().empty()) {
                message = playback.error();
            }
            returnAfterQueue = false;
            wavActive = false;
        }
    };
    const auto startWav = [&]() {
        encoder = std::move(loadedWav);
        loadedWavPath.clear();
        auto* ptt = preparePtt();
        wavActive = true;
        returnAfterQueue = false;
        playback.start(selectedDevice, *encoder, ptt);
        message = "Opening audio output for WAV...";
    };
    if (options.sendImmediately) startWav();
    while (!quit) {
        settleFinishedPlayback();
        if (wsprEnabled) {
            const auto wallNow = std::chrono::system_clock::now();
            const auto steadyNow = std::chrono::steady_clock::now();
            const double clockChange = std::chrono::duration<double>(
                (wallNow - wsprWall) - std::chrono::duration_cast<
                    std::chrono::system_clock::duration>(steadyNow - wsprSteady)).count();
            wsprWall = wallNow;
            wsprSteady = steadyNow;
            const bool lateFinish = rtty::modems::wspr::slotAction(wallNow, wsprSlot, wsprSending)
                == rtty::modems::wspr::SlotAction::Overdue;
            if (std::abs(clockChange) > 0.25 || lateFinish
                    || (wsprSending && (!playback.error().empty() || playback.underflowed()))) {
                const std::string reason = wsprSending && !playback.error().empty() ? playback.error()
                    : wsprSending && playback.underflowed() ? "audio underrun"
                    : lateFinish ? "transmission exceeded slot"
                    : "UTC clock changed";
                playback.stop();
                encoder.reset();
                serialPtt.reset();
                wsprEnabled = false;
                wsprSending = false;
                message = "WSPR stopped: " + reason;
                if (!playback.error().empty()) message += "; " + playback.error();
            }
        }
        if (beaconSending && (!playback.error().empty() || playback.underflowed())) {
            playback.stop();
            textBuffer.endTransmission(playback.writtenCharacters());
            encoder.reset();
            serialPtt.reset();
            beaconEnabled = false;
            beaconSending = false;
            beaconNext.reset();
            returnAfterQueue = false;
            message = playback.error().empty()
                ? "Beacon disabled: audio underrun" : "Beacon disabled: " + playback.error();
        }
        const auto timerNow = rtty::TransmitTimer::Clock::now();
        if (playback.active() || playback.pttKeyed()) {
            if (!totStarted) {
                totStarted = timerNow;
            }
            const auto limit = std::chrono::duration<double>(
                options.totMinutes * 60.0);
            if (options.totMinutes > 0.0 && timerNow - *totStarted >= limit) {
                if (tuneMode) {
                    playback.stop();
                    tuneTone.reset();
                    serialPtt.reset();
                    tuneMode = false;
                } else {
                    playback.stop();
                    textBuffer.endTransmission(playback.writtenCharacters());
                    encoder.reset();
                    serialPtt.reset();
                    wavActive = false;
                }
                returnAfterQueue = false;
                totStarted.reset();
                beaconEnabled = false;
                beaconSending = false;
                beaconNext.reset();
                wsprEnabled = false;
                wsprSending = false;
                message = "Time-on-transmit limit reached; TX stopped";
            }
        } else if (!playback.requested()) {
            totStarted.reset();
        }
        if (textBuffer.operationCount() > kMaximumTextLength * 4) {
            textBuffer.compactWritten(playback.writtenCharacters());
        }
        auto textView = textBuffer.view(playback.writtenCharacters());
        if (flrig) flrig->setTransmitting(playback.active());
        const auto& modem = modems[static_cast<std::size_t>(selectedModem)];
        const double activeBaudRate = modem.family == rtty::ModemFamily::Cw
            ? cwWordsPerMinute : modem.adjustableBaud ? baudRate : modem.fixedBaudRate;
        const double activeRangeValue =
            rtty::modemRangeValue(modem, options.shift);
        const bool showBeaconCountdown = beaconEnabled && !beaconSending && beaconNext.has_value();
        std::chrono::seconds beaconRemaining{0};
        if (beaconNext) {
            beaconRemaining = rtty::secondsUntil(*beaconNext, timerNow);
        }
        const auto wsprNow = std::chrono::system_clock::now();
        if (modem.family == rtty::ModemFamily::Wspr && !wsprEnabled) {
            const auto& call = options.wsprCall.empty() ? settings.callSign : options.wsprCall;
            const auto& grid = options.wsprGrid.empty() ? settings.reporterLocator : options.wsprGrid;
            wsprMessage = (call.empty() ? "<callsign required>" : call) + " "
                + (grid.empty() ? "<grid required>" : grid) + " "
                + (options.wsprDbm < 0 ? "<--wspr-dbm required>"
                                       : std::to_string(options.wsprDbm) + " dBm");
        }
        const auto wsprRemaining = wsprEnabled && wsprNow < wsprSlot
            ? std::chrono::ceil<std::chrono::seconds>(wsprSlot - wsprNow)
            : std::chrono::seconds{0};
        drawUi(textView, playback, selectedDevice, modem, activeBaudRate,
               centerFrequency, activeRangeValue, reversePolarity,
               playback.outputLevel(), pttMode,
               settings.txRsidEnabled, rsidSkipped,
               colorsEnabled,
               transmitTimer.update(playback.active(), playback.requested(),
                                    rtty::TransmitTimer::Clock::now()),
               message, tuneMode, options.totMinutes, beaconEnabled,
               showBeaconCountdown, beaconRemaining, wsprEnabled, wsprRemaining,
               wsprMessage, settings.callSign,
               loadedWav != nullptr, wavActive, recorder.active(), contactCallsign,
               editingContact, contactDraft, contactError, templateError,
               logPreview, logError, flrig.get(), settings.reporterDialHz);
        const int key = getch();
        settleFinishedPlayback();
        textView = textBuffer.view(playback.writtenCharacters());
        if (key != ERR) {
            templateError.clear();
            if (!logPreview) logError.clear();
        }
        if (modem.family == rtty::ModemFamily::Wspr) {
            if (key == kCtrlL && !wsprEnabled && !playback.requested() && !playback.active()) {
                if (loadedWav) {
                    loadedWav.reset();
                    loadedWavPath.clear();
                    message = "WAV unloaded";
                } else {
                    message = "No WAV loaded";
                }
                continue;
            }
            if ((key == KEY_F(2) || key == kCtrlX)
                    && (wsprEnabled || (!playback.requested() && !playback.active()))) {
                if (wsprEnabled) {
                    wsprEnabled = false;
                    wsprSending = false;
                    playback.stop();
                    encoder.reset();
                    serialPtt.reset();
                    message = playback.error().empty() ? "WSPR stopped" : playback.error();
                } else if (playback.requested() || playback.active() || encoder
                        || tuneMode || loadedWav || !textView.text.empty()) {
                    message = "Stop TX, unload WAV and clear the buffer before WSPR";
                } else if (playback.pttFault()) {
                    message = "Cannot arm WSPR: " + playback.error();
                } else if (centerFrequency < 1400.0 || centerFrequency > 1600.0) {
                    message = "Set WSPR audio center to 1400-1600 Hz";
                } else {
                    const std::string call = options.wsprCall.empty()
                        ? settings.callSign : options.wsprCall;
                    std::string grid = options.wsprGrid.empty()
                        ? settings.reporterLocator : options.wsprGrid;
                    if (options.wsprGrid.empty() && grid.size() == 6) grid.resize(4);
                    std::string detail;
                    if (!rtty::modems::wspr::encode(call, grid, options.wsprDbm,
                                                    wsprTones, detail)) {
                        message = "Cannot arm WSPR: " + detail;
                    } else {
                        playback.clearError();
                        wsprMessage = call + " " + grid + " "
                            + std::to_string(options.wsprDbm) + " dBm";
                        wsprWall = std::chrono::system_clock::now();
                        wsprSteady = std::chrono::steady_clock::now();
                        wsprSlot = rtty::modems::wspr::nextSlot(wsprWall + std::chrono::seconds(2));
                        wsprEnabled = true;
                        message = "WSPR armed; F2 stops";
                    }
                }
                continue;
            }
            if (wsprEnabled) {
                if (key == KEY_F(10)) {
                    quit = true;
                    continue;
                }
                if (key != ERR) {
                    message = "Stop WSPR with F2 before other actions";
                    continue;
                }
                const auto now = std::chrono::system_clock::now();
                const auto action = rtty::modems::wspr::slotAction(now, wsprSlot, wsprSending);
                if (action == rtty::modems::wspr::SlotAction::Start
                        || action == rtty::modems::wspr::SlotAction::Missed) {
                    if (action == rtty::modems::wspr::SlotAction::Missed) {
                        wsprEnabled = false;
                        message = "WSPR stopped: missed UTC slot";
                        continue;
                    }
                    encoder = std::make_unique<rtty::modems::wspr::TransmitModem>(
                        kSampleRate, centerFrequency, wsprTones);
                    auto* ptt = preparePtt();
                    wsprSending = true;
                    playback.start(selectedDevice, *encoder, ptt,
                                   wsprSlot + std::chrono::seconds(1));
                    message = "Opening audio output for WSPR";
                }
                continue;
            }
            if (key != ERR && key != KEY_F(10) && key != KEY_F(12)
                    && key != KEY_F(4) && key != KEY_F(11)
                    && key != KEY_F(1) && key != KEY_F(9)
                    && key != KEY_UP && key != KEY_DOWN && key != KEY_F(3)
                    && !(wavActive && (key == KEY_F(2) || key == kCtrlR))
                    && rtty::tui::tuningStep(key) == 0) {
                message = "WSPR uses the configured callsign, grid and --wspr-dbm";
                continue;
            }
        }
        if (beaconEnabled) {
            if (key == kCtrlX || key == KEY_F(2)) {
                beaconEnabled = false;
                beaconNext.reset();
                if (beaconSending) {
                    playback.stop();
                    textBuffer.endTransmission(playback.writtenCharacters());
                    encoder.reset();
                    serialPtt.reset();
                    beaconSending = false;
                    returnAfterQueue = false;
                }
                message = playback.error().empty() ? "Beacon disabled" : playback.error();
                continue;
            }
            if (key != ERR && key != KEY_F(10)) {
                templateError = "Disable beacon with Ctrl+X or F2 before other actions";
                continue;
            }
            if (key == ERR && beaconNext && rtty::TransmitTimer::Clock::now() >= *beaconNext) {
                std::string text;
                std::string detail;
                if (!rtty::renderBeaconTemplate(directory / "qso-beacon.conf",
                        settings.callSign, contactCallsign, text, detail)) {
                    beaconEnabled = false;
                    beaconNext.reset();
                    message = "Beacon disabled: " + detail;
                    continue;
                }
                const auto& selected = modems[static_cast<std::size_t>(selectedModem)];
                auto nextEncoder = rtty::createTransmitModem(
                    selected, {kSampleRate, baudRate, centerFrequency, options.shift,
                               reversePolarity, settings.txRsidEnabled, cwWordsPerMinute});
                rtty::TransmitBuffer nextBuffer;
                if (!appendTemplate(nextBuffer, nullptr, text, detail)
                        || !nextBuffer.queuePending(*nextEncoder, detail)) {
                    beaconEnabled = false;
                    beaconNext.reset();
                    message = "Beacon disabled: invalid message for this mode: " + detail;
                    continue;
                }
                nextEncoder->finishAfterQueue();
                textBuffer = std::move(nextBuffer);
                encoder = std::move(nextEncoder);
                auto* ptt = preparePtt();
                rsidSkipped = settings.txRsidEnabled
                    && !rtty::rsid::codeForMode(selected.name,
                        selected.adjustableBaud ? baudRate : selected.fixedBaudRate);
                beaconNext.reset();
                beaconSending = true;
                returnAfterQueue = true;
                playback.start(selectedDevice, *encoder, ptt);
                message = "Opening audio output for beacon";
                continue;
            }
        }
        const int tuningStep = rtty::tui::tuningStep(key);
        const bool stopKey = (playback.requested() || playback.active())
            && (key == KEY_F(2) || key == kCtrlR || (tuneMode && key == kCtrlG));
        if (logPreview && key != KEY_F(10) && !stopKey) {
            if (key == 27) {
                logPreview.reset();
                logError.clear();
                message = "QSO logging cancelled";
            } else if (key == '\n' || key == '\r' || key == KEY_ENTER) {
                if (flrig && flrig->frequency() != std::optional<std::uint64_t>(logPreview->dialHz)) {
                    logPreview.reset();
                    logError = "flrig VFO changed or unavailable; press Ctrl+D to retry";
                } else if (rtty::appendAdifContact(directory / "log.adi", *logPreview, logError)) {
                    logPreview.reset();
                    message = "QSO saved to log.adi";
                    logError = message;
                }
            }
            continue;
        }
        if (editingContact && key != KEY_F(10) && !stopKey) {
            if (key == 27) {
                editingContact = false;
                contactForLog = false;
                contactError.clear();
                message = "Contact callsign unchanged";
            } else if (key == '\n' || key == '\r' || key == KEY_ENTER) {
                if (contactError.empty()) {
                    if (contactForLog && !rtty::validContactCallsign(contactDraft)) {
                        contactError = "A contact callsign is required to log a QSO";
                        continue;
                    }
                    contactCallsign = contactDraft;
                    editingContact = false;
                    message = contactCallsign.empty() ? "Contact callsign cleared"
                        : "Contact callsign set: " + contactCallsign;
                    if (contactForLog) {
                        contactForLog = false;
                        prepareLog();
                    }
                }
            } else if (key == kCtrlU) {
                contactDraft.clear();
                contactError.clear();
            } else if (key == KEY_BACKSPACE || key == 127 || key == 8) {
                if (!contactDraft.empty()) contactDraft.pop_back();
                contactError.clear();
            } else if ((key >= 'a' && key <= 'z') || (key >= 'A' && key <= 'Z')
                    || (key >= '0' && key <= '9') || key == '/') {
                if (contactDraft.size() == kMaximumContactCallsignLength) {
                    contactError = "Contact callsign is limited to 32 characters";
                } else {
                    contactDraft.push_back(static_cast<char>(
                        key >= 'a' && key <= 'z' ? key - 'a' + 'A' : key));
                    contactError.clear();
                }
            } else if (key != ERR) {
                contactError = "Use letters, digits, or / for the contact callsign";
            }
            continue;
        }
        if (key == KEY_F(10)) {
            quit = true;
        } else if (key == kCtrlX) {
            if (playback.requested() || playback.active() || encoder || tuneMode || loadedWav) {
                message = "Stop TX and unload WAV before enabling beacon";
            } else if (!textView.text.empty()) {
                message = "Clear the TX buffer before enabling beacon";
            } else if (playback.pttFault()) {
                message = "Cannot enable beacon: " + playback.error();
            } else {
                beaconEnabled = true;
                beaconNext = rtty::TransmitTimer::Clock::now();
                message = "Beacon enabled; starting TX";
            }
        } else if (key == kCtrlK) {
            contactDraft = contactCallsign;
            contactError.clear();
            contactForLog = false;
            editingContact = true;
        } else if (key == kCtrlD) {
            logError.clear();
            if (contactCallsign.empty()) {
                contactDraft.clear();
                contactError.clear();
                contactForLog = true;
                editingContact = true;
                message = "Enter the contact callsign to log this QSO";
            } else {
                prepareLog();
            }
        } else if (key == kCtrlP || key == kCtrlB || key == kCtrlA) {
            std::string text;
            std::string detail;
            const bool signoff = key == kCtrlB;
            const bool cq = key == kCtrlA;
            const std::string label = cq ? "CQ" : signoff ? "Sign-off" : "Closing";
            const std::string lowerLabel = cq ? "CQ" : signoff ? "sign-off" : "closing";
            const bool transmitting = playback.requested() || playback.active();
            if (tuneMode || wavActive || loadedWav) {
                templateError = label + " template requires text transmission";
            } else if (playback.finishing()) {
                templateError = "Transmission is already finishing";
            } else if (!(cq ? rtty::renderCqTemplate(
                    directory / "qso-cq.conf", settings.callSign, contactCallsign, text, detail)
                : signoff ? rtty::renderSignoffTemplate(
                    directory / "qso-signoff.conf", settings.callSign, contactCallsign, text, detail)
                : rtty::renderClosingTemplate(directory / "qso-templates.conf",
                    settings.callSign, contactCallsign, text, detail))) {
                templateError = detail;
            } else {
                if (!textView.text.empty() && textView.text.back() != ' '
                        && textView.text.back() != '\n'
                        && textView.text.back() != '\r'
                        && text.front() != ' ' && text.front() != '\n') {
                    text.insert(text.begin(), ' ');
                }
                if (textView.text.size() + text.size() > kMaximumTextLength) {
                    templateError = label + " template would exceed the TX buffer limit";
                } else {
                    auto validator = rtty::createTransmitModem(
                        modem, {kSampleRate, baudRate, centerFrequency,
                                options.shift, reversePolarity, false, cwWordsPerMinute});
                    rtty::TransmitBuffer scratch;
                    if (!appendTemplate(scratch, validator.get(), text, detail)) {
                        templateError = label + " template is not valid for this mode: " + detail;
                    } else if (transmitting && encoder == nullptr) {
                        templateError = "Transmitter unavailable; " + lowerLabel + " template not queued";
                    } else if (!appendTemplate(textBuffer,
                                               transmitting ? encoder.get() : nullptr,
                                               text, detail)) {
                        templateError = label + " template partially queued; TX continues: " + detail;
                    } else if (transmitting) {
                        if (playback.finishAfterQueue()) {
                            returnAfterQueue = true;
                            message = label + " template queued; finishing TX";
                        } else {
                            templateError = "TX stopped before the " + lowerLabel + " template could finish";
                        }
                    } else {
                        message = label + " template added to TX buffer";
                    }
                }
            }
        } else if (key == kCtrlL) {
            if (playback.requested() || playback.active()) {
                message = "Stop transmission before loading WAV";
            } else if (const auto path = rtty::tui::promptPath("Load WAV for TX")) {
                try {
                    auto next = std::make_unique<rtty::WavTransmitModem>(
                        *path, static_cast<int>(kSampleRate));
                    loadedWav = std::move(next);
                    loadedWavPath = *path;
                    message = "WAV loaded: " + loadedWavPath + " (F2 starts)";
                } catch (const std::runtime_error& failure) {
                    message = failure.what();
                }
            }
        } else if (key == kCtrlE) {
            if (playback.requested() || playback.active()) {
                message = "Stop transmission before changing WAV recording";
            } else if (recorder.active()) {
                recorder.stop();
                message = recorder.error().empty() ? "WAV recording saved" : recorder.error();
            } else if (const auto path = rtty::tui::promptPath("Create TX WAV recording")) {
                std::string wavError;
                message = recorder.start(*path, static_cast<int>(kSampleRate), wavError)
                    ? "Recording TX audio" : wavError;
            }
        } else if (key == kCtrlN) {
            settings.txRsidEnabled = !settings.txRsidEnabled;
            message = settings.txRsidEnabled
                ? "TX RSID enabled for the next transmission"
                : "TX RSID disabled";
        } else if (key == KEY_F(12)) {
            if (playback.requested() || playback.active()) {
                message = "Stop transmission before changing modem";
            } else {
                std::vector<std::string> modemNames;
                std::vector<std::size_t> transmitModemIndexes;
                int selectedPosition = 0;
                for (std::size_t index = 0; index < modems.size(); ++index) {
                    if (!modems[index].transmitSupported) continue;
                    if (index == static_cast<std::size_t>(selectedModem))
                        selectedPosition = static_cast<int>(transmitModemIndexes.size());
                    modemNames.emplace_back(modems[index].name);
                    transmitModemIndexes.push_back(index);
                }
                const int selection =
                    rtty::tui::chooseModem(modemNames, selectedPosition);
                if (selection >= 0) {
                    const auto& selected =
                        modems[transmitModemIndexes[static_cast<std::size_t>(selection)]];
                    const double halfSpan =
                        rtty::modemHalfSpan(selected, options.shift);
                    if (centerFrequency - halfSpan <= 0.0
                            || centerFrequency + halfSpan
                                >= kSampleRate / 2.0) {
                        message = "Selected modem tone range is outside audio limits";
                    } else {
                        selectedModem = static_cast<int>(
                            transmitModemIndexes[static_cast<std::size_t>(selection)]);
                        message = std::string(selected.name) + " selected";
                    }
                }
            }
        } else if (key == KEY_F(1) || key == KEY_F(9)
                   || key == KEY_UP || key == KEY_DOWN) {
            const float adjustment = key == KEY_F(9) || key == KEY_UP
                ? 0.05F : -0.05F;
            const float candidate = std::clamp(
                playback.outputLevel() + adjustment, 0.0F, 1.0F);
            if (playback.setOutputLevel(candidate)) {
                message = "TX output level set to "
                    + std::to_string(static_cast<int>(
                        std::lround(candidate * 100.0F))) + "%";
            } else {
                message = "Could not set TX output level";
            }
        } else if (key == kCtrlR) {
            if (playback.finishAfterQueue()) {
                returnAfterQueue = !wavActive;
                message = wavActive ? "Playing WAV to its end" : tuneMode ? "Stopping tune mode"
                    : "Finishing queued text before stopping TX";
            } else {
                message = "No active transmission to finish";
            }
        } else if (key == kCtrlG) {
            if (tuneMode) {
                playback.stop();
                tuneTone.reset();
                serialPtt.reset();
                tuneMode = false;
                returnAfterQueue = false;
                message = "Tune mode stopped";
            } else if (playback.requested() || playback.active()) {
                message = "Stop text transmission before entering tune mode";
            } else {
                tuneTone = std::make_unique<TuneToneModem>(
                    kSampleRate, centerFrequency);
                auto* ptt = preparePtt();
                playback.start(selectedDevice, *tuneTone, ptt);
                tuneMode = true;
                message = "Tune mode started; use arrows to adjust frequency";
            }
        } else if (key == KEY_F(2) || key == kCtrlT) {
            if (playback.requested() || playback.active()) {
                if (key == KEY_F(2)) {
                    playback.stop();
                    if (tuneMode) {
                        tuneTone.reset();
                        serialPtt.reset();
                        tuneMode = false;
                        returnAfterQueue = false;
                        message = "Tune mode stopped";
                    } else {
                        textBuffer.endTransmission(playback.writtenCharacters());
                        encoder.reset();
                        serialPtt.reset();
                        wavActive = false;
                        returnAfterQueue = false;
                        message = "Transmission stopped; unsent text retained";
                    }
                }
            } else {
                settleFinishedPlayback();
                if (loadedWav) {
                    startWav();
                    continue;
                }
                const auto& selected =
                    modems[static_cast<std::size_t>(selectedModem)];
                auto nextEncoder = rtty::createTransmitModem(
                    selected, {kSampleRate, baudRate, centerFrequency,
                               options.shift, reversePolarity,
                               settings.txRsidEnabled, cwWordsPerMinute});
                std::string encodeError;
                if (!textBuffer.queuePending(*nextEncoder, encodeError)) {
                    message = "Cannot transmit buffer: " + encodeError;
                } else {
                    encoder = std::move(nextEncoder);
                    auto* ptt = preparePtt();
                    returnAfterQueue = false;
                    rsidSkipped = settings.txRsidEnabled
                        && !rtty::rsid::codeForMode(selected.name,
                            selected.adjustableBaud ? baudRate : selected.fixedBaudRate);
                    playback.start(selectedDevice, *encoder, ptt);
                    message = rsidSkipped
                        ? "Opening audio output; RSID unavailable for this mode"
                        : "Opening audio output...";
                }
            }
        } else if (key == KEY_F(3)) {
            if ((playback.requested() || playback.active()) && !tuneMode) {
                message = "Stop transmission before clearing the buffer";
            } else {
                textBuffer.clear();
                message = "TX buffer cleared";
            }
        } else if (key == KEY_F(4)) {
            if (playback.requested() || playback.active()) {
                message = "Stop transmission before changing output device";
            } else {
                selectedDevice = chooseDevice(devices, selectedDevice);
                message = "Selected " + deviceLabel(selectedDevice);
            }
        } else if (key == KEY_F(11)) {
            if (playback.requested() || playback.active()) {
                message = "Stop transmission before changing PTT";
            } else {
                const auto selection = choosePttMode();
                if (selection) {
                    if (*selection == rtty::AppSettings::PttMode::Cat) {
                        message = "CAT PTT is reserved and not implemented";
                    } else if (*selection == rtty::AppSettings::PttMode::Flrig && !flrig) {
                        message = "Configure flrig endpoint before selecting FLRIG PTT";
                    } else if (*selection == rtty::AppSettings::PttMode::Tty) {
                        const auto port = choosePttPort(pttPort);
                        if (port) {
                            pttPort = *port;
                            pttMode = port->empty() ? rtty::AppSettings::PttMode::Off
                                                    : rtty::AppSettings::PttMode::Tty;
                            playback.clearError();
                            message = port->empty() ? "RTS PTT disabled"
                                : "RTS PTT configured: " + pttPort;
                        }
                    } else {
                        pttMode = *selection;
                        playback.clearError();
                        message = pttMode == rtty::AppSettings::PttMode::Off
                            ? "PTT disabled" : "FLRIG PTT selected";
                    }
                }
            }
        } else if (key == KEY_F(5)) {
            if (modem.family == rtty::ModemFamily::Cw) {
                if (playback.requested() || playback.active()) {
                    message = "Stop transmission before changing CW speed";
                } else {
                    constexpr std::array<double, 6> speeds = {10, 15, 20, 25, 30, 40};
                    const auto next = std::upper_bound(speeds.begin(), speeds.end(), cwWordsPerMinute);
                    cwWordsPerMinute = next == speeds.end() ? speeds.front() : *next;
                    message = "CW speed set to " + std::to_string(static_cast<int>(cwWordsPerMinute)) + " WPM";
                }
            } else if (!modem.adjustableBaud) {
                message = std::string(modem.name) + " uses its fixed "
                    + std::to_string(modem.fixedBaudRate) + " baud rate";
            } else if ((playback.requested() || playback.active()) && !tuneMode) {
                message = "Stop transmission before changing baud rate";
            } else {
                baudPosition = (baudPosition + 1) % baudRates.size();
                baudRate = baudRates[baudPosition];
                message = "Baud rate changed";
            }
        } else if (key == KEY_F(6)) {
            if (!modem.adjustablePolarity) {
                message = "Polarity reversal is not available for "
                    + std::string(modem.name);
            } else if ((playback.requested() || playback.active()) && !tuneMode) {
                message = "Stop transmission before changing polarity";
            } else {
                reversePolarity = !reversePolarity;
                message = reversePolarity
                    ? "Reverse polarity enabled" : "Reverse polarity disabled";
            }
        } else if (tuningStep != 0) {
            if (playback.requested() || playback.active()) {
                if (tuneMode) {
                    const double candidate = centerFrequency + tuningStep;
                    if (candidate <= 100.0 || candidate >= kSampleRate / 2.0 - 100.0) {
                        message = "Tune frequency must stay inside audio limits";
                    } else {
                        centerFrequency = candidate;
                        tuneTone->setFrequency(centerFrequency);
                        message = "Tune tone set to "
                            + std::to_string(static_cast<int>(std::lround(centerFrequency)))
                            + " Hz";
                    }
                } else {
                    message = "Stop transmission before tuning";
                }
            } else {
                const double candidate = centerFrequency + tuningStep;
                const double halfSpan =
                    rtty::modemHalfSpan(modem, options.shift);
                const double lowerTone = candidate - halfSpan;
                const double upperTone = candidate + halfSpan;
                if (lowerTone <= 0.0 || upperTone >= kSampleRate / 2.0) {
                    message = "Center adjustment would put a tone out of range";
                } else {
                    centerFrequency = candidate;
                    message = "Audio center changed";
                }
            }
        } else if (key == KEY_BACKSPACE || key == 127 || key == 8) {
            if ((playback.requested() || playback.active()) && !tuneMode) {
                if (!textView.text.empty()) {
                    if (textView.text.back() == '\n' || textView.text.back() == '\r') {
                        message = "Backspace cannot cross a transmitted line break";
                    } else {
                        std::string encodeError;
                        if (encoder != nullptr
                                && encoder->enqueueCharacter('\b', encodeError)) {
                            textBuffer.append('\b', encoder->queuedCharacters());
                        } else {
                            message = "Could not queue backspace: "
                                + (encoder ? encodeError
                                           : "transmitter unavailable");
                        }
                    }
                }
            } else {
                settleFinishedPlayback();
                textView = textBuffer.view(playback.writtenCharacters());
                if (!textView.text.empty() && !textBuffer.erasePendingTail()) {
                    if (textView.text.back() == '\n' || textView.text.back() == '\r') {
                        message = "Backspace cannot cross a transmitted line break";
                    } else if (modem.family == rtty::ModemFamily::Rtty
                            || modem.family == rtty::ModemFamily::Cw
                            || modem.family == rtty::ModemFamily::Olivia
                            || modem.family == rtty::ModemFamily::Contestia
                            || modem.family == rtty::ModemFamily::Mt63) {
                        message = std::string(modem.name)
                            + " cannot backspace transmitted text";
                    } else {
                        textBuffer.append('\b');
                    }
                }
            }
        } else if (key == '\n' || key == '\r' || key == KEY_ENTER) {
            if (textView.text.size() >= kMaximumTextLength) {
                message = "TX buffer is full";
            } else if ((playback.requested() || playback.active()) && !tuneMode) {
                std::string encodeError;
                if (encoder != nullptr && encoder->enqueueCharacter('\r', encodeError)) {
                    const auto carriageReturnOrdinal = encoder->queuedCharacters();
                    if (encoder->enqueueCharacter('\n', encodeError)) {
                        textBuffer.append('\n', encoder->queuedCharacters());
                    } else {
                        textBuffer.append('\r', carriageReturnOrdinal);
                        message = "Carriage return queued; newline failed: " + encodeError;
                    }
                } else {
                    message = "Could not queue newline: "
                        + (encoder ? encodeError : "transmitter unavailable");
                }
            } else {
                textBuffer.append('\n');
            }
        } else if (key >= 32 && key <= 126) {
            if (textView.text.size() >= kMaximumTextLength) {
                message = "TX buffer is full";
            } else if ((playback.requested() || playback.active()) && !tuneMode) {
                std::string encodeError;
                if (encoder != nullptr && encoder->enqueueCharacter(
                        static_cast<char>(key), encodeError)) {
                    textBuffer.append(static_cast<char>(key), encoder->queuedCharacters());
                } else {
                    message = "Could not queue character: " + encodeError;
                }
            } else {
                textBuffer.append(static_cast<char>(key));
            }
        }
    }

    playback.stop();
    encoder.reset();
    tuneTone.reset();
    serialPtt.reset();
    recorder.stop();
    if (!recorder.error().empty()) std::cerr << recorder.error() << '\n';
    settings.deviceIndex = selectedDevice;
    settings.deviceLabel = deviceLabel(selectedDevice);
    settings.modem = std::string(modems[static_cast<std::size_t>(selectedModem)].name);
    settings.baudRate = baudRate;
    settings.centerFrequency = centerFrequency;
    settings.shift = options.shift;
    settings.reversePolarity = reversePolarity;
    settings.outputLevelPercent = playback.outputLevel() * 100.0;
    settings.pttPort = pttPort;
    settings.pttMode = pttMode;
    const bool saved = rtty::saveSettings(directory / "tx.conf", settings, settingsError);
    if (!saved) {
        std::cerr << "Could not save TX settings: " << settingsError << '\n';
    }
    if (playback.pttFault()) {
        std::cerr << playback.error() << '\n';
    }
    return saved && !playback.pttFault() && recorder.error().empty() ? 0 : 1;
}
