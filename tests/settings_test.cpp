#include "rtty/settings.hpp"
#include "rtty/qso_template.hpp"

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
#include <utility>
#include <vector>

namespace {

bool check(bool condition, const char* message) {
    if (!condition) {
        std::cerr << message << '\n';
    }
    return condition;
}

bool testSettings(const std::filesystem::path& directory) {
    const auto path = directory / "config" / "rx.conf";
    rtty::AppSettings original;
    original.deviceIndex = 3;
    original.deviceLabel = "Device \"A=1 #2\" (host)";
    original.modem = "BPSK63";
    original.baudRate = 50;
    original.centerFrequency = 1510;
    original.shift = 450;
    original.reversePolarity = true;
    original.afcEnabled = true;
    original.squelchEnabled = true;
    original.squelchThresholdDbfs = -52;
    original.squelchMode = rtty::SquelchMode::Relative;
    original.squelchBandThresholdDbfs = -61;
    original.squelchRelativeThresholdDb = 9;
    original.waterfallRangeDb = 65.0;
    original.txRsidEnabled = true;
    original.callSign = "KD2YCK";
    original.reporterLocator = "FN42ab";
    original.reporterDialHz = 14074000;
    original.reporterAntenna = "EFHW 10m \"sloper\"";
    original.flrigEndpoint = "localhost:12345";
    original.flrigVfo = rtty::FlrigVfoId::B;
    original.pskReporterEnabled = true;
    original.outputLevelPercent = 45;
    original.pttPort = "/dev/serial/by-id/USB \"radio\"";
    original.pttMode = rtty::AppSettings::PttMode::Tty;
    rtty::AppSettings loaded;
    bool found = true;
    std::string error;
    if (!check(rtty::loadSettings(path, loaded, found, error) && !found,
               "Missing settings should use defaults")
            || !check(rtty::saveSettings(path, original, error), "Could not save settings")
            || !check(rtty::loadSettings(path, loaded, found, error) && found,
                      "Could not reload settings")
            || !check(loaded.deviceIndex == original.deviceIndex
                      && loaded.deviceLabel == original.deviceLabel
                      && loaded.modem == original.modem
                      && loaded.baudRate == original.baudRate
                      && loaded.centerFrequency == original.centerFrequency
                      && loaded.shift == original.shift
                      && loaded.reversePolarity == original.reversePolarity
                      && loaded.afcEnabled == original.afcEnabled
                      && loaded.squelchEnabled == original.squelchEnabled
                      && loaded.squelchThresholdDbfs == original.squelchThresholdDbfs
                      && loaded.squelchMode == original.squelchMode
                      && loaded.squelchBandThresholdDbfs == original.squelchBandThresholdDbfs
                      && loaded.squelchRelativeThresholdDb == original.squelchRelativeThresholdDb
                      && loaded.waterfallRangeDb == original.waterfallRangeDb
                      && loaded.txRsidEnabled == original.txRsidEnabled
                      && loaded.callSign == original.callSign
                      && loaded.reporterLocator == original.reporterLocator
                      && loaded.reporterDialHz == original.reporterDialHz
                      && loaded.reporterAntenna == original.reporterAntenna
                      && loaded.flrigEndpoint == original.flrigEndpoint
                      && loaded.flrigVfo == original.flrigVfo
                      && loaded.pskReporterEnabled
                      && loaded.outputLevelPercent == original.outputLevelPercent
                      && loaded.pttPort == original.pttPort
                      && loaded.pttMode == original.pttMode,
                      "Settings did not round-trip")) {
        return false;
    }
    {
        std::ifstream input(path);
        const std::string contents{std::istreambuf_iterator<char>(input),
                                   std::istreambuf_iterator<char>()};
        if (!check(contents.find("modemy 13\n") == 0
                   && contents.find("ptt_mode=\"tty\"\n") != std::string::npos
                   && contents.find("device_index=3\n") != std::string::npos
                   && contents.find("squelch_enabled=1\n") != std::string::npos
                   && contents.find("squelch_threshold_dbfs=-52\n") != std::string::npos
                   && contents.find("squelch_mode=relative\n") != std::string::npos
                   && contents.find("squelch_band_threshold_dbfs=-61\n") != std::string::npos
                   && contents.find("squelch_relative_threshold_db=9\n") != std::string::npos
                   && contents.find("waterfall_range_db=65\n") != std::string::npos
                   && contents.find("tx_rsid_enabled=1\n") != std::string::npos
                   && contents.find("call_sign=\"KD2YCK\"\n") != std::string::npos
                   && contents.find("reporter_locator=\"FN42ab\"\n") != std::string::npos
                   && contents.find("reporter_dial_hz=14074000\n") != std::string::npos
                   && contents.find("flrig_endpoint=\"localhost:12345\"\n") != std::string::npos
                   && contents.find("flrig_vfo=\"B\"\n") != std::string::npos
                   && contents.find("psk_reporter_enabled=1\n") != std::string::npos
                   && contents.find("ptt_port=\"/dev/serial/by-id/USB \\\"radio\\\"\"\n")
                       != std::string::npos,
                   "Settings were not saved as named properties")) {
            return false;
        }
    }
    original.pttMode = rtty::AppSettings::PttMode::Flrig;
    if (!check(rtty::saveSettings(path, original, error)
               && rtty::loadSettings(path, loaded, found, error) && found
               && loaded.pttMode == rtty::AppSettings::PttMode::Flrig,
               "FLRIG PTT mode did not round-trip")) return false;
    original.pttMode = rtty::AppSettings::PttMode::Tty;
    if (!check(rtty::saveSettings(path, original, error),
               "Could not restore serial PTT settings")) return false;
    original.centerFrequency = 1600;
    if (!check(rtty::saveSettings(path, original, error), "Could not replace settings")
            || !check(rtty::loadSettings(path, loaded, found, error)
                      && loaded.centerFrequency == 1600, "Settings replacement failed")) {
        return false;
    }
    original.pttPort = "relative-device";
    if (!check(!rtty::saveSettings(path, original, error) && !error.empty(),
               "Relative PTT path was saved")) {
        return false;
    }
    original.pttPort.clear();
    original.callSign = "ABCDEFGHIJKLM";
    if (!check(!rtty::saveSettings(path, original, error) && !error.empty(),
               "Call sign longer than 12 characters was saved")) {
        return false;
    }
    original.callSign = "ABCDEFGHIJKL";
    if (!check(rtty::saveSettings(path, original, error)
                   && rtty::loadSettings(path, loaded, found, error)
                   && loaded.callSign == "ABCDEFGHIJKL",
               "12-character call sign did not round-trip")) {
        return false;
    }
    original.callSign.clear();
    {
        std::ofstream legacy(path);
        legacy << "modemy 1\n3 \"Device\" \"RTTY\" 45.45 2210 170 0 35\n";
    }
    if (!check(rtty::loadSettings(path, loaded, found, error) && found
               && !loaded.afcEnabled && loaded.pttPort.empty()
               && !loaded.pskReporterEnabled && loaded.reporterDialHz == 0
               && loaded.reporterLocator.empty() && loaded.flrigEndpoint.empty()
               && loaded.flrigVfo == rtty::FlrigVfoId::A,
               "Legacy settings did not default AFC and PTT to off")) {
        return false;
    }
    if (::chmod(path.parent_path().c_str(), 0755) != 0
            || !check(rtty::saveSettings(path, original, error),
                      "Could not save settings in an existing directory")) {
        return false;
    }
    struct stat directoryInfo {};
    if (!check(::stat(path.parent_path().c_str(), &directoryInfo) == 0
                   && (directoryInfo.st_mode & 0777) == 0700,
               "Existing settings directory permissions were not restricted")) {
        return false;
    }
    {
        std::ofstream legacy(path);
        legacy << "modemy 2\n3 \"Device\" \"RTTY\" 45.45 2210 170 0 35 1\n";
    }
    if (!check(rtty::loadSettings(path, loaded, found, error) && found
               && loaded.afcEnabled && loaded.pttPort.empty(),
               "Version 2 settings did not default PTT to off")) {
        return false;
    }
    {
        std::ofstream legacy(path);
        legacy << "modemy 3\n3 \"Device\" \"RTTY\" 45.45 2210 170 0 35 1\n"
                  "\"/dev/ttyUSB5\"\n";
    }
    if (!check(rtty::loadSettings(path, loaded, found, error) && found
               && loaded.afcEnabled && loaded.pttPort == "/dev/ttyUSB5",
               "Version 3 settings did not preserve AFC and PTT")
            || !check(rtty::saveSettings(path, loaded, error)
                      && rtty::loadSettings(path, loaded, found, error)
                      && loaded.pttPort == "/dev/ttyUSB5",
                      "Migrating version 3 settings lost PTT")) {
        return false;
    }
    {
        std::ofstream named(path);
        named << "modemy 4\n# Properties can be reordered\n"
                 "ptt_port \"/dev/ttyUSB5\" # RTS port\n"
                 "afc_enabled 1\noutput_level_percent 35\nreverse_polarity 0\n"
                 "shift 170\ncenter_frequency 2210\nbaud_rate 45.45\n"
                 "modem \"Olivia 8/500\"\ndevice_label \"USB audio\"\n"
                 "device_index 3\n";
    }
    if (!check(rtty::loadSettings(path, loaded, found, error) && found
               && loaded.modem == "Olivia 8/500" && loaded.afcEnabled
               && loaded.deviceIndex == 3 && loaded.pttPort == "/dev/ttyUSB5",
               "Version 4 named settings did not load")) {
        return false;
    }
    {
        std::ofstream named(path);
        named << "modemy 5\n# Properties can be reordered\n"
                 "ptt_port=\"/dev/ttyUSB5\" # RTS port\n"
                 "afc_enabled = 1\noutput_level_percent=35\nreverse_polarity=0\n"
                 "shift=170\ncenter_frequency=2210\nbaud_rate=45.45\n"
                 "modem=\"Olivia 8/500\"\ndevice_label=\"USB=audio #1\"\n"
                 "device_index=3\n";
    }
    if (!check(rtty::loadSettings(path, loaded, found, error) && found
               && loaded.modem == "Olivia 8/500" && loaded.afcEnabled
               && loaded.deviceLabel == "USB=audio #1" && loaded.deviceIndex == 3
               && loaded.pttPort == "/dev/ttyUSB5" && !loaded.squelchEnabled
               && loaded.squelchThresholdDbfs == -40,
               "Reordered equals-delimited settings with comments did not load")) {
        return false;
    }
    for (const std::string extra : {"device_index=4\n", "unexpected=1\n",
                                    "device_index 4\n"}) {
        std::ofstream append(path, std::ios::app);
        append << extra;
        append.close();
        if (!check(!rtty::loadSettings(path, loaded, found, error) && !error.empty(),
                   "Duplicate, unknown, or malformed setting was accepted")) {
            return false;
        }
        std::filesystem::resize_file(path, std::filesystem::file_size(path) - extra.size());
    }
    {
        std::ofstream incomplete(path);
        incomplete << "modemy 5\ndevice_index=3\n";
    }
    if (!check(!rtty::loadSettings(path, loaded, found, error) && !error.empty(),
               "Incomplete named settings were accepted")) {
        return false;
    }
    {
        std::ofstream legacy(path);
        legacy << "modemy 6\ndevice_index=3\ndevice_label=\"Device\"\n"
                  "modem=\"RTTY\"\nbaud_rate=45.45\ncenter_frequency=2210\n"
                  "shift=170\nreverse_polarity=0\noutput_level_percent=35\n"
                  "afc_enabled=0\nptt_port=\"\"\nsquelch_enabled=1\n"
                  "squelch_threshold_dbfs=-50\n";
    }
    if (!check(rtty::loadSettings(path, loaded, found, error) && found
               && loaded.squelchEnabled && loaded.squelchThresholdDbfs == -50
               && loaded.squelchMode == rtty::SquelchMode::Wideband
               && loaded.squelchBandThresholdDbfs == rtty::kSquelchDefaultDbfs
               && loaded.squelchRelativeThresholdDb == rtty::kSquelchDefaultRelativeDb,
               "Version 6 squelch settings did not preserve wideband behavior")) {
        return false;
    }
    {
        std::ofstream previous(path);
        previous << "modemy 8\ndevice_index=3\ndevice_label=\"Device\"\n"
                    "modem=\"RTTY\"\nbaud_rate=45.45\ncenter_frequency=2210\n"
                    "shift=170\nreverse_polarity=0\noutput_level_percent=35\n"
                    "afc_enabled=0\nptt_port=\"\"\nsquelch_enabled=1\n"
                    "squelch_threshold_dbfs=-50\nsquelch_mode=wideband\n"
                    "squelch_band_threshold_dbfs=-40\n"
                   "squelch_relative_threshold_db=6\nwaterfall_range_db=75\n";
        previous.close();
        if (!check(rtty::loadSettings(path, loaded, found, error) && found
                   && loaded.waterfallRangeDb == 75.0,
                   "Version 8 settings did not default TX RSID")) {
            return false;
        }
    }
    {
        std::ofstream previous(path);
        previous << "modemy 9\ndevice_index=3\ndevice_label=\"Device\"\n"
                    "modem=\"RTTY\"\nbaud_rate=45.45\ncenter_frequency=2210\n"
                    "shift=170\nreverse_polarity=0\noutput_level_percent=35\n"
                    "afc_enabled=0\nptt_port=\"\"\nsquelch_enabled=0\n"
                    "squelch_threshold_dbfs=-40\nsquelch_mode=wideband\n"
                    "squelch_band_threshold_dbfs=-40\n"
                    "squelch_relative_threshold_db=6\nwaterfall_range_db=75\n"
                    "tx_rsid_enabled=0\ncall_sign=\"KD2YCK\"\n";
        previous.close();
        if (!check(rtty::loadSettings(path, loaded, found, error) && found
                   && loaded.callSign == "KD2YCK",
                   "Version 9 settings with an optional call sign did not load")) {
            return false;
        }
    }
    original.squelchThresholdDbfs = -81;
    if (!check(!rtty::saveSettings(path, original, error) && !error.empty(),
               "Out-of-range squelch threshold was saved")) {
        return false;
    }
    original.squelchThresholdDbfs = -52;
    original.waterfallRangeDb = 101.0;
    if (!check(!rtty::saveSettings(path, original, error) && !error.empty(),
               "Out-of-range waterfall range was saved")) {
        return false;
    }
    original.waterfallRangeDb = 65.0;
    if (!check(rtty::saveSettings(path, original, error), "Could not save squelch settings")) {
        return false;
    }
    std::ifstream saved(path);
    const std::string validSettings{std::istreambuf_iterator<char>(saved),
                                    std::istreambuf_iterator<char>()};
    {
        std::string version10 = validSettings;
        version10.replace(0, std::string("modemy 12").size(), "modemy 10");
        const auto pttMode = version10.find("ptt_mode=");
        if (pttMode != std::string::npos) {
            version10.erase(pttMode, version10.find('\n', pttMode) - pttMode + 1);
        }
        const auto position = version10.find("reporter_locator=");
        if (!check(position != std::string::npos, "Missing reporter settings")) return false;
        version10.erase(position);
        std::ofstream previous(path);
        previous << version10;
        previous.close();
        if (!check(rtty::loadSettings(path, loaded, found, error) && found
                   && !loaded.pskReporterEnabled && loaded.reporterLocator.empty()
                   && loaded.reporterDialHz == 0,
                   "Version 10 settings did not default reporting to off")) return false;
    }
    {
        std::string commented = validSettings;
        const auto position = commented.find("squelch_mode=relative\n");
        if (!check(position != std::string::npos, "Missing saved squelch mode")) {
            return false;
        }
        commented.insert(position + std::string("squelch_mode=relative").size(),
                         "#comment");
        std::ofstream output(path);
        output << commented;
        output.close();
        if (!check(rtty::loadSettings(path, loaded, found, error)
                   && loaded.squelchMode == rtty::SquelchMode::Relative,
                   "Inline comment after squelch mode was rejected")) {
            return false;
        }
    }
    for (const auto& pair : {std::pair<std::string, std::string>{
                                  "squelch_enabled=1", "squelch_enabled=2"},
                              {"squelch_threshold_dbfs=-52",
                               "squelch_threshold_dbfs=-81"},
                              {"squelch_mode=relative", "squelch_mode=unknown"},
                              {"squelch_band_threshold_dbfs=-61",
                               "squelch_band_threshold_dbfs=1"},
                              {"squelch_relative_threshold_db=9",
                               "squelch_relative_threshold_db=41"},
                              {"psk_reporter_enabled=1", "psk_reporter_enabled=2"},
                              {"reporter_dial_hz=14074000", "reporter_dial_hz=4294967295"}}) {
        std::string invalid = validSettings;
        const auto position = invalid.find(pair.first);
        if (!check(position != std::string::npos, "Missing saved squelch setting")) {
            return false;
        }
        invalid.replace(position, pair.first.size(), pair.second);
        std::ofstream corrupt(path);
        corrupt << invalid;
        corrupt.close();
        if (!check(!rtty::loadSettings(path, loaded, found, error) && !error.empty(),
                   "Invalid squelch setting was accepted")) {
            return false;
        }
    }
    {
        std::ofstream corrupt(path);
        corrupt << "modemy 3\n3 \"Device\" \"RTTY\" 45.45 2210 170 0 35 0\n"
                   "\"relative-device\"\n";
    }
    if (!check(!rtty::loadSettings(path, loaded, found, error) && !error.empty(),
               "A relative PTT device path was accepted")) {
        return false;
    }
    {
        std::ofstream corrupt(path);
        corrupt << "modemy 1\n3 \"Device\" \"RTTY\" 45.45 2210 170 9 35\n";
    }
    if (!check(!rtty::loadSettings(path, loaded, found, error) && !error.empty(),
               "Invalid settings were accepted")) {
        return false;
    }
    return check(!rtty::saveSettings(path / "rx.conf", original, error)
                 && !error.empty(), "Settings save failure was not reported");
}

bool testCommonSettings(const std::filesystem::path& directory) {
    std::filesystem::create_directories(directory);
    const auto commonPath = directory / "common.conf";
    const auto specificPath = directory / "rx.conf";
    const auto writeCommon = [&](const std::string& call, int baud) {
        std::ofstream common(commonPath);
        common << "modemy-common 1\n# Shared station and tuning settings\n"
               << "call_sign=\"" << call << "\"\nreporter_locator=\"FN42\"\n"
               << "reporter_dial_hz=14074000\nflrig_endpoint=\"localhost:12345\"\n"
               << "flrig_vfo=\"B\"\n"
               << "modem=\"RTTY WX\"\n"
               << "baud_rate=" << baud << "\ncenter_frequency=1800\n"
               << "shift=200\nreverse_polarity=1\n";
        return static_cast<bool>(common);
    };
    if (!writeCommon("N1DQ", 50)) return false;
    rtty::AppSettings settings;
    bool found = true;
    std::string error;
    if (!check(rtty::loadLayeredSettings(commonPath, specificPath, settings, found, error)
            && !found && settings.callSign == "N1DQ"
            && settings.reporterLocator == "FN42" && settings.reporterDialHz == 14074000
            && settings.flrigEndpoint == "localhost:12345"
            && settings.flrigVfo == rtty::FlrigVfoId::B
            && settings.modem == "RTTY WX" && settings.baudRate == 50
            && settings.centerFrequency == 1800 && settings.shift == 200
            && settings.reversePolarity, "Common settings were not inherited")) return false;
    settings.deviceIndex = 0;
    settings.deviceLabel = "Device";
    if (!check(rtty::saveSettings(specificPath, settings, error),
               "Could not save inherited settings")) return false;
    const auto contents = [&] {
        std::ifstream input(specificPath);
        return std::string{std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
    };
    for (const std::string key : {"call_sign=", "reporter_locator=", "reporter_dial_hz=", "flrig_endpoint=", "flrig_vfo=",
                                   "modem=", "baud_rate=", "center_frequency=", "shift=",
                                   "reverse_polarity="}) {
        if (!check(contents().find(key) == std::string::npos,
                   "Inherited setting was copied into the specific file")) return false;
    }
    {
        std::string legacy = contents();
        legacy.replace(0, std::string("modemy 12").size(), "modemy 11");
        const auto pttMode = legacy.find("ptt_mode=");
        if (pttMode != std::string::npos) {
            legacy.erase(pttMode, legacy.find('\n', pttMode) - pttMode + 1);
        }
        std::ofstream specific(specificPath);
        specific << legacy;
        specific.close();
        if (!check(rtty::loadLayeredSettings(commonPath, specificPath, settings, found, error)
                   && settings.callSign == "N1DQ" && settings.modem == "RTTY WX"
                   && rtty::saveSettings(specificPath, settings, error),
                   "Version 11 could not inherit removed shared properties")) return false;
    }
    if (!writeCommon("K1ABC", 75)
            || !check(rtty::loadLayeredSettings(commonPath, specificPath, settings, found, error)
                      && found && settings.callSign == "K1ABC" && settings.baudRate == 75,
                      "Changes to common settings did not propagate")) return false;
    {
        std::ofstream specific(specificPath, std::ios::app);
        specific << "call_sign=\"\"\nreporter_dial_hz=0\nflrig_endpoint=\"\"\nflrig_vfo=\"A\"\n"
                    "reverse_polarity=0\nshift=200\n";
    }
    if (!check(rtty::loadLayeredSettings(commonPath, specificPath, settings, found, error)
               && settings.callSign.empty() && settings.reporterDialHz == 0
               && settings.flrigEndpoint.empty()
               && settings.flrigVfo == rtty::FlrigVfoId::A
               && !settings.reversePolarity && settings.shift == 200,
               "Explicit empty, zero, false, or equal override was not respected")) return false;
    settings.baudRate = 60;
    if (!check(rtty::saveSettings(specificPath, settings, error)
               && contents().find("call_sign=\"\"\n") != std::string::npos
               && contents().find("reporter_dial_hz=0\n") != std::string::npos
               && contents().find("flrig_endpoint=\"\"\n") != std::string::npos
               && contents().find("flrig_vfo=\"A\"\n") != std::string::npos
               && contents().find("reverse_polarity=0\n") != std::string::npos
               && contents().find("shift=200\n") != std::string::npos
               && contents().find("baud_rate=60\n") != std::string::npos,
               "Explicit or changed settings were not saved as overrides")) return false;
    if (!writeCommon("W1XYZ", 50)
            || !check(rtty::loadLayeredSettings(commonPath, specificPath, settings, found, error)
                      && settings.callSign.empty() && settings.reporterDialHz == 0
                      && settings.flrigVfo == rtty::FlrigVfoId::A
                      && !settings.reversePolarity && settings.baudRate == 60
                      && settings.shift == 200,
                      "Specific overrides did not survive common changes")) return false;
    {
        std::string invalid = contents();
        const auto position = invalid.find("flrig_vfo=\"A\"");
        if (position == std::string::npos) return false;
        invalid.replace(position, std::string("flrig_vfo=\"A\"").size(), "flrig_vfo=\"C\"");
        std::ofstream specific(specificPath);
        specific << invalid;
    }
    if (!check(!rtty::loadLayeredSettings(commonPath, specificPath, settings, found, error)
               && !error.empty(), "Invalid app-specific flrig VFO was accepted")) return false;
    {
        std::ofstream common(commonPath);
        common << "modemy-common 1\ncall_sign=\"N1DQ\"\ncall_sign=\"W1XYZ\"\n";
    }
    if (!check(!rtty::loadLayeredSettings(commonPath, specificPath, settings, found, error)
               && !error.empty(), "Duplicate common settings were accepted")) return false;
    {
        std::ofstream common(commonPath);
        common << "modemy-common 1\npsk_reporter_enabled=1\n";
    }
    if (!check(!rtty::loadLayeredSettings(commonPath, specificPath, settings, found, error)
               && !error.empty(), "RX-only setting was accepted in common config")) return false;
    {
        std::ofstream common(commonPath);
        common << "modemy-common 1\nreverse_polarity=2\n";
    }
    if (!check(!rtty::loadLayeredSettings(commonPath, specificPath, settings, found, error)
               && !error.empty(), "Invalid common setting was accepted")) return false;
    {
        std::ofstream common(commonPath);
        common << "modemy-common 1\nflrig_vfo=\"C\"\n";
    }
    return check(!rtty::loadLayeredSettings(commonPath, specificPath, settings, found, error)
                 && !error.empty(), "Invalid common flrig VFO was accepted");
}

bool testDeviceResolution() {
    rtty::AppSettings settings;
    settings.deviceIndex = 3;
    settings.deviceLabel = "USB (host)";
    int index = -1;
    std::string error;
    if (!check(rtty::resolveSavedDevice(settings,
                   {{3, "USB (host)"}, {7, "USB (host)"}}, index, error)
               && index == 3, "Original device not selected")
            || !check(rtty::resolveSavedDevice(settings,
                   {{3, "Built-in (host)"}, {8, "USB (host)"}}, index, error)
               && index == 8, "Device was not resolved after reordering")
            || !check(!rtty::resolveSavedDevice(settings,
                   {{3, "Built-in (host)"}}, index, error) && !error.empty(),
                   "Missing device was silently replaced")
            || !check(!rtty::resolveSavedDevice(settings,
                   {{8, "USB (host)"}, {9, "USB (host)"}}, index, error)
               && !error.empty(), "Ambiguous device was silently selected")) {
        return false;
    }
    return true;
}

bool testTextSaving(const std::filesystem::path& directory) {
    const auto outputDirectory = directory / "text";
    std::filesystem::path first;
    std::filesystem::path second;
    std::string error;
    const std::string text = "Hello\r\nWorld\n";
    if (!check(!rtty::saveReceivedText(outputDirectory, "", first, error),
               "Empty text was saved")
            || !check(rtty::saveReceivedText(outputDirectory, text, first, error),
                      "Could not save received text")
            || !check(rtty::saveReceivedText(outputDirectory, text, second, error),
                      "Could not save received text a second time")
            || !check(first != second, "Saved text overwrote an earlier file")) {
        return false;
    }
    std::ifstream input(first, std::ios::binary);
    const std::string contents{std::istreambuf_iterator<char>(input),
                               std::istreambuf_iterator<char>()};
    if (!check(contents == text, "Saved text differs from RX buffer")) {
        return false;
    }
    return check(!rtty::saveReceivedText(first, text, second, error) && !error.empty(),
                 "Text save failure was not reported");
}

bool testClosingTemplate(const std::filesystem::path& directory) {
    const auto path = directory / "qso-templates.conf";
    std::string text;
    std::string error;
    const auto render = [&](const std::string& mine, const std::string& other) {
        return rtty::renderClosingTemplate(path, mine, other, text, error);
    };
    if (!check(render("K1ABC", "M0ABC/P") && text == "btu M0ABC/P de K1ABC k",
               "Default closing template substitution failed")
            || !check(render("K1ABC", "") && text == "btu de K1ABC k",
                      "Empty contact left extra whitespace")
            || !check(!render("", "M0ABC") && !error.empty(),
                      "Missing own callsign was accepted")) return false;
    const auto signoffPath = directory / "qso-signoff.conf";
    const auto renderSignoff = [&](const std::string& mine, const std::string& other) {
        return rtty::renderSignoffTemplate(signoffPath, mine, other, text, error);
    };
    if (!check(renderSignoff("K1ABC", "M0ABC/P")
                   && text == "73 M0ABC/P de K1ABC sk",
               "Default sign-off substitution failed")
            || !check(renderSignoff("K1ABC", "") && text == "73 de K1ABC sk",
                      "Empty sign-off contact left extra whitespace")
            || !check(!renderSignoff("", "M0ABC") && !error.empty(),
                      "Sign-off accepted missing own callsign")) return false;
    {
        std::ofstream output(signoffPath);
        output << "thanks $otherCallsign\nde $myCallsign 73\n";
    }
    if (!check(renderSignoff("K1ABC", "M0ABC")
                   && text == "thanks M0ABC\nde K1ABC 73",
               "Custom sign-off substitution failed")
            || !check(render("K1ABC", "M0ABC") && text == "btu M0ABC de K1ABC k",
                      "Sign-off customization changed closing template")) return false;
    {
        std::ofstream output(signoffPath);
        output << "$unknown";
    }
    if (!check(!renderSignoff("K1ABC", "M0ABC")
                   && error.find("Unknown sign-off template variable") != std::string::npos,
               "Unknown sign-off variable was not reported")) return false;
    const auto cqPath = directory / "qso-cq.conf";
    const auto renderCq = [&](const std::string& mine, const std::string& other) {
        return rtty::renderCqTemplate(cqPath, mine, other, text, error);
    };
    if (!check(renderCq("KD2YCK", "M0ABC")
                   && text == "cq cq cq\ncq cq cq\n\nde KD2YCK KD2YCK pse k",
               "Default CQ substitution failed")
            || !check(!renderCq("", "") && error.find("callsign") != std::string::npos,
                      "CQ accepted missing own callsign")) return false;
    {
        std::ofstream output(cqPath);
        output << "cq de $myCallsign\npse k\n";
    }
    if (!check(renderCq("K1ABC", "") && text == "cq de K1ABC\npse k",
               "Custom CQ substitution failed")
            || !check(render("K1ABC", "M0ABC") && text == "btu M0ABC de K1ABC k",
                      "CQ customization changed closing template")) return false;
    {
        std::ofstream output(cqPath);
        output << "$unknown";
    }
    if (!check(!renderCq("K1ABC", "")
                   && error.find("Unknown CQ template variable") != std::string::npos,
               "Unknown CQ variable was not reported")) return false;
    const auto beaconPath = directory / "qso-beacon.conf";
    if (!check(rtty::renderBeaconTemplate(beaconPath, "K1ABC", "", text, error)
                   && text == "beacon de K1ABC K1ABC",
               "Default beacon substitution failed")
            || !check(!rtty::renderBeaconTemplate(beaconPath, "", "", text, error),
                      "Beacon accepted missing callsign")) return false;
    {
        std::ofstream output(beaconPath);
        output << "test $myCallsign\n";
    }
    if (!check(rtty::renderBeaconTemplate(beaconPath, "N1ABC", "", text, error)
                   && text == "test N1ABC",
               "Custom beacon substitution failed")) return false;
    {
        std::ofstream output(path, std::ios::binary);
        output << "73 $otherCallsign\r\nde $myCallsign kn\r\n";
    }
    if (!check(render("K1ABC", "M0ABC") && text == "73 M0ABC\nde K1ABC kn",
               "Custom multiline template substitution failed")
            || !check(render("K1ABC", "") && text == "73\nde K1ABC kn",
                      "Empty contact at line end left whitespace")) return false;
    {
        std::ofstream output(path);
        output << "$myCallsignXYZ";
    }
    if (!check(!render("K1ABC", "") && error.find("myCallsignXYZ") != std::string::npos,
               "Unknown variable was not reported")) return false;
    {
        std::ofstream output(path);
        output << std::string(8193, 'a');
    }
    if (!check(!render("K1ABC", "") && error.find("8192") != std::string::npos,
               "Oversized template was not rejected")) return false;
    {
        std::ofstream output(path);
        output << "$otherCallsign";
    }
    if (!check(!render("K1ABC", "") && !error.empty(),
               "Empty expansion was accepted")) return false;
    {
        std::ofstream output(path, std::ios::binary);
        output << "bad\ttext";
    }
    if (!check(!render("K1ABC", "") && !error.empty(),
               "Unsupported control character was accepted")) return false;
    return check(!rtty::renderClosingTemplate(directory, "K1ABC", "", text, error)
                     && !error.empty(),
                 "Unreadable template was silently accepted");
}

}  // namespace

int main() {
    std::string pattern = (std::filesystem::temp_directory_path()
                           / "modemy-settings-test-XXXXXX").string();
    if (::mkdtemp(pattern.data()) == nullptr) {
        std::cerr << "Could not create settings test directory\n";
        return 1;
    }
    const std::filesystem::path directory(pattern);
    const bool success = testSettings(directory)
        && testCommonSettings(directory / "common")
        && testDeviceResolution() && testTextSaving(directory)
        && testClosingTemplate(directory);
    std::error_code error;
    std::filesystem::remove_all(directory, error);
    if (error) {
        std::cerr << "Could not clean up settings test directory: "
                  << error.message() << '\n';
        return 1;
    }
    return success ? 0 : 1;
}
