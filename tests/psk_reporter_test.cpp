#include "rtty/psk_reporter.hpp"

#include <algorithm>
#include <cstdint>
#include <chrono>
#include <arpa/inet.h>
#include <iostream>
#include <limits>
#include <poll.h>
#include <string>
#include <sys/socket.h>
#include <unistd.h>
#include <vector>

namespace {

std::uint16_t read16(const std::vector<std::uint8_t>& packet, std::size_t offset) {
    return static_cast<std::uint16_t>((packet.at(offset) << 8) | packet.at(offset + 1));
}

std::uint32_t read32(const std::vector<std::uint8_t>& packet, std::size_t offset) {
    return (static_cast<std::uint32_t>(read16(packet, offset)) << 16)
        | read16(packet, offset + 2);
}

std::string readString(const std::vector<std::uint8_t>& packet, std::size_t& offset) {
    const auto length = packet.at(offset++);
    std::string result;
    for (unsigned i = 0; i < length; ++i) result += static_cast<char>(packet.at(offset++));
    return result;
}

bool verifyPacket(const std::vector<std::uint8_t>& packet,
                  const std::vector<rtty::ReporterSpot>& spots,
                  const std::string& receiverLocator = "FN42HN",
                  const std::vector<std::string>& station = {}) {
    if (packet.size() < 16 || read16(packet, 0) != 10
            || read16(packet, 2) != packet.size()) return false;
    std::size_t offset = 16;
    const std::size_t fields = 3 + station.size();
    const std::size_t templateLength = (10 + 8 * fields + 3) / 4 * 4;
    if (read16(packet, offset) != 3 || read16(packet, offset + 2) != templateLength
            || read16(packet, offset + 4) != 0x9992
            || read16(packet, offset + 6) != fields) return false;
    if (!station.empty() && (read16(packet, offset + 34) != 0x8009
            || read16(packet, offset + 42) != 0x800d
            || read32(packet, offset + 46) != 30351)) return false;
    offset += templateLength;
    const auto hasSnr = [&spots](bool present) {
        return std::any_of(spots.begin(), spots.end(), [present](const auto& spot) {
            return spot.snrDb.has_value() == present;
        });
    };
    if (hasSnr(false)) {
        if (read16(packet, offset) != 2 || read16(packet, offset + 2) != 52
                || read16(packet, offset + 4) != 0x9993) return false;
        offset += 52;
    }
    if (hasSnr(true)) {
        if (read16(packet, offset) != 2 || read16(packet, offset + 2) != 60
                || read16(packet, offset + 4) != 0x9994
                || read16(packet, offset + 6) != 7
                || read16(packet, offset + 24) != 0x8006
                || read16(packet, offset + 26) != 1
                || read32(packet, offset + 28) != 30351) return false;
        offset += 60;
    }
    const auto receiverSet = offset;
    if (read16(packet, offset) != 0x9992) return false;
    const auto receiverLength = read16(packet, offset + 2);
    offset += 4;
    if (readString(packet, offset) != "N1DQ" || readString(packet, offset) != receiverLocator
            || readString(packet, offset) != rtty::reporterSoftware()) return false;
    for (const auto& text : station)
        if (readString(packet, offset) != text) return false;
    offset = receiverSet + receiverLength;
    std::vector<std::string> seen;
    while (offset < packet.size()) {
        const auto start = offset;
        const auto id = read16(packet, offset);
        const auto length = read16(packet, offset + 2);
        if ((id != 0x9993 && id != 0x9994) || length < 4 || length % 4 != 0
                || start + length > packet.size()) return false;
        const auto end = start + length;
        offset += 4;
        while (offset < end && packet.at(offset) != 0) {
            const auto callsign = readString(packet, offset);
            const auto found = std::find_if(spots.begin(), spots.end(),
                [&](const auto& spot) { return spot.callsign == callsign; });
            if (found == spots.end()
                    || std::find(seen.begin(), seen.end(), callsign) != seen.end()
                    || found->snrDb.has_value() != (id == 0x9994)
                    || read32(packet, offset) != found->frequencyHz) return false;
            offset += 4;
            if (found->snrDb && packet.at(offset++) != static_cast<std::uint8_t>(*found->snrDb))
                return false;
            if (readString(packet, offset) != found->mode || packet.at(offset++) != 1
                    || readString(packet, offset) != found->locator
                    || read32(packet, offset) != found->utcSeconds) return false;
            offset += 4;
            if (offset > end) return false;
            seen.push_back(callsign);
        }
        if (end - offset >= 4) return false;
        while (offset < end) if (packet.at(offset++) != 0) return false;
    }
    return seen.size() == spots.size();
}

bool testPacket() {
    const rtty::ReporterConfig config{"n1dq", "fn42hn", 14074000};
    const std::vector<rtty::ReporterSpot> spots{
        {"W1ABC", "FN42", "FT8", 14075000, 1700000000, -21},
        {"AJ4VD", "", "WSPR", 14075600, 1700000100, std::nullopt},
        {"K1XYZ", "", "FT8", 14075200, 1700000020, 0},
        {"K2XYZ", "FN20", "FT8", 14075300, 1700000030, 127},
        {"K3XYZ", "FN20", "FT8", 14075400, 1700000040, -128}
    };
    const auto packet = rtty::reporterPacket(config, spots, 1700000200, 7, 42);
    return read32(packet, 4) == 1700000200 && read32(packet, 8) == 7
        && read32(packet, 12) == 42 && verifyPacket(packet, spots);
}

bool testValidation() {
    std::string error;
    return rtty::validReporterConfig({"N1DQ", "FN42hn", 14074000}, error)
        && !rtty::validReporterConfig({"", "FN42", 14074000}, error) && !error.empty()
        && !rtty::validReporterConfig({"N1DQ", "ZZ99", 14074000}, error)
        && !rtty::validReporterConfig({"N1DQ", "FN42", 0}, error)
        && rtty::validReporterConfig({"N1DQ", "FN42", 0, true}, error)
        && !rtty::validReporterConfig({"N1DQ", "FN42", UINT32_MAX}, error)
        && !rtty::validReporterCallsign("<...>")
        && !rtty::validReporterCallsign("N1//DQ")
        && rtty::validReporterCallsign("EA8/N1DQ");
}

bool testLoopback() {
    const int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) return false;
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (bind(fd, reinterpret_cast<sockaddr*>(&address), sizeof(address)) != 0) {
        close(fd);
        return false;
    }
    socklen_t addressSize = sizeof(address);
    if (getsockname(fd, reinterpret_cast<sockaddr*>(&address), &addressSize) != 0) {
        close(fd);
        return false;
    }
    const auto receive = [fd] {
        pollfd descriptor{fd, POLLIN, 0};
        if (poll(&descriptor, 1, 3000) != 1) return std::vector<std::uint8_t>{};
        std::vector<std::uint8_t> data(1200);
        const auto count = recv(fd, data.data(), data.size(), 0);
        if (count < 0) return std::vector<std::uint8_t>{};
        data.resize(static_cast<std::size_t>(count));
        return data;
    };
    bool correct = false;
    {
        rtty::PskReporter reporter({"N1DQ", "FN42", 14074000}, "127.0.0.1",
                                   std::to_string(ntohs(address.sin_port)),
                                   std::chrono::milliseconds(400));
        const rtty::DecodedSpot first{"W1ABC", "FN42", "FT8", 1000, 1700000000, -21.2};
        reporter.submit(first);
        reporter.submit(first);
        reporter.submit({"AJ4VD", "EL89", "WSPR", 1500.4, 1700000010});
        reporter.submit({"N2XYZ", "", "FT8", 1300, 1700000015,
                         std::numeric_limits<double>::quiet_NaN()});
        const bool invalidReported = reporter.error().find("SNR out of range") != std::string::npos;
        auto packet = receive();
        if (!packet.empty()) {
            const bool firstCorrect = verifyPacket(packet, {
                {"W1ABC", "FN42", "FT8", 14075000, 1700000000, -21},
                {"AJ4VD", "EL89", "WSPR", 14075500, 1700000010, std::nullopt},
                {"N2XYZ", "", "FT8", 14075300, 1700000015, std::nullopt}
            }, "FN42");
            reporter.submit(first);
            reporter.submit({"K1XYZ", "", "FT8", 1200, 1700000020, 3.6});
            auto next = receive();
            if (!next.empty()) {
                const bool nextCorrect = read32(next, 8) == 3
                    && verifyPacket(next, {
                        {"K1XYZ", "", "FT8", 14075200, 1700000020, 4}
                    }, "FN42");
                correct = invalidReported && firstCorrect && nextCorrect && reporter.error().empty();
                reporter.submit({"K2XYZ", "", "FT8", 1200, 1700000030});
                correct = correct && reporter.active() && reporter.stop() == 1
                    && !reporter.active();
            }
        }
    }
    if (correct) {
        rtty::PskReporter reporter({"N1DQ", "FN42", 14074000}, "127.0.0.1",
                                   std::to_string(ntohs(address.sin_port)),
                                   std::chrono::seconds(5));
        reporter.submit({"K2XYZ", "", "FT8", 1200, 1700000030});
        const auto unsent = reporter.stop();
        const auto packet = receive();
        correct = unsent == 0 && !packet.empty() && reporter.error().empty()
            && verifyPacket(packet, {
                {"K2XYZ", "", "FT8", 14075200, 1700000030, std::nullopt}
            }, "FN42");
    }
    if (correct) {
        rtty::PskReporter reporter({"N1DQ", "FN42", 0, true}, "127.0.0.1",
                                   std::to_string(ntohs(address.sin_port)),
                                   std::chrono::seconds(5));
        reporter.submit({"K3XYZ", "", "FT8", 1200, 1700000030}, 7074000);
        reporter.submit({"K4XYZ", "", "WSPR", 1500, 1700000030}, 14095600);
        reporter.submit({"K6XYZ", "", "FT4", 1000, 1700000037}, 14080000);
        reporter.submit({"K5XYZ", "", "FT8", 1000, 1700000030}, 0);
        const auto unsent = reporter.stop();
        const auto packet = receive();
        correct = unsent == 0 && !packet.empty() && verifyPacket(packet, {
            {"K3XYZ", "", "FT8", 7075200, 1700000030, std::nullopt},
            {"K4XYZ", "", "WSPR", 14097100, 1700000030, std::nullopt},
            {"K6XYZ", "", "FT4", 14081000, 1700000037, std::nullopt}
        }, "FN42");
    }
    close(fd);
    return correct;
}

bool testAnnouncement() {
    const int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) return false;
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    socklen_t addressSize = sizeof(address);
    if (bind(fd, reinterpret_cast<sockaddr*>(&address), sizeof(address)) != 0
            || getsockname(fd, reinterpret_cast<sockaddr*>(&address), &addressSize) != 0) {
        close(fd);
        return false;
    }
    const auto receive = [fd](int timeout) {
        pollfd descriptor{fd, POLLIN, 0};
        if (poll(&descriptor, 1, timeout) != 1) return std::vector<std::uint8_t>{};
        std::vector<std::uint8_t> data(1200);
        const auto count = recv(fd, data.data(), data.size(), 0);
        data.resize(count < 0 ? 0 : static_cast<std::size_t>(count));
        return data;
    };
    bool correct = false;
    {
        rtty::PskReporter reporter({"N1DQ", "FN42", 14074000, false, "EFHW"}, "127.0.0.1",
                                   std::to_string(ntohs(address.sin_port)),
                                   std::chrono::seconds(20));
        reporter.setStation(true, "FLRig IC-7300");
        reporter.submit({"W1ABC", "FN42", "FT8", 1000, 1700000000});
        // Announced at a tenth of the interval, without waiting for the first batch.
        const auto packet = receive(5000);
        correct = !packet.empty()
            && verifyPacket(packet, {}, "FN42", {"EFHW", "FLRig IC-7300"});
        // An announcement must not cause pending spots to be dropped on exit.
        correct = correct && reporter.stop() == 0 && verifyPacket(receive(3000), {
            {"W1ABC", "FN42", "FT8", 14075000, 1700000000, std::nullopt}
        }, "FN42", {"EFHW", "FLRig IC-7300"});
    }
    if (correct) {
        // Switching to a monitored mode after startup announces immediately.
        rtty::PskReporter reporter({"N1DQ", "FN42", 14074000}, "127.0.0.1",
                                   std::to_string(ntohs(address.sin_port)),
                                   std::chrono::seconds(10));
        correct = receive(1500).empty();
        reporter.setStation(true, "");
        const auto packet = receive(3000);
        correct = correct && !packet.empty() && verifyPacket(packet, {}, "FN42");
    }
    close(fd);
    return correct;
}
}

int main() {
    if (!testValidation() || !testPacket() || !testLoopback() || !testAnnouncement()) {
        std::cerr << "PSK Reporter validation, IPFIX packet, or loopback failed\n";
        return 1;
    }
    std::cout << "PSK Reporter packet tests passed\n";
    return 0;
}
