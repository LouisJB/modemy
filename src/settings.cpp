#include "rtty/settings.hpp"
#include "rtty/flrig.hpp"

#include <algorithm>
#include <array>
#include <cerrno>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <fcntl.h>
#include <fstream>
#include <iomanip>
#include <limits>
#include <set>
#include <sstream>
#include <sys/stat.h>
#include <unistd.h>
#include <utility>

namespace rtty {
namespace {

bool validReporterAntenna(const std::string& text) {
    return text.size() <= 64 && std::none_of(text.begin(), text.end(), [](unsigned char ch) {
        return ch < 0x20 || ch == 0x7f;
    });
}

bool validPttPort(const std::string& path) {
    return path.find('\0') == std::string::npos
        && (path.empty() || std::filesystem::path(path).is_absolute());
}

std::optional<FlrigVfoId> parseFlrigVfo(const std::string& value) {
    if (value == "A") return FlrigVfoId::A;
    if (value == "B") return FlrigVfoId::B;
    return std::nullopt;
}

std::optional<AppSettings::PttMode> parsePttMode(const std::string& value) {
    if (value == "off") return AppSettings::PttMode::Off;
    if (value == "tty") return AppSettings::PttMode::Tty;
    if (value == "flrig") return AppSettings::PttMode::Flrig;
    if (value == "cat") return AppSettings::PttMode::Cat;
    return std::nullopt;
}

const char* pttModeName(AppSettings::PttMode mode) {
    switch (mode) {
    case AppSettings::PttMode::Off: return "off";
    case AppSettings::PttMode::Tty: return "tty";
    case AppSettings::PttMode::Flrig: return "flrig";
    case AppSettings::PttMode::Cat: return "cat";
    }
    return nullptr;
}

bool ensureDirectory(const std::filesystem::path& directory, std::string& error) {
    if (::mkdir(directory.c_str(), 0700) == 0) {
        return true;
    }
    if (errno == EEXIST) {
        struct stat info {};
        if (::stat(directory.c_str(), &info) == 0 && S_ISDIR(info.st_mode)) {
            if (::chmod(directory.c_str(), 0700) == 0) {
                return true;
            }
            error = "Cannot restrict permissions on " + directory.string()
                + ": " + std::strerror(errno);
            return false;
        }
        error = directory.string() + " exists but is not a directory";
    } else {
        error = "Cannot create " + directory.string() + ": " + std::strerror(errno);
    }
    return false;
}

bool writeFile(int fd, const std::string& contents, std::string& error) {
    std::size_t offset = 0;
    while (offset < contents.size()) {
        const ssize_t count = ::write(fd, contents.data() + offset,
                                      contents.size() - offset);
        if (count < 0 && errno == EINTR) {
            continue;
        }
        if (count <= 0) {
            error = count == 0 ? "Write returned zero bytes" : std::strerror(errno);
            ::close(fd);
            return false;
        }
        offset += static_cast<std::size_t>(count);
    }
    if (::close(fd) != 0) {
        error = std::strerror(errno);
        return false;
    }
    return true;
}

bool readPropertyKey(std::istream& input, bool equals, std::string& key,
                     std::string& error) {
    if (!equals) {
        if (!(input >> key)) {
            error = "Could not read settings property";
            return false;
        }
        return true;
    }
    while (input.peek() != std::char_traits<char>::eof()) {
        const auto character = static_cast<unsigned char>(input.peek());
        if (!std::isalnum(character) && character != '_') break;
        key.push_back(static_cast<char>(input.get()));
    }
    input >> std::ws;
    if (key.empty() || input.get() != '=') {
        error = "Expected '=' after settings property: " + key;
        return false;
    }
    return true;
}

bool readCommonSettings(const std::filesystem::path& path, CommonSettings& common,
                        std::string& error) {
    std::error_code ec;
    const bool exists = std::filesystem::exists(path, ec);
    if (ec) {
        error = "Cannot inspect " + path.string() + ": " + ec.message();
        return false;
    }
    if (!exists) return true;
    std::ifstream input(path);
    if (!input) {
        error = "Cannot open settings file " + path.string();
        return false;
    }
    std::string header;
    int version = 0;
    if (!(input >> header >> version) || header != "modemy-common" || version != 1) {
        error = "Invalid common settings header in " + path.string();
        return false;
    }
    std::set<std::string> seen;
    for (;;) {
        input >> std::ws;
        if (input.peek() == std::char_traits<char>::eof()) {
            if (input.bad()) {
                error = "Could not read " + path.string();
                return false;
            }
            break;
        }
        if (input.peek() == '#') {
            std::string comment;
            std::getline(input, comment);
            continue;
        }
        std::string key;
        std::string detail;
        if (!readPropertyKey(input, true, key, detail)) {
            error = "Invalid common settings file " + path.string() + ": " + detail;
            return false;
        }
        if (!seen.insert(key).second) {
            error = "Duplicate common settings property: " + key;
            return false;
        }
        if (key == "call_sign") {
            std::string value;
            input >> std::quoted(value);
            common.callSign = value;
        } else if (key == "reporter_locator") {
            std::string value;
            input >> std::quoted(value);
            common.reporterLocator = value;
        } else if (key == "reporter_dial_hz") {
            std::uint64_t value = 0;
            input >> value;
            common.reporterDialHz = value;
        } else if (key == "flrig_endpoint") {
            std::string value;
            input >> std::quoted(value);
            common.flrigEndpoint = value;
        } else if (key == "flrig_vfo") {
            std::string value;
            input >> std::quoted(value);
            common.flrigVfo = parseFlrigVfo(value);
            if (!common.flrigVfo) {
                error = "Invalid common flrig_vfo; expected A or B";
                return false;
            }
        } else if (key == "modem") {
            std::string value;
            input >> std::quoted(value);
            common.modem = value;
        } else if (key == "baud_rate" || key == "center_frequency" || key == "shift") {
            double value = 0;
            input >> value;
            if (key == "baud_rate") common.baudRate = value;
            else if (key == "center_frequency") common.centerFrequency = value;
            else common.shift = value;
        } else if (key == "reverse_polarity") {
            int value = -1;
            input >> value;
            if (value != 0 && value != 1) {
                error = "Invalid common reverse_polarity";
                return false;
            }
            common.reversePolarity = value == 1;
        } else {
            error = "Unknown common settings property: " + key;
            return false;
        }
        if (!input) {
            error = "Invalid common settings property: " + key;
            return false;
        }
    }
    if ((common.callSign && (common.callSign->size() > 12
            || common.callSign->find_first_of("\n\r\t") != std::string::npos))
            || (common.reporterLocator && (common.reporterLocator->size() > 6
                || common.reporterLocator->find_first_of("\n\r\t") != std::string::npos))
            || (common.reporterDialHz && *common.reporterDialHz > UINT32_MAX - 3000U)
            || (common.flrigEndpoint && !validFlrigEndpoint(*common.flrigEndpoint))
            || (common.modem && common.modem->empty())
            || (common.baudRate && (!std::isfinite(*common.baudRate) || *common.baudRate <= 0))
            || (common.centerFrequency && !std::isfinite(*common.centerFrequency))
            || (common.shift && (!std::isfinite(*common.shift) || *common.shift <= 0))) {
        error = "Invalid common settings values in " + path.string();
        return false;
    }
    return true;
}

bool readNamedSettings(std::istream& input, int version, AppSettings& settings,
                       int& reverse, int& afc, int& squelch, int& txRsid,
                       int& pskReporter, std::set<std::string>& seen, std::string& error) {
    for (;;) {
        input >> std::ws;
        if (input.peek() == std::char_traits<char>::eof()) {
            if (input.bad()) {
                error = "Could not read settings";
                return false;
            }
            break;
        }
        if (input.peek() == '#') {
            std::string comment;
            std::getline(input, comment);
            continue;
        }
        std::string key;
        if (!readPropertyKey(input, version != 4, key, error)) return false;
        if (!seen.insert(key).second) {
            error = "Duplicate settings property: " + key;
            return false;
        }
        if (key == "device_index") {
            input >> settings.deviceIndex;
        } else if (key == "device_label") {
            input >> std::quoted(settings.deviceLabel);
        } else if (key == "modem") {
            input >> std::quoted(settings.modem);
        } else if (key == "baud_rate") {
            input >> settings.baudRate;
        } else if (key == "center_frequency") {
            input >> settings.centerFrequency;
        } else if (key == "shift") {
            input >> settings.shift;
        } else if (key == "reverse_polarity") {
            input >> reverse;
        } else if (key == "output_level_percent") {
            input >> settings.outputLevelPercent;
        } else if (key == "afc_enabled") {
            input >> afc;
        } else if (key == "ptt_port") {
            input >> std::quoted(settings.pttPort);
        } else if (version >= 13 && key == "ptt_mode") {
            std::string value;
            input >> std::quoted(value);
            const auto mode = parsePttMode(value);
            if (!mode) {
                error = "Invalid ptt_mode; expected off, tty, flrig, or cat";
                return false;
            }
            settings.pttMode = *mode;
        } else if (version >= 6 && key == "squelch_enabled") {
            input >> squelch;
        } else if (version >= 6 && key == "squelch_threshold_dbfs") {
            input >> settings.squelchThresholdDbfs;
        } else if (version >= 7 && key == "squelch_mode") {
            std::string mode;
            input >> std::ws;
            while (input.peek() != std::char_traits<char>::eof()
                    && input.peek() != '#'
                    && !std::isspace(static_cast<unsigned char>(input.peek()))) {
                mode.push_back(static_cast<char>(input.get()));
            }
            if (mode == "wideband") {
                settings.squelchMode = SquelchMode::Wideband;
            } else if (mode == "band") {
                settings.squelchMode = SquelchMode::Band;
            } else if (mode == "relative") {
                settings.squelchMode = SquelchMode::Relative;
            } else {
                error = "Invalid squelch mode: " + mode;
                return false;
            }
        } else if (version >= 7 && key == "squelch_band_threshold_dbfs") {
            input >> settings.squelchBandThresholdDbfs;
        } else if (version >= 7 && key == "squelch_relative_threshold_db") {
            input >> settings.squelchRelativeThresholdDb;
        } else if (version >= 8 && key == "waterfall_range_db") {
            input >> settings.waterfallRangeDb;
        } else if (version >= 9 && key == "tx_rsid_enabled") {
            input >> txRsid;
        } else if (key == "call_sign") {
            input >> std::quoted(settings.callSign);
        } else if (version >= 11 && key == "reporter_locator") {
            input >> std::quoted(settings.reporterLocator);
        } else if (version >= 11 && key == "reporter_dial_hz") {
            input >> settings.reporterDialHz;
        } else if (version >= 12 && key == "reporter_antenna") {
            input >> std::quoted(settings.reporterAntenna);
        } else if (version >= 12 && key == "flrig_endpoint") {
            input >> std::quoted(settings.flrigEndpoint);
        } else if (version >= 12 && key == "flrig_vfo") {
            std::string value;
            input >> std::quoted(value);
            const auto vfo = parseFlrigVfo(value);
            if (!vfo) {
                error = "Invalid flrig_vfo; expected A or B";
                return false;
            }
            settings.flrigVfo = *vfo;
        } else if (version >= 11 && key == "psk_reporter_enabled") {
            input >> pskReporter;
        } else {
            error = "Unknown settings property: " + key;
            return false;
        }
        if (!input) {
            error = "Invalid value for settings property: " + key;
            return false;
        }
    }
    constexpr std::array<const char*, 5> required = {
        "device_index", "device_label", "output_level_percent", "afc_enabled", "ptt_port"
    };
    for (const char* key : required) {
        if (seen.count(key) == 0) {
            error = std::string("Missing settings property: ") + key;
            return false;
        }
    }
    if (version >= 13 && seen.count("ptt_mode") == 0) {
        error = "Missing settings property: ptt_mode";
        return false;
    }
    if ((version >= 6 && (seen.count("squelch_enabled") == 0
                          || seen.count("squelch_threshold_dbfs") == 0))
            || (version >= 7 && (seen.count("squelch_mode") == 0
                || seen.count("squelch_band_threshold_dbfs") == 0
                || seen.count("squelch_relative_threshold_db") == 0))
            || (version >= 8 && seen.count("waterfall_range_db") == 0)
            || (version >= 9 && seen.count("tx_rsid_enabled") == 0)
            || (version >= 11 && seen.count("psk_reporter_enabled") == 0)) {
        error = "Missing required settings properties";
        return false;
    }
    return true;
}

}  // namespace

bool settingsDirectory(std::filesystem::path& directory, std::string& error) {
    const char* home = std::getenv("HOME");
    if (home == nullptr || *home == '\0') {
        error = "HOME is not set; cannot locate ~/.modemy";
        return false;
    }
    directory = std::filesystem::path(home) / ".modemy";
    return true;
}

static bool loadSettingsImpl(const std::filesystem::path& path, AppSettings& settings,
                             bool& found, std::string& error,
                             const CommonSettings* common) {
    found = false;
    AppSettings loaded;
    if (common != nullptr) {
        loaded.layered = true;
        loaded.common = *common;
        if (common->callSign) loaded.callSign = *common->callSign;
        if (common->reporterLocator) loaded.reporterLocator = *common->reporterLocator;
        if (common->reporterDialHz) loaded.reporterDialHz = *common->reporterDialHz;
        if (common->flrigEndpoint) loaded.flrigEndpoint = *common->flrigEndpoint;
        if (common->flrigVfo) loaded.flrigVfo = *common->flrigVfo;
        if (common->modem) loaded.modem = *common->modem;
        if (common->baudRate) loaded.baudRate = *common->baudRate;
        if (common->centerFrequency) loaded.centerFrequency = *common->centerFrequency;
        if (common->shift) loaded.shift = *common->shift;
        if (common->reversePolarity) loaded.reversePolarity = *common->reversePolarity;
    }
    std::error_code ec;
    const bool exists = std::filesystem::exists(path, ec);
    if (ec) {
        error = "Cannot inspect " + path.string() + ": " + ec.message();
        return false;
    }
    if (!exists) {
        if (common != nullptr) settings = std::move(loaded);
        return true;
    }
    std::ifstream input(path);
    if (!input) {
        error = "Cannot open settings file " + path.string();
        return false;
    }
    std::string header;
    int version = 0;
    int reverse = loaded.reversePolarity ? 1 : 0;
    int afc = 0;
    int squelch = 0;
    int txRsid = 0;
    int pskReporter = 0;
    if (!(input >> header >> version) || header != "modemy"
            || (version != 1 && version != 2 && version != 3 && version != 4
                && version != 5 && version != 6 && version != 7 && version != 8
                && version != 9 && version != 10 && version != 11 && version != 12
                && version != 13)) {
        error = "Invalid settings file " + path.string();
        return false;
    }
    std::set<std::string> seen;
    if (version >= 4) {
        std::string detail;
        if (!readNamedSettings(input, version, loaded, reverse, afc, squelch,
                               txRsid, pskReporter, seen, detail)) {
            error = "Invalid settings file " + path.string() + ": " + detail;
            return false;
        }
    } else {
        if (!(input >> loaded.deviceIndex >> std::quoted(loaded.deviceLabel)
              >> std::quoted(loaded.modem) >> loaded.baudRate
              >> loaded.centerFrequency >> loaded.shift >> reverse
              >> loaded.outputLevelPercent)
                || (version >= 2 && !(input >> afc))
                || (version >= 3 && !(input >> std::quoted(loaded.pttPort)))) {
            error = "Invalid settings file " + path.string();
            return false;
        }
        input >> std::ws;
        if (!input.eof()) {
            error = "Invalid settings file " + path.string();
            return false;
        }
        seen = {"modem", "baud_rate", "center_frequency", "shift", "reverse_polarity"};
    }
    if (loaded.deviceIndex < 0 || loaded.deviceLabel.empty()
            || loaded.modem.empty() || (reverse != 0 && reverse != 1)
            || (afc != 0 && afc != 1)
            || (squelch != 0 && squelch != 1)
            || (txRsid != 0 && txRsid != 1)
            || (pskReporter != 0 && pskReporter != 1)
            || loaded.squelchThresholdDbfs < kSquelchMinDbfs
            || loaded.squelchThresholdDbfs > kSquelchMaxDbfs
            || loaded.squelchBandThresholdDbfs < kSquelchMinDbfs
            || loaded.squelchBandThresholdDbfs > kSquelchMaxDbfs
            || loaded.squelchRelativeThresholdDb < kSquelchMinRelativeDb
            || loaded.squelchRelativeThresholdDb > kSquelchMaxRelativeDb
            || !std::isfinite(loaded.baudRate) || loaded.baudRate <= 0.0
            || !std::isfinite(loaded.centerFrequency)
            || !std::isfinite(loaded.shift) || loaded.shift <= 0.0
            || !std::isfinite(loaded.outputLevelPercent)
            || loaded.outputLevelPercent < 0.0 || loaded.outputLevelPercent > 100.0
            || !std::isfinite(loaded.waterfallRangeDb)
            || loaded.waterfallRangeDb < 30.0 || loaded.waterfallRangeDb > 100.0
            || loaded.callSign.size() > 12
            || loaded.callSign.find_first_of("\n\r\t") != std::string::npos
            || loaded.reporterLocator.size() > 6
            || loaded.reporterLocator.find_first_of("\n\r\t") != std::string::npos
            || loaded.reporterDialHz > UINT32_MAX - 3000U
            || !validReporterAntenna(loaded.reporterAntenna)
            || !validFlrigEndpoint(loaded.flrigEndpoint)
            || !validPttPort(loaded.pttPort)) {
        error = "Invalid settings values in " + path.string();
        return false;
    }
    if (version < 13) {
        loaded.pttMode = loaded.pttPort.empty() ? AppSettings::PttMode::Off
                                                : AppSettings::PttMode::Tty;
    }
    loaded.reversePolarity = reverse == 1;
    loaded.afcEnabled = afc == 1;
    loaded.squelchEnabled = squelch == 1;
    loaded.txRsidEnabled = txRsid == 1;
    loaded.pskReporterEnabled = pskReporter == 1;
    if (loaded.layered) loaded.overrides = std::move(seen);
    settings = std::move(loaded);
    found = true;
    return true;
}

bool loadSettings(const std::filesystem::path& path, AppSettings& settings,
                  bool& found, std::string& error) {
    return loadSettingsImpl(path, settings, found, error, nullptr);
}

bool loadLayeredSettings(const std::filesystem::path& commonPath,
                         const std::filesystem::path& specificPath,
                         AppSettings& settings, bool& found, std::string& error) {
    CommonSettings common;
    if (!readCommonSettings(commonPath, common, error)) return false;
    return loadSettingsImpl(specificPath, settings, found, error, &common);
}

bool saveSettings(const std::filesystem::path& path, const AppSettings& settings,
                  std::string& error) {
    if (settings.callSign.size() > 12
            || settings.callSign.find_first_of("\n\r\t") != std::string::npos) {
        error = "Call sign must be at most 12 characters and contain no whitespace controls";
        return false;
    }
    if (settings.reporterLocator.size() > 6
            || settings.reporterLocator.find_first_of("\n\r\t") != std::string::npos
            || settings.reporterDialHz > UINT32_MAX - 3000U) {
        error = "Invalid PSK Reporter locator or dial frequency";
        return false;
    }
    if (!validReporterAntenna(settings.reporterAntenna)) {
        error = "Antenna description must be at most 64 bytes without control characters";
        return false;
    }
    if (!validFlrigEndpoint(settings.flrigEndpoint)) {
        error = "Invalid flrig endpoint; expected server:port";
        return false;
    }
    if (settings.flrigVfo != FlrigVfoId::A && settings.flrigVfo != FlrigVfoId::B) {
        error = "Invalid flrig VFO; expected A or B";
        return false;
    }
    if (settings.squelchThresholdDbfs < kSquelchMinDbfs
            || settings.squelchThresholdDbfs > kSquelchMaxDbfs) {
        error = "Squelch threshold must be between -80 and 0 dBFS";
        return false;
    }
    if (settings.squelchBandThresholdDbfs < kSquelchMinDbfs
            || settings.squelchBandThresholdDbfs > kSquelchMaxDbfs
            || settings.squelchRelativeThresholdDb < kSquelchMinRelativeDb
            || settings.squelchRelativeThresholdDb > kSquelchMaxRelativeDb) {
        error = "Invalid band or relative squelch threshold";
        return false;
    }
    const char* squelchMode = nullptr;
    switch (settings.squelchMode) {
    case SquelchMode::Wideband: squelchMode = "wideband"; break;
    case SquelchMode::Band: squelchMode = "band"; break;
    case SquelchMode::Relative: squelchMode = "relative"; break;
    }
    if (squelchMode == nullptr) {
        error = "Invalid squelch mode";
        return false;
    }
    if (!validPttPort(settings.pttPort)) {
        error = "PTT device path must be empty or absolute";
        return false;
    }
    if (pttModeName(settings.pttMode) == nullptr) {
        error = "Invalid PTT mode";
        return false;
    }
    if (!std::isfinite(settings.waterfallRangeDb)
            || settings.waterfallRangeDb < 30.0 || settings.waterfallRangeDb > 100.0) {
        error = "Waterfall dynamic range must be between 30 and 100 dB";
        return false;
    }
    if (!ensureDirectory(path.parent_path(), error)) {
        return false;
    }
    const AppSettings defaults;
    const auto writeShared = [&settings](const char* key, bool changed) {
        return !settings.layered || settings.overrides.count(key) != 0 || changed;
    };
    std::ostringstream output;
    output << "modemy 13\n" << std::setprecision(std::numeric_limits<double>::max_digits10)
           << "device_index=" << settings.deviceIndex << '\n'
           << "device_label=" << std::quoted(settings.deviceLabel) << '\n';
    if (writeShared("modem", settings.modem != settings.common.modem.value_or(defaults.modem)))
        output << "modem=" << std::quoted(settings.modem) << '\n';
    if (writeShared("baud_rate", settings.baudRate != settings.common.baudRate.value_or(defaults.baudRate)))
        output << "baud_rate=" << settings.baudRate << '\n';
    if (writeShared("center_frequency", settings.centerFrequency
            != settings.common.centerFrequency.value_or(defaults.centerFrequency)))
        output << "center_frequency=" << settings.centerFrequency << '\n';
    if (writeShared("shift", settings.shift != settings.common.shift.value_or(defaults.shift)))
        output << "shift=" << settings.shift << '\n';
    if (writeShared("reverse_polarity", settings.reversePolarity
            != settings.common.reversePolarity.value_or(defaults.reversePolarity)))
        output << "reverse_polarity=" << (settings.reversePolarity ? 1 : 0) << '\n';
    output << "output_level_percent=" << settings.outputLevelPercent << '\n'
           << "afc_enabled=" << (settings.afcEnabled ? 1 : 0) << '\n'
           << "ptt_port=" << std::quoted(settings.pttPort) << '\n'
           << "ptt_mode=" << std::quoted(pttModeName(settings.pttMode)) << '\n'
           << "squelch_enabled=" << (settings.squelchEnabled ? 1 : 0) << '\n'
           << "squelch_threshold_dbfs=" << settings.squelchThresholdDbfs << '\n'
           << "squelch_mode=" << squelchMode << '\n'
           << "squelch_band_threshold_dbfs=" << settings.squelchBandThresholdDbfs << '\n'
           << "squelch_relative_threshold_db=" << settings.squelchRelativeThresholdDb << '\n'
           << "waterfall_range_db=" << settings.waterfallRangeDb << '\n'
           << "tx_rsid_enabled=" << (settings.txRsidEnabled ? 1 : 0) << '\n';
    if (writeShared("call_sign", settings.callSign
            != settings.common.callSign.value_or(defaults.callSign)))
        output << "call_sign=" << std::quoted(settings.callSign) << '\n';
    if (writeShared("reporter_locator", settings.reporterLocator
            != settings.common.reporterLocator.value_or(defaults.reporterLocator)))
        output << "reporter_locator=" << std::quoted(settings.reporterLocator) << '\n';
    if (writeShared("reporter_dial_hz", settings.reporterDialHz
            != settings.common.reporterDialHz.value_or(defaults.reporterDialHz)))
        output << "reporter_dial_hz=" << settings.reporterDialHz << '\n';
    if (!settings.reporterAntenna.empty())
        output << "reporter_antenna=" << std::quoted(settings.reporterAntenna) << '\n';
    if (writeShared("flrig_endpoint", settings.flrigEndpoint
            != settings.common.flrigEndpoint.value_or(defaults.flrigEndpoint)))
        output << "flrig_endpoint=" << std::quoted(settings.flrigEndpoint) << '\n';
    if (writeShared("flrig_vfo", settings.flrigVfo
            != settings.common.flrigVfo.value_or(defaults.flrigVfo)))
        output << "flrig_vfo=\"" << (settings.flrigVfo == FlrigVfoId::A ? "A" : "B") << "\"\n";
    output << "psk_reporter_enabled=" << (settings.pskReporterEnabled ? 1 : 0) << '\n';
    std::string temporary = path.string() + ".tmp.XXXXXX";
    const int fd = ::mkstemp(temporary.data());
    if (fd < 0) {
        error = "Cannot create temporary settings file: " + std::string(std::strerror(errno));
        return false;
    }
    if (!writeFile(fd, output.str(), error)) {
        ::unlink(temporary.c_str());
        error = "Cannot write settings: " + error;
        return false;
    }
    if (::rename(temporary.c_str(), path.c_str()) != 0) {
        error = "Cannot replace " + path.string() + ": " + std::strerror(errno);
        ::unlink(temporary.c_str());
        return false;
    }
    return true;
}

bool resolveSavedDevice(const AppSettings& settings,
                        const std::vector<SettingsDevice>& devices,
                        int& index, std::string& error) {
    int matches = 0;
    int matchingIndex = -1;
    bool originalMatches = false;
    for (const auto& device : devices) {
        if (device.label == settings.deviceLabel) {
            ++matches;
            matchingIndex = device.index;
            originalMatches = originalMatches || device.index == settings.deviceIndex;
        }
    }
    if (originalMatches) {
        index = settings.deviceIndex;
        return true;
    }
    if (matches == 1) {
        index = matchingIndex;
        return true;
    }
    error = matches == 0 ? "Saved audio device is unavailable: "
                         : "Saved audio device is ambiguous: ";
    error += settings.deviceLabel + "; use --device INDEX to select one.";
    return false;
}

bool saveReceivedText(const std::filesystem::path& directory,
                      const std::string& text, std::filesystem::path& savedPath,
                      std::string& error) {
    if (text.empty()) {
        error = "RX buffer is empty";
        return false;
    }
    if (!ensureDirectory(directory, error)) {
        return false;
    }
    const std::time_t now = std::time(nullptr);
    std::tm localTime {};
    if (now == static_cast<std::time_t>(-1) || localtime_r(&now, &localTime) == nullptr) {
        error = "Cannot determine current time";
        return false;
    }
    std::ostringstream name;
    name << "rx-" << std::put_time(&localTime, "%Y%m%d-%H%M%S");
    for (int suffix = 0; suffix < 10000; ++suffix) {
        const std::string filename = name.str()
            + (suffix == 0 ? "" : "-" + std::to_string(suffix)) + ".txt";
        const auto candidate = directory / filename;
        const int fd = ::open(candidate.c_str(), O_WRONLY | O_CREAT | O_EXCL, 0600);
        if (fd < 0) {
            if (errno == EEXIST) {
                continue;
            }
            error = "Cannot create " + candidate.string() + ": " + std::strerror(errno);
            return false;
        }
        if (!writeFile(fd, text, error)) {
            ::unlink(candidate.c_str());
            error = "Cannot write " + candidate.string() + ": " + error;
            return false;
        }
        savedPath = candidate;
        return true;
    }
    error = "Cannot create a unique RX text filename";
    return false;
}

}  // namespace rtty
