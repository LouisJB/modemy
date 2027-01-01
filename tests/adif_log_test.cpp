#include "rtty/adif_log.hpp"
#include "rtty/modem_catalog.hpp"

#include <cstdlib>
#include <array>
#include <filesystem>
#include <fcntl.h>
#include <fstream>
#include <iostream>
#include <iterator>
#include <string>
#include <sys/file.h>
#include <unistd.h>

namespace {
std::string readFile(const std::filesystem::path& path) {
    std::ifstream input(path);
    return {std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
}

bool testAdif(const std::filesystem::path& directory) {
    rtty::AdifContact contact{"M0ABC/P", "k1abc", "THOR22",
                              14074000, 1500, 1704067200};
    std::string record, error;
    const std::string expected =
        "<CALL:7>M0ABC/P <QSO_DATE:8>20240101 <TIME_ON:6>000000 "
        "<MODE:4>THOR <SUBMODE:6>THOR22 <APP_MODEMY_MODE:6>THOR22 "
        "<STATION_CALLSIGN:5>K1ABC <FREQ:9>14.075500 "
        "<APP_MODEMY_DIAL_HZ:8>14074000 <APP_MODEMY_AUDIO_HZ:4>1500 <EOR>\n";
    if (!rtty::adifRecord(contact, record, error) || record != expected) {
        std::cerr << "Unexpected ADIF record: " << record << " " << error << '\n';
        return false;
    }
    for (const auto& modem : rtty::modemCatalog()) {
        if (!modem.transmitSupported || modem.family == rtty::ModemFamily::Wspr) continue;
        contact.modem = modem.name;
        if (!rtty::adifRecord(contact, record, error)) {
            std::cerr << modem.name << ": " << error << '\n';
            return false;
        }
    }
    struct Mapping {
        const char* modem;
        const char* fields;
    };
    constexpr std::array<Mapping, 7> mappings = {{
        {"CW", "<MODE:2>CW"},
        {"MFSK32", "<MODE:4>MFSK <SUBMODE:6>MFSK32"},
        {"BPSK31", "<MODE:3>PSK <SUBMODE:5>PSK31"},
        {"BPSK63", "<MODE:3>PSK <SUBMODE:5>PSK63"},
        {"PSK125R", "<MODE:3>PSK <APP_MODEMY_MODE:7>PSK125R"},
        {"DominoEX11", "<MODE:6>DOMINO <SUBMODE:8>DOMINOEX"},
        {"Contestia 8/500", "<MODE:8>CONTESTI"}
    }};
    for (const auto& mapping : mappings) {
        contact.modem = mapping.modem;
        if (!rtty::adifRecord(contact, record, error)
                || record.find(mapping.fields) == std::string::npos) {
            std::cerr << "Incorrect ADIF mode mapping for " << mapping.modem << '\n';
            return false;
        }
    }
    contact.modem = "SCAMPFSK";
    contact.dialHz = 0;
    if (!rtty::adifRecord(contact, record, error)
            || record.find("<MODE:3>FSK") == std::string::npos
            || record.find("<FREQ:") != std::string::npos) return false;

    const auto path = directory / "logs" / "log.adi";
    if (!rtty::appendAdifContact(path, contact, error)
            || !rtty::appendAdifContact(path, contact, error)) {
        std::cerr << error << '\n';
        return false;
    }
    const auto contents = readFile(path);
    const auto first = contents.find("<EOR>");
    if (contents.find("<EOH>") == std::string::npos || first == std::string::npos
            || contents.find("<EOR>", first + 5) == std::string::npos) return false;
    const int fd = open(path.c_str(), O_RDWR);
    if (fd < 0 || flock(fd, LOCK_EX | LOCK_NB) != 0) {
        if (fd >= 0) close(fd);
        return false;
    }
    const bool lockedWrite = rtty::appendAdifContact(path, contact, error);
    flock(fd, LOCK_UN);
    close(fd);
    if (lockedWrite || error.empty() || readFile(path) != contents) return false;
    contact.callsign = "";
    if (rtty::appendAdifContact(path, contact, error) || readFile(path) != contents)
        return false;
    contact.callsign = "N1ABC";
    {
        std::ofstream invalid(directory / "invalid.adi");
        invalid << "<CALL:5>N1ABC";
    }
    if (rtty::appendAdifContact(directory / "invalid.adi", contact, error)
            || readFile(directory / "invalid.adi") != "<CALL:5>N1ABC"
            || error.empty()) return false;
    return !rtty::appendAdifContact(directory, contact, error) && !error.empty();
}
}

int main() {
    std::string pattern = (std::filesystem::temp_directory_path()
                           / "modemy-adif-test-XXXXXX").string();
    if (mkdtemp(pattern.data()) == nullptr) return 1;
    const std::filesystem::path directory(pattern);
    const bool success = testAdif(directory);
    std::error_code error;
    std::filesystem::remove_all(directory, error);
    if (error) {
        std::cerr << "Could not clean test directory: " << error.message() << '\n';
        return 1;
    }
    if (!success) std::cerr << "ADIF logging test failed\n";
    return success ? 0 : 1;
}
