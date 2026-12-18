#include <cerrno>
#include <chrono>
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
#include <unistd.h>

#ifdef __APPLE__
#include <util.h>
#else
#include <pty.h>
#endif

namespace {

class Receiver {
public:
    Receiver(const char* executable, const std::filesystem::path& home,
             bool inputZero, bool invalidDevice = false, bool interactive = true) {
        winsize size{};
        size.ws_row = 40;
        size.ws_col = 120;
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
            setenv("TERM", "xterm", 1);
            if (inputZero) {
                setenv("MODEMY_TEST_INPUT_ZERO", "1", 1);
            } else {
                unsetenv("MODEMY_TEST_INPUT_ZERO");
            }
            if (invalidDevice) {
                execl(executable, executable, "--device", "0", nullptr);
            } else {
                execl(executable, executable, nullptr);
            }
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

    bool waitFor(const std::string& text) {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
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
    if (settings.find("device_index 2\n") == std::string::npos
            || settings.find("device_label \"Input B (Fake Audio)\"\n")
                == std::string::npos) {
        std::cerr << "Chosen input was not saved\n";
        return false;
    }
    Receiver restored(executable, home, false);
    if (!restored.waitFor("F9 Copy F10 Quit") || !restored.send("\033[21~")
            || !restored.exitsWith(0)) {
        return false;
    }
    return readFile(home / ".modemy" / "rx.conf").find("device_index 2\n")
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
    if (!rx.waitFor("F9 Copy F10 Quit") || !rx.send("\033[21~") || !rx.exitsWith(0)) {
        return false;
    }
    const std::string settings = readFile(home / ".modemy" / "rx.conf");
    return settings.find("device_index 0\n") != std::string::npos;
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

}  // namespace

int main(int argc, char** argv) {
    if (argc != 2) {
        std::cerr << "Expected receiver fixture path\n";
        return 1;
    }
    std::string pattern = (std::filesystem::temp_directory_path()
                           / "modemy-rx-startup-test-XXXXXX").string();
    if (mkdtemp(pattern.data()) == nullptr) {
        std::cerr << "Could not create receiver test directory\n";
        return 1;
    }
    const std::filesystem::path directory(pattern);
    const bool success = testPicker(argv[1], directory / "picker")
        && testCancel(argv[1], directory / "cancel")
        && testExistingDefault(argv[1], directory / "default")
        && testInvalidExplicitDevice(argv[1], directory / "invalid")
        && testNonInteractive(argv[1], directory / "noninteractive")
        && testMissingSavedDevice(argv[1], directory / "missing");
    std::error_code error;
    std::filesystem::remove_all(directory, error);
    if (error) {
        std::cerr << "Could not clean up receiver test directory: "
                  << error.message() << '\n';
        return 1;
    }
    return success ? 0 : 1;
}
