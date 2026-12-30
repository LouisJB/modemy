#include "rtty/audio_capture.hpp"
#include "rtty/modem_catalog.hpp"
#include "rtty/text_edit.hpp"
#include "rtty/modems/dominoex/receive.hpp"
#include "rtty/modems/ft8/receive.hpp"
#include "rtty/modems/mfsk/receive.hpp"
#include "rtty/modems/mt63/receive.hpp"
#include "rtty/modems/olivia/receive.hpp"
#include "rtty/modems/psk/receive.hpp"
#include "rtty/modems/rtty/receive.hpp"
#include "rtty/modems/scamp/modem.hpp"
#include "rtty/modems/thor/receive.hpp"
#include "rtty/modems/wspr/receive.hpp"
#include "rtty/modem_menu.hpp"
#include "rtty/path_prompt.hpp"
#include "rtty/psk_reporter.hpp"
#include "rtty/rx_text.hpp"
#include "rtty/rx_tuning.hpp"
#include "rtty/settings.hpp"
#include "rtty/flrig.hpp"
#include "rtty/meter.hpp"
#include "rtty/waterfall.hpp"
#include "rtty/wav.hpp"
#include "rtty/version.hpp"

#include <curses.h>
#include <portaudio.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cerrno>
#include <clocale>
#include <csignal>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <cwchar>
#include <exception>
#include <iostream>
#include <iomanip>
#include <memory>
#include <mutex>
#include <langinfo.h>
#include <sstream>
#include <stdexcept>
#include <string>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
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
    ~CursesSession() { close(); }
    void close() {
        if (active_) {
            endwin();
            active_ = false;
        }
    }

private:
    bool active_ = true;
};

constexpr short kPairTitle = 1;
constexpr short kPairRx = 2;
constexpr short kPairInfo = 3;
constexpr short kPairActive = 4;
constexpr short kPairWarning = 5;
constexpr short kPairError = 6;
constexpr short kPairControls = 7;
constexpr short kFirstWaterfallPair = 8;
constexpr short kFirstWaterfallGlyphPair =
    kFirstWaterfallPair + rtty::tui::kWaterfallPalette256.size();
constexpr short kPairSlotMarker =
    kFirstWaterfallGlyphPair + rtty::tui::kWaterfallPalette256.size();

struct WaterfallPalette {
    bool filled = false;
    bool glyphColors = false;
    short bluePair = kPairInfo;
    short slotMarkerPair = kPairWarning;
};

struct Options {
    double baudRate = 45.45;
    double centerFrequency = 2210.0;
    double legacyMarkFrequency = 2125.0;
    double shift = 170.0;
    bool reversePolarity = false;
    bool listDevices = false;
    bool help = false;
    bool centerSpecified = false;
    bool markSpecified = false;
    bool deviceSpecified = false;
    int deviceIndex = -1;
    std::string wavPath;
    std::string recordPath;
};

struct InputDevice {
    int index;
    std::string name;
};

struct UiSnapshot {
    std::string text;
    std::string status;
    rtty::modems::rtty::SignalStatus signal;
    bool saveMessage;
    bool followLive;
    std::size_t textViewEnd;
};

struct SharedState {
    mutable std::mutex mutex;
    std::string decodedText;
    rtty::modems::rtty::SignalStatus signal;
    std::string message = "Opening audio input...";
    bool saveMessage = false;
    bool followLive = true;
    std::size_t textViewEnd = 0;
};

constexpr std::size_t kMaximumTextLength = 256 * 1024;

bool isSlotMonitor(rtty::ModemFamily family) {
    return family == rtty::ModemFamily::Ft8 || family == rtty::ModemFamily::Ft4
        || family == rtty::ModemFamily::Wspr;
}

void configureReceiveModem(rtty::ReceiveModem& modem,
                           SharedState& shared,
                           const rtty::ModemDescriptor& descriptor,
                           bool afcEnabled, rtty::Squelch& squelch,
                           rtty::PskReporter* reporter, std::uint64_t dialHz,
                           rtty::FlrigVfo* flrig) {
    auto slotDialHz = std::make_shared<std::uint64_t>(dialHz);
    auto displayDialHz = std::make_shared<std::uint64_t>(dialHz);
    auto displayIsCurrent = std::make_shared<bool>(false);
    modem.setTextCallback([&shared, &squelch, &descriptor, displayDialHz,
                           displayIsCurrent, flrig](char character) {
        if (!isSlotMonitor(descriptor.family)
                && !squelch.allowsText()) {
            return;
        }
        std::lock_guard<std::mutex> lock(shared.mutex);
        if (isSlotMonitor(descriptor.family)
                && character == '\n'
                && (shared.decodedText.empty()
                    || shared.decodedText.back() == '\n')) {
            return;
        }
        if (character == '\b') {
            rtty::erasePreviousCharacter(shared.decodedText);
            shared.textViewEnd = std::min(shared.textViewEnd,
                                          shared.decodedText.size());
            return;
        }
        shared.decodedText.push_back(character);
        if (character == ']' && isSlotMonitor(descriptor.family)) {
            rtty::tui::appendConfiguredVfoToSlotHeader(
                shared.decodedText, *displayDialHz, flrig != nullptr,
                flrig ? flrig->vfo() : rtty::FlrigVfoId::A, *displayIsCurrent);
        }
        if (shared.decodedText.size() > kMaximumTextLength) {
            const std::size_t removed =
                shared.decodedText.size() - kMaximumTextLength;
            shared.decodedText.erase(
                0, removed);
            if (!shared.followLive) {
                shared.textViewEnd = shared.textViewEnd > removed
                    ? shared.textViewEnd - removed : 0;
            }
        }
    });
    if (descriptor.family == rtty::ModemFamily::Rtty) {
        auto& decoder =
            static_cast<rtty::modems::rtty::RttyReceiveModem&>(modem);
        decoder.setAfcEnabled(afcEnabled);
        decoder.setSignalCallback(
            [&shared](const rtty::modems::rtty::SignalStatus& signal) {
                std::lock_guard<std::mutex> lock(shared.mutex);
                shared.signal = signal;
            });
    } else if (descriptor.family == rtty::ModemFamily::Psk) {
        static_cast<rtty::modems::psk::ReceiveModem&>(modem).setAfcEnabled(afcEnabled);
    } else if (isSlotMonitor(descriptor.family)) {
        // FT4's 7.5-second interval is conservatively covered by eight whole seconds.
        const int seconds = descriptor.family == rtty::ModemFamily::Ft8 ? 15
            : descriptor.family == rtty::ModemFamily::Ft4 ? 8 : 120;
        const auto slotCallback = [flrig, slotDialHz, displayDialHz,
                                   displayIsCurrent, seconds](std::int64_t start) {
            if (flrig != nullptr) {
                const auto slotFrequency = flrig->frequencyForSlot(start, seconds);
                *slotDialHz = slotFrequency.value_or(0);
                *displayDialHz = slotFrequency.value_or(0);
                *displayIsCurrent = false;
                if (!slotFrequency) {
                    const auto currentFrequency = flrig->frequency();
                    *displayDialHz = currentFrequency.value_or(0);
                    *displayIsCurrent = currentFrequency.has_value();
                }
            }
        };
        const auto spotCallback = [reporter, slotDialHz, &shared](const rtty::DecodedSpot& spot) {
            if (reporter == nullptr) return;
            if (*slotDialHz == 0) {
                std::lock_guard<std::mutex> lock(shared.mutex);
                shared.message = "PSK Reporter spot skipped: slot VFO unavailable or changed";
                return;
            }
            reporter->submit(spot, *slotDialHz);
        };
        if (descriptor.family == rtty::ModemFamily::Ft8
                || descriptor.family == rtty::ModemFamily::Ft4) {
            auto& decoder = static_cast<rtty::modems::ft8::ReceiveModem&>(modem);
            decoder.setSlotCallback(slotCallback);
            decoder.setSpotCallback(spotCallback);
        } else {
            auto& decoder = static_cast<rtty::modems::wspr::ReceiveModem&>(modem);
            decoder.setSlotCallback(slotCallback);
            decoder.setSpotCallback(spotCallback);
        }
    }
}

bool initializeColors() {
    if (!has_colors() || start_color() == ERR) {
        return false;
    }

    const short background = use_default_colors() == OK ? -1 : COLOR_BLACK;
    return init_pair(kPairTitle, COLOR_CYAN, background) == OK
        && init_pair(kPairRx, COLOR_GREEN, background) == OK
        && init_pair(kPairInfo, COLOR_YELLOW, background) == OK
        && init_pair(kPairActive, COLOR_GREEN, background) == OK
        && init_pair(kPairWarning, COLOR_YELLOW, background) == OK
        && init_pair(kPairError, COLOR_RED, background) == OK
        && init_pair(kPairControls, COLOR_YELLOW, background) == OK;
}

WaterfallPalette initializeWaterfallPalette(bool colorsEnabled) {
    WaterfallPalette palette;
    if (!colorsEnabled) {
        return palette;
    }
    if (COLOR_PAIRS > kPairSlotMarker
            && (init_pair(kPairSlotMarker, COLOR_MAGENTA, -1) == OK
                || init_pair(kPairSlotMarker, COLOR_MAGENTA, COLOR_BLACK) == OK)) {
        palette.slotMarkerPair = kPairSlotMarker;
    }
    if (COLORS >= 256
            && COLOR_PAIRS >= kFirstWaterfallPair
                + static_cast<int>(rtty::tui::kWaterfallPalette256.size())) {
        palette.filled = true;
        for (std::size_t i = 0; i < rtty::tui::kWaterfallPalette256.size(); ++i) {
            if (init_pair(static_cast<short>(kFirstWaterfallPair + i), COLOR_WHITE,
                          rtty::tui::kWaterfallPalette256[i]) == ERR) {
                palette.filled = false;
                break;
            }
        }
    }
    if (!palette.filled && COLORS >= 8 && COLOR_PAIRS > kFirstWaterfallPair) {
        if (init_pair(kFirstWaterfallPair, COLOR_BLUE, -1) == OK
                || init_pair(kFirstWaterfallPair, COLOR_BLUE, COLOR_BLACK) == OK) {
            palette.bluePair = kFirstWaterfallPair;
        }
    }
    if (palette.filled && COLOR_PAIRS >= kFirstWaterfallGlyphPair
            + static_cast<int>(rtty::tui::kWaterfallPalette256.size())) {
        palette.glyphColors = true;
        for (std::size_t i = 0; i < rtty::tui::kWaterfallPalette256.size(); ++i) {
            if (init_pair(static_cast<short>(kFirstWaterfallGlyphPair + i),
                          rtty::tui::kWaterfallPalette256[i], COLOR_BLACK) == ERR) {
                palette.glyphColors = false;
                break;
            }
        }
    }
    return palette;
}

bool supportsWaterfallUnicode() {
#ifdef MODEMY_WIDE_CURSES
    const char* locale = std::setlocale(LC_CTYPE, "");
    const char* terminal = std::getenv("TERM");
    if (locale == nullptr || terminal == nullptr || std::strcmp(terminal, "dumb") == 0) {
        return false;
    }
    const char* encoding = nl_langinfo(CODESET);
    if (encoding == nullptr
            || (std::strcmp(encoding, "UTF-8") != 0 && std::strcmp(encoding, "UTF8") != 0)) {
        return false;
    }
    for (std::size_t i = 0; i < rtty::tui::kWaterfallPalette256.size(); ++i) {
        if (wcwidth(rtty::tui::waterfallShadeGlyph(i)) != 1) {
            return false;
        }
    }
    return true;
#else
    return false;
#endif
}

void printUsage(const char* executable) {
    std::cout
        << "Usage: " << executable << " [options]\n"
        << "  --list-devices       List available audio input devices\n"
        << "  --device INDEX       Select a PortAudio input device\n"
        << "  --play-wav PATH      Decode WAV instead of live audio\n"
        << "  --record-wav PATH    Record RX audio to a new WAV file\n"
        << "  --call-sign CALL     Receiver callsign for PSK Reporter\n"
        << "  --grid LOCATOR       Receiver Maidenhead locator\n"
        << "  --antenna TEXT       Antenna description for PSK Reporter\n"
        << "  --dial-hz HZ         Radio USB dial frequency in Hz\n"
        << "  --pskreporter        Enable FT8/FT4/WSPR PSK Reporter uploads\n"
        << "  --no-pskreporter     Disable PSK Reporter uploads\n"
        << "  --baud RATE          Baud rate (default 45.45)\n"
        << "  --center HZ          Audio center frequency (default 2210)\n"
        << "  --shift HZ           Tone separation (default 170)\n"
        << "  --mark HZ            Legacy mark-tone option (2125 default)\n"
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
            } else if (argument == "--reverse") {
                options.reversePolarity = true;
                settings.overrides.insert("reverse_polarity");
            } else if (argument == "--normal") {
                options.reversePolarity = false;
                settings.overrides.insert("reverse_polarity");
            } else if (argument == "--device" && i + 1 < argc) {
                options.deviceIndex = std::stoi(argv[++i]);
                options.deviceSpecified = true;
            } else if (argument == "--play-wav" && i + 1 < argc) {
                options.wavPath = argv[++i];
            } else if (argument == "--record-wav" && i + 1 < argc) {
                options.recordPath = argv[++i];
            } else if (argument == "--call-sign" && i + 1 < argc) {
                settings.callSign = argv[++i];
                settings.overrides.insert("call_sign");
            } else if (argument == "--grid" && i + 1 < argc) {
                settings.reporterLocator = argv[++i];
                settings.overrides.insert("reporter_locator");
            } else if (argument == "--antenna" && i + 1 < argc) {
                settings.reporterAntenna = argv[++i];
            } else if (argument == "--dial-hz" && i + 1 < argc) {
                const std::string value = argv[++i];
                std::size_t end = 0;
                if (value.empty() || value.find_first_not_of("0123456789") != std::string::npos)
                    throw std::invalid_argument("dial frequency must be an integer in Hz");
                settings.reporterDialHz = std::stoull(value, &end);
                if (end != value.size() || settings.reporterDialHz > UINT32_MAX - 3000U)
                    throw std::out_of_range("dial frequency out of range");
                settings.overrides.insert("reporter_dial_hz");
            } else if (argument == "--pskreporter") {
                settings.pskReporterEnabled = true;
            } else if (argument == "--no-pskreporter") {
                settings.pskReporterEnabled = false;
            } else if (argument == "--baud" && i + 1 < argc) {
                options.baudRate = std::stod(argv[++i]);
                settings.overrides.insert("baud_rate");
            } else if (argument == "--center" && i + 1 < argc) {
                options.centerFrequency = std::stod(argv[++i]);
                options.centerSpecified = true;
                settings.overrides.insert("center_frequency");
            } else if (argument == "--mark" && i + 1 < argc) {
                options.legacyMarkFrequency = std::stod(argv[++i]);
                options.markSpecified = true;
                settings.overrides.insert("center_frequency");
            } else if (argument == "--shift" && i + 1 < argc) {
                options.shift = std::stod(argv[++i]);
                settings.overrides.insert("shift");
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

    if (options.centerSpecified && options.markSpecified) {
        std::cerr << "Use either --center or --mark, not both.\n";
        return false;
    }
    if (options.markSpecified) {
        options.centerFrequency =
            options.legacyMarkFrequency + options.shift / 2.0;
    }
    if (!std::isfinite(options.baudRate)
            || !std::isfinite(options.centerFrequency)
            || !std::isfinite(options.shift)
            || options.baudRate <= 0.0 || options.shift <= 0.0
            || options.centerFrequency <= 0.0
            || options.centerFrequency >= kSampleRate / 2.0) {
        std::cerr << "Baud and shift must be positive; center must be "
                     "between 0 Hz and the 24 kHz Nyquist limit.\n";
        return false;
    }
    return true;
}

std::vector<InputDevice> inputDevices() {
    std::vector<InputDevice> devices;
    const PaDeviceIndex count = Pa_GetDeviceCount();
    if (count < 0) {
        return devices;
    }
    for (PaDeviceIndex index = 0; index < count; ++index) {
        const PaDeviceInfo* info = Pa_GetDeviceInfo(index);
        if (info != nullptr && info->maxInputChannels > 0) {
            devices.push_back({static_cast<int>(index), info->name});
        }
    }
    return devices;
}

void printDevices(const std::vector<InputDevice>& devices) {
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

int chooseDevice(const std::vector<InputDevice>& devices, int selected) {
    if (devices.empty()) {
        return -1;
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
        mvprintw(0, 2, "Select audio input");
        mvprintw(1, 2, "Up/Down or j/k to move, Enter to select, Esc to cancel");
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
            mvaddnstr(row + 3, 2, label.c_str(), columns - 4);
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
        } else if (key == '\n' || key == KEY_ENTER) {
            timeout(100);
            return devices[selectedPosition].index;
        } else if (key == 27) {
            timeout(100);
            return selected;
        }
    }
}

bool writeClipboardCommand(const std::vector<std::string>& arguments,
                           const std::string& text) {
    int descriptors[2];
    if (pipe(descriptors) != 0) {
        return false;
    }

    const pid_t child = fork();
    if (child < 0) {
        close(descriptors[0]);
        close(descriptors[1]);
        return false;
    }
    if (child == 0) {
        dup2(descriptors[0], STDIN_FILENO);
        close(descriptors[0]);
        close(descriptors[1]);
        std::vector<char*> argv;
        argv.reserve(arguments.size() + 1);
        for (const auto& argument : arguments) {
            argv.push_back(const_cast<char*>(argument.c_str()));
        }
        argv.push_back(nullptr);
        execvp(argv[0], argv.data());
        _exit(127);
    }

    close(descriptors[0]);
    std::size_t written = 0;
    while (written < text.size()) {
        const ssize_t count = write(
            descriptors[1], text.data() + written, text.size() - written);
        if (count < 0 && errno == EINTR) {
            continue;
        }
        if (count <= 0) {
            break;
        }
        written += static_cast<std::size_t>(count);
    }
    close(descriptors[1]);

    int status = 0;
    while (waitpid(child, &status, 0) < 0) {
        if (errno != EINTR) {
            return false;
        }
    }
    return written == text.size() && WIFEXITED(status)
        && WEXITSTATUS(status) == 0;
}

bool copyToClipboard(const std::string& text) {
#if defined(__APPLE__)
    return writeClipboardCommand({"pbcopy"}, text);
#elif defined(__linux__)
    if (std::getenv("WAYLAND_DISPLAY") != nullptr
            && writeClipboardCommand({"wl-copy"}, text)) {
        return true;
    }
    if (std::getenv("DISPLAY") != nullptr
            && writeClipboardCommand(
                {"xclip", "-selection", "clipboard"}, text)) {
        return true;
    }
    return std::getenv("DISPLAY") != nullptr
        && writeClipboardCommand({"xsel", "--clipboard", "--input"}, text);
#else
    (void)text;
    return false;
#endif
}

std::vector<std::size_t> wrappedLineEnds(const std::string& text, int width) {
    std::vector<std::size_t> ends;
    if (width <= 0) {
        return {text.size()};
    }
    std::size_t lineLength = 0;
    for (std::size_t i = 0; i < text.size(); ++i) {
        const char character = text[i];
        if (character == '\n') {
            if (ends.empty() || ends.back() != i) {
                ends.push_back(i);
            }
            lineLength = 0;
        } else if (character != '\r') {
            if (lineLength >= static_cast<std::size_t>(width)) {
                ends.push_back(i);
                lineLength = 0;
            }
            ++lineLength;
        }
    }
    if (ends.empty() || ends.back() != text.size()) {
        ends.push_back(text.size());
    }
    return ends;
}

std::size_t textPageRows(int rows, int columns) {
    int textHeader = 9;
    if (rows >= 23 && columns >= 40) {
        textHeader += std::min(12, rows - 20) + 2;
    }
    return static_cast<std::size_t>(
        std::max(1, rows - 4 - (textHeader + 2)));
}

UiSnapshot snapshot(const SharedState& state) {
    std::lock_guard<std::mutex> lock(state.mutex);
    return {state.decodedText, state.message, state.signal, state.saveMessage,
            state.followLive, state.textViewEnd};
}

void drawWaterfall(const rtty::AudioSpectrum::History& history,
                   int top, int height, int width, double lowHz, double highHz,
                   double centerHz, double halfSpan, bool colorsEnabled,
                   const WaterfallPalette& palette, float floorDb,
                   bool showPeaks, bool shaded, bool unicode) {
    if (height <= 0 || width <= 0) {
        return;
    }
    const auto cellColor = [&](const rtty::tui::WaterfallCell& cell) {
        short pair = 0;
        if (colorsEnabled) {
            if (shaded && palette.glyphColors) {
                pair = static_cast<short>(kFirstWaterfallGlyphPair + cell.intensity);
            } else if (!shaded && palette.filled) {
                pair = static_cast<short>(kFirstWaterfallPair + cell.intensity);
            } else {
                pair = cell.intensity < 7 ? palette.bluePair
                    : cell.intensity < 12 ? kPairInfo
                    : cell.intensity < 18 ? kPairActive
                    : cell.intensity < 22 ? kPairWarning : kPairError;
            }
        }
        return colorsEnabled ? COLOR_PAIR(pair) : 0;
    };
    const auto drawCell = [&](int row, int column, const rtty::tui::WaterfallCell& cell) {
        const auto color = cellColor(cell);
#ifdef MODEMY_WIDE_CURSES
        if (shaded && unicode) {
            const wchar_t glyph[] = {rtty::tui::waterfallShadeGlyph(cell.intensity), L'\0'};
            attron(color);
            mvaddnwstr(row, column, glyph, 1);
            attroff(color);
            return;
        }
#else
        (void)unicode;
#endif
        const char glyph = shaded ? rtty::tui::waterfallAsciiShade(cell.intensity)
            : palette.filled ? ' ' : cell.glyph;
        mvaddch(row, column, static_cast<chtype>(glyph) | color);
    };
    const int dataTop = top + (showPeaks ? 1 : 0);
    const int dataHeight = height - (showPeaks ? 1 : 0);
    for (int row = 0; row < dataHeight; ++row) {
        std::vector<float> magnitudes(static_cast<std::size_t>(width), -100.0F);
        if (static_cast<std::size_t>(row) < history.size()) {
            magnitudes = rtty::spectrumColumns(
                history[static_cast<std::size_t>(row)], kSampleRate,
                lowHz, highHz, static_cast<std::size_t>(width));
        }
        for (std::size_t column = 0; column < magnitudes.size(); ++column) {
            const auto cell = rtty::tui::waterfallCell(magnitudes[column], floorDb);
            drawCell(dataTop + row, 2 + static_cast<int>(column), cell);
        }
    }
    if (showPeaks && !history.empty()) {
        const auto latest = rtty::spectrumColumns(
            history.front(), kSampleRate, lowHz, highHz,
            static_cast<std::size_t>(width));
        const auto peaks = rtty::tui::waterfallPeakColumns(latest, floorDb);
        for (std::size_t column = 0; column < peaks.size(); ++column) {
            if (peaks[column]) {
                const auto cell = rtty::tui::waterfallCell(latest[column], floorDb);
                drawCell(top, 2 + static_cast<int>(column), cell);
            }
        }
    }
    const auto marker = [&](double frequency, char symbol) {
        if (frequency < lowHz || frequency > highHz) {
            return;
        }
        const int column = std::min(width - 1, static_cast<int>(
            (frequency - lowHz) / (highHz - lowHz) * width));
        const attr_t markerStyle =
            (colorsEnabled ? COLOR_PAIR(kPairWarning) : 0) | A_BOLD;
        attron(markerStyle);
        mvaddch(top + height - 1, 2 + column, symbol);
        attroff(markerStyle);
    };
    if (dataHeight > 0) {
        const int markerRow = top + height - 1;
        if (markerRow != top || !showPeaks) {
            marker(centerHz - halfSpan, '[');
            marker(centerHz + halfSpan, ']');
            marker(centerHz, '|');
        }
    }
}

void drawUi(const SharedState& state, const rtty::AudioCapture& capture,
            int selectedDevice, const rtty::ModemDescriptor& modem,
            bool signalLocked,
            double baudRate, double activeCenter,
            double rangeValue,
            bool reversePolarity, bool afcEnabled, bool colorsEnabled,
            const rtty::modems::psk::AfcStatus& pskAfc,
            const rtty::Squelch& squelch, const WaterfallPalette& palette,
            bool waterfallGuides, float waterfallFloorDb, bool showPeaks,
            bool shadedWaterfall, bool unicodeWaterfall,
            const std::string& callSign, std::uint64_t dialHz,
            const rtty::FlrigVfo* flrig, bool recording,
            const rtty::PskReporter* reporter) {
    const UiSnapshot current = snapshot(state);
    erase();
    int rows;
    int columns;
    getmaxyx(stdscr, rows, columns);
    const auto style = [colorsEnabled](short pair, attr_t emphasis = 0) {
        return (colorsEnabled ? COLOR_PAIR(pair) : 0) | emphasis;
    };
    const attr_t titleStyle = style(kPairTitle, A_BOLD);
    attron(titleStyle);
    std::string title = std::string(modem.receiveTitle) + "  |  " + rtty::kAppVersion;
    const auto titleWidth = static_cast<std::size_t>(std::max(0, columns - 4));
    if (reporter != nullptr) {
        const std::string indicator = reporter->active() ? " [PSKR ON]" : " [PSKR OFF]";
        if (indicator.size() <= titleWidth) {
            title.resize(std::min(title.size(), titleWidth - indicator.size()));
            title += indicator;
        } else {
            title = indicator.substr(0, titleWidth);
        }
    }
    mvaddnstr(0, 2, title.c_str(), static_cast<int>(titleWidth));
    attroff(titleStyle);
    const std::time_t now = std::time(nullptr);
    std::tm utc{};
    gmtime_r(&now, &utc);
    char clockText[32]{};
    std::strftime(clockText, sizeof(clockText), "%Y-%m-%d %H:%M:%S", &utc);
    const std::string clockLabel = std::string(clockText)
        + (callSign.empty() ? "" : " - " + callSign);
    const int clockColumn = std::max(
        (columns - static_cast<int>(clockLabel.size())) / 2,
        4 + static_cast<int>(title.size()));
    if (clockColumn >= 2 && clockColumn + static_cast<int>(clockLabel.size()) < columns - 2) {
        attron(style(kPairInfo, A_BOLD));
        mvaddnstr(0, clockColumn, clockLabel.c_str(), static_cast<int>(clockLabel.size()));
        attroff(style(kPairInfo, A_BOLD));
    }

    const char* listening = capture.active() ? "LISTENING"
        : (capture.requested() ? "STARTING" : "STOPPED");
    const short listeningPair = capture.active() ? kPairActive
        : (capture.requested() ? kPairWarning : kPairError);
    attron(style(listeningPair, A_BOLD));
    mvprintw(1, 2, "[%s]", listening);
    attroff(style(listeningPair, A_BOLD));

    constexpr int meterWidth = 10;
    constexpr double meterFloorDbfs = -40.0;
    const bool audioActive = capture.active();
    const double rmsAmplitude =
        audioActive ? capture.rmsAmplitude() : 0.0;
    const double rmsDbfs = rmsAmplitude > 0.0
        ? 20.0 * std::log10(rmsAmplitude) : meterFloorDbfs;
    const int filledSegments = audioActive
        ? std::clamp(static_cast<int>(std::lround(
              (rmsDbfs - meterFloorDbfs) / -meterFloorDbfs * meterWidth)),
              0, meterWidth)
        : 0;
    const bool clipping = capture.clipped();
    attron(style(kPairInfo, A_BOLD));
    mvaddstr(1, 17, "RMS");
    attroff(style(kPairInfo, A_BOLD));
    mvaddch(1, 23, '[');
    for (int segment = 0; segment < meterWidth; ++segment) {
        if (segment < filledSegments) {
            const short pair = clipping ? kPairError
                : (segment >= 8 ? kPairWarning : kPairActive);
            attron(style(pair, A_BOLD));
            mvaddch(1, 24 + segment, '#');
            attroff(style(pair, A_BOLD));
        } else {
            attron(style(kPairInfo));
            mvaddch(1, 24 + segment, '.');
            attroff(style(kPairInfo));
        }
    }
    mvaddch(1, 34, ']');
    if (!audioActive) {
        mvaddstr(1, 36, "-- dBFS");
    } else if (rmsAmplitude <= 0.0 || rmsDbfs < meterFloorDbfs) {
        mvaddstr(1, 36, "<-40 dBFS");
    } else {
        mvprintw(1, 36, "%5.1f dBFS", rmsDbfs);
    }
    if (clipping) {
        attron(style(kPairError, A_BOLD));
        mvaddstr(1, 48, "CLIP");
        attroff(style(kPairError, A_BOLD));
    }

    if (flrig && columns >= 66) {
        const auto meter = flrig->meter();
        std::string text = "--";
        int segments = 0;
        if (meter && meter->transmitting) {
            text = "TX";
        } else if (meter) {
            const auto reading = rtty::sMeterReading(meter->value);
            text = reading.label;
            segments = reading.segments;
        }
        attron(style(kPairInfo, A_BOLD));
        mvaddstr(1, 54, "S");
        attroff(style(kPairInfo, A_BOLD));
        attron(style(kPairActive, A_BOLD));
        const std::string line = columns >= 79 ? rtty::meterBar(segments) + " " + text : text;
        mvaddnstr(1, 56, line.c_str(), columns - 57);
        attroff(style(kPairActive, A_BOLD));
    }

    attron(style(kPairInfo, A_BOLD));
    mvaddstr(2, 2, "INPUT");
    mvaddstr(3, 2, flrig
        ? (flrig->vfo() == rtty::FlrigVfoId::A ? "VFO A" : "VFO B") : "VFO CFG");
    mvaddstr(4, 2, "MODE");
    const bool bandwidthMode = modem.family == rtty::ModemFamily::Psk
        || modem.family == rtty::ModemFamily::DominoEx
        || modem.family == rtty::ModemFamily::Thor
        || modem.family == rtty::ModemFamily::Olivia
        || modem.family == rtty::ModemFamily::Contestia
        || modem.family == rtty::ModemFamily::Mt63
        || modem.family == rtty::ModemFamily::Scamp
        || isSlotMonitor(modem.family);
    mvaddstr(5, 2, bandwidthMode ? "RANGE" : "TONES");
    mvaddstr(6, 2, "SIGNAL");
    mvaddstr(7, 2, "DETECTOR");
    attroff(style(kPairInfo, A_BOLD));
    attron(style(kPairActive, A_BOLD));
    const auto wavPath = capture.wavPath();
    const std::string inputLabel = wavPath.empty()
        ? deviceLabel(selectedDevice) : "WAV: " + wavPath;
    mvaddnstr(2, 11, inputLabel.c_str(),
              std::max(0, columns - 13));
    attroff(style(kPairActive, A_BOLD));
    const auto lastRigDialHz = flrig && dialHz == 0 ? flrig->lastFrequency()
        : std::nullopt;
    const short dialPair = flrig && dialHz == 0 ? kPairError : kPairActive;
    attron(style(dialPair, A_BOLD));
    if (dialHz == 0) {
        std::string label;
        if (lastRigDialHz) {
            std::ostringstream staleLabel;
            staleLabel << std::fixed << std::setprecision(6)
                << static_cast<double>(*lastRigDialHz) / 1000000.0
                << " MHz STALE: " << flrig->error();
            label = staleLabel.str();
        } else {
            label = flrig ? "FLRIG N/A: " + flrig->error() : "N/A";
        }
        mvaddnstr(3, 11, label.c_str(), std::max(0, columns - 13));
    } else {
        std::ostringstream label;
        label << std::fixed << std::setprecision(6)
              << static_cast<double>(dialHz) / 1000000.0 << " MHz";
        if (flrig) {
            const auto mode = flrig->mode();
            label << "  Rig: " << mode.value_or("N/A");
            if (!mode) label << " (" << flrig->modeError() << ')';
        }
        mvaddnstr(3, 11, label.str().c_str(), std::max(0, columns - 13));
    }
    attroff(style(dialPair, A_BOLD));
    attron(style(kPairInfo, A_BOLD));
    mvaddstr(4, 11, "Baud");
    mvaddstr(4, 23, "Center");
    const bool rttyMode = modem.family == rtty::ModemFamily::Rtty;
    mvaddnstr(4, 36, modem.rangeLabel.data(), 8);
    mvaddstr(4, 48, "Rev");
    attroff(style(kPairInfo, A_BOLD));
    attron(style(kPairActive, A_BOLD));
    mvprintw(4, 16, "%.2f", baudRate);
    mvprintw(4, 30, "%.0f", activeCenter);
    mvprintw(4, 42, bandwidthMode
        ? "%.1f" : "%.0f", rangeValue);
    mvprintw(4, 52, "%s",
             rttyMode ? (reversePolarity ? "On" : "Off") : "N/A");
    const double halfSpan = rtty::modemHalfSpan(modem, rangeValue);
    if (modem.family == rtty::ModemFamily::Ft8
            || modem.family == rtty::ModemFamily::Ft4) {
        mvaddstr(5, 11, "200 - 3000 Hz");
    } else if (modem.family == rtty::ModemFamily::Wspr) {
        mvaddstr(5, 11, "1250 - 1750 Hz");
    } else {
        mvprintw(5, 11, "%.1f - %.1f Hz",
                 activeCenter - halfSpan, activeCenter + halfSpan);
    }
    attroff(style(kPairActive, A_BOLD));

    const char* tone = current.signal.tone
            == rtty::modems::rtty::Tone::Mark ? "MARK"
        : (current.signal.tone == rtty::modems::rtty::Tone::Space
            ? "SPACE" : "NONE");
    const bool signalDetected = rttyMode
        ? current.signal.detected : signalLocked;
    const short signalPair = signalDetected
        ? kPairActive : kPairWarning;
    attron(style(signalPair, A_BOLD));
    const char* signalText = "WAITING FOR PREAMBLE";
    if (rttyMode) {
        signalText = current.signal.detected ? "DETECTED" : "NO SIGNAL";
    } else if (modem.family == rtty::ModemFamily::Ft8) {
        signalText = "FT8 SLOT MONITOR";
    } else if (modem.family == rtty::ModemFamily::Ft4) {
        signalText = "FT4 MONITOR";
    } else if (modem.family == rtty::ModemFamily::Wspr) {
        signalText = "WSPR-2 SLOT MONITOR";
    } else if (signalLocked) {
        signalText = modem.family == rtty::ModemFamily::Psk
            ? "CARRIER LOCKED" : "SYNC LOCKED";
    } else if (modem.family == rtty::ModemFamily::Olivia
            || modem.family == rtty::ModemFamily::Contestia) {
        signalText = "WAITING FOR BLOCK";
    }
    mvprintw(6, 11, "%s", signalText);
    attroff(style(signalPair, A_BOLD));
    if (rttyMode) {
        mvprintw(6, 23, "Mark/space power %.6f / %.6f",
                 current.signal.markPower, current.signal.spacePower);
    } else {
        mvaddnstr(6, 23, modem.signalDescription.data(),
                  std::max(0, columns - 25));
    }
    const short tonePair =
        current.signal.tone == rtty::modems::rtty::Tone::Mark
        ? kPairActive
        : (current.signal.tone == rtty::modems::rtty::Tone::Space
            ? kPairInfo : kPairWarning);
    attron(style(tonePair, A_BOLD));
    const bool pskMode = modem.family == rtty::ModemFamily::Psk;
    mvprintw(7, 11, "%s",
             rttyMode ? tone : pskMode ? "PSK" : modem.detectorDescription.data());
    attroff(style(tonePair, A_BOLD));
    if (rttyMode || pskMode) {
        const bool valid = audioActive && (rttyMode
            ? current.signal.tuningValid : pskAfc.tracking);
        const bool tracking = afcEnabled && audioActive && (rttyMode
            ? current.signal.afcTracking : pskAfc.tracking);
        const bool limited = rttyMode ? current.signal.afcLimited : pskAfc.limited;
        const double offset = rttyMode
            ? current.signal.frequencyOffsetHz : pskAfc.frequencyOffsetHz;
        const double correction = rttyMode
            ? current.signal.afcCorrectionHz : pskAfc.correctionHz;
        attron(style(tracking ? kPairActive : kPairInfo, A_BOLD));
        mvprintw(7, 23, "AFC %-5s", !afcEnabled ? "OFF"
                 : audioActive && limited ? "LIMIT"
                 : tracking ? "TRACK" : "WAIT");
        attroff(style(tracking ? kPairActive : kPairInfo, A_BOLD));
        if (valid) {
            std::string scale(11, '.');
            scale[5] = '|';
            const auto position = static_cast<std::size_t>(std::clamp(
                static_cast<int>(std::lround(
                    (offset + 40.0) / 8.0)), 0, 10));
            scale[position] = '^';
            mvprintw(7, 33, "[%s] %+5.1fHz", scale.c_str(),
                     offset);
        } else {
            mvaddstr(7, 33, "[ no estimate ]");
        }
        if (afcEnabled && audioActive) {
            mvprintw(7, 57, "corr %+5.1fHz", correction);
        }
    }

    const auto sql = squelch.status();
    const char* sqlState = !sql.enabled ? "OFF"
        : !audioActive ? "WAIT" : sql.referenceMissing ? "NO REF"
        : !sql.measurementValid ? "WAIT" : sql.open ? "OPEN" : "MUTED";
    const char* sqlMode = sql.mode == rtty::SquelchMode::Wideband ? "WIDE"
        : sql.mode == rtty::SquelchMode::Band ? "BAND" : "REL";
    attron(style(sql.enabled && audioActive && sql.open ? kPairActive : kPairInfo, A_BOLD));
    std::ostringstream sqlLabel;
    sqlLabel << "SQL " << sqlState << ' ' << sqlMode << " T:" << sql.threshold() << " L:";
    if (audioActive && sql.measurementValid) {
        sqlLabel << static_cast<int>(std::lround(sql.level));
    } else {
        sqlLabel << "--";
    }
    sqlLabel << (sql.mode == rtty::SquelchMode::Relative ? " dB" : " dBFS")
             << " s/m [/]";
    const bool sqlOpen = sql.enabled && audioActive && sql.measurementValid
        && !sql.referenceMissing && sql.open;
    const bool sqlMuted = sql.enabled && audioActive && sql.measurementValid
        && !sql.referenceMissing && !sql.open;
    const short sqlPair = sqlOpen ? kPairActive
        : sqlMuted ? kPairError : kPairInfo;
    attron(style(sqlPair, A_BOLD));
    mvaddnstr(8, 2, sqlLabel.str().c_str(), std::max(0, columns - 4));
    attroff(style(sqlPair, A_BOLD));

    int textHeader = 9;
    if (rows >= 23 && columns >= 40) {
        const int waterfallRows = std::min(12, rows - 20);
        const int overviewRows = waterfallRows / 2;
        const int fineRows = waterfallRows - overviewRows;
        const int width = columns - 4;
        const auto history = audioActive
            ? capture.spectrum() : rtty::AudioSpectrum::History{};
        const double fineLow = std::clamp(activeCenter - 250.0,
                                          0.0, kSampleRate / 2.0 - 500.0);
        attron(style(kPairInfo, A_BOLD));
        std::ostringstream overviewLabel;
        overviewLabel << "OVERVIEW "
            << (!shadedWaterfall ? "[classic] "
                : unicodeWaterfall ? "[shade UTF-8] " : "[shade ASCII] ");
        if (waterfallGuides) {
            overviewLabel << "0 | 1k | 2k | 3kHz  "
                << static_cast<int>(waterfallFloorDb) << "..-15dBFS  "
                << "new 0s / old 4s";
        } else {
            overviewLabel << "0-3000 Hz  | center  [ ] range";
        }
        mvaddnstr(textHeader, 2, overviewLabel.str().c_str(), width);
        attroff(style(kPairInfo, A_BOLD));
        drawWaterfall(history, textHeader + 1, overviewRows, width,
                      0.0, 3000.0, activeCenter, halfSpan, colorsEnabled, palette,
                      waterfallFloorDb, showPeaks, shadedWaterfall, unicodeWaterfall);
        textHeader += overviewRows + 1;
        attron(style(kPairInfo, A_BOLD));
        std::ostringstream fineLabel;
        if (waterfallGuides) {
            fineLabel << "FINE " << static_cast<int>(std::lround(fineLow))
                      << " | " << static_cast<int>(std::lround(fineLow + 250.0))
                      << " | " << static_cast<int>(std::lround(fineLow + 500.0))
                      << " Hz  " << static_cast<int>(waterfallFloorDb)
                      << "..-15dBFS  new 0s / old 4s";
        } else {
            fineLabel << "FINE " << static_cast<int>(std::lround(fineLow))
                      << "-" << static_cast<int>(std::lround(fineLow + 500.0))
                      << " Hz  | center  [ ] range";
        }
        mvaddnstr(textHeader, 2, fineLabel.str().c_str(), width);
        attroff(style(kPairInfo, A_BOLD));
        drawWaterfall(history, textHeader + 1, fineRows, width,
                      fineLow, fineLow + 500.0, activeCenter, halfSpan,
                      colorsEnabled, palette, waterfallFloorDb, showPeaks,
                      shadedWaterfall, unicodeWaterfall);
        textHeader += fineRows + 1;
    }

    mvhline(textHeader, 0, ACS_HLINE, columns);
    attron(style(kPairRx, A_BOLD));
    mvaddstr(textHeader, 2, "RX TEXT");
    attroff(style(kPairRx, A_BOLD));

    const int textTop = textHeader + 2;
    const int textBottom = std::max(textTop, rows - 4);
    const int textWidth = std::max(1, columns - 4);
    const std::size_t viewEnd = current.followLive
        ? current.text.size()
        : std::min(current.textViewEnd, current.text.size());
    if (!current.followLive) {
        const std::size_t newCharacters = current.text.size() - viewEnd;
        std::ostringstream scrollStatus;
        scrollStatus << "SCROLLBACK  " << newCharacters
                     << " new chars  End=live";
        attron(style(kPairWarning, A_BOLD));
        mvaddnstr(textHeader, 12, scrollStatus.str().c_str(),
                  std::max(0, columns - 14));
        attroff(style(kPairWarning, A_BOLD));
    }
    const auto lines = rtty::tui::wrappedRxLines(
        current.text, viewEnd, current.followLive, textWidth, callSign);
    const std::size_t visibleCount = static_cast<std::size_t>(
        std::max(0, textBottom - textTop));
    const std::size_t firstLine = lines.size() > visibleCount
        ? lines.size() - visibleCount : 0;
    for (std::size_t i = firstLine; i < lines.size(); ++i) {
        const int row = textTop + static_cast<int>(i - firstLine);
        if (row >= textBottom) {
            break;
        }
        for (std::size_t column = 0; column < lines[i].size();) {
            const auto marker = lines[i][column].marker;
            const bool ownCallsign = lines[i][column].ownCallsign;
            const short pair = marker == rtty::tui::RxMarker::Ft8 ? palette.slotMarkerPair
                : marker == rtty::tui::RxMarker::Rsid ? kPairWarning
                : ownCallsign ? kPairInfo : kPairRx;
            const std::size_t start = column;
            std::string text;
            while (column < lines[i].size() && lines[i][column].marker == marker
                    && lines[i][column].ownCallsign == ownCallsign) {
                text.push_back(lines[i][column++].character);
            }
            attron(style(pair, A_BOLD));
            mvaddnstr(row, 2 + static_cast<int>(start), text.c_str(),
                      static_cast<int>(text.size()));
            attroff(style(pair, A_BOLD));
        }
    }

    mvhline(rows - 4, 0, ACS_HLINE, columns);
    attron(style(kPairControls, A_BOLD));
    const std::string controls = std::string(rttyMode || pskMode ? "F1 AFC " : "")
        + "F2 RX F3 Clear F4 Input "
        + (modem.adjustableBaud ? "F5 Baud " : "")
        + (modem.adjustablePolarity ? "F6 Rev " : "")
        + "F7/8 10Hz  w Guides +/- dB  p Peaks  g Style";
    mvaddnstr(rows - 3, 2, controls.c_str(),
              std::max(0, columns - 4));
    mvaddnstr(rows - 2, 2,
              recording ? "Ctrl+L WAV Ctrl+E Stop recording F9 Copy F10 Quit F11 Save F12 Mode"
                        : "Ctrl+L WAV Ctrl+E Record F9 Copy F10 Quit F11 Save F12 Mode",
              std::max(0, columns - 4));
    attroff(style(kPairControls, A_BOLD));
    std::string error = capture.error();
    if (error.empty() && reporter != nullptr) error = reporter->error();
    const bool showError = !error.empty();
    const bool showListening = audioActive
        && current.status == "Opening audio input...";
    const std::string message = current.saveMessage ? current.status
        : showError ? error
        : (showListening ? "Audio input open - listening" : current.status);
    const short messagePair = showError ? kPairError
        : (showListening ? kPairActive : kPairWarning);
    attron(style(messagePair));
    mvaddnstr(rows - 1, 2, message.c_str(), columns - 4);
    attroff(style(messagePair));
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
                || !rtty::loadLayeredSettings(directory / "common.conf", directory / "rx.conf",
                                              settings, settingsFound, settingsError)) {
            std::cerr << settingsError << '\n';
            return 1;
        }
        options.deviceIndex = settings.deviceIndex;
        options.baudRate = settings.baudRate;
        options.centerFrequency = settings.centerFrequency;
        options.shift = settings.shift;
        options.reversePolarity = settings.reversePolarity;
    }
    if (!parseOptions(argc, argv, options, settings)) {
        return 2;
    }
    if (options.help) {
        return 0;
    }
    const rtty::ReporterConfig reporterConfig{
        settings.callSign, settings.reporterLocator, settings.reporterDialHz,
        !settings.flrigEndpoint.empty(), settings.reporterAntenna};
    std::string reporterError;
    if (settings.pskReporterEnabled
            && !rtty::validReporterConfig(reporterConfig, reporterError)) {
        std::cerr << reporterError << '\n';
        return 2;
    }

    std::signal(SIGPIPE, SIG_IGN);
    PaError error = Pa_Initialize();
    if (error != paNoError) {
        std::cerr << "Could not initialize PortAudio: "
                  << Pa_GetErrorText(error) << '\n';
        return 1;
    }
    PortAudioSession portAudioSession;

    const auto devices = inputDevices();
    if (options.listDevices) {
        printDevices(devices);
        return 0;
    }
    if (devices.empty() && options.wavPath.empty()) {
        std::cerr << "No audio input devices were found.\n";
        return 1;
    }

    int selectedDevice = options.deviceIndex < 0 ? 0 : options.deviceIndex;
    if (settingsFound && !options.deviceSpecified && options.wavPath.empty()) {
        std::vector<rtty::SettingsDevice> available;
        for (const auto& device : devices) {
            available.push_back({device.index, deviceLabel(device.index)});
        }
        if (!rtty::resolveSavedDevice(settings, available, selectedDevice, settingsError)) {
            std::cerr << settingsError << '\n';
            return 1;
        }
    }
    const bool deviceAvailable = std::any_of(
        devices.begin(), devices.end(), [selectedDevice](const InputDevice& device) {
            return device.index == selectedDevice;
        });
    const bool chooseInitialDevice = options.wavPath.empty() && !deviceAvailable && !settingsFound
        && !options.deviceSpecified;
    if (!deviceAvailable && options.wavPath.empty()) {
        if (!chooseInitialDevice) {
            std::cerr << "Invalid audio input device index: "
                      << selectedDevice << '\n';
            return 1;
        }
        if (!isatty(STDIN_FILENO) || !isatty(STDOUT_FILENO)) {
            std::cerr << "Audio input device 0 is unavailable; use --list-devices "
                         "and --device INDEX to select an input.\n";
            return 1;
        }
    }

    SharedState shared;
    const auto configureRsidReporting = [&shared](rtty::AudioCapture& input,
                                                  double centerFrequency) {
        input.setRsidCenterFrequency(centerFrequency);
        input.setRsidCallback([&shared](const rtty::rsid::Detection& detection) {
            std::ostringstream line;
            line << "\n[RSID found: " << detection.mode.name << " @ "
                 << std::fixed << std::setprecision(1)
                 << detection.centerFrequency << " Hz]\n";
            std::lock_guard<std::mutex> lock(shared.mutex);
            shared.decodedText += line.str();
            if (shared.decodedText.size() > kMaximumTextLength) {
                shared.decodedText.erase(0,
                    shared.decodedText.size() - kMaximumTextLength);
            }
            shared.followLive = true;
            shared.textViewEnd = 0;
            shared.message = "RSID found: " + std::string(detection.mode.name);
        });
    };
    int selectedModem = 0;
    bool reversePolarity = options.reversePolarity;
    bool afcEnabled = settingsFound && settings.afcEnabled;
    rtty::Squelch squelch(settingsFound && settings.squelchEnabled,
                          settings.squelchThresholdDbfs, settings.squelchMode,
                          settings.squelchBandThresholdDbfs,
                          settings.squelchRelativeThresholdDb);
    double rttyBaudRate = options.baudRate;
    const auto& modems = rtty::modemCatalog();
    if (settingsFound || settings.common.modem.has_value()) {
        const auto found = std::find_if(modems.begin(), modems.end(),
            [&settings](const rtty::ModemDescriptor& modem) {
                return modem.name == settings.modem;
            });
        if (found == modems.end()) {
            std::cerr << "Saved RX modem is unavailable: " << settings.modem << '\n';
            return 1;
        }
        selectedModem = static_cast<int>(found - modems.begin());
        if (!found->receiveSupported) {
            selectedModem = 0;
            shared.message = std::string(found->name) + " is TX-only; RX uses RTTY";
        }
    }
    const auto& initialModem = modems[static_cast<std::size_t>(selectedModem)];
    if (!options.wavPath.empty() && isSlotMonitor(initialModem.family)) {
        std::cerr << "WAV input is not yet supported for FT8, FT4 or WSPR slot monitors.\n";
        return 2;
    }
    const double initialHalfSpan = rtty::modemHalfSpan(initialModem, options.shift);
    if (!isSlotMonitor(initialModem.family)
            && (options.centerFrequency - initialHalfSpan <= 0.0
            || options.centerFrequency + initialHalfSpan >= kSampleRate / 2.0)) {
        std::cerr << "Selected RX modem tone range is outside audio limits.\n";
        return 2;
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
    std::unique_ptr<rtty::PskReporter> reporter;
    if (settings.pskReporterEnabled)
        reporter = std::make_unique<rtty::PskReporter>(reporterConfig);
    auto decoder = rtty::createReceiveModem(
        initialModem, {kSampleRate, rttyBaudRate, options.centerFrequency,
                    options.shift, reversePolarity});
    configureReceiveModem(*decoder, shared, initialModem, afcEnabled, squelch,
                          reporter.get(), settings.reporterDialHz, flrig.get());
    rtty::WavRecorder recorder;
    if (!options.recordPath.empty()) {
        std::string wavError;
        if (!recorder.start(options.recordPath, static_cast<int>(kSampleRate), wavError)) {
            std::cerr << wavError << '\n';
            return 1;
        }
    }
    auto capture = std::make_unique<rtty::AudioCapture>(
        *decoder, kSampleRate, squelch);
    capture->setRecorder(&recorder);
    configureRsidReporting(*capture, options.centerFrequency);
    capture->setSquelchBand(options.centerFrequency,
        isSlotMonitor(initialModem.family) ? 1500.0
            : initialHalfSpan + (initialModem.adjustableBaud
                ? rttyBaudRate : initialModem.fixedBaudRate) / 2.0);
    const bool unicodeWaterfall = supportsWaterfallUnicode();
    initscr();
    CursesSession cursesSession;
    cbreak();
    noecho();
    const bool colorsEnabled = initializeColors();
    const auto waterfallPalette = initializeWaterfallPalette(colorsEnabled);
    keypad(stdscr, TRUE);
    if (!rtty::tui::defineModifiedTuningKeys()) {
        shared.message = "Some modified arrow keys are unavailable in this terminal";
    }
    curs_set(0);
    timeout(100);

    if (chooseInitialDevice) {
        selectedDevice = chooseDevice(devices, -1);
        if (selectedDevice < 0) {
            std::cerr << "No audio input selected; receiver not started.\n";
            return 1;
        }
    }
    bool wasWavPlaying = false;
    if (!options.wavPath.empty()) {
        std::string wavError;
        if (!capture->startWav(options.wavPath, wavError)) {
            std::cerr << wavError << '\n';
            return 1;
        }
        shared.message = "Playing WAV input";
        wasWavPlaying = true;
    } else {
        capture->start(selectedDevice);
    }
    bool quit = false;
    bool waterfallGuides = true;
    bool showWaterfallPeaks = true;
    bool shadedWaterfall = false;
    float waterfallRangeDb = static_cast<float>(settings.waterfallRangeDb);
    double centerFrequency = options.centerFrequency;
    const std::array<double, 3> baudRates = {45.45, 50.0, 75.0};
    std::size_t baudPosition = 0;
    for (std::size_t i = 0; i < baudRates.size(); ++i) {
        if (std::abs(baudRates[i] - options.baudRate) < 0.01) {
            baudPosition = i;
            break;
        }
    }

    const auto effectiveCenter = [&]() {
        const auto& modem = modems[static_cast<std::size_t>(selectedModem)];
        if (modem.family == rtty::ModemFamily::Rtty && afcEnabled) {
            return static_cast<rtty::modems::rtty::RttyReceiveModem&>(*decoder)
                .effectiveCenterFrequency();
        }
        if (modem.family == rtty::ModemFamily::Psk) {
            return static_cast<rtty::modems::psk::ReceiveModem&>(*decoder)
                .effectiveCenterFrequency();
        }
        return centerFrequency;
    };

    const auto adjustCenter = [&](double offset) {
        const double adjustedCenter = effectiveCenter() + offset;
        const auto& modem = modems[static_cast<std::size_t>(selectedModem)];
        const double halfSpan = rtty::modemHalfSpan(modem, options.shift);
        const double lowerTone = adjustedCenter - halfSpan;
        const double upperTone = adjustedCenter + halfSpan;
        std::lock_guard<std::mutex> lock(shared.mutex);
        if (lowerTone <= 0.0 || upperTone >= kSampleRate / 2.0) {
            shared.message = "Center adjustment would put a tone out of range";
            return;
        }
        decoder->setCenterFrequency(adjustedCenter);
        centerFrequency = adjustedCenter;
        shared.signal = {};
        std::ostringstream message;
        message << "Audio center set to " << centerFrequency << " Hz";
        shared.message = message.str();
    };

    while (!quit) {
        if (wasWavPlaying && !capture->requested()) {
            std::lock_guard<std::mutex> lock(shared.mutex);
            shared.message = "WAV finished; F2 starts live input";
            wasWavPlaying = false;
        }
        const auto& modem = modems[static_cast<std::size_t>(selectedModem)];
        const bool rttyMode = modem.family == rtty::ModemFamily::Rtty;
        const bool pskMode = modem.family == rtty::ModemFamily::Psk;
        const double baudRate = rttyMode
            ? static_cast<rtty::modems::rtty::RttyReceiveModem&>(*decoder)
                  .baudRate()
            : modem.fixedBaudRate;
        const double activeCenter = effectiveCenter();
        capture->setRsidCenterFrequency(activeCenter);
        const auto pskAfc = pskMode
            ? static_cast<rtty::modems::psk::ReceiveModem&>(*decoder).afcStatus()
            : rtty::modems::psk::AfcStatus{};
        capture->setSquelchBand(activeCenter,
            isSlotMonitor(modem.family) ? 1500.0
                : rtty::modemHalfSpan(modem, options.shift) + baudRate / 2.0);
        const bool signalLocked =
            (modem.family == rtty::ModemFamily::Mfsk
                && static_cast<rtty::modems::mfsk::ReceiveModem&>(*decoder)
                       .synchronized())
            || (modem.family == rtty::ModemFamily::Psk
                && static_cast<rtty::modems::psk::ReceiveModem&>(*decoder)
                       .synchronized())
            || (modem.family == rtty::ModemFamily::DominoEx
                && static_cast<rtty::modems::dominoex::ReceiveModem&>(
                       *decoder).synchronized())
            || (modem.family == rtty::ModemFamily::Thor
                && static_cast<rtty::modems::thor::ReceiveModem&>(*decoder)
                       .synchronized())
            || (modem.family == rtty::ModemFamily::Mt63
                && static_cast<rtty::modems::mt63::ReceiveModem&>(*decoder)
                       .synchronized())
            || (modem.family == rtty::ModemFamily::Scamp
                && static_cast<rtty::modems::scamp::ReceiveModem&>(*decoder)
                       .synchronized())
            || ((modem.family == rtty::ModemFamily::Olivia
                 || modem.family == rtty::ModemFamily::Contestia)
                && static_cast<rtty::modems::olivia::ReceiveModem&>(
                       *decoder).synchronized());
        if (reporter != nullptr) {
            std::string rig;
            if (flrig) {
                const auto name = flrig->transceiver();
                rig = name.empty() ? "FLRig" : "FLRig " + name;
            }
            reporter->setStation(capture->active() && capture->wavPath().empty()
                                     && isSlotMonitor(modem.family), rig);
        }
        drawUi(shared, *capture, selectedDevice, modem, signalLocked,
               baudRate,
               activeCenter,
               rtty::modemRangeValue(modem, options.shift),
               reversePolarity, afcEnabled, colorsEnabled, pskAfc, squelch,
               waterfallPalette, waterfallGuides, -15.0F - waterfallRangeDb,
               showWaterfallPeaks, shadedWaterfall, unicodeWaterfall,
               settings.callSign, flrig ? flrig->frequency().value_or(0) : settings.reporterDialHz,
               flrig.get(),
               recorder.active(), reporter.get());
        const int key = getch();
        if (key != ERR && key != KEY_F(11)) {
            std::lock_guard<std::mutex> lock(shared.mutex);
            shared.saveMessage = false;
        }
        const int tuningStep = rtty::tui::tuningStep(key);
        if (tuningStep != 0) {
            if (isSlotMonitor(modem.family)) {
                std::lock_guard<std::mutex> lock(shared.mutex);
                shared.message = modem.family != rtty::ModemFamily::Wspr
                    ? (modem.family == rtty::ModemFamily::Ft4
                        ? "FT4 monitor scans the full audio passband"
                        : "FT8 monitor scans the full audio passband")
                    : "WSPR-2 monitor scans 1250-1750 Hz";
            } else {
                adjustCenter(tuningStep);
            }
            continue;
        }
        switch (key) {
        case 12: {
            if (isSlotMonitor(modem.family)) {
                std::lock_guard<std::mutex> lock(shared.mutex);
                shared.message = "WAV input is not yet supported for FT8, FT4 or WSPR";
            } else if (const auto path = rtty::tui::promptPath("Open WAV for RX")) {
                std::string wavError;
                const bool started = capture->startWav(*path, wavError);
                if (started) wasWavPlaying = true;
                std::lock_guard<std::mutex> lock(shared.mutex);
                shared.message = started ? "Playing WAV input" : wavError;
            }
            break;
        }
        case 5: {
            if (recorder.active()) {
                recorder.stop();
                std::lock_guard<std::mutex> lock(shared.mutex);
                shared.message = recorder.error().empty()
                    ? "WAV recording saved" : recorder.error();
            } else if (const auto path = rtty::tui::promptPath("Create RX WAV recording")) {
                std::string wavError;
                const bool started = recorder.start(*path, static_cast<int>(kSampleRate), wavError);
                std::lock_guard<std::mutex> lock(shared.mutex);
                shared.message = started ? "Recording RX audio" : wavError;
            }
            break;
        }
        case KEY_PPAGE:
        case KEY_UP: {
            int rows;
            int columns;
            getmaxyx(stdscr, rows, columns);
            const std::size_t pageRows = key == KEY_PPAGE
                ? textPageRows(rows, columns) : 1;
            std::lock_guard<std::mutex> lock(shared.mutex);
            const auto ends = wrappedLineEnds(
                shared.decodedText, std::max(1, columns - 4));
            const auto current = shared.followLive ? ends.end()
                : std::lower_bound(ends.begin(), ends.end(), shared.textViewEnd);
            const std::size_t currentEnd = shared.followLive ? ends.size()
                : static_cast<std::size_t>(current - ends.begin()) + 1;
            if (currentEnd > pageRows) {
                const std::size_t targetEnd = currentEnd - pageRows;
                shared.textViewEnd = ends[targetEnd - 1];
                shared.followLive = false;
            }
            break;
        }
        case KEY_NPAGE:
        case KEY_DOWN: {
            int rows;
            int columns;
            getmaxyx(stdscr, rows, columns);
            const std::size_t pageRows = key == KEY_NPAGE
                ? textPageRows(rows, columns) : 1;
            std::lock_guard<std::mutex> lock(shared.mutex);
            if (!shared.followLive) {
                const auto ends = wrappedLineEnds(
                    shared.decodedText, std::max(1, columns - 4));
                const auto current = std::lower_bound(
                    ends.begin(), ends.end(), shared.textViewEnd);
                const std::size_t currentEnd =
                    static_cast<std::size_t>(current - ends.begin()) + 1;
                const std::size_t targetEnd = std::min(
                    ends.size(), currentEnd + pageRows);
                if (targetEnd >= ends.size()) {
                    shared.followLive = true;
                    shared.textViewEnd = 0;
                } else {
                    shared.textViewEnd = ends[targetEnd - 1];
                }
            }
            break;
        }
        case KEY_HOME: {
            int rows;
            int columns;
            getmaxyx(stdscr, rows, columns);
            const std::size_t pageRows = textPageRows(rows, columns);
            std::lock_guard<std::mutex> lock(shared.mutex);
            const auto ends = wrappedLineEnds(
                shared.decodedText, std::max(1, columns - 4));
            shared.followLive = false;
            shared.textViewEnd = ends[std::min(pageRows, ends.size()) - 1];
            break;
        }
        case KEY_END: {
            std::lock_guard<std::mutex> lock(shared.mutex);
            shared.followLive = true;
            shared.textViewEnd = 0;
            break;
        }
        case 'w':
        case 'W':
            waterfallGuides = !waterfallGuides;
            break;
        case 'p':
        case 'P':
            showWaterfallPeaks = !showWaterfallPeaks;
            break;
        case 'g':
        case 'G': {
            shadedWaterfall = !shadedWaterfall;
            std::lock_guard<std::mutex> lock(shared.mutex);
            shared.message = !shadedWaterfall ? "Waterfall style: classic"
                : unicodeWaterfall ? "Waterfall style: shaded Unicode"
                : "Waterfall style: shaded ASCII fallback";
            break;
        }
        case '+':
        case '=':
            waterfallRangeDb = std::max(30.0F, waterfallRangeDb - 5.0F);
            break;
        case '-':
        case '_':
            waterfallRangeDb = std::min(100.0F, waterfallRangeDb + 5.0F);
            break;
        case 's':
        case 'S': {
            const bool enabled = !squelch.status().enabled;
            squelch.setEnabled(enabled);
            std::lock_guard<std::mutex> lock(shared.mutex);
            shared.message = enabled ? "Squelch enabled" : "Squelch disabled";
            break;
        }
        case 'm':
        case 'M': {
            const auto mode = squelch.status().mode;
            squelch.setMode(mode == rtty::SquelchMode::Wideband
                ? rtty::SquelchMode::Band
                : mode == rtty::SquelchMode::Band
                    ? rtty::SquelchMode::Relative : rtty::SquelchMode::Wideband);
            break;
        }
        case '[':
        case ']': {
            const int direction = key == ']' ? 1 : -1;
            const auto sql = squelch.status();
            const int threshold = std::clamp(sql.threshold() + direction,
                sql.mode == rtty::SquelchMode::Relative
                    ? rtty::kSquelchMinRelativeDb : rtty::kSquelchMinDbfs,
                sql.mode == rtty::SquelchMode::Relative
                    ? rtty::kSquelchMaxRelativeDb : rtty::kSquelchMaxDbfs);
            if (!squelch.setThreshold(threshold)) {
                std::lock_guard<std::mutex> lock(shared.mutex);
                shared.message = "Invalid squelch threshold";
            }
            break;
        }
        case KEY_F(1):
            if (rttyMode) {
                auto& rttyDecoder =
                    static_cast<rtty::modems::rtty::RttyReceiveModem&>(*decoder);
                if (afcEnabled) {
                    centerFrequency = rttyDecoder.effectiveCenterFrequency();
                    rttyDecoder.setCenterFrequency(centerFrequency);
                }
                afcEnabled = !afcEnabled;
                rttyDecoder.setAfcEnabled(afcEnabled);
                std::lock_guard<std::mutex> lock(shared.mutex);
                shared.signal = {};
                shared.message = afcEnabled ? "RTTY AFC enabled" : "RTTY AFC disabled";
            } else if (pskMode) {
                auto& pskDecoder =
                    static_cast<rtty::modems::psk::ReceiveModem&>(*decoder);
                afcEnabled = !afcEnabled;
                pskDecoder.setAfcEnabled(afcEnabled);
                centerFrequency = pskDecoder.effectiveCenterFrequency();
                std::lock_guard<std::mutex> lock(shared.mutex);
                shared.message = afcEnabled ? "PSK AFC enabled" : "PSK AFC disabled";
            } else {
                std::lock_guard<std::mutex> lock(shared.mutex);
                shared.message = "AFC is available for RTTY and PSK modes";
            }
            break;
        case KEY_F(10):
            quit = true;
            break;
        case KEY_F(2):
            if (capture->requested()) {
                capture->stop();
                wasWavPlaying = false;
                centerFrequency = effectiveCenter();
                decoder->setCenterFrequency(centerFrequency);
                std::lock_guard<std::mutex> lock(shared.mutex);
                shared.message = "Listening stopped";
            } else {
                if (devices.empty() || !std::any_of(devices.begin(), devices.end(),
                        [selectedDevice](const InputDevice& device) {
                            return device.index == selectedDevice;
                        })) {
                    std::lock_guard<std::mutex> lock(shared.mutex);
                    shared.message = "Select an available live input with F4";
                    break;
                }
                {
                    std::lock_guard<std::mutex> lock(shared.mutex);
                    shared.message = "Opening audio input...";
                }
                capture->start(selectedDevice);
            }
            break;
        case KEY_F(4):
            if (capture->requested()) {
                capture->stop();
                wasWavPlaying = false;
                centerFrequency = effectiveCenter();
                decoder->setCenterFrequency(centerFrequency);
            }
            selectedDevice = chooseDevice(devices, selectedDevice);
            if (selectedDevice >= 0) {
                std::lock_guard<std::mutex> lock(shared.mutex);
                shared.message = "Selected " + deviceLabel(selectedDevice);
            }
            break;
        case KEY_F(5):
            if (modem.adjustableBaud) {
                baudPosition = (baudPosition + 1) % baudRates.size();
                rttyBaudRate = baudRates[baudPosition];
                static_cast<rtty::modems::rtty::RttyReceiveModem&>(*decoder)
                    .setBaudRate(rttyBaudRate);
            } else {
                std::lock_guard<std::mutex> lock(shared.mutex);
                std::ostringstream message;
                message << modem.name << " uses its fixed "
                        << modem.fixedBaudRate << " baud rate";
                shared.message = message.str();
            }
            break;
        case KEY_F(6):
            if (modem.adjustablePolarity) {
                reversePolarity = !reversePolarity;
                static_cast<rtty::modems::rtty::RttyReceiveModem&>(*decoder)
                    .setReversePolarity(reversePolarity);
            } else {
                std::lock_guard<std::mutex> lock(shared.mutex);
                shared.message = "Polarity reversal is not available for "
                    + std::string(modem.name);
            }
            break;
        case KEY_F(3):
            {
                std::lock_guard<std::mutex> lock(shared.mutex);
                shared.decodedText.clear();
                shared.followLive = true;
                shared.textViewEnd = 0;
                shared.message = "RX buffer cleared";
            }
            break;
        case KEY_F(9):
            {
                std::string text;
                {
                    std::lock_guard<std::mutex> lock(shared.mutex);
                    text = shared.decodedText;
                }
                const bool copied = copyToClipboard(text);
                std::lock_guard<std::mutex> lock(shared.mutex);
                shared.message = copied
                    ? "RX buffer copied to clipboard"
                    : "Clipboard tool unavailable (pbcopy, wl-copy, xclip, or xsel)";
            }
            break;
        case KEY_F(11):
            {
                const std::string text = snapshot(shared).text;
                std::filesystem::path savedPath;
                std::string saveError;
                const bool saved = rtty::saveReceivedText(
                    directory, text, savedPath, saveError);
                std::lock_guard<std::mutex> lock(shared.mutex);
                shared.message = saved
                    ? "Saved ~/.modemy/" + savedPath.filename().string()
                    : "Save failed: " + saveError;
                shared.saveMessage = true;
            }
            break;
        case KEY_F(12):
            {
                std::vector<std::string> modemNames;
                std::vector<std::size_t> receiveModemIndexes;
                int selectedPosition = 0;
                for (std::size_t index = 0; index < modems.size(); ++index) {
                    if (!modems[index].receiveSupported) continue;
                    if (index == static_cast<std::size_t>(selectedModem))
                        selectedPosition = static_cast<int>(receiveModemIndexes.size());
                    modemNames.emplace_back(modems[index].name);
                    receiveModemIndexes.push_back(index);
                }
                const int position = rtty::tui::chooseModem(modemNames, selectedPosition);
                const int selection = position < 0 ? -1
                    : static_cast<int>(receiveModemIndexes[static_cast<std::size_t>(position)]);
                if (selection >= 0 && selection != selectedModem) {
                    if (capture->requested() && !capture->wavPath().empty()) {
                        std::lock_guard<std::mutex> lock(shared.mutex);
                        shared.message = "Stop WAV playback before changing modem";
                        break;
                    }
                    const auto& selected =
                        modems[static_cast<std::size_t>(selection)];
                    const double halfSpan =
                        rtty::modemHalfSpan(selected, options.shift);
                    const double nextCenter = effectiveCenter();
                    if (!isSlotMonitor(selected.family)
                            && (nextCenter - halfSpan <= 0.0
                                || nextCenter + halfSpan >= kSampleRate / 2.0)) {
                        std::lock_guard<std::mutex> lock(shared.mutex);
                        shared.message = std::string(selected.name)
                            + " tone range would exceed audio limits";
                        break;
                    }
                    const bool wasListening = capture->requested();
                    capture->stop();
                    centerFrequency = effectiveCenter();
                    if (!isSlotMonitor(selected.family)
                            && (centerFrequency - halfSpan <= 0.0
                                || centerFrequency + halfSpan >= kSampleRate / 2.0)) {
                        decoder->setCenterFrequency(centerFrequency);
                        if (wasListening) {
                            capture->start(selectedDevice);
                        }
                        std::lock_guard<std::mutex> lock(shared.mutex);
                        shared.signal = {};
                        shared.message = std::string(selected.name)
                            + " tone range would exceed audio limits";
                        break;
                    }
                    capture.reset();
                    decoder.reset();
                    selectedModem = selection;
                    decoder = rtty::createReceiveModem(
                        selected,
                        {kSampleRate, rttyBaudRate, centerFrequency,
                         options.shift, reversePolarity});
                    configureReceiveModem(*decoder, shared, selected, afcEnabled, squelch,
                                          reporter.get(), settings.reporterDialHz, flrig.get());
                    capture = std::make_unique<rtty::AudioCapture>(
                        *decoder, kSampleRate, squelch);
                    capture->setRecorder(&recorder);
                    configureRsidReporting(*capture, centerFrequency);
                    capture->setSquelchBand(centerFrequency,
                        isSlotMonitor(selected.family) ? 1500.0
                            : rtty::modemHalfSpan(selected, options.shift)
                                + (selected.adjustableBaud
                                    ? rttyBaudRate : selected.fixedBaudRate) / 2.0);
                    if (wasListening) {
                        capture->start(selectedDevice);
                    }
                    std::lock_guard<std::mutex> lock(shared.mutex);
                    shared.signal = {};
                    shared.message = std::string(selected.name)
                        + (selected.family == rtty::ModemFamily::Rtty
                            ? " modem selected"
                            : (selected.family == rtty::ModemFamily::Psk
                                ? " selected; waiting for PSK preamble"
                                : (selected.family == rtty::ModemFamily::DominoEx
                                    ? " selected; waiting for DominoEX header"
                                    : (selected.family == rtty::ModemFamily::Thor
                                        ? " selected; waiting for THOR preamble"
                            : (selected.family == rtty::ModemFamily::Ft8
                                ? " selected; monitoring FT8 slots"
                                : (selected.family == rtty::ModemFamily::Ft4
                                ? " selected; monitoring FT4 slots"
                                : (selected.family == rtty::ModemFamily::Wspr
                                ? " selected; monitoring WSPR-2 slots"
                                    : ((selected.family == rtty::ModemFamily::Olivia
                                        || selected.family == rtty::ModemFamily::Contestia)
                                        ? " selected; waiting for block"
                                        : " selected; waiting for tuning preamble"))))))));
                }
            }
            break;
        default:
            break;
        }
    }

    capture->stop();
    recorder.stop();
    centerFrequency = effectiveCenter();
    capture.reset();
    decoder.reset();
    cursesSession.close();
    if (reporter != nullptr) {
        const auto pending = reporter->stop();
        if (!reporter->error().empty()) std::cerr << reporter->error() << '\n';
        if (pending != 0) {
            std::cerr << "PSK Reporter: " << pending
                      << " unsent spot(s) discarded on exit\n";
        }
    }
    if (std::any_of(devices.begin(), devices.end(), [selectedDevice](const InputDevice& device) {
            return device.index == selectedDevice;
        })) {
        settings.deviceIndex = selectedDevice;
        settings.deviceLabel = deviceLabel(selectedDevice);
    }
    settings.modem = std::string(modems[static_cast<std::size_t>(selectedModem)].name);
    settings.baudRate = rttyBaudRate;
    settings.centerFrequency = centerFrequency;
    settings.shift = options.shift;
    settings.reversePolarity = reversePolarity;
    settings.afcEnabled = afcEnabled;
    settings.squelchEnabled = squelch.status().enabled;
    settings.squelchThresholdDbfs = squelch.status().thresholdDbfs;
    settings.squelchMode = squelch.status().mode;
    settings.squelchBandThresholdDbfs = squelch.status().bandThresholdDbfs;
    settings.squelchRelativeThresholdDb = squelch.status().relativeThresholdDb;
    settings.waterfallRangeDb = waterfallRangeDb;
    const bool saved = rtty::saveSettings(directory / "rx.conf", settings, settingsError);
    if (!saved) {
        std::cerr << "Could not save RX settings: " << settingsError << '\n';
        return 1;
    }
    if (!recorder.error().empty()) {
        std::cerr << recorder.error() << '\n';
        return 1;
    }
    return 0;
}
