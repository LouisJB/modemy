#include "rtty/flrig.hpp"
#include "rtty/meter.hpp"

#include <arpa/inet.h>
#include <atomic>
#include <chrono>
#include <csignal>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <poll.h>
#include <string>
#include <sys/socket.h>
#include <sys/ioctl.h>
#include <sys/wait.h>
#include <thread>
#include <unistd.h>

#ifdef __APPLE__
#include <util.h>
#else
#include <pty.h>
#endif

namespace {
using namespace std::chrono_literals;

class Server {
public:
    Server() {
        fd_ = socket(AF_INET, SOCK_STREAM, 0);
        sockaddr_in address{};
#ifdef __APPLE__
        address.sin_len = sizeof(address);
#endif
        address.sin_family = AF_INET;
        address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        if (fd_ < 0 || bind(fd_, reinterpret_cast<sockaddr*>(&address), sizeof(address)) != 0
                || listen(fd_, 4) != 0) return;
        socklen_t length = sizeof(address);
        if (getsockname(fd_, reinterpret_cast<sockaddr*>(&address), &length) != 0) return;
        port = ntohs(address.sin_port);
        worker_ = std::thread([this] { run(); });
    }
    ~Server() {
        stopping_ = true;
        if (worker_.joinable()) worker_.join();
        if (fd_ >= 0) close(fd_);
    }

    std::atomic<int> mode{0};
    std::atomic<std::uint64_t> hz{14074000};
    std::atomic<std::uint64_t> hzB{7074000};
    std::atomic<int> rigModeA{0};
    std::atomic<int> rigModeB{1};
    std::atomic<bool> modeFault{false};
    std::atomic<int> ptt{0};
    std::atomic<int> smeter{58};
    std::atomic<int> swr{24};
    std::atomic<bool> meterFault{false};
    std::atomic<int> power{50};
    std::atomic<int> powerScale{10};
    std::atomic<bool> powerFault{false};
    std::atomic<bool> scaleAsString{false};
    std::atomic<std::int64_t> switchAt{0};
    std::atomic<std::uint64_t> switchHz{0};
    std::atomic<unsigned> aRequests{0};
    std::atomic<unsigned> bRequests{0};
    std::atomic<bool> badRequest{false};
    unsigned port = 0;

private:
    void run() {
        while (!stopping_) {
            pollfd descriptor{fd_, POLLIN, 0};
            if (poll(&descriptor, 1, 100) != 1) continue;
            const int client = accept(fd_, nullptr, nullptr);
            if (client < 0) continue;
            timeval timeout{1, 0};
            setsockopt(client, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));
            std::string input;
            char buffer[2048];
            std::size_t expected = std::string::npos;
            while (input.size() < 8192) {
                const auto n = recv(client, buffer, sizeof(buffer), 0);
                if (n <= 0) break;
                input.append(buffer, static_cast<std::size_t>(n));
                const auto end = input.find("\r\n\r\n");
                if (end != std::string::npos && expected == std::string::npos) {
                    const auto pos = input.find("Content-Length:");
                    if (pos == std::string::npos) break;
                    expected = end + 4 + std::stoul(input.substr(pos + 15));
                }
                if (expected != std::string::npos && input.size() >= expected) break;
            }
            const bool xcvr = input.find("<methodName>rig.get_xcvr</methodName>")
                != std::string::npos;
            const bool vfoA = input.find("<methodName>rig.get_vfoA</methodName>")
                != std::string::npos;
            const bool vfoB = input.find("<methodName>rig.get_vfoB</methodName>")
                != std::string::npos;
            const bool modeA = input.find("<methodName>rig.get_modeA</methodName>")
                != std::string::npos;
            const bool modeB = input.find("<methodName>rig.get_modeB</methodName>")
                != std::string::npos;
            if (vfoA || modeA) ++aRequests;
            if (vfoB || modeB) ++bRequests;
            const bool getPtt = input.find("<methodName>rig.get_ptt</methodName>")
                != std::string::npos;
            const bool setPtt = input.find("<methodName>rig.set_ptt</methodName>")
                != std::string::npos;
            if (setPtt) {
                const bool keyed = input.find("<i4>1</i4>") != std::string::npos;
                ptt.store(keyed ? 1 : 0);
            }
            const bool getSmeter = input.find("<methodName>rig.get_smeter</methodName>")
                != std::string::npos;
            const bool getSwr = input.find("<methodName>rig.get_swrmeter</methodName>")
                != std::string::npos;
            const bool getPower = input.find("<methodName>rig.get_pwrmeter</methodName>")
                != std::string::npos;
            const bool getPowerScale = input.find("<methodName>rig.get_pwrmeter_scale</methodName>")
                != std::string::npos;
            const bool meter = getPtt || getSmeter || getSwr;
            if (input.find("POST /RPC2 ") != 0
                    || (!xcvr && !vfoA && !vfoB && !modeA && !modeB && !meter
                        && !getPower && !getPowerScale && !setPtt))
                badRequest = true;
            const auto currentMode = mode.load();
            if (currentMode == 3) {
                std::this_thread::sleep_for(2s);
            } else {
                const int selectedMode = modeA ? rigModeA.load() : rigModeB.load();
                std::uint64_t vfoFrequency = vfoA ? hz.load() : hzB.load();
                const auto switchTime = switchAt.load();
                if (vfoA && switchTime != 0
                        && std::chrono::system_clock::now()
                            >= std::chrono::system_clock::time_point(
                                std::chrono::seconds(switchTime))) {
                    vfoFrequency = switchHz.load();
                }
                const std::string value = xcvr ? (currentMode == 1 ? "" : "FAKE")
                    : (modeA || modeB) ? (selectedMode == 0 ? "USB" : selectedMode == 1 ? "LSB" : "AM")
                    : std::to_string(vfoFrequency);
                const std::string content = currentMode == 4 ? "<string>" + value + "</string>"
                    : currentMode == 5 ? "<int>123</int>"
                    : setPtt ? "<nil/>"
                    : getPtt ? "<i4>" + std::to_string(ptt.load()) + "</i4>"
                    : getPowerScale ? (scaleAsString
                        ? "<string>" + std::to_string(powerScale.load()) + "</string>"
                        : "<int>" + std::to_string(powerScale.load()) + "</int>")
                    : getPower ? std::to_string(power.load())
                    : getSmeter ? std::to_string(smeter.load())
                    : getSwr ? std::to_string(swr.load()) : value;
                const std::string body = currentMode == 2 || (modeFault && (modeA || modeB))
                        || (meterFault && meter) || (powerFault && (getPower || getPowerScale))
                    ? "<methodResponse><fault/></methodResponse>"
                    : "<?xml version=\"1.0\"?><methodResponse><params><param><value>"
                        + content + "</value></param></params></methodResponse>";
                const std::string reply = "HTTP/1.1 200 OK\r\nConnection: close\r\nContent-Length: "
                    + std::to_string(body.size()) + "\r\n\r\n" + body;
                send(client, reply.data(), reply.size(), 0);
            }
            close(client);
        }
    }
    int fd_ = -1;
    std::atomic<bool> stopping_{false};
    std::thread worker_;
};

template<typename Predicate>
bool waitUntil(Predicate predicate, std::chrono::milliseconds timeout = 5s) {
    const auto end = std::chrono::steady_clock::now() + timeout;
    while (std::chrono::steady_clock::now() < end) {
        if (predicate()) return true;
        std::this_thread::sleep_for(25ms);
    }
    return predicate();
}

bool check(bool condition, const char* message) {
    if (!condition) std::cerr << message << '\n';
    return condition;
}

class Terminal {
public:
    Terminal(const char* executable, const std::filesystem::path& home,
             unsigned short columns = 120) {
        winsize size{};
        size.ws_row = 40;
        size.ws_col = columns;
        pid_ = forkpty(&fd_, nullptr, nullptr, &size);
        if (pid_ == 0) {
            setenv("HOME", home.c_str(), 1);
            setenv("TERM", "xterm", 1);
            setenv("MODEMY_TEST_INPUT_ZERO", "1", 1);
            execl(executable, executable, static_cast<char*>(nullptr));
            _exit(127);
        }
    }
    ~Terminal() {
        if (pid_ > 0) {
            kill(pid_, SIGKILL);
            waitpid(pid_, nullptr, 0);
        }
        if (fd_ >= 0) close(fd_);
    }
    bool waitFor(const std::string& text) {
        const auto end = std::chrono::steady_clock::now() + 6s;
        while (std::chrono::steady_clock::now() < end) {
            if (output_.find(text) != std::string::npos) return true;
            pollfd descriptor{fd_, POLLIN, 0};
            if (poll(&descriptor, 1, 100) > 0 && (descriptor.revents & POLLIN)) {
                char buffer[4096];
                const auto count = read(fd_, buffer, sizeof(buffer));
                if (count > 0) output_.append(buffer, static_cast<std::size_t>(count));
            }
        }
        std::cerr << "Timed out waiting for " << text << "\n" << output_ << '\n';
        return false;
    }
    bool send(const std::string& text) {
        return write(fd_, text.data(), text.size()) == static_cast<ssize_t>(text.size());
    }
    void clear() { output_.clear(); }
    bool quit() {
        if (!send("\033[21~")) return false;
        int status = 0;
        const bool exited = waitUntil([&] {
            if (waitpid(pid_, &status, WNOHANG) == pid_) return true;
            pollfd descriptor{fd_, POLLIN, 0};
            if (poll(&descriptor, 1, 25) > 0 && (descriptor.revents & POLLIN)) {
                char buffer[4096];
                read(fd_, buffer, sizeof(buffer));
            }
            return false;
        });
        if (exited) pid_ = -1;
        return exited && WIFEXITED(status) && WEXITSTATUS(status) == 0;
    }
private:
    int fd_ = -1;
    pid_t pid_ = -1;
    std::string output_;
};

bool testUi(const char* rxExecutable, const char* txExecutable) {
    char name[] = "/tmp/modemy-flrig-ui-XXXXXX";
    const char* temporary = mkdtemp(name);
    if (temporary == nullptr) return false;
    const std::filesystem::path home(temporary);
    std::filesystem::create_directories(home / ".modemy");
    Server server;
    if (server.port == 0) return false;
    {
        std::ofstream common(home / ".modemy" / "common.conf");
        common << "modemy-common 1\ncall_sign=\"K1ABC\"\nreporter_dial_hz=21000000\n"
               << "center_frequency=1500\nflrig_endpoint=\"127.0.0.1:"
               << server.port << "\"\n";
    }
    bool success = false;
    {
        Terminal rx(rxExecutable, home);
        success = rx.waitFor("VFO A") && rx.waitFor("14.074000 MHz")
            && rx.waitFor("Rig: USB") && rx.waitFor("S9+10dB") && rx.quit();
    }
    if (success) {
        Terminal tx(txExecutable, home);
        success = tx.waitFor("VFO A 14074000 Hz") && tx.waitFor("Rig: USB")
            && tx.waitFor("PWR") && tx.send("\033OQ") && tx.waitFor("5.0W")
            && tx.send("\033OQ") && tx.waitFor("Transmission stopped")
            && tx.send("\004")
            && tx.waitFor("Enter saves") && tx.send("N1ABC\n")
            && tx.waitFor("14.075500 MHz (USB") && tx.send("\n")
            && tx.waitFor("QSO saved to log.adi");
        server.hz = 7074000;
        std::this_thread::sleep_for(2s);
        tx.clear();
        success = success && tx.send("\004") && tx.waitFor("7.075500 MHz (USB");
        server.hz = 14074000;
        std::this_thread::sleep_for(2s);
        tx.clear();
        success = success && tx.send("\n")
            && tx.waitFor("flrig VFO changed or unavailable");
        server.mode = 1;
        tx.clear();
        success = success && tx.waitFor("VFO A 14074000 Hz STALE") && tx.send("\004")
            && tx.waitFor("Cannot log QSO: flrig VFO A unavailable")
            && tx.waitFor("flrig transceiver is offline") && tx.quit();
    }
    if (success) {
        server.mode = 0;
        Terminal medium(txExecutable, home, 80);
        success = medium.waitFor("SWR") && medium.waitFor("PWR")
            && medium.send("\033OQ") && medium.waitFor("5.0W")
            && medium.send("\033OQ") && medium.waitFor("Transmission stopped") && medium.quit();
        server.mode = 1;
    }
    if (success) {
        Terminal offline(rxExecutable, home);
        success = offline.waitFor("FLRIG N/A") && offline.waitFor("transceiver is offline")
            && offline.quit();
    }
    if (success) {
        server.mode = 0;
        Terminal narrow(txExecutable, home, 60);
        success = narrow.waitFor("VFO A 14074000 Hz") && narrow.quit();
    }
    if (success) {
        server.modeFault = true;
        Terminal missingMode(txExecutable, home);
        success = missingMode.waitFor("VFO A 14074000 Hz")
            && missingMode.waitFor("Rig: N/A")
            && missingMode.waitFor("rig.get_modeA: invalid XML-RPC response")
            && missingMode.quit();
        server.modeFault = false;
    }
    if (success) {
        const auto manualHome = home / "manual";
        std::filesystem::create_directories(manualHome / ".modemy");
        std::ofstream common(manualHome / ".modemy" / "common.conf");
        common << "modemy-common 1\nreporter_dial_hz=21000000\n";
        common.close();
        Terminal manual(txExecutable, manualHome, 60);
        success = manual.waitFor("VFO CFG 21000000 Hz") && manual.quit();
    }
    if (success) {
        const auto bHome = home / "vfo-b";
        std::filesystem::create_directories(bHome / ".modemy");
        std::ofstream common(bHome / ".modemy" / "common.conf");
        common << "modemy-common 1\nflrig_endpoint=\"127.0.0.1:" << server.port
               << "\"\nflrig_vfo=\"B\"\ncenter_frequency=1500\n";
        common.close();
        Terminal rxB(rxExecutable, bHome);
        success = rxB.waitFor("VFO B") && rxB.waitFor("7.074000 MHz")
            && rxB.waitFor("Rig: LSB") && rxB.quit();
        if (success) {
            Terminal txB(txExecutable, bHome);
            success = txB.waitFor("VFO B 7074000 Hz") && txB.waitFor("Rig: LSB")
                && txB.send("\004") && txB.waitFor("Enter saves") && txB.send("N1ABC\n")
                && txB.waitFor("7.075500 MHz (USB") && txB.send("\n")
                && txB.waitFor("QSO saved to log.adi") && txB.quit();
            std::ifstream bLog(bHome / ".modemy" / "log.adi");
            const std::string bContents{std::istreambuf_iterator<char>(bLog),
                                        std::istreambuf_iterator<char>()};
            success = success && bContents.find("<FREQ:8>7.075500") != std::string::npos;
        }
    }
    std::ifstream log(home / ".modemy" / "log.adi");
    const std::string contents{std::istreambuf_iterator<char>(log),
                               std::istreambuf_iterator<char>()};
    success = success && contents.find("<FREQ:9>14.075500") != std::string::npos
        && contents.find("21.001500") == std::string::npos
        && contents.find("<EOR>", contents.find("<EOR>") + 5) == std::string::npos;
    std::error_code error;
    std::filesystem::remove_all(home, error);
    return success && !error;
}
}

int main(int argc, char** argv) {
    std::signal(SIGPIPE, SIG_IGN);
    if (argc == 4 && std::string(argv[1]) == "--ui") return testUi(argv[2], argv[3]) ? 0 : 1;
    if (!check(rtty::validFlrigEndpoint("") && rtty::validFlrigEndpoint("localhost:12345")
            && rtty::validFlrigEndpoint("[::1]:12345")
            && !rtty::validFlrigEndpoint("localhost") && !rtty::validFlrigEndpoint("a:0")
            && !rtty::validFlrigEndpoint("a:65536") && !rtty::validFlrigEndpoint("a/b:123"),
            "Endpoint validation failed")) return 1;
    Server server;
    if (!check(server.port != 0, "Cannot start fake flrig")) return 1;
    rtty::FlrigVfo vfo("127.0.0.1:" + std::to_string(server.port));
    if (!check(waitUntil([&] { return vfo.frequency() == 14074000; }), "Initial VFO failed"))
        return 1;
    if (!check(vfo.mode() == "USB", "VFO A mode not returned")) return 1;
    const auto meterIs = [&](bool transmitting, int value) {
        const auto meter = vfo.meter();
        return meter && meter->transmitting == transmitting && meter->value == value;
    };
    if (!check(waitUntil([&] { return meterIs(false, 58); }), "S-meter not read")) return 1;
    if (!check(!vfo.powerWatts(), "Power shown while TX is stopped")) return 1;
    server.ptt = 1;
    if (!check(waitUntil([&] { return meterIs(true, 24); }), "SWR not read on PTT")) return 1;
    server.ptt = 0;
    if (!check(waitUntil([&] { return meterIs(false, 58); }), "S-meter not restored")) return 1;
    vfo.setTransmitting(true);
    if (!check(!vfo.meter(), "S-meter value shown as SWR")
            || !check(waitUntil([&] { return meterIs(true, 24); }),
                      "SWR not read for local transmit")
            || !check(waitUntil([&] { return vfo.powerWatts() == 5.0; }),
                      "Scaled power not read for local transmit")) return 1;
    server.power = 0;
    if (!check(waitUntil([&] { return vfo.powerWatts() == 0.0; }),
               "Valid zero power was not retained")) return 1;
    server.power = -1;
    if (!check(waitUntil([&] { return !vfo.powerWatts(); }),
               "Invalid power returned a reading")) return 1;
    server.power = 50;
    server.powerScale = 0;
    if (!check(waitUntil([&] { return !vfo.powerWatts(); }),
               "Unsupported power meter returned a reading")
            || !check(meterIs(true, 24) && vfo.frequency() == 14074000,
                      "Unsupported power meter invalidated SWR or VFO")) return 1;
    server.powerScale = 10;
    server.scaleAsString = true;
    if (!check(waitUntil([&] { return vfo.powerWatts() == 5.0; }),
               "String power scale was not read")) return 1;
    server.powerFault = true;
    if (!check(waitUntil([&] { return !vfo.powerWatts(); }),
               "Power fault retained a reading")
            || !check(meterIs(true, 24) && vfo.frequency() == 14074000,
                      "Power fault invalidated SWR or VFO")) return 1;
    server.powerFault = false;
    if (!check(waitUntil([&] { return vfo.powerWatts() == 5.0; }),
               "Power meter did not recover")) return 1;
    server.meterFault = true;
    if (!check(waitUntil([&] { return !vfo.meter() && vfo.powerWatts() == 5.0; }),
               "SWR failure invalidated power")) return 1;
    server.meterFault = false;
    if (!check(waitUntil([&] { return meterIs(true, 24); }),
               "SWR did not recover")) return 1;
    vfo.setTransmitting(false);
    if (!check(!vfo.powerWatts(), "Power persisted after TX stopped")) return 1;
    vfo.setTransmitting(true);
    if (!check(!vfo.powerWatts(), "Power from previous TX was reused")
            || !check(waitUntil([&] { return vfo.powerWatts() == 5.0; }),
                      "Power was not read after TX restarted")) return 1;
    vfo.setTransmitting(false);
    server.meterFault = true;
    if (!check(waitUntil([&] { return !vfo.meter(); }), "Meter fault kept a reading")
            || !check(vfo.frequency() == 14074000 && vfo.error().empty(),
                      "Meter fault invalidated VFO")) return 1;
    server.meterFault = false;
    if (!check(rtty::sMeterReading(50).label == "S9"
            && rtty::sMeterReading(58).label == "S9+10dB"
            && rtty::swrReading(0).label == "1.0"
            && rtty::swrReading(24).level == rtty::MeterLevel::Warning
            && rtty::swrReading(48).label == "3.0"
            && rtty::swrReading(48).level == rtty::MeterLevel::Danger
            && rtty::swrReading(100).label == ">3", "Meter scaling failed")) return 1;
    server.rigModeA = 2;
    if (!check(waitUntil([&] { return vfo.mode() == "AM"; }), "Mode change missed")) return 1;
    server.modeFault = true;
    if (!check(waitUntil([&] { return !vfo.mode() && !vfo.modeError().empty(); }),
               "Mode fault did not invalidate mode")
            || !check(vfo.frequency() == 14074000, "Mode fault invalidated frequency")) return 1;
    server.modeFault = false;
    if (!check(waitUntil([&] { return vfo.mode() == "AM"; }), "Mode recovery failed")) return 1;
    server.mode = 4;
    std::this_thread::sleep_for(1500ms);
    if (!check(vfo.frequency() == 14074000, "Typed XML-RPC string failed")) return 1;
    server.mode = 5;
    if (!check(waitUntil([&] { return !vfo.frequency(); }),
               "Unexpected XML-RPC value type accepted")
            || !check(vfo.lastFrequency() == 14074000,
               "Last successful VFO frequency was not retained")) return 1;
    server.mode = 0;
    if (!check(waitUntil([&] { return vfo.frequency() == 14074000; }),
               "Recovery after invalid XML-RPC type failed")) return 1;
    const auto start = std::chrono::duration_cast<std::chrono::seconds>(
        std::chrono::system_clock::now().time_since_epoch()).count() + 1;
    std::this_thread::sleep_for(2500ms);
    if (!check(vfo.frequencyForSlot(start, 1) == 14074000, "Stable slot not recognized"))
        return 1;
    server.hz = 7074000;
    if (!check(waitUntil([&] { return vfo.frequency() == 7074000; }), "VFO change missed")
            || !check(!vfo.frequencyForSlot(start, 4), "Changed slot was accepted"))
        return 1;
    std::this_thread::sleep_for(4s);
    const auto boundaryEnd = std::chrono::duration_cast<std::chrono::seconds>(
        std::chrono::system_clock::now().time_since_epoch()).count() + 3;
    const auto boundaryStart = boundaryEnd - 4;
    server.switchHz = 14074000;
    server.switchAt = boundaryEnd;
    std::this_thread::sleep_until(std::chrono::system_clock::time_point(
        std::chrono::seconds(boundaryEnd)) + 100ms);
    if (!check(vfo.frequencyForSlot(boundaryStart, 4) == 7074000,
               "Post-slot VFO change invalidated the preceding slot")) return 1;
    if (!check(waitUntil([&] { return vfo.frequency() == 14074000; }),
               "Post-slot VFO change was not polled")) return 1;
    const auto transmitSlotStart = std::chrono::duration_cast<std::chrono::seconds>(
        std::chrono::system_clock::now().time_since_epoch()).count() + 3;
    server.switchHz = 7074000;
    server.switchAt = transmitSlotStart + 1;
    std::this_thread::sleep_until(std::chrono::system_clock::time_point(
        std::chrono::seconds(transmitSlotStart + 4)) + 100ms);
    if (!check(vfo.frequencyForSlot(transmitSlotStart, 4) == 7074000,
               "Early TX VFO change invalidated the slot")) return 1;
    if (!check(waitUntil([&] { return vfo.frequency() == 7074000; }),
               "Early TX VFO change was not polled")) return 1;
    server.switchAt = 0;
    server.hz = 7074000;
    if (!check(waitUntil([&] { return vfo.frequency() == 7074000; }),
               "VFO recovery after post-slot change failed")) return 1;
    server.mode = 1;
    if (!check(waitUntil([&] { return !vfo.frequency(); }), "Offline rig returned a VFO")
            || !check(!vfo.mode(), "Offline rig returned a stale mode")
            || !check(!vfo.error().empty(), "Offline rig did not report an error")) return 1;
    server.mode = 2;
    std::this_thread::sleep_for(1500ms);
    if (!check(!vfo.frequency(), "XML-RPC fault returned a VFO")) return 1;
    server.mode = 0;
    if (!check(waitUntil([&] { return vfo.frequency() == 7074000; }), "Recovery failed"))
        return 1;
    server.mode = 3;
    if (!check(waitUntil([&] { return !vfo.frequency(); }, 5s), "Timeout kept stale VFO")
            || !check(!server.badRequest, "Wrong XML-RPC method or path")) return 1;
    {
        Server bServer;
        if (!check(bServer.port != 0, "Cannot start VFO B server")) return 1;
        rtty::FlrigVfo vfoB("127.0.0.1:" + std::to_string(bServer.port), rtty::FlrigVfoId::B);
        if (!check(waitUntil([&] { return vfoB.frequency() == 7074000 && vfoB.mode() == "LSB"; }),
                   "VFO B frequency or mode failed")
                || !check(bServer.aRequests == 0 && bServer.bRequests >= 2,
                          "VFO B read queried VFO A")) return 1;
        bServer.rigModeB = 2;
        if (!check(waitUntil([&] { return vfoB.mode() == "AM"; }),
                   "VFO B mode change missed")) return 1;
    }
    {
        Server pttServer;
        if (!check(pttServer.port != 0, "Cannot start PTT flrig server")) return 1;
        rtty::FlrigVfo pttVfo("127.0.0.1:" + std::to_string(pttServer.port));
        std::string failure;
        if (!check(pttVfo.key(failure) && pttServer.ptt == 1,
                   "flrig PTT key request failed")
                || !check(pttVfo.unkey(failure) && pttServer.ptt == 0,
                          "flrig PTT release request failed")) return 1;
    }
    return 0;
}
