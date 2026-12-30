#include "rtty/adif_log.hpp"

#include <algorithm>
#include <array>
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <iomanip>
#include <limits>
#include <sstream>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>

namespace rtty {
namespace {

struct Mode {
    std::string_view modem;
    std::string_view mode;
    std::string_view submode;
};

constexpr std::array<Mode, 17> kModes = {{
    {"RTTY", "RTTY", ""}, {"RTTY WX", "RTTY", ""},
    {"MFSK16", "MFSK", "MFSK16"}, {"MFSK32", "MFSK", "MFSK32"},
    {"BPSK31", "PSK", "PSK31"}, {"BPSK63", "PSK", "PSK63"},
    {"PSK125R", "PSK", ""}, {"SCAMPFSK", "FSK", ""},
    {"DominoEX11", "DOMINO", "DOMINOEX"},
    {"Olivia 8/250", "OLIVIA", ""}, {"Olivia 8/500", "OLIVIA", ""},
    {"Contestia 8/250", "CONTESTI", ""}, {"Contestia 8/500", "CONTESTI", ""},
    {"THOR16", "THOR", "THOR16"}, {"THOR22", "THOR", "THOR22"},
    {"MT63-1000L", "MT63", ""}, {"CW", "CW", ""}
}};

void field(std::string& record, std::string_view name, std::string_view value) {
    record += '<';
    record += name;
    record += ':' + std::to_string(value.size()) + '>';
    record += value;
    record += ' ';
}

bool completeEnding(int fd, off_t size, std::string& error) {
    constexpr std::size_t kTailSize = 4096;
    const auto length = static_cast<std::size_t>(std::min<off_t>(size, kTailSize));
    std::string tail(length, '\0');
    const ssize_t count = pread(fd, tail.data(), length, size - length);
    if (count < 0 || static_cast<std::size_t>(count) != length) {
        error = "Cannot inspect existing ADIF log";
        return false;
    }
    const auto end = tail.find_last_not_of(" \t\r\n");
    if (end == std::string::npos || end < 4) {
        error = "Existing ADIF log has no complete final record";
        return false;
    }
    std::string suffix = tail.substr(end - 4, 5);
    for (char& ch : suffix) {
        if (ch >= 'a' && ch <= 'z') ch = static_cast<char>(ch - 'a' + 'A');
    }
    if (suffix != "<EOR>" && suffix != "<EOH>") {
        error = "Existing ADIF log has no complete final record";
        return false;
    }
    return true;
}
}

bool validContactCallsign(std::string_view callsign) {
    if (callsign.empty() || callsign.size() > 32) return false;
    return std::all_of(callsign.begin(), callsign.end(), [](char ch) {
        return (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') || ch == '/';
    });
}

bool adifRecord(const AdifContact& contact, std::string& record, std::string& error) {
    record.clear();
    error.clear();
    if (!validContactCallsign(contact.callsign)) {
        error = "Enter a contact callsign using letters, digits, or /";
        return false;
    }
    std::string station = contact.stationCallsign;
    for (char& ch : station) {
        if (ch >= 'a' && ch <= 'z') ch = static_cast<char>(ch - 'a' + 'A');
    }
    if (!station.empty() && !validContactCallsign(station)) {
        error = "Configured station callsign cannot be written to ADIF";
        return false;
    }
    const auto mode = std::find_if(kModes.begin(), kModes.end(),
        [&](const Mode& value) { return value.modem == contact.modem; });
    if (mode == kModes.end()) {
        error = "No ADIF mode mapping for " + contact.modem;
        return false;
    }
    std::tm utc{};
    if (gmtime_r(&contact.loggedAt, &utc) == nullptr) {
        error = "Cannot determine UTC log time";
        return false;
    }
    char date[16]{}, time[16]{};
    if (std::strftime(date, sizeof(date), "%Y%m%d", &utc) == 0
            || std::strftime(time, sizeof(time), "%H%M%S", &utc) == 0) {
        error = "Cannot format UTC log time";
        return false;
    }
    field(record, "CALL", contact.callsign);
    field(record, "QSO_DATE", date);
    field(record, "TIME_ON", time);
    field(record, "MODE", mode->mode);
    if (!mode->submode.empty()) field(record, "SUBMODE", mode->submode);
    field(record, "APP_MODEMY_MODE", contact.modem);
    if (!station.empty()) field(record, "STATION_CALLSIGN", station);
    if (contact.dialHz != 0) {
        if (contact.audioHz > std::numeric_limits<std::uint64_t>::max() - contact.dialHz) {
            error = "Configured frequency is out of range";
            record.clear();
            return false;
        }
        const auto rfHz = contact.dialHz + contact.audioHz;
        std::ostringstream frequency;
        frequency << rfHz / 1000000 << '.' << std::setfill('0')
                  << std::setw(6) << rfHz % 1000000;
        field(record, "FREQ", frequency.str());
        field(record, "APP_MODEMY_DIAL_HZ", std::to_string(contact.dialHz));
        field(record, "APP_MODEMY_AUDIO_HZ", std::to_string(contact.audioHz));
    }
    record += "<EOR>\n";
    return true;
}

bool appendAdifContact(const std::filesystem::path& path,
                       const AdifContact& contact, std::string& error) {
    std::string record;
    if (!adifRecord(contact, record, error)) return false;
    std::error_code ec;
    std::filesystem::create_directories(path.parent_path(), ec);
    if (ec) {
        error = "Cannot create log directory: " + ec.message();
        return false;
    }
    const int fd = open(path.c_str(), O_RDWR | O_CREAT | O_APPEND, 0600);
    if (fd < 0) {
        error = "Cannot open ADIF log: " + std::string(std::strerror(errno));
        return false;
    }
    bool success = false;
    if (flock(fd, LOCK_EX | LOCK_NB) != 0) {
        error = "Cannot lock ADIF log: " + std::string(std::strerror(errno));
    } else {
        struct stat info{};
        if (fstat(fd, &info) != 0 || !S_ISREG(info.st_mode)) {
            error = "ADIF log is not a readable regular file";
        } else if (info.st_size == 0 || completeEnding(fd, info.st_size, error)) {
            if (info.st_size == 0) {
                record.insert(0, "Modemy ADIF log\n<ADIF_VER:5>3.1.7 <PROGRAMID:6>Modemy <EOH>\n");
            } else {
                record.insert(0, "\n");
            }
            std::size_t written = 0;
            while (written < record.size()) {
                const ssize_t n = write(fd, record.data() + written, record.size() - written);
                if (n < 0 && errno == EINTR) continue;
                if (n <= 0) {
                    error = "Cannot append ADIF log; a partial record may have been written";
                    break;
                }
                written += static_cast<std::size_t>(n);
            }
            if (written == record.size()) {
                if (fsync(fd) == 0) success = true;
                else error = "Could not sync ADIF log; check for a saved record before retrying";
            }
        }
        flock(fd, LOCK_UN);
    }
    if (close(fd) != 0 && success) {
        error = "Could not close ADIF log; check for a saved record before retrying";
        success = false;
    }
    return success;
}

}  // namespace rtty
