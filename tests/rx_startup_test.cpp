#include <algorithm>
#include <cerrno>
#include <chrono>
#include <clocale>
#include <cmath>
#include <csignal>
#include <cstdlib>
#include <filesystem>
#include <fcntl.h>
#include <fstream>
#include <iostream>
#include <iterator>
#include <poll.h>
#include <string>
#include <sys/ioctl.h>
#include <sys/wait.h>
#include <thread>
#include <unistd.h>
#include <vector>
#include <sndfile.h>

#ifdef __APPLE__
#include <util.h>
#else
#include <pty.h>
#endif

namespace {

class Receiver {
public:
    Receiver(const char* executable, const std::filesystem::path& home,
             bool inputZero, bool invalidDevice = false, bool interactive = true,
             bool signal = false, const char* terminal = "xterm",
             const char* pskSignal = nullptr,
             const char* extraOption = nullptr,
             const char* extraValue = nullptr,
             const char* extraOption2 = nullptr,
             const char* extraValue2 = nullptr,
             const std::vector<std::string>& extraArguments = {},
             unsigned short columns = 120, unsigned short rows = 40,
             const char* locale = nullptr) {
        winsize size{};
        size.ws_row = rows;
        size.ws_col = columns;
        if (interactive) {
            pid_ = forkpty(&terminal_, nullptr, nullptr, &size);
        } else {
            int descriptors[2];
            if (pipe(descriptors) != 0) {
                return;
            }
            pid_ = fork();
            if (pid_ == 0) {
                close(descriptors[0]);
                const int input = open("/dev/null", O_RDONLY);
                if (input < 0 || dup2(input, STDIN_FILENO) < 0
                        || dup2(descriptors[1], STDOUT_FILENO) < 0
                        || dup2(descriptors[1], STDERR_FILENO) < 0) {
                    _exit(127);
                }
                close(input);
                close(descriptors[1]);
            } else {
                close(descriptors[1]);
                terminal_ = descriptors[0];
            }
        }
        if (pid_ == 0) {
            setenv("HOME", home.c_str(), 1);
            setenv("TERM", terminal, 1);
            if (locale != nullptr) {
                setenv("LC_ALL", locale, 1);
            }
            if (inputZero) {
                setenv("MODEMY_TEST_INPUT_ZERO", "1", 1);
            } else {
                unsetenv("MODEMY_TEST_INPUT_ZERO");
            }
            if (signal) {
                setenv("MODEMY_TEST_SIGNAL", "1", 1);
            } else {
                unsetenv("MODEMY_TEST_SIGNAL");
            }
            if (pskSignal != nullptr) {
                setenv("MODEMY_TEST_PSK", pskSignal, 1);
            } else {
                unsetenv("MODEMY_TEST_PSK");
            }
            std::vector<char*> arguments = {const_cast<char*>(executable)};
            if (invalidDevice) {
                arguments.push_back(const_cast<char*>("--device"));
                arguments.push_back(const_cast<char*>("0"));
            }
            if (extraOption != nullptr) {
                arguments.push_back(const_cast<char*>(extraOption));
                if (extraValue != nullptr) {
                    arguments.push_back(const_cast<char*>(extraValue));
                }
                if (extraOption2 != nullptr) {
                    arguments.push_back(const_cast<char*>(extraOption2));
                    if (extraValue2 != nullptr) arguments.push_back(const_cast<char*>(extraValue2));
                }
            }
            for (const auto& argument : extraArguments)
                arguments.push_back(const_cast<char*>(argument.c_str()));
            arguments.push_back(nullptr);
            execv(executable, arguments.data());
            _exit(127);
        }
    }

    ~Receiver() {
        if (pid_ > 0) {
            kill(pid_, SIGKILL);
            waitpid(pid_, nullptr, 0);
        }
        if (terminal_ >= 0) {
            close(terminal_);
        }
    }

    bool waitFor(const std::string& text,
                 std::chrono::seconds timeout = std::chrono::seconds(5)) {
        const auto deadline = std::chrono::steady_clock::now() + timeout;
        while (std::chrono::steady_clock::now() < deadline) {
            if (output_.find(text) != std::string::npos) {
                return true;
            }
            pollfd descriptor{terminal_, POLLIN, 0};
            const int ready = poll(&descriptor, 1, 100);
            if (ready > 0 && (descriptor.revents & POLLIN)) {
                char buffer[4096];
                const ssize_t count = read(terminal_, buffer, sizeof(buffer));
                if (count > 0) {
                    output_.append(buffer, static_cast<std::size_t>(count));
                }
            } else if (ready < 0 && errno != EINTR) {
                break;
            }
        }
        std::cerr << "Timed out waiting for: " << text << '\n'
                  << "Terminal output: " << output_ << '\n';
        return false;
    }

    bool send(const std::string& keys) {
        std::size_t offset = 0;
        while (offset < keys.size()) {
            const ssize_t count = write(terminal_, keys.data() + offset,
                                        keys.size() - offset);
            if (count < 0 && errno == EINTR) {
                continue;
            }
            if (count <= 0) {
                std::cerr << "Could not send receiver keys\n";
                return false;
            }
            offset += static_cast<std::size_t>(count);
        }
        return true;
    }

    void clearOutput() {
        output_.clear();
    }

    bool noTextFor(const std::string& text, std::chrono::milliseconds duration) {
        const auto deadline = std::chrono::steady_clock::now() + duration;
        while (std::chrono::steady_clock::now() < deadline) {
            pollfd descriptor{terminal_, POLLIN, 0};
            if (poll(&descriptor, 1, 25) > 0 && (descriptor.revents & POLLIN)) {
                char buffer[4096];
                const ssize_t count = read(terminal_, buffer, sizeof(buffer));
                if (count > 0) output_.append(buffer, static_cast<std::size_t>(count));
            }
            if (output_.find(text) != std::string::npos) return false;
        }
        return true;
    }

    bool textHasForeground(const std::string& text, int expected) const {
        const auto textPosition = output_.find(text);
        if (textPosition == std::string::npos) {
            return false;
        }
        int foreground = -1;
        for (std::size_t i = 0; i + 2 < textPosition; ++i) {
            if (output_[i] != '\033' || output_[i + 1] != '[') {
                continue;
            }
            std::vector<int> parameters;
            std::size_t end = i + 2;
            int value = 0;
            while (end < textPosition
                    && ((output_[end] >= '0' && output_[end] <= '9')
                        || output_[end] == ';')) {
                if (output_[end] == ';') {
                    parameters.push_back(value);
                    value = 0;
                } else {
                    value = value * 10 + (output_[end] - '0');
                }
                ++end;
            }
            if (end >= textPosition || output_[end] != 'm') {
                continue;
            }
            parameters.push_back(value);
            for (std::size_t p = 0; p < parameters.size(); ++p) {
                const int code = parameters[p];
                if ((code == 38 || code == 48) && p + 1 < parameters.size()) {
                    const int mode = parameters[++p];
                    p = std::min(parameters.size() - 1,
                                 p + (mode == 5 ? 1 : mode == 2 ? 3 : 0));
                } else if (code == 0 || code == 39) {
                    foreground = -1;
                } else if (code >= 30 && code <= 37) {
                    foreground = code - 30;
                }
            }
            i = end;
        }
        return foreground == expected;
    }

    bool exitsWith(int code) {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        while (std::chrono::steady_clock::now() < deadline) {
            int status = 0;
            const pid_t result = waitpid(pid_, &status, WNOHANG);
            if (result == pid_) {
                pid_ = -1;
                if (WIFEXITED(status) && WEXITSTATUS(status) == code) {
                    return true;
                }
                std::cerr << "Receiver exited with unexpected status " << status << '\n';
                return false;
            }
            if (result < 0 && errno != EINTR) {
                break;
            }
            pollfd descriptor{terminal_, POLLIN, 0};
            if (poll(&descriptor, 1, 10) > 0 && (descriptor.revents & POLLIN)) {
                char buffer[4096];
                const ssize_t count = read(terminal_, buffer, sizeof(buffer));
                if (count > 0) {
                    output_.append(buffer, static_cast<std::size_t>(count));
                }
            }
        }
        std::cerr << "Receiver did not exit; terminal output: " << output_ << '\n';
        return false;
    }

private:
    int terminal_ = -1;
    pid_t pid_ = -1;
    std::string output_;
};

std::string readFile(const std::filesystem::path& path) {
    std::ifstream input(path);
    return {std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
}

bool testPicker(const char* executable, const std::filesystem::path& home) {
    std::filesystem::create_directory(home);
    Receiver rx(executable, home, false);
    if (!rx.waitFor("Select audio input") || !rx.send("j\n")
            || !rx.waitFor("F9 Copy F10 Quit") || !rx.send("\033[21~")
            || !rx.exitsWith(0)) {
        return false;
    }
    const std::string settings = readFile(home / ".modemy" / "rx.conf");
    if (settings.find("device_index=2\n") == std::string::npos
            || settings.find("device_label=\"Input B (Fake Audio)\"\n")
                == std::string::npos) {
        std::cerr << "Chosen input was not saved\n";
        return false;
    }
    Receiver restored(executable, home, false);
    if (!restored.waitFor("F9 Copy F10 Quit") || !restored.send("\033[21~")
            || !restored.exitsWith(0)) {
        return false;
    }
    return readFile(home / ".modemy" / "rx.conf").find("device_index=2\n")
        != std::string::npos;
}

bool testCancel(const char* executable, const std::filesystem::path& home) {
    std::filesystem::create_directory(home);
    Receiver rx(executable, home, false);
    return rx.waitFor("Select audio input") && rx.send("\033")
        && rx.waitFor("No audio input selected") && rx.exitsWith(1)
        && !std::filesystem::exists(home / ".modemy" / "rx.conf");
}

bool testExistingDefault(const char* executable, const std::filesystem::path& home) {
    std::filesystem::create_directory(home);
    Receiver rx(executable, home, true);
    if (!rx.waitFor("VFO CFG") || !rx.waitFor("N/A")
            || !rx.waitFor("F9 Copy F10 Quit") || !rx.send("s")
            || !rx.waitFor("Squelch enabled") || !rx.send("]")
            || !rx.send("m") || !rx.waitFor("BAND") || !rx.send("]")
            || !rx.send("m") || !rx.waitFor("REL") || !rx.send("]]")
            || !rx.send("\033[21~") || !rx.exitsWith(0)) {
        return false;
    }
    const std::string settings = readFile(home / ".modemy" / "rx.conf");
    if (settings.find("device_index=0\n") == std::string::npos
        || settings.find("squelch_enabled=1\n") == std::string::npos
        || settings.find("squelch_threshold_dbfs=-39\n") == std::string::npos
        || settings.find("squelch_mode=relative\n") == std::string::npos
        || settings.find("squelch_band_threshold_dbfs=-39\n") == std::string::npos
        || settings.find("squelch_relative_threshold_db=8\n") == std::string::npos) {
        return false;
    }
    Receiver restored(executable, home, true);
    return restored.waitFor("REL") && restored.send("\033[21~")
        && restored.exitsWith(0);
}

bool testInvalidExplicitDevice(const char* executable, const std::filesystem::path& home) {
    std::filesystem::create_directory(home);
    Receiver rx(executable, home, false, true);
    return rx.waitFor("Invalid audio input device index: 0") && rx.exitsWith(1)
        && !std::filesystem::exists(home / ".modemy" / "rx.conf");
}

bool testNonInteractive(const char* executable, const std::filesystem::path& home) {
    std::filesystem::create_directory(home);
    Receiver rx(executable, home, false, false, false);
    return rx.waitFor("use --list-devices and --device INDEX")
        && rx.exitsWith(1)
        && !std::filesystem::exists(home / ".modemy" / "rx.conf");
}

bool testMissingSavedDevice(const char* executable, const std::filesystem::path& home) {
    std::filesystem::create_directories(home / ".modemy");
    const auto path = home / ".modemy" / "rx.conf";
    const std::string original =
        "modemy 3\n4 \"Missing (Fake Audio)\" \"RTTY\" 45.45 2210 170 0 35 0 \"\"\n";
    {
        std::ofstream config(path);
        config << original;
    }
    Receiver rx(executable, home, false);
    return rx.waitFor("Saved audio device is unavailable") && rx.exitsWith(1)
        && readFile(path) == original;
}

bool testSquelch(const char* executable, const std::filesystem::path& home) {
    std::filesystem::create_directories(home / ".modemy");
    {
        std::ofstream config(home / ".modemy" / "rx.conf");
        config << "modemy 6\ndevice_index=0\ndevice_label=\"Output only (Fake Audio)\"\n"
                  "modem=\"RTTY\"\nbaud_rate=45.45\ncenter_frequency=2210\n"
                  "shift=170\nreverse_polarity=0\noutput_level_percent=35\n"
                  "afc_enabled=0\nptt_port=\"\"\nsquelch_enabled=1\n"
                  "squelch_threshold_dbfs=-10\n";
    }
    Receiver rx(executable, home, true, false, true, true);
    if (!rx.waitFor("MUTED")) {
        return false;
    }
    std::this_thread::sleep_for(std::chrono::seconds(1));
    if (!rx.send("\033[23~") || !rx.waitFor("RX buffer is empty")
            || !rx.send("s") || !rx.waitFor("quelch disabled")) {
        return false;
    }
    std::this_thread::sleep_for(std::chrono::seconds(1));
    if (!rx.send("\033[23~") || !rx.waitFor("aved ~/.modemy/")) {
        return false;
    }
    std::string decoded;
    for (const auto& entry : std::filesystem::directory_iterator(home / ".modemy")) {
        if (entry.path().extension() == ".txt") {
            decoded += readFile(entry.path());
        }
    }
    if (decoded.find('Q') == std::string::npos) {
        std::cerr << "Disabled squelch did not allow decoded RTTY text\n";
        return false;
    }
    if (!rx.send("\033OR") || !rx.waitFor("RX buffer cleared")
            || !rx.send("s") || !rx.waitFor("quelch enabled")
            || !rx.send(std::string(20, '['))) {
        return false;
    }
    std::this_thread::sleep_for(std::chrono::seconds(1));
    if (!rx.send("\033[23~") || !rx.send("\033[21~") || !rx.exitsWith(0)) {
        return false;
    }
    int savedFiles = 0;
    for (const auto& entry : std::filesystem::directory_iterator(home / ".modemy")) {
        if (entry.path().extension() == ".txt" && readFile(entry.path()).find('Q')
                != std::string::npos) {
            ++savedFiles;
        }
    }
    if (savedFiles < 2) {
        std::cerr << "Open squelch did not allow decoded RTTY text\n";
        return false;
    }
    const std::string config = readFile(home / ".modemy" / "rx.conf");
    return config.find("squelch_enabled=1\n") != std::string::npos
        && config.find("squelch_threshold_dbfs=-30\n") != std::string::npos;
}

bool testRsidReport(const char* executable, const std::filesystem::path& home) {
    std::filesystem::create_directories(home / ".modemy");
    Receiver receiver(executable, home, true, false, true, false,
                      "xterm", "RSID");
    const std::string marker = "[RSID found: MFSK16 @ 2215.4 Hz]";
    if (!receiver.waitFor("RSID found: MFSK16")
            || !receiver.waitFor(marker)
            || !receiver.textHasForeground(marker, 3)
            || !receiver.send("\033[21~") || !receiver.exitsWith(0)) {
        std::cerr << "RX did not report a detected RSID in the text status\n";
        return false;
    }
    return true;
}

bool testRxDisplay(const char* executable, const std::filesystem::path& directory) {
    struct Terminal {
        const char* name;
        const char* quit;
        bool color;
    };
    const Terminal terminals[] = {
        {"xterm", "\033[21~", true},
        {"xterm-256color", "\033[21~", true},
        {"vt100", "\033Ox", false}
    };
    for (const auto& terminal : terminals) {
        const auto home = directory / terminal.name;
        std::filesystem::create_directories(home);
        Receiver receiver(executable, home, true, false, true, true, terminal.name);
        if (!receiver.waitFor("Q|")
                || (terminal.color && !receiver.textHasForeground("Q|", 2))
                || !receiver.send(terminal.quit) || !receiver.exitsWith(0)) {
            std::cerr << "Decoded RX text was not displayed correctly on "
                      << terminal.name << '\n';
            return false;
        }
    }
    return testRsidReport(executable, directory / "rsid");
}

bool testTunedSquelch(const char* executable, const std::filesystem::path& home,
                      const char* mode, const char* label) {
    std::filesystem::create_directories(home / ".modemy");
    {
        std::ofstream config(home / ".modemy" / "rx.conf");
        config << "modemy 7\ndevice_index=0\ndevice_label=\"Output only (Fake Audio)\"\n"
                  "modem=\"RTTY\"\nbaud_rate=45.45\ncenter_frequency=2210\n"
                  "shift=170\nreverse_polarity=0\noutput_level_percent=35\n"
                  "afc_enabled=0\nptt_port=\"\"\nsquelch_enabled=1\n"
                  "squelch_threshold_dbfs=-40\nsquelch_mode=" << mode
               << "\nsquelch_band_threshold_dbfs=-40\n"
                  "squelch_relative_threshold_db=6\n";
    }
    Receiver rx(executable, home, true, false, true, true);
    if (!rx.waitFor(label) || !rx.waitFor("OPEN")) {
        return false;
    }
    std::this_thread::sleep_for(std::chrono::seconds(1));
    if (!rx.send("\033[23~") || !rx.waitFor("aved ~/.modemy/")) {
        return false;
    }
    rx.clearOutput();
    std::string retune;
    for (int i = 0; i < 10; ++i) {
        retune += "\033[1;5C";
    }
    if (!rx.send(retune) || !rx.waitFor("MUTED")
            || !rx.send("\033[21~") || !rx.exitsWith(0)) {
        return false;
    }
    for (const auto& entry : std::filesystem::directory_iterator(home / ".modemy")) {
        if (entry.path().extension() == ".txt"
                && readFile(entry.path()).find('Q') != std::string::npos) {
            return true;
        }
    }
    std::cerr << label << " squelch did not pass decoded RTTY text\n";
    return false;
}

bool testPskAfc(const char* executable, const std::filesystem::path& home,
                const char* mode, const char* baud) {
    std::filesystem::create_directories(home / ".modemy");
    {
        std::ofstream config(home / ".modemy" / "rx.conf");
        config << "modemy 6\ndevice_index=0\ndevice_label=\"Output only (Fake Audio)\"\n"
                  "modem=\"" << mode << "\"\nbaud_rate=45.45\ncenter_frequency=2210\n"
                  "shift=170\nreverse_polarity=0\noutput_level_percent=35\n"
                  "afc_enabled=0\nptt_port=\"\"\nsquelch_enabled=0\n"
                  "squelch_threshold_dbfs=-40\n";
    }
    Receiver rx(executable, home, true, false, true, false, "xterm", baud);
    if (!rx.waitFor("F1 AFC") || !rx.send("\033OP")
            || !rx.waitFor("PSK AFC enabled") || !rx.waitFor("TRACK")) {
        return false;
    }
    std::this_thread::sleep_for(std::chrono::seconds(1));
    if (!rx.send("\033[23~") || !rx.waitFor("aved ~/.modemy/")
            || !rx.send("\033[21~") || !rx.exitsWith(0)) {
        return false;
    }
    const std::string config = readFile(home / ".modemy" / "rx.conf");
    const std::string prefix = "center_frequency=";
    const auto position = config.find(prefix);
    if (position == std::string::npos
            || std::abs(std::stod(config.substr(position + prefix.size())) - 2222.0) > 3.0
            || config.find("afc_enabled=1\n") == std::string::npos) {
        std::cerr << mode << " AFC did not save its corrected center and enabled state\n";
        return false;
    }
    bool received = false;
    for (const auto& entry : std::filesystem::directory_iterator(home / ".modemy")) {
        if (entry.path().extension() == ".txt"
                && readFile(entry.path()).find('Q') != std::string::npos) {
            received = true;
        }
    }
    if (!received) {
        std::cerr << mode << " AFC did not pass received text\n";
        return false;
    }
    Receiver restored(executable, home, true, false, true, false, "xterm", baud);
    if (!restored.waitFor("F1 AFC") || !restored.send("\033OP")
            || !restored.waitFor("PSK AFC disabled")
            || !restored.send("\033[21~") || !restored.exitsWith(0)) {
        return false;
    }
    const std::string disabled = readFile(home / ".modemy" / "rx.conf");
    const auto disabledPosition = disabled.find(prefix);
    return disabledPosition != std::string::npos
        && std::abs(std::stod(disabled.substr(disabledPosition + prefix.size())) - 2222.0) < 3.0
        && disabled.find("afc_enabled=0\n") != std::string::npos;
}

bool testScampTx(const char* executable, const std::filesystem::path& directory) {
    for (bool rsidEnabled : {false, true}) {
        const auto home = directory / (rsidEnabled ? "scamp-rsid" : "scamp");
        std::filesystem::create_directories(home / ".modemy");
        {
            std::ofstream config(home / ".modemy" / "tx.conf");
            config << "modemy 6\ndevice_index=0\n"
                      "device_label=\"Output only (Fake Audio)\"\n"
                      "modem=\"RTTY\"\nbaud_rate=45.45\n"
                      "center_frequency=2210\nshift=170\nreverse_polarity=0\n"
                      "output_level_percent=35\nafc_enabled=0\nptt_port=\"\"\n"
                      "squelch_enabled=0\nsquelch_threshold_dbfs=-40\n";
        }
        Receiver tx(executable, home, true);
        if (!tx.waitFor("F10 Quit")
                || (rsidEnabled && (!tx.send("\016")
                    || !tx.waitFor("RSID enabled for the next")))
                || !tx.send("\033[24~") || !tx.waitFor("Select modem")) {
            return false;
        }
        for (int i = 0; i < 7; ++i) {
            if (!tx.send("\033OB")) return false;
        }
        if (!tx.send("\n") || !tx.waitFor("SCAMPFSK selected")
                || (rsidEnabled && !tx.waitFor("(unavailable)"))) return false;
        tx.clearOutput();
        if (!tx.send("\033OQ")
                || !tx.waitFor(rsidEnabled ? "transmitting; RSID unavailable"
                                           : "transmitting; typed text")
                || !tx.send("\033OQ")) {
            return false;
        }
        if (!tx.send("\033[21~") || !tx.exitsWith(0)) return false;
        const auto saved = readFile(home / ".modemy" / "tx.conf");
        if (saved.find(rsidEnabled ? "tx_rsid_enabled=1\n" : "tx_rsid_enabled=0\n")
                == std::string::npos) {
            std::cerr << "SCAMP TX changed the saved RSID setting\n";
            return false;
        }
        if (rsidEnabled) {
            Receiver restored(executable, home, true);
            if (!restored.waitFor("F10 Quit") || !restored.send("\033OQ")
                    || !restored.waitFor("transmitting; RSID unavailable")
                    || !restored.send("\033OQ") || !restored.send("\033[21~")
                    || !restored.exitsWith(0)) return false;
        }
    }
    return true;
}

bool testTxAdifLog(const char* executable, const std::filesystem::path& home) {
    std::filesystem::create_directories(home / ".modemy");
    {
        std::ofstream common(home / ".modemy" / "common.conf");
        common << "modemy-common 1\ncall_sign=\"K1ABC\"\n"
                  "reporter_dial_hz=14074000\ncenter_frequency=1500\n";
    }
    const auto path = home / ".modemy" / "log.adi";
    Receiver tx(executable, home, true);
    if (!tx.waitFor("Contact: -") || !tx.send("\004") || !tx.waitFor("Enter saves")
            || !tx.send("\n") || !tx.waitFor("callsign is required")
            || !tx.send("m0abc/p\n") || !tx.waitFor("Log QSO:")
            || !tx.waitFor("14.075500 MHz (USB")
            || !tx.send("\033") || !tx.waitFor("logging cancelled")
            || std::filesystem::exists(path)) return false;
    tx.clearOutput();
    if (!tx.send("\004") || !tx.waitFor("Log QSO:") || !tx.send("\n")
            || !tx.waitFor("saved to log.adi")) return false;
    const std::string first = readFile(path);
    if (first.find("<CALL:7>M0ABC/P") == std::string::npos
            || first.find("<MODE:4>RTTY") == std::string::npos
            || first.find("<FREQ:9>14.075500") == std::string::npos
            || first.find("<EOR>") == std::string::npos) return false;
    tx.clearOutput();
    if (!tx.send("\033OQ") || !tx.waitFor("transmitting; typed text")
            || !tx.send("\004") || !tx.waitFor("Log QSO:")
            || !tx.send("\n") || !tx.waitFor("saved to log.adi")
            || !tx.send("\033OQ") || !tx.waitFor("Transmission stopped")) return false;
    const std::string second = readFile(path);
    const auto end = second.find("<EOR>");
    if (end == std::string::npos || second.find("<EOR>", end + 5) == std::string::npos)
        return false;
    tx.clearOutput();
    if (!tx.send("\033OQ") || !tx.waitFor("transmitting; typed text")
            || !tx.send("\004") || !tx.waitFor("Log QSO:")
            || !tx.send("\033OQ") || !tx.waitFor("Transmission stopped")
            || !tx.send("\n") || !tx.waitFor("saved to log.adi")) return false;
    {
        std::ofstream damaged(path);
        damaged << "<CALL:5>N1ABC";
    }
    tx.clearOutput();
    if (!tx.send("\004") || !tx.waitFor("Log QSO:") || !tx.send("\n")
            || !tx.waitFor("no complete final record")
            || readFile(path) != "<CALL:5>N1ABC"
            || !tx.send("\033") || !tx.send("\033[21~") || !tx.exitsWith(0))
        return false;

    const auto noDial = home / "no-dial";
    std::filesystem::create_directories(noDial);
    Receiver withoutFrequency(executable, noDial, true);
    if (!withoutFrequency.waitFor("Contact: -") || !withoutFrequency.send("\004")
            || !withoutFrequency.waitFor("Enter saves") || !withoutFrequency.send("n1abc\n")
            || !withoutFrequency.waitFor("not set (omitted)")
            || !withoutFrequency.send("\n") || !withoutFrequency.waitFor("QSO saved")
            || !withoutFrequency.send("\033[21~") || !withoutFrequency.exitsWith(0))
        return false;
    return readFile(noDial / ".modemy" / "log.adi").find("<FREQ:") == std::string::npos;
}

bool testTxClosingTemplate(const char* executable, const std::filesystem::path& home) {
    std::filesystem::create_directories(home / ".modemy");
    {
        std::ofstream common(home / ".modemy" / "common.conf");
        common << "modemy-common 1\ncall_sign=\"K1ABC\"\n";
    }
    Receiver tx(executable, home, true);
    if (!tx.waitFor("Contact: -") || !tx.send("HELLO\020")
            || !tx.waitFor("Closing template added to TX buffer")
            || !tx.waitFor(" btu de K1ABC k")
            || !tx.noTextFor("transmitting; typed text", std::chrono::milliseconds(200)))
        return false;
    tx.clearOutput();
    if (!tx.send("\002") || !tx.waitFor("Sign-off template added to TX buffer")
            || !tx.waitFor("73 de K1ABC sk")
            || !tx.noTextFor("transmitting; typed text", std::chrono::milliseconds(200)))
        return false;
    tx.clearOutput();
    if (!tx.send("\001") || !tx.waitFor("cq cq cq")
            || !tx.waitFor("de K1ABC K1ABC pse k")
            || !tx.noTextFor("transmitting; typed text", std::chrono::milliseconds(200)))
        return false;
    tx.clearOutput();
    if (!tx.send("\033OR") || !tx.waitFor("TX buffer cleared")
            || !tx.send("\013") || !tx.waitFor("Enter saves")
            || !tx.send("m0abc/p\n") || !tx.waitFor("M0ABC/P")
            || !tx.send("\033OQ") || !tx.waitFor("transmitting; typed text")
            || !tx.send("\020") || !tx.waitFor("btu M0ABC/P de K1ABC k")
            || !tx.waitFor("Finishing queued text")
            || !tx.waitFor("Transmission finished; audio output closed")) return false;
    tx.clearOutput();
    if (!tx.send("\033OQ") || !tx.waitFor("transmitting; typed text")
            || !tx.send("\002") || !tx.waitFor("73 M0ABC/P de K1ABC sk")
            || !tx.waitFor("Finishing queued text")
            || !tx.waitFor("Transmission finished; audio output closed")) return false;
    {
        std::ofstream output(home / ".modemy" / "qso-signoff.conf");
        output << "thanks $otherCallsign de $myCallsign sk\n";
    }
    tx.clearOutput();
    if (!tx.send("\002") || !tx.waitFor("thanks M0ABC/P de K1ABC sk")
            || !tx.waitFor("Sign-off template added to TX buffer")) return false;
    {
        std::ofstream output(home / ".modemy" / "qso-signoff.conf");
        output << "$unknown";
    }
    tx.clearOutput();
    if (!tx.send("\002") || !tx.waitFor("Unknown sign-off template variable")) return false;
    {
        std::ofstream output(home / ".modemy" / "qso-cq.conf");
        output << "cq de $myCallsign k\n";
    }
    tx.clearOutput();
    if (!tx.send("\033OR") || !tx.waitFor("TX buffer cleared")
            || !tx.send("\033OQ") || !tx.waitFor("transmitting; typed text")
            || !tx.send("\001") || !tx.waitFor("cq de K1ABC k")
            || !tx.waitFor("Finishing queued text")
            || !tx.waitFor("Transmission finished; audio output closed")) return false;
    {
        std::ofstream output(home / ".modemy" / "qso-cq.conf");
        output << "$unknown";
    }
    tx.clearOutput();
    if (!tx.send("\001") || !tx.waitFor("Unknown CQ template variable")) return false;
    {
        std::ofstream output(home / ".modemy" / "qso-templates.conf");
        output << "73 $otherCallsign de $myCallsign kn\n";
    }
    tx.clearOutput();
    if (!tx.send("\020") || !tx.waitFor("73 M0ABC/P de K1ABC kn")
            || !tx.waitFor("Closing template added to TX buffer")) return false;
    {
        std::ofstream output(home / ".modemy" / "qso-templates.conf");
        output << "$unknown";
    }
    tx.clearOutput();
    if (!tx.send("\020") || !tx.waitFor("Unknown closing template variable")) return false;
    {
        std::ofstream output(home / ".modemy" / "qso-templates.conf");
        output << "de $myCallsign ^";
    }
    tx.clearOutput();
    if (!tx.send("\033OQ") || !tx.waitFor("transmitting; typed text")
            || !tx.send("\020") || !tx.waitFor("not valid for this mode")
            || !tx.noTextFor("Finishing queued text", std::chrono::milliseconds(200))
            || !tx.send("\033OQ") || !tx.waitFor("Transmission stopped")
            || !tx.send("\033[21~") || !tx.exitsWith(0)) return false;

    const auto missingHome = home / "missing-call";
    std::filesystem::create_directories(missingHome);
    Receiver missing(executable, missingHome, true);
    return missing.waitFor("Contact: -") && missing.send("\020")
        && missing.waitFor("Configure your callsign")
        && missing.send("\033[21~") && missing.exitsWith(0);
}

bool testTxBeacon(const char* executable, const std::filesystem::path& home) {
    std::filesystem::create_directories(home / ".modemy");
    {
        std::ofstream common(home / ".modemy" / "common.conf");
        common << "modemy-common 1\ncall_sign=\"K1ABC\"\n";
    }
    Receiver tx(executable, home, true, false, true, false, "xterm", nullptr,
                "--beacon-seconds", "3", "--baud", "75");
    if (!tx.waitFor("Type a message") || !tx.send("HELLO\030")
            || !tx.waitFor("Clear the TX buffer before enabling beacon")
            || !tx.send("\033OR") || !tx.waitFor("TX buffer cleared")
            || !tx.send("\030") || !tx.waitFor("beacon de K1ABC K1ABC")
            || !tx.waitFor("Beacon sent; waiting 3 seconds")
            || !tx.waitFor("BEACON WAIT 3s")) return false;
    tx.clearOutput();
    // Curses updates just the countdown digit after its first display.
    if (!tx.waitFor("\033[2;16H")) return false;
    if (!tx.send("\030") || !tx.waitFor("disabled")) return false;
    tx.clearOutput();
    if (!tx.noTextFor("BEACON", std::chrono::milliseconds(1300))
            || !tx.send("\030") || !tx.waitFor("BEACON TX")
            || !tx.waitFor("Beacon sent; waiting 3 seconds")) return false;
    {
        std::ofstream output(home / ".modemy" / "qso-beacon.conf");
        output << "cq de $myCallsign k\n";
    }
    tx.clearOutput();
    if (!tx.noTextFor("BEACON TX", std::chrono::milliseconds(750))
            || !tx.waitFor("BEACON TX")
            || !tx.waitFor("cq de K1ABC k")) return false;
    tx.clearOutput();
    if (!tx.send("\033OQ") || !tx.waitFor("disabled")) return false;
    tx.clearOutput();
    if (!tx.noTextFor("BEACON", std::chrono::milliseconds(1300)))
        return false;
    {
        std::ofstream output(home / ".modemy" / "qso-beacon.conf");
        output << "$unknown";
    }
    tx.clearOutput();
    if (!tx.send("\033OR") || !tx.waitFor("TX buffer cleared")
            || !tx.send("\030") || !tx.waitFor("Unknown beacon template variable")
            || !tx.noTextFor("BEACON TX", std::chrono::milliseconds(1300))
            || !tx.send("\033[21~") || !tx.exitsWith(0)) return false;
    Receiver restart(executable, home, true, false, true, false, "xterm", nullptr,
                     "--beacon-seconds", "1");
    if (!restart.waitFor("Type a message")
            || !restart.noTextFor("BEACON TX", std::chrono::milliseconds(1300))
            || !restart.send("\033[21~") || !restart.exitsWith(0)) return false;

    const auto limitHome = home / "limit";
    std::filesystem::create_directories(limitHome / ".modemy");
    {
        std::ofstream common(limitHome / ".modemy" / "common.conf");
        common << "modemy-common 1\ncall_sign=\"K1ABC\"\n";
    }
    Receiver limited(executable, limitHome, true, false, true, false, "xterm", nullptr,
                     "--beacon-seconds", "1", "--tot-minutes", "0.0001");
    if (!limited.waitFor("Type a message") || !limited.send("\030")
            || !limited.waitFor("Time-on-transmit limit reached")) return false;
    limited.clearOutput();
    if (!limited.noTextFor("BEACON TX", std::chrono::milliseconds(1300))
            || !limited.send("\033[21~") || !limited.exitsWith(0)) return false;

    const auto pttHome = home / "ptt-error";
    std::filesystem::create_directories(pttHome / ".modemy");
    {
        std::ofstream common(pttHome / ".modemy" / "common.conf");
        common << "modemy-common 1\ncall_sign=\"K1ABC\"\n";
        std::ofstream config(pttHome / ".modemy" / "tx.conf");
        config << "modemy 6\ndevice_index=0\ndevice_label=\"Output only (Fake Audio)\"\n"
                  "modem=\"RTTY\"\nbaud_rate=45.45\ncenter_frequency=2210\n"
                  "shift=170\nreverse_polarity=0\noutput_level_percent=35\n"
                  "afc_enabled=0\nptt_port=\"/dev/modemy-nonexistent-ptt\"\n"
                  "squelch_enabled=0\nsquelch_threshold_dbfs=-40\n";
    }
    Receiver pttFailure(executable, pttHome, true, false, true, false, "xterm", nullptr,
                        "--beacon-seconds", "1");
    if (!pttFailure.waitFor("Type a message") || !pttFailure.send("\030")
            || !pttFailure.waitFor("Cannot open PTT port")) return false;
    pttFailure.clearOutput();
    if (!pttFailure.noTextFor("BEACON TX", std::chrono::milliseconds(1300))
            || !pttFailure.send("\033[21~") || !pttFailure.exitsWith(0)) return false;

    Receiver invalid(executable, home, true, false, false, false, "xterm", nullptr,
                     "--beacon-seconds", "1x");
    return invalid.waitFor("Invalid beacon interval") && invalid.exitsWith(2);
}

bool testTxPttUi(const char* executable, const std::filesystem::path& home) {
    std::filesystem::create_directories(home / ".modemy");
    {
        std::ofstream config(home / ".modemy" / "tx.conf");
        config << "modemy 6\ndevice_index=0\ndevice_label=\"Output only (Fake Audio)\"\n"
                  "modem=\"RTTY\"\nbaud_rate=45.45\ncenter_frequency=2210\n"
                  "shift=170\nreverse_polarity=0\noutput_level_percent=35\n"
                  "afc_enabled=0\nptt_port=\"/test/fake-ptt\"\n"
                  "squelch_enabled=0\nsquelch_threshold_dbfs=-40\n";
    }
    Receiver tx(executable, home, true);
    if (!tx.waitFor("PTT RTS") || tx.textHasForeground("PTT RTS", 1)
            || !tx.send("\033OQ") || !tx.waitFor("PTT KEYED")
            || !tx.textHasForeground("PTT KEYED", 1)) {
        std::cerr << "TX PTT indicator did not display keyed state in red\n";
        return false;
    }
    tx.clearOutput();
    if (!tx.send("\033OQ") || !tx.waitFor("PTT RTS")
            || tx.textHasForeground("PTT RTS", 1)
            || !tx.waitFor("Transmission stopped")
            || !tx.send("\033[21~") || !tx.exitsWith(0)) {
        std::cerr << "TX PTT indicator did not return to its unkeyed state\n";
        return false;
    }
    return true;
}

bool createWav(const std::filesystem::path& path);

bool testTxWspr(const char* executable, const std::filesystem::path& home) {
    std::filesystem::create_directories(home / ".modemy");
    {
        std::ofstream common(home / ".modemy" / "common.conf");
        common << "modemy-common 1\ncall_sign=\"AJ4VD\"\n"
                  "reporter_locator=\"EL89\"\nmodem=\"WSPR-2 TX\"\n";
    }
    Receiver tx(executable, home, true, false, true, false, "xterm", nullptr,
                "--center", "1500", "--wspr-dbm", "3");
    if (!tx.waitFor("AJ4VD EL89 3 dBm") || !tx.send("\033OQ")
            || !tx.waitFor("WSPR RX") || !tx.send("A")
            || !tx.waitFor("Stop WSPR with F2") || !tx.send("\033OQ")
            || !tx.waitFor("WSPR stopped") || !tx.send("\033[21~")
            || !tx.exitsWith(0)) return false;
    Receiver missing(executable, home, true, false, true, false, "xterm", nullptr,
                     "--center", "1500");
    if (!missing.waitFor("<--wspr-dbm required>") || !missing.send("\033OQ")
            || !missing.waitFor("WSPR power must be") || !missing.send("\033[21~")
            || !missing.exitsWith(0)) return false;
    const auto wav = home / "input.wav";
    if (!createWav(wav)) return false;
    Receiver loaded(executable, home, true, false, true, false, "xterm", nullptr,
                    "--center", "1500", "--wspr-dbm", "3",
                    {"--play-wav", wav.string()});
    if (!loaded.waitFor("WAV LOADED") || !loaded.send("\033OQ")
            || !loaded.waitFor("unload WAV") || !loaded.send("\014")
            || !loaded.waitFor("WAV unloaded") || !loaded.send("\033OQ")
            || !loaded.waitFor("WSPR RX")) return false;
    loaded.clearOutput();
    if (!loaded.send("\033OQ") || !loaded.waitFor("stopped") || !loaded.send("\033[21~")
            || !loaded.exitsWith(0)) return false;
    Receiver playing(executable, home, true, false, true, false, "xterm", nullptr,
                     "--center", "1500", "--wspr-dbm", "3",
                     {"--play-wav", wav.string(), "--send-immediately"});
    if (!playing.waitFor("WAV PLAYBACK") || !playing.send("\033OQ")
            || !playing.waitFor("Transmission stopped") || !playing.send("\033[21~")
            || !playing.exitsWith(0)) return false;
    Receiver invalid(executable, home, true, false, false, false, "xterm", nullptr,
                     "--wspr-dbm", "5");
    return invalid.waitFor("WSPR dBm must be") && invalid.exitsWith(2);
}

bool testTxWsprCycle(const char* executable, const std::filesystem::path& home) {
    std::filesystem::create_directories(home / ".modemy");
    {
        std::ofstream common(home / ".modemy" / "common.conf");
        common << "modemy-common 1\ncall_sign=\"AJ4VD\"\n"
                  "reporter_locator=\"EL89\"\nmodem=\"WSPR-2 TX\"\n";
    }
    Receiver tx(executable, home, true, false, true, false, "xterm", nullptr,
                "--center", "1500", "--wspr-dbm", "3");
    if (!tx.waitFor("AJ4VD EL89 3 dBm") || !tx.send("\033OQ")
            || !tx.waitFor("WSPR RX")
            || !tx.waitFor("transmitting; F2 stops", std::chrono::seconds(130))) return false;
    const auto first = std::chrono::steady_clock::now();
    if (!tx.waitFor("WSPR sent; receiving until next slot", std::chrono::seconds(90)))
        return false;
    tx.clearOutput();
    if (!tx.waitFor("transmitting; F2 stops", std::chrono::seconds(220))) return false;
    const auto interval = std::chrono::steady_clock::now() - first;
    return interval >= std::chrono::seconds(238) && interval <= std::chrono::seconds(242)
        && tx.send("\033OQ") && tx.waitFor("stopped")
        && tx.send("\033[21~") && tx.exitsWith(0);
}

bool testCwUi(const char* rxExecutable, const char* txExecutable,
              const std::filesystem::path& home) {
    std::filesystem::create_directories(home / ".modemy");
    {
        std::ofstream common(home / ".modemy" / "common.conf");
        common << "modemy-common 1\ncall_sign=\"K1ABC\"\n";
        std::ofstream beacon(home / ".modemy" / "qso-beacon.conf");
        beacon << "E $myCallsign\n";
    }
    {
        Receiver tx(txExecutable, home, true, false, true, false, "xterm", nullptr,
                    "--cw-wpm", "30");
        if (!tx.waitFor("Type a message") || !tx.send("\033[24~")
                || !tx.waitFor("Select modem") || !tx.send("\033OA\n")
                || !tx.waitFor("CW selected") || !tx.waitFor("CW TX")
                || !tx.send("\033[15~") || !tx.waitFor("40 WPM")
                || !tx.send("SOS\033OQ") || !tx.waitFor("transmitting; typed text")
                || !tx.send("\022") || !tx.waitFor("Transmission finished; audio output closed")
                || !tx.send("\030") || !tx.waitFor("E K1ABC")
                || !tx.waitFor("Beacon sent; waiting 300 seconds")
                || !tx.send("\030") || !tx.waitFor("disabled")
                || !tx.send("\033[21~") || !tx.exitsWith(0)) return false;
    }
    {
        Receiver restored(txExecutable, home, true);
        if (!restored.waitFor("CW TX") || !restored.send("\033[21~")
                || !restored.exitsWith(0)) return false;
    }
    {
        std::ofstream common(home / ".modemy" / "common.conf");
        common << "modemy-common 1\ncall_sign=\"K1ABC\"\nmodem=\"CW\"\n";
    }
    Receiver rx(rxExecutable, home, true);
    return rx.waitFor("RTTY RX") && rx.waitFor("CW is TX-only; RX uses RTTY")
        && rx.send("\033[21~") && rx.exitsWith(0);
}

bool testTxContact(const char* executable, const std::filesystem::path& home) {
    std::filesystem::create_directories(home);
    {
        Receiver tx(executable, home, true);
        if (!tx.waitFor("Contact: -") || !tx.send("\013")
                || !tx.waitFor("Enter saves") || !tx.send("m0abc/p\n")
                || !tx.waitFor("Contact callsign set: M0ABC/P")) return false;
        tx.clearOutput();
        if (!tx.send("\013") || !tx.waitFor("Enter saves")
                || !tx.send("\025TEMP\033") || !tx.waitFor("unchanged"))
            return false;
        tx.clearOutput();
        if (!tx.send("\013") || !tx.waitFor("Enter saves") || !tx.send("\n")
                || !tx.waitFor("set: M0ABC/P")) return false;
        tx.clearOutput();
        if (!tx.send("\013") || !tx.waitFor("Enter saves") || !tx.send("\025N1@")
                || !tx.waitFor("Use letters, digits, or /")
                || !tx.send("\n\025n1ac\177b\n")
                || !tx.waitFor("N1AB")) return false;
        tx.clearOutput();
        if (!tx.send("\013") || !tx.waitFor("Enter saves")
                || !tx.send("\025" + std::string(33, 'A'))
                || !tx.waitFor("limited to 32 characters") || !tx.send("\n\033")
                || !tx.waitFor("unchanged")) return false;
        tx.clearOutput();
        if (!tx.send("\013") || !tx.waitFor("Enter saves") || !tx.send("\025\n")
                || !tx.waitFor("cleared")) return false;
        tx.clearOutput();
        if (!tx.send("\033OQ") || !tx.waitFor("transmitting; typed text")
                || !tx.send("\013") || !tx.waitFor("Enter saves")
                || !tx.send("w1xyz\033OQ") || !tx.waitFor("Transmission stopped")
                || !tx.send("\n") || !tx.waitFor("W1XYZ")
                || !tx.send("\033[21~") || !tx.exitsWith(0)) return false;
    }
    if (readFile(home / ".modemy" / "tx.conf").find("W1XYZ") != std::string::npos) {
        std::cerr << "Contact callsign was saved in settings\n";
        return false;
    }
    {
        Receiver restarted(executable, home, true);
        if (!restarted.waitFor("Contact: -") || !restarted.send("\033[21~")
                || !restarted.exitsWith(0)) return false;
    }
    const auto timerHome = home / "timer";
    std::filesystem::create_directories(timerHome);
    Receiver timed(executable, timerHome, true, false, true, false,
                   "xterm", nullptr, "--tot-minutes", "0.01");
    return timed.waitFor("Contact: -") && timed.send("\033OQ")
        && timed.waitFor("transmitting; typed text") && timed.send("\013")
        && timed.waitFor("Enter saves") && timed.waitFor("Time-on-transmit limit reached")
        && timed.send("\033[21~") && timed.exitsWith(0);
}

bool testTxTuning(const char* executable, const std::filesystem::path& directory) {
    if (!testScampTx(executable, directory)) return false;
    struct KeyCase {
        const char* name;
        const char* key;
        double initialCenter;
        double expectedCenter;
        double expectedVolume;
        bool transmitting;
    };
    const KeyCase cases[] = {
        {"left-application", "\033OD", 2210, 2200, 35, false},
        {"right-application", "\033OC", 2210, 2220, 35, false},
        {"left-normal", "\033[D", 2210, 2200, 35, false},
        {"right-normal", "\033[C", 2210, 2220, 35, false},
        {"f7", "\033[18~", 2210, 2200, 35, false},
        {"f8", "\033[19~", 2210, 2220, 35, false},
        {"shift-left", "\033[1;2D", 2210, 2209, 35, false},
        {"shift-right", "\033[1;2C", 2210, 2211, 35, false},
        {"ctrl-left", "\033[1;5D", 2210, 2110, 35, false},
        {"ctrl-right", "\033[1;5C", 2210, 2310, 35, false},
        {"lower-limit", "\033OD", 90, 90, 35, false},
        {"upper-limit", "\033OC", 23910, 23910, 35, false},
        {"up-volume", "\033[A", 2210, 2210, 40, false},
        {"down-volume", "\033[B", 2210, 2210, 30, false},
        {"up-volume-application", "\033OA", 2210, 2210, 40, false},
        {"down-volume-application", "\033OB", 2210, 2210, 30, false},
        {"active-right", "\033OC", 2210, 2210, 35, true},
        {"active-f7", "\033[18~", 2210, 2210, 35, true},
        {"active-up-volume", "\033[A", 2210, 2210, 40, true}
    };
    for (const auto& test : cases) {
        const auto home = directory / test.name;
        std::filesystem::create_directories(home / ".modemy");
        {
            std::ofstream config(home / ".modemy" / "tx.conf");
            config << "modemy 6\ndevice_index=0\ndevice_label=\"Output only (Fake Audio)\"\n"
                      "modem=\"RTTY\"\nbaud_rate=45.45\ncenter_frequency="
                   << test.initialCenter
                   << "\nshift=170\nreverse_polarity=0\noutput_level_percent=35\n"
                      "afc_enabled=0\nptt_port=\"\"\nsquelch_enabled=0\n"
                      "squelch_threshold_dbfs=-40\n";
        }
        Receiver tx(executable, home, true);
        if (!tx.waitFor("F10 Quit")) {
            std::cerr << test.name << ": TX did not start\n";
            return false;
        }
        if (test.transmitting
                && (!tx.send("\033OQ") || !tx.waitFor("transmitting; typed text"))) {
            std::cerr << test.name << ": TX did not enter transmission\n";
            return false;
        }
        if (!tx.send(test.key)
                || (test.transmitting && !tx.send("\033OQ"))
                || !tx.send("\033[21~") || !tx.exitsWith(0)) {
            std::cerr << test.name << ": TX did not process keys and exit\n";
            return false;
        }
        const std::string settings = readFile(home / ".modemy" / "tx.conf");
        const std::string centerKey = "center_frequency=";
        const std::string volumeKey = "output_level_percent=";
        const auto centerPosition = settings.find(centerKey);
        const auto volumePosition = settings.find(volumeKey);
        if (centerPosition == std::string::npos || volumePosition == std::string::npos
                || std::abs(std::stod(settings.substr(centerPosition + centerKey.size()))
                            - test.expectedCenter) > 0.001
                || std::abs(std::stod(settings.substr(volumePosition + volumeKey.size()))
                            - test.expectedVolume) > 0.01) {
            std::cerr << test.name << ": incorrect saved TX settings\n";
            return false;
        }
    }
    const auto rsidHome = directory / "rsid-toggle";
    std::filesystem::create_directories(rsidHome / ".modemy");
    {
        std::ofstream config(rsidHome / ".modemy" / "tx.conf");
        config << "modemy 6\ndevice_index=0\n"
                  "device_label=\"Output only (Fake Audio)\"\n"
                  "modem=\"RTTY\"\nbaud_rate=45.45\n"
                  "center_frequency=2210\nshift=170\nreverse_polarity=0\n"
                  "output_level_percent=35\nafc_enabled=0\nptt_port=\"\"\n"
                  "squelch_enabled=0\nsquelch_threshold_dbfs=-40\n";
    }
    Receiver rsid(executable, rsidHome, true);
    if (!rsid.waitFor("[Ctrl+N] RSID OFF") || !rsid.send("\016")
            || !rsid.waitFor("RSID enabled for the next") || !rsid.send("\033[21~")
            || !rsid.exitsWith(0)
            || readFile(rsidHome / ".modemy" / "tx.conf").find(
                "tx_rsid_enabled=1\n") == std::string::npos) {
        std::cerr << "TX RSID toggle was not saved\n";
        return false;
    }
    const auto tuneHome = directory / "live-tune";
    std::filesystem::create_directories(tuneHome / ".modemy");
    {
        std::ofstream config(tuneHome / ".modemy" / "tx.conf");
        config << "modemy 6\ndevice_index=0\n"
                  "device_label=\"Output only (Fake Audio)\"\n"
                  "modem=\"RTTY\"\nbaud_rate=45.45\n"
                  "center_frequency=2210\nshift=170\nreverse_polarity=0\n"
                  "output_level_percent=35\nafc_enabled=0\nptt_port=\"\"\n"
                  "squelch_enabled=0\nsquelch_threshold_dbfs=-40\n";
    }
    Receiver tune(executable, tuneHome, true);
    if (!tune.waitFor("Ctrl+G Tune") || !tune.send("\007")
            || !tune.waitFor("TUNING") || !tune.send("\033[C")
            || !tune.send("\007") || !tune.send("\033[21~")
            || !tune.exitsWith(0)) {
        std::cerr << "Tune mode did not start, retune, stop, and exit\n";
        return false;
    }
    const std::string tunedSettings = readFile(tuneHome / ".modemy" / "tx.conf");
    const auto tunedCenterPosition = tunedSettings.find("center_frequency=");
    if (tunedCenterPosition == std::string::npos
            || std::abs(std::stod(tunedSettings.substr(
                    tunedCenterPosition + std::string("center_frequency=").size()))
                    - 2220.0) > 0.001) {
        std::cerr << "Tune mode did not save its adjusted center frequency\n";
        return false;
    }
    for (const bool tuneMode : {false, true}) {
        const auto totHome = directory / (tuneMode ? "tune-tot" : "text-tot");
        std::filesystem::create_directories(totHome / ".modemy");
        {
            std::ofstream config(totHome / ".modemy" / "tx.conf");
            config << "modemy 6\ndevice_index=0\n"
                      "device_label=\"Output only (Fake Audio)\"\n"
                      "modem=\"RTTY\"\nbaud_rate=45.45\n"
                      "center_frequency=2210\nshift=170\nreverse_polarity=0\n"
                      "output_level_percent=35\nafc_enabled=0\nptt_port=\"\"\n"
                      "squelch_enabled=0\nsquelch_threshold_dbfs=-40\n";
        }
        Receiver timed(executable, totHome, true, false, true, false,
                       "xterm", nullptr, "--tot-minutes", "0.02");
        const std::string startKey = tuneMode ? "\007" : "\033OQ";
        if (!timed.waitFor("Ctrl+G Tune") || !timed.send(startKey)
                || !timed.waitFor(tuneMode ? "TUNING" : "TRANSMITTING")
                || !timed.waitFor("on-transmit limit reached")
                || !timed.send("\033[21~") || !timed.exitsWith(0)) {
            std::cerr << (tuneMode ? "Tune" : "Text")
                      << " TX did not stop at its time limit\n";
            return false;
        }
    }
    return true;
}

bool testWaterfallTerminals(const char* executable, const std::filesystem::path& home) {
    std::filesystem::create_directories(home / "color");
    Receiver color(executable, home / "color", true, false, true, true, "xterm-256color");
    if (!color.waitFor("\033[48;5;214m") || !color.send("++")
            || !color.send("\033[21~")
            || !color.exitsWith(0)) {
        return false;
    }
    std::ifstream saved(home / "color" / ".modemy" / "rx.conf");
    const std::string contents{std::istreambuf_iterator<char>(saved),
                               std::istreambuf_iterator<char>()};
    if (contents.find("waterfall_range_db=65\n") == std::string::npos) {
        std::cerr << "RX did not persist the adjusted waterfall dynamic range\n";
        return false;
    }

    std::filesystem::create_directories(home / "mono");
    Receiver mono(executable, home / "mono", true, false, true, true, "vt100");
    return mono.waitFor("F9 Copy F10 Quit") && mono.send("\033Ox")
        && mono.exitsWith(0);
}

bool testWaterfallStyles(const char* executable, const std::filesystem::path& home) {
    std::filesystem::create_directories(home / "ascii");
    Receiver ascii(executable, home / "ascii", true, false, true, true, "xterm-256color",
                   nullptr, nullptr, nullptr, nullptr, nullptr, {}, 120, 40, "C");
    if (!ascii.waitFor("[classic]") || !ascii.send("g")
            || !ascii.waitFor("Waterfall style: shaded ASCII fallback")
            || !ascii.waitFor("shade ASCII]")
            || !ascii.waitFor("\033[38;5;")
            || !ascii.noTextFor("\xe2\x96", std::chrono::milliseconds(300))) {
        return false;
    }
    ascii.clearOutput();
    if (!ascii.send("G") || !ascii.waitFor("classic")
            || !ascii.send("\033[21~") || !ascii.exitsWith(0)) {
        return false;
    }
    std::filesystem::create_directories(home / "mono");
    Receiver mono(executable, home / "mono", true, false, true, true, "vt100",
                  nullptr, nullptr, nullptr, nullptr, nullptr, {}, 120, 40, "C");
    if (!mono.waitFor("[classic]") || !mono.send("g")
            || !mono.waitFor("Waterfall style: shaded ASCII fallback")
            || !mono.waitFor("shade ASCII]")
            || !mono.send("\033Ox") || !mono.exitsWith(0)) {
        return false;
    }
    const char* utf8Locale = nullptr;
    for (const char* candidate : {"C.UTF-8", "en_US.UTF-8"}) {
        if (std::setlocale(LC_CTYPE, candidate) != nullptr) {
            utf8Locale = candidate;
            break;
        }
    }
    std::setlocale(LC_CTYPE, "C");
    if (utf8Locale != nullptr) {
        std::filesystem::create_directories(home / "unicode");
        Receiver unicode(executable, home / "unicode", true, false, true, true,
                         "xterm-256color", nullptr, nullptr, nullptr, nullptr, nullptr,
                         {}, 120, 40, utf8Locale);
#ifdef MODEMY_WIDE_CURSES
        if (!unicode.waitFor("[classic]") || !unicode.send("g")
                || !unicode.waitFor("Waterfall style: shaded Unicode")
                || !unicode.waitFor("shade UTF-8]") || !unicode.waitFor("\xe2\x96")) {
            return false;
        }
#else
        if (!unicode.waitFor("[classic]") || !unicode.send("g")
                || !unicode.waitFor("Waterfall style: shaded ASCII fallback")
                || !unicode.waitFor("shade ASCII]")
                || !unicode.noTextFor("\xe2\x96", std::chrono::milliseconds(300))) {
            return false;
        }
#endif
        if (!unicode.send("\033[21~") || !unicode.exitsWith(0)) return false;
    } else {
        std::cerr << "Skipping Unicode waterfall test: no UTF-8 locale available\n";
    }
    return true;
}

bool createWav(const std::filesystem::path& path) {
    SF_INFO info{};
    info.samplerate = 48000;
    info.channels = 1;
    info.format = SF_FORMAT_WAV | SF_FORMAT_PCM_16;
    SNDFILE* file = sf_open(path.c_str(), SFM_WRITE, &info);
    if (file == nullptr) return false;
    const std::vector<float> silence(96000, 0.0F);
    const auto count = sf_writef_float(file, silence.data(), silence.size());
    return sf_close(file) == 0 && count == static_cast<sf_count_t>(silence.size());
}

bool testReporting(const char* executable, const std::filesystem::path& directory) {
    std::filesystem::create_directories(directory);
    {
        const auto narrowHome = directory / "narrow";
        std::filesystem::create_directory(narrowHome);
        Receiver narrow(executable, narrowHome, true, false, true, false, "xterm",
                        nullptr, nullptr, nullptr, nullptr, nullptr,
                        {"--call-sign", "N1DQ", "--grid", "FN42", "--dial-hz",
                         "14074000", "--pskreporter"}, 40, 23);
        if (!narrow.waitFor("VFO CFG") || !narrow.waitFor("14.074000 MHz")
                || !narrow.waitFor("PSKR ON") || !narrow.send("\033[24~")
                || !narrow.waitFor("Select modem")) return false;
        narrow.clearOutput();
        if (!narrow.send("\033OA\n") || !narrow.waitFor("WSPR-2 RX")
                || !narrow.waitFor("PSKR ON") || !narrow.waitFor("14.074000 MHz")
                || !narrow.send("\033[21~") || !narrow.exitsWith(0)) return false;
    }
    {
        Receiver invalid(executable, directory, true, false, false, false,
                         "xterm", nullptr, "--pskreporter");
        if (!invalid.waitFor("PSK Reporter requires a valid receiver callsign")
                || !invalid.exitsWith(2)) return false;
    }
    {
        Receiver enabled(executable, directory, true, false, true, false, "xterm",
                         nullptr, nullptr, nullptr, nullptr, nullptr,
                         {"--call-sign", "N1DQ", "--grid", "FN42", "--dial-hz",
                          "14074000", "--pskreporter"});
        if (!enabled.waitFor("PSKR ON") || !enabled.waitFor("VFO CFG")
                || !enabled.waitFor("14.074000 MHz")
                || !enabled.send("\033[24~") || !enabled.waitFor("Select modem")) return false;
        enabled.clearOutput();
        if (!enabled.send("\033OA\n") || !enabled.waitFor("WSPR-2 RX")
                || !enabled.waitFor("PSKR ON") || !enabled.waitFor("14.074000 MHz")
                || !enabled.send("\033[24~") || !enabled.waitFor("Select modem")) return false;
        enabled.clearOutput();
        if (!enabled.send("\033OA\n") || !enabled.waitFor("FT8 RX")
                || !enabled.waitFor("PSKR ON") || !enabled.waitFor("14.074000 MHz")
                || !enabled.send("\033[24~") || !enabled.waitFor("Select modem")) return false;
        enabled.clearOutput();
        if (!enabled.send("\033OA\n") || !enabled.waitFor("FT4 RX")
                || !enabled.waitFor("FT4 MONITOR") || !enabled.waitFor("PSKR ON")
                || !enabled.send("\033[21~") || !enabled.exitsWith(0)) return false;
    }
    {
        std::ifstream input(directory / ".modemy" / "rx.conf");
        const std::string contents{std::istreambuf_iterator<char>(input),
                                   std::istreambuf_iterator<char>()};
        if (contents.find("psk_reporter_enabled=1") == std::string::npos
                || contents.find("reporter_dial_hz=14074000") == std::string::npos)
            return false;
    }
    Receiver disabled(executable, directory, true, false, true, false,
                      "xterm", nullptr, "--no-pskreporter");
    if (!disabled.waitFor("listening")
            || !disabled.waitFor("14.074000 MHz")
            || !disabled.noTextFor("PSKR ON", std::chrono::milliseconds(300))
            || !disabled.send("\033[21~") || !disabled.exitsWith(0)) return false;
    std::ifstream input(directory / ".modemy" / "rx.conf");
    const std::string contents{std::istreambuf_iterator<char>(input),
                               std::istreambuf_iterator<char>()};
    return contents.find("psk_reporter_enabled=0") != std::string::npos;
}

bool testCommonConfig(const char* rxExecutable, const char* txExecutable,
                      const std::filesystem::path& home) {
    std::filesystem::create_directories(home / ".modemy");
    const auto writeCommon = [&](const char* call, const char* modem, int baud, int dial) {
        std::ofstream common(home / ".modemy" / "common.conf");
        common << "modemy-common 1\ncall_sign=\"" << call << "\"\n"
               << "reporter_locator=\"FN42\"\nreporter_dial_hz=" << dial
               << "\nmodem=\"" << modem << "\"\nbaud_rate=" << baud
               << "\ncenter_frequency=1800\nshift=170\nreverse_polarity=0\n";
        return static_cast<bool>(common);
    };
    if (!writeCommon("N1DQ", "RTTY WX", 50, 14074000)) return false;
    {
        Receiver rx(rxExecutable, home, true, false, true, false,
                    "xterm", nullptr, "--baud", "50");
        if (!rx.waitFor("RTTY WX RX") || !rx.waitFor("N1DQ")
                || !rx.waitFor("14.074000 MHz")
                || !rx.send("\033[21~") || !rx.exitsWith(0)) return false;
    }
    {
        Receiver tx(txExecutable, home, true);
        if (!tx.waitFor("RTTY WX TX") || !tx.waitFor("N1DQ")
                || !tx.send("\033[21~") || !tx.exitsWith(0)) return false;
    }
    const auto rxPath = home / ".modemy" / "rx.conf";
    const auto txPath = home / ".modemy" / "tx.conf";
    const std::string rxSaved = readFile(rxPath);
    const std::string txSaved = readFile(txPath);
    if (rxSaved.find("baud_rate=50\n") == std::string::npos
            || rxSaved.find("call_sign=") != std::string::npos
            || rxSaved.find("modem=") != std::string::npos
            || txSaved.find("call_sign=") != std::string::npos
            || txSaved.find("baud_rate=") != std::string::npos
            || txSaved.find("modem=") != std::string::npos) return false;
    if (!writeCommon("K1ABC", "RTTY", 75, 7100000)) return false;
    {
        Receiver rx(rxExecutable, home, true);
        if (!rx.waitFor("RTTY RX") || !rx.waitFor("K1ABC")
                || !rx.waitFor("7.100000 MHz")
                || !rx.send("\033[21~") || !rx.exitsWith(0)) return false;
    }
    {
        Receiver tx(txExecutable, home, true);
        if (!tx.waitFor("RTTY TX") || !tx.waitFor("K1ABC")
                || !tx.send("\033[21~") || !tx.exitsWith(0)) return false;
    }
    if (readFile(rxPath).find("baud_rate=50\n") == std::string::npos
            || readFile(txPath).find("baud_rate=") != std::string::npos
            || !writeCommon("K1ABC", "WSPR-2 Monitor", 75, 7100000)) return false;
    Receiver receiveOnly(txExecutable, home, true);
    return receiveOnly.waitFor("WSPR-2 Monitor is RX-only; TX uses RTTY")
        && receiveOnly.send("\033[21~") && receiveOnly.exitsWith(0)
        && readFile(txPath).find("modem=\"RTTY\"\n") != std::string::npos;
}

bool testWavUi(const char* executable, const std::filesystem::path& directory, bool tx) {
    std::filesystem::create_directories(directory);
    const auto source = directory / "source.wav";
    if (!createWav(source)) return false;
    const std::string path = source.string();
    if (!tx) {
        {
            Receiver rx(executable, directory, false, false, true, false,
                        "xterm", nullptr, "--play-wav", path.c_str());
            if (!rx.waitFor("WAV:") || !rx.waitFor("WAV finished")
                    || !rx.send("\033[21~") || !rx.exitsWith(0)) return false;
        }
        const auto interactiveHome = directory / "interactive";
        std::filesystem::create_directories(interactiveHome);
        const auto recorded = interactiveHome / "rx-recording.wav";
        Receiver interactive(executable, interactiveHome, true);
        if (!interactive.waitFor("listening") || !interactive.send("\014")
                || !interactive.waitFor("Open WAV for RX") || !interactive.send(path + "\n")
                || !interactive.waitFor("WAV finished") || !interactive.send("\005")
                || !interactive.waitFor("Create RX WAV recording")
                || !interactive.send(recorded.string() + "\n")
                || !interactive.waitFor("Recording RX audio")) return false;
        interactive.clearOutput();
        if (!interactive.send("\033OQ") || !interactive.waitFor("listening")) return false;
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
        if (!interactive.send("\005") || !interactive.waitFor("WAV recording saved")
                || !interactive.send("\033[21~") || !interactive.exitsWith(0)) return false;
        SF_INFO recordedInfo{};
        SNDFILE* input = sf_open(recorded.c_str(), SFM_READ, &recordedInfo);
        if (input == nullptr) return false;
        sf_close(input);
        if (recordedInfo.frames == 0) return false;
        const auto slotHome = directory / "slot";
        std::filesystem::create_directories(slotHome / ".modemy");
        {
            std::ofstream config(slotHome / ".modemy" / "rx.conf");
            config << "modemy 6\ndevice_index=0\ndevice_label=\"Output only (Fake Audio)\"\n"
                      "modem=\"WSPR-2 Monitor\"\nbaud_rate=45.45\ncenter_frequency=2210\n"
                      "shift=170\nreverse_polarity=0\noutput_level_percent=35\n"
                      "afc_enabled=0\nptt_port=\"\"\nsquelch_enabled=0\n"
                      "squelch_threshold_dbfs=-40\n";
        }
        Receiver slot(executable, slotHome, true, false, false, false,
                      "xterm", nullptr, "--play-wav", path.c_str());
        return slot.waitFor("WAV input is not yet supported") && slot.exitsWith(2);
    }
    const auto recording = directory / "tx-recording.wav";
    const std::string recordedPath = recording.string();
    {
        Receiver armed(executable, directory, true, false, true, false,
                       "xterm", nullptr, "--play-wav", path.c_str(),
                       "--record-wav", recordedPath.c_str());
        if (!armed.waitFor("WAV LOADED") || !armed.noTextFor("TRANSMITTING", std::chrono::milliseconds(300))
                || !armed.send("\033OQ") || !armed.waitFor("transmitting WAV")
                || !armed.waitFor("WAV transmission finished")
                || !armed.send("\033[21~") || !armed.exitsWith(0)) return false;
    }
    SF_INFO info{};
    SNDFILE* file = sf_open(recording.c_str(), SFM_READ, &info);
    if (file == nullptr) return false;
    sf_close(file);
    if (info.frames < 96000) return false;
    {
        const auto interactiveHome = directory / "interactive-tx";
        std::filesystem::create_directories(interactiveHome);
        const auto interactiveRecording = interactiveHome / "recording.wav";
        Receiver interactive(executable, interactiveHome, true);
        if (!interactive.waitFor("Type a message") || !interactive.send("\005")
                || !interactive.waitFor("Create TX WAV recording")
                || !interactive.send(interactiveRecording.string() + "\n")
                || !interactive.waitFor("Recording TX audio") || !interactive.send("\014")
                || !interactive.waitFor("Load WAV for TX") || !interactive.send(path + "\n")
                || !interactive.waitFor("WAV LOADED")
                || !interactive.noTextFor("transmitting WAV", std::chrono::milliseconds(300))
                || !interactive.send("\033OQ") || !interactive.waitFor("transmitting WAV")
                || !interactive.waitFor("WAV transmission finished") || !interactive.send("\005")
                || !interactive.waitFor("recording saved")
                || !interactive.send("\033[21~") || !interactive.exitsWith(0)) return false;
        SF_INFO recordedInfo{};
        SNDFILE* input = sf_open(interactiveRecording.c_str(), SFM_READ, &recordedInfo);
        if (input == nullptr) return false;
        sf_close(input);
        if (recordedInfo.frames < 96000) return false;
    }
    {
        Receiver immediate(executable, directory, true, false, true, false,
                           "xterm", nullptr, "--play-wav", path.c_str(), "--send-immediately");
        if (!immediate.waitFor("transmitting WAV") || !immediate.waitFor("WAV transmission finished")
                || !immediate.send("\033[21~") || !immediate.exitsWith(0)) return false;
    }
    Receiver invalid(executable, directory, true, false, false, false,
                     "xterm", nullptr, "--send-immediately");
    return invalid.waitFor("--send-immediately requires --play-wav") && invalid.exitsWith(2);
}

bool testTxAudio(const char* executable, const std::filesystem::path& home) {
    std::filesystem::create_directories(home / ".modemy");
    const auto configPath = home / ".modemy" / "tx.conf";
    {
        std::ofstream config(configPath);
        config << "modemy 6\ndevice_index=0\ndevice_label=\"Output only (Fake Audio)\"\n"
                  "modem=\"RTTY\"\nbaud_rate=45.45\ncenter_frequency=2210\n"
                  "shift=170\nreverse_polarity=0\noutput_level_percent=35\n"
                  "afc_enabled=0\nptt_port=\"/dev/modemy-nonexistent-ptt\"\n"
                  "squelch_enabled=0\nsquelch_threshold_dbfs=-40\n";
    }
    const auto original = readFile(configPath);
    setenv("MODEMY_TEST_VERIFY_SILENCE", "1", 1);
    {
        Receiver test(executable, home, false, false, false, false, "xterm", nullptr,
                      nullptr, nullptr, nullptr, nullptr,
                      {"--test-audio", "--test-audio-cycles", "2"});
        if (!test.waitFor("output level 0%; PTT disabled")
                || !test.waitFor("Result: 0 of 2 cycles reported an underrun")
                || !test.exitsWith(0) || readFile(configPath) != original) return false;
    }
    setenv("MODEMY_TEST_AUDIO_UNDERFLOW", "1", 1);
    {
        Receiver test(executable, home, false, false, false, false, "xterm", nullptr,
                      nullptr, nullptr, nullptr, nullptr,
                      {"--test-audio", "--test-audio-cycles", "2"});
        if (!test.waitFor("underrun observed after approximately")
                || !test.waitFor("Result: 1 of 2 cycles reported an underrun")
                || !test.exitsWith(1)) return false;
    }
    unsetenv("MODEMY_TEST_AUDIO_UNDERFLOW");
    setenv("MODEMY_TEST_AUDIO_WRITE_FAIL", "1", 1);
    {
        Receiver test(executable, home, false, false, false, false, "xterm", nullptr,
                      nullptr, nullptr, nullptr, nullptr,
                      {"--test-audio", "--test-audio-cycles", "2"});
        if (!test.waitFor("ERROR: Audio playback failed") || !test.exitsWith(1)) return false;
    }
    unsetenv("MODEMY_TEST_AUDIO_WRITE_FAIL");
    unsetenv("MODEMY_TEST_VERIFY_SILENCE");
    {
        Receiver invalid(executable, home, false, false, false, false, "xterm", nullptr,
                         nullptr, nullptr, nullptr, nullptr,
                         {"--test-audio", "--record-wav", (home / "test.wav").string()});
        if (!invalid.waitFor("--test-audio cannot be combined")
                || !invalid.exitsWith(2)
                || std::filesystem::exists(home / "test.wav")) return false;
    }
    Receiver invalid(executable, home, false, false, false, false, "xterm", nullptr,
                     nullptr, nullptr, nullptr, nullptr,
                     {"--test-audio-cycles", "2"});
    return invalid.waitFor("Audio test options require --test-audio")
        && invalid.exitsWith(2);
}

}  // namespace

int main(int argc, char** argv) {
    const bool testCommon = argc == 4 && std::string(argv[1]) == "--common-config";
    const bool testCw = argc == 4 && std::string(argv[1]) == "--cw-ui";
    const bool testTx = argc == 3 && std::string(argv[1]) == "--tx-tuning";
    const bool testContact = argc == 3 && std::string(argv[1]) == "--tx-contact";
    const bool testClosing = argc == 3 && std::string(argv[1]) == "--tx-closing";
    const bool testBeacon = argc == 3 && std::string(argv[1]) == "--tx-beacon";
    const bool testPttUi = argc == 3 && std::string(argv[1]) == "--tx-ptt-ui";
    const bool testWspr = argc == 3 && std::string(argv[1]) == "--tx-wspr";
    const bool testWsprCycle = argc == 3 && std::string(argv[1]) == "--tx-wspr-cycle";
    const bool testAudio = argc == 3 && std::string(argv[1]) == "--tx-audio";
    const bool testLogging = argc == 3 && std::string(argv[1]) == "--tx-log";
    const bool testDisplay = argc == 3 && std::string(argv[1]) == "--rx-display";
    const bool testTxWav = argc == 3 && std::string(argv[1]) == "--tx-wav";
    const bool testRxWav = argc == 3 && std::string(argv[1]) == "--rx-wav";
    const bool testRxReporting = argc == 3 && std::string(argv[1]) == "--rx-reporting";
    const bool testWaterfall = argc == 3 && std::string(argv[1]) == "--waterfall-styles";
    if (argc != 2 && !testTx && !testContact && !testClosing && !testBeacon && !testPttUi && !testWspr
            && !testWsprCycle && !testAudio && !testLogging
            && !testDisplay && !testTxWav && !testRxWav
            && !testRxReporting && !testCommon && !testCw && !testWaterfall) {
        std::cerr << "Expected receiver fixture path or a test mode and fixture path\n";
        return 1;
    }
    std::string pattern = (std::filesystem::temp_directory_path()
                           / "modemy-rx-startup-test-XXXXXX").string();
    if (mkdtemp(pattern.data()) == nullptr) {
        std::cerr << "Could not create receiver test directory\n";
        return 1;
    }
    const std::filesystem::path directory(pattern);
    const bool success = testCommon ? testCommonConfig(argv[2], argv[3], directory / "common")
        : testCw ? testCwUi(argv[2], argv[3], directory / "cw")
        : testWaterfall ? testWaterfallStyles(argv[2], directory / "waterfall-styles")
        : testTx ? testTxTuning(argv[2], directory / "tx")
        : testContact ? testTxContact(argv[2], directory / "tx-contact")
        : testClosing ? testTxClosingTemplate(argv[2], directory / "tx-closing")
        : testBeacon ? testTxBeacon(argv[2], directory / "tx-beacon")
        : testPttUi ? testTxPttUi(argv[2], directory / "tx-ptt-ui")
        : testWspr ? testTxWspr(argv[2], directory / "tx-wspr")
        : testWsprCycle ? testTxWsprCycle(argv[2], directory / "tx-wspr-cycle")
        : testAudio ? testTxAudio(argv[2], directory / "tx-audio")
        : testLogging ? testTxAdifLog(argv[2], directory / "tx-log")
        : testRxReporting ? testReporting(argv[2], directory / "reporting")
        : testTxWav || testRxWav ? testWavUi(argv[2], directory / "wav", testTxWav)
        : testDisplay ? testRxDisplay(argv[2], directory / "display")
        : testPicker(argv[1], directory / "picker")
        && testCancel(argv[1], directory / "cancel")
        && testExistingDefault(argv[1], directory / "default")
        && testInvalidExplicitDevice(argv[1], directory / "invalid")
        && testNonInteractive(argv[1], directory / "noninteractive")
        && testMissingSavedDevice(argv[1], directory / "missing")
        && testSquelch(argv[1], directory / "squelch")
        && testRsidReport(argv[1], directory / "rsid-report")
        && testTunedSquelch(argv[1], directory / "band", "band", "BAND")
        && testTunedSquelch(argv[1], directory / "relative", "relative", "REL")
        && testPskAfc(argv[1], directory / "psk31", "BPSK31", "31")
        && testPskAfc(argv[1], directory / "psk63", "BPSK63", "63")
        && testWaterfallTerminals(argv[1], directory / "waterfall");
    std::error_code error;
    std::filesystem::remove_all(directory, error);
    if (error) {
        std::cerr << "Could not clean up receiver test directory: "
                  << error.message() << '\n';
        return 1;
    }
    return success ? 0 : 1;
}
