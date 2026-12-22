#include "rtty/psk_reporter.hpp"

#include <cstdint>
#include <chrono>
#include <arpa/inet.h>
#include <iostream>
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

bool testPacket() {
    const rtty::ReporterConfig config{"n1dq", "fn42hn", 14074000};
    const std::vector<rtty::ReporterSpot> spots{
        {"W1ABC", "FN42", "FT8", 14075000, 1700000000},
        {"AJ4VD", "", "WSPR", 14075600, 1700000100}
    };
    const auto packet = rtty::reporterPacket(config, spots, 1700000200, 7, 42);
    if (read16(packet, 0) != 10 || read16(packet, 2) != packet.size()
            || read32(packet, 4) != 1700000200 || read32(packet, 8) != 7
            || read32(packet, 12) != 42) return false;
    std::size_t offset = 16;
    if (read16(packet, offset) != 3 || read16(packet, offset + 2) != 36
            || read16(packet, offset + 4) != 0x9992) return false;
    offset += 36;
    if (read16(packet, offset) != 2 || read16(packet, offset + 2) != 52
            || read16(packet, offset + 4) != 0x9993) return false;
    offset += 52;
    const auto receiverSet = offset;
    if (read16(packet, offset) != 0x9992) return false;
    const auto receiverLength = read16(packet, offset + 2);
    offset += 4;
    if (readString(packet, offset) != "N1DQ" || readString(packet, offset) != "FN42HN"
            || readString(packet, offset) != "Modemy 0.1.0") return false;
    offset = receiverSet + receiverLength;
    const auto senderSet = offset;
    if (read16(packet, offset) != 0x9993) return false;
    const auto senderLength = read16(packet, offset + 2);
    offset += 4;
    for (const auto& spot : spots) {
        if (readString(packet, offset) != spot.callsign
                || read32(packet, offset) != spot.frequencyHz) return false;
        offset += 4;
        if (readString(packet, offset) != spot.mode || packet.at(offset++) != 1
                || readString(packet, offset) != spot.locator
                || read32(packet, offset) != spot.utcSeconds) return false;
        offset += 4;
    }
    return senderSet + senderLength == packet.size() && senderLength % 4 == 0;
}

bool testValidation() {
    std::string error;
    return rtty::validReporterConfig({"N1DQ", "FN42hn", 14074000}, error)
        && !rtty::validReporterConfig({"", "FN42", 14074000}, error) && !error.empty()
        && !rtty::validReporterConfig({"N1DQ", "ZZ99", 14074000}, error)
        && !rtty::validReporterConfig({"N1DQ", "FN42", 0}, error)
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
        const rtty::DecodedSpot first{"W1ABC", "FN42", "FT8", 1000, 1700000000};
        reporter.submit(first);
        reporter.submit(first);
        reporter.submit({"AJ4VD", "EL89", "WSPR", 1500.4, 1700000010});
        auto packet = receive();
        if (!packet.empty()) {
            std::size_t offset = 16 + 36 + 52;
            offset += read16(packet, offset + 2);
            const auto setEnd = offset + read16(packet, offset + 2);
            offset += 4;
            const bool firstCorrect = readString(packet, offset) == "W1ABC"
                && read32(packet, offset) == 14075000;
            offset += 4;
            const bool firstFields = readString(packet, offset) == "FT8"
                && packet.at(offset++) == 1 && readString(packet, offset) == "FN42"
                && read32(packet, offset) == 1700000000;
            offset += 4;
            const bool secondCorrect = readString(packet, offset) == "AJ4VD"
                && read32(packet, offset) == 14075500;
            offset += 4;
            const bool secondFields = readString(packet, offset) == "WSPR"
                && packet.at(offset++) == 1 && readString(packet, offset) == "EL89"
                && read32(packet, offset) == 1700000010;
            offset += 4;
            reporter.submit(first);
            reporter.submit({"K1XYZ", "", "FT8", 1200, 1700000020});
            auto next = receive();
            if (!next.empty()) {
                std::size_t nextOffset = 16 + 36 + 52;
                nextOffset += read16(next, nextOffset + 2);
                const auto nextEnd = nextOffset + read16(next, nextOffset + 2);
                nextOffset += 4;
                const bool nextCorrect = read32(next, 8) == 2
                    && readString(next, nextOffset) == "K1XYZ"
                    && read32(next, nextOffset) == 14075200;
                nextOffset += 4;
                const bool fields = readString(next, nextOffset) == "FT8"
                    && next.at(nextOffset++) == 1 && readString(next, nextOffset).empty()
                    && read32(next, nextOffset) == 1700000020;
                nextOffset += 4;
                correct = firstCorrect && firstFields && secondCorrect && secondFields
                    && setEnd - offset < 4 && nextCorrect && fields
                    && nextEnd - nextOffset < 4 && reporter.error().empty();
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
        correct = reporter.stop() == 0 && !receive().empty() && reporter.error().empty();
    }
    close(fd);
    return correct;
}
}

int main() {
    if (!testValidation() || !testPacket() || !testLoopback()) {
        std::cerr << "PSK Reporter validation, IPFIX packet, or loopback failed\n";
        return 1;
    }
    std::cout << "PSK Reporter packet tests passed\n";
    return 0;
}
