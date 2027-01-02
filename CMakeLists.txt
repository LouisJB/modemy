cmake_minimum_required(VERSION 3.16)
project(modemy VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

find_package(PkgConfig REQUIRED)
pkg_check_modules(PORTAUDIO REQUIRED IMPORTED_TARGET portaudio-2.0)
pkg_check_modules(SNDFILE REQUIRED IMPORTED_TARGET sndfile)
pkg_check_modules(SAMPLERATE REQUIRED IMPORTED_TARGET samplerate)
pkg_check_modules(CURL REQUIRED IMPORTED_TARGET libcurl)
pkg_check_modules(LIBXML2 REQUIRED IMPORTED_TARGET libxml-2.0)
find_package(Curses REQUIRED)
find_package(Threads REQUIRED)

include(CheckCXXSourceCompiles)
set(CMAKE_REQUIRED_INCLUDES ${CURSES_INCLUDE_DIRS})
set(CMAKE_REQUIRED_LIBRARIES ${CURSES_LIBRARIES})
set(CMAKE_REQUIRED_DEFINITIONS -D_XOPEN_SOURCE_EXTENDED=1)
check_cxx_source_compiles(
    "#include <curses.h>\nint main() { return waddnwstr(stdscr, L\"x\", 1); }"
    MODEMY_CURSES_HAS_WIDE)
set(MODEMY_RX_CURSES_LIBRARIES ${CURSES_LIBRARIES})
set(MODEMY_RX_CURSES_INCLUDES ${CURSES_INCLUDE_DIRS})
if(NOT MODEMY_CURSES_HAS_WIDE)
    pkg_check_modules(NCURSESW QUIET IMPORTED_TARGET ncursesw)
    if(NCURSESW_FOUND)
        set(CMAKE_REQUIRED_INCLUDES ${NCURSESW_INCLUDE_DIRS})
        set(CMAKE_REQUIRED_LIBRARIES PkgConfig::NCURSESW)
        check_cxx_source_compiles(
            "#include <curses.h>\nint main() { return waddnwstr(stdscr, L\"x\", 1); }"
            MODEMY_NCURSESW_HAS_WIDE)
        if(MODEMY_NCURSESW_HAS_WIDE)
            set(MODEMY_RX_CURSES_LIBRARIES PkgConfig::NCURSESW)
            set(MODEMY_RX_CURSES_INCLUDES ${NCURSESW_INCLUDE_DIRS})
        endif()
    endif()
endif()
unset(CMAKE_REQUIRED_INCLUDES)
unset(CMAKE_REQUIRED_LIBRARIES)
unset(CMAKE_REQUIRED_DEFINITIONS)

add_library(ft8_decoder
    third_party/ft8_lib/ft8/constants.c
    third_party/ft8_lib/ft8/crc.c
    third_party/ft8_lib/ft8/decode.c
    third_party/ft8_lib/ft8/encode.c
    third_party/ft8_lib/ft8/ldpc.c
    third_party/ft8_lib/ft8/message.c
    third_party/ft8_lib/ft8/text.c
    third_party/ft8_lib/common/monitor.c
    third_party/ft8_lib/fft/kiss_fft.c
    third_party/ft8_lib/fft/kiss_fftr.c
)
target_include_directories(ft8_decoder PUBLIC third_party/ft8_lib)

add_library(modem_rtty
    src/modems/rtty/receive.cpp
    src/modems/rtty/transmit.cpp
)
target_include_directories(modem_rtty PUBLIC include)
target_compile_options(modem_rtty PRIVATE -Wall -Wextra -Wpedantic)

add_library(modem_cw src/modems/cw/transmit.cpp)
target_include_directories(modem_cw PUBLIC include)
target_compile_options(modem_cw PRIVATE -Wall -Wextra -Wpedantic)

add_library(modem_mfsk
    src/modems/mfsk/receive.cpp
    src/modems/mfsk/transmit.cpp
)
target_include_directories(modem_mfsk PUBLIC include)
target_compile_options(modem_mfsk PRIVATE -Wall -Wextra -Wpedantic)

add_library(modem_psk
    src/modems/psk/receive.cpp
    src/modems/psk/transmit.cpp
)
target_include_directories(modem_psk PUBLIC include)
target_compile_options(modem_psk PRIVATE -Wall -Wextra -Wpedantic)

add_library(modem_dominoex
    src/modems/dominoex/receive.cpp
    src/modems/dominoex/transmit.cpp
)
target_include_directories(modem_dominoex PUBLIC include)
target_compile_options(modem_dominoex PRIVATE -Wall -Wextra -Wpedantic)

add_library(modem_thor
    src/modems/thor/receive.cpp
    src/modems/thor/transmit.cpp
)
target_include_directories(modem_thor PUBLIC include)
target_compile_options(modem_thor PRIVATE -Wall -Wextra -Wpedantic)

add_library(modem_olivia
    src/modems/olivia/receive.cpp
    src/modems/olivia/transmit.cpp
)
target_include_directories(modem_olivia PUBLIC include)
target_compile_options(modem_olivia PRIVATE -Wall -Wextra -Wpedantic)

add_library(modem_mt63
    src/modems/mt63/receive.cpp
    src/modems/mt63/transmit.cpp
)
target_include_directories(modem_mt63 PUBLIC include)
target_compile_options(modem_mt63 PRIVATE -Wall -Wextra -Wpedantic)

add_library(modem_scamp src/modems/scamp/modem.cpp)
target_include_directories(modem_scamp PUBLIC include)
target_compile_options(modem_scamp PRIVATE -Wall -Wextra -Wpedantic)

add_library(modem_ft8 src/modems/ft8/receive.cpp)
target_include_directories(modem_ft8 PUBLIC include)
target_compile_options(modem_ft8 PRIVATE -Wall -Wextra -Wpedantic)
target_link_libraries(modem_ft8 PUBLIC ft8_decoder Threads::Threads)

add_library(modem_wspr
    src/modems/wspr/decode.cpp
    src/modems/wspr/receive.cpp
    src/modems/wspr/transmit.cpp
)
target_include_directories(modem_wspr PUBLIC include)
target_compile_options(modem_wspr PRIVATE -Wall -Wextra -Wpedantic)
target_link_libraries(modem_wspr PUBLIC ft8_decoder Threads::Threads)

add_library(modem_catalog src/modem_catalog.cpp)
target_include_directories(modem_catalog PUBLIC include)
target_compile_options(modem_catalog PRIVATE -Wall -Wextra -Wpedantic)
target_link_libraries(modem_catalog PUBLIC
    modem_rtty modem_cw modem_mfsk modem_psk modem_dominoex modem_thor modem_olivia modem_mt63 modem_scamp
    modem_ft8 modem_wspr
)

add_library(modem_rsid src/rsid.cpp)
target_include_directories(modem_rsid PUBLIC include)
target_compile_options(modem_rsid PRIVATE -Wall -Wextra -Wpedantic)
target_link_libraries(modem_catalog PUBLIC modem_rsid)

add_library(app_settings src/settings.cpp src/qso_template.cpp src/adif_log.cpp src/flrig.cpp)
target_include_directories(app_settings PUBLIC include)
target_compile_options(app_settings PRIVATE -Wall -Wextra -Wpedantic)
target_link_libraries(app_settings PUBLIC PkgConfig::CURL PkgConfig::LIBXML2 Threads::Threads)

add_library(psk_reporter src/psk_reporter.cpp)
set(MODEMY_BUILD_INFO ${CMAKE_CURRENT_BINARY_DIR}/generated/rtty/build_info.hpp)
add_custom_target(build_info
    COMMAND ${CMAKE_COMMAND} -DSOURCE_DIR=${CMAKE_CURRENT_SOURCE_DIR}
        -DOUTPUT=${MODEMY_BUILD_INFO} -P ${CMAKE_CURRENT_SOURCE_DIR}/build_info.cmake
    BYPRODUCTS ${MODEMY_BUILD_INFO}
    VERBATIM)
add_dependencies(psk_reporter build_info)
target_include_directories(psk_reporter PUBLIC include ${CMAKE_CURRENT_BINARY_DIR}/generated)
target_compile_options(psk_reporter PRIVATE -Wall -Wextra -Wpedantic)
target_link_libraries(psk_reporter PUBLIC Threads::Threads)

add_library(audio_wav src/wav.cpp)
target_include_directories(audio_wav PUBLIC include)
target_compile_options(audio_wav PRIVATE -Wall -Wextra -Wpedantic)
target_link_libraries(audio_wav PUBLIC PkgConfig::SNDFILE PkgConfig::SAMPLERATE Threads::Threads)

add_executable(modemy-rx
    src/audio_capture.cpp
    src/audio_spectrum.cpp
    src/main.cpp
)
target_include_directories(modemy-rx PRIVATE ${MODEMY_RX_CURSES_INCLUDES})
target_compile_options(modemy-rx PRIVATE -Wall -Wextra -Wpedantic)
if(MODEMY_CURSES_HAS_WIDE OR MODEMY_NCURSESW_HAS_WIDE)
    target_compile_definitions(modemy-rx PRIVATE _XOPEN_SOURCE_EXTENDED=1 MODEMY_WIDE_CURSES=1)
endif()
target_link_libraries(modemy-rx PRIVATE
    modem_catalog
    app_settings
    psk_reporter
    audio_wav
    PkgConfig::PORTAUDIO
    ${MODEMY_RX_CURSES_LIBRARIES}
)

add_executable(modemy-tx
    src/audio_playback.cpp
    src/ptt.cpp
    src/tx_main.cpp
)
target_include_directories(modemy-tx PRIVATE ${CURSES_INCLUDE_DIRS})
target_compile_options(modemy-tx PRIVATE -Wall -Wextra -Wpedantic)
target_link_libraries(modemy-tx PRIVATE
    modem_catalog
    app_settings
    audio_wav
    PkgConfig::PORTAUDIO
    ${CURSES_LIBRARIES}
)

enable_testing()
add_executable(rx_text_test tests/rx_text_test.cpp)
target_include_directories(rx_text_test PRIVATE include)
target_compile_options(rx_text_test PRIVATE -Wall -Wextra -Wpedantic)
add_test(NAME rx_text_test COMMAND rx_text_test)

add_executable(ptt_test src/ptt.cpp tests/ptt_test.cpp)
target_include_directories(ptt_test PRIVATE include)
target_compile_options(ptt_test PRIVATE -Wall -Wextra -Wpedantic)
add_test(NAME ptt_test COMMAND ptt_test)

add_executable(playback_ptt_test src/audio_playback.cpp tests/playback_ptt_test.cpp)
target_include_directories(playback_ptt_test PRIVATE include ${PORTAUDIO_INCLUDE_DIRS})
target_compile_options(playback_ptt_test PRIVATE -Wall -Wextra -Wpedantic)
target_link_libraries(playback_ptt_test PRIVATE Threads::Threads audio_wav)
add_test(NAME playback_ptt_test COMMAND playback_ptt_test)

add_executable(rx_tuning_test tests/rx_tuning_test.cpp)
target_include_directories(rx_tuning_test PRIVATE include ${CURSES_INCLUDE_DIRS})
target_compile_options(rx_tuning_test PRIVATE -Wall -Wextra -Wpedantic)
add_test(NAME rx_tuning_test COMMAND rx_tuning_test)

add_executable(cw_modem_test tests/cw_modem_test.cpp)
target_link_libraries(cw_modem_test PRIVATE modem_catalog)
target_compile_options(cw_modem_test PRIVATE -Wall -Wextra -Wpedantic)
add_test(NAME cw_modem_test COMMAND cw_modem_test)

add_executable(audio_spectrum_test
    src/audio_spectrum.cpp
    tests/audio_spectrum_test.cpp
)
target_include_directories(audio_spectrum_test PRIVATE include)
target_compile_options(audio_spectrum_test PRIVATE -Wall -Wextra -Wpedantic)
add_test(NAME audio_spectrum_test COMMAND audio_spectrum_test)

add_executable(olivia_wire_test tests/olivia_wire_test.cpp)
target_include_directories(olivia_wire_test PRIVATE include)
target_compile_options(olivia_wire_test PRIVATE -Wall -Wextra -Wpedantic)
add_test(NAME olivia_wire_test COMMAND olivia_wire_test)

add_executable(olivia_modem_test tests/olivia_modem_test.cpp)
target_link_libraries(olivia_modem_test PRIVATE modem_catalog)
target_compile_options(olivia_modem_test PRIVATE -Wall -Wextra -Wpedantic)
add_test(NAME olivia_modem_test COMMAND olivia_modem_test)

add_executable(mt63_modem_test tests/mt63_modem_test.cpp)
target_link_libraries(mt63_modem_test PRIVATE modem_catalog)
target_compile_options(mt63_modem_test PRIVATE -Wall -Wextra -Wpedantic)
target_compile_definitions(mt63_modem_test PRIVATE
    MT63_REFERENCE_FILE="${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/mt63-1000l-reference.raw"
    MT63_REFERENCE_1630_FILE="${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/mt63-1000l-1630.raw")
add_test(NAME mt63_modem_test COMMAND mt63_modem_test)

add_executable(rtty_modem_test tests/rtty_modem_test.cpp)
target_link_libraries(rtty_modem_test PRIVATE modem_catalog)
target_compile_options(rtty_modem_test PRIVATE -Wall -Wextra -Wpedantic)
add_test(NAME rtty_modem_test COMMAND rtty_modem_test)

add_executable(mfsk_modem_test tests/mfsk_modem_test.cpp)
target_link_libraries(mfsk_modem_test PRIVATE modem_catalog)
target_compile_options(mfsk_modem_test PRIVATE -Wall -Wextra -Wpedantic)
add_test(NAME mfsk_modem_test COMMAND mfsk_modem_test)

add_executable(psk_modem_test tests/psk_modem_test.cpp)
target_link_libraries(psk_modem_test PRIVATE modem_catalog)
target_compile_options(psk_modem_test PRIVATE -Wall -Wextra -Wpedantic)
add_test(NAME psk_modem_test COMMAND psk_modem_test)
add_executable(scamp_modem_test tests/scamp_modem_test.cpp)
target_link_libraries(scamp_modem_test PRIVATE modem_scamp)
target_compile_options(scamp_modem_test PRIVATE -Wall -Wextra -Wpedantic)
add_test(NAME scamp_modem_test COMMAND scamp_modem_test)

add_executable(dominoex_modem_test tests/dominoex_modem_test.cpp)
target_link_libraries(dominoex_modem_test PRIVATE modem_catalog)
target_compile_options(dominoex_modem_test PRIVATE -Wall -Wextra -Wpedantic)
add_test(NAME dominoex_modem_test COMMAND dominoex_modem_test)

add_executable(thor_modem_test tests/thor_modem_test.cpp)
target_link_libraries(thor_modem_test PRIVATE modem_catalog)
target_compile_options(thor_modem_test PRIVATE -Wall -Wextra -Wpedantic)
add_test(NAME thor_modem_test COMMAND thor_modem_test)

add_executable(rsid_test tests/rsid_test.cpp)
target_link_libraries(rsid_test PRIVATE modem_catalog)
target_compile_options(rsid_test PRIVATE -Wall -Wextra -Wpedantic)
add_test(NAME rsid_test COMMAND rsid_test)

add_executable(ft8_monitor_test tests/ft8_monitor_test.cpp)
target_link_libraries(ft8_monitor_test PRIVATE modem_catalog)
target_compile_options(ft8_monitor_test PRIVATE -Wall -Wextra -Wpedantic)
add_test(NAME ft8_monitor_test COMMAND ft8_monitor_test)

add_executable(wspr_monitor_test tests/wspr_monitor_test.cpp)
target_link_libraries(wspr_monitor_test PRIVATE modem_catalog)
target_compile_options(wspr_monitor_test PRIVATE -Wall -Wextra -Wpedantic)
add_test(NAME wspr_monitor_test COMMAND wspr_monitor_test)

add_executable(wav_test
    src/audio_capture.cpp
    src/audio_spectrum.cpp
    tests/wav_test.cpp
)
target_link_libraries(wav_test PRIVATE audio_wav modem_catalog PkgConfig::PORTAUDIO)
target_compile_options(wav_test PRIVATE -Wall -Wextra -Wpedantic)
add_test(NAME wav_test COMMAND wav_test)

add_executable(audio_playback_test
    src/audio_playback.cpp
    tests/audio_playback_test.cpp
)
target_include_directories(audio_playback_test PRIVATE include)
target_compile_options(audio_playback_test PRIVATE -Wall -Wextra -Wpedantic)
target_link_libraries(audio_playback_test PRIVATE PkgConfig::PORTAUDIO audio_wav)
add_test(NAME audio_playback_test COMMAND audio_playback_test)

add_executable(settings_test tests/settings_test.cpp)
target_link_libraries(settings_test PRIVATE app_settings)
target_compile_options(settings_test PRIVATE -Wall -Wextra -Wpedantic)
add_test(NAME settings_test COMMAND settings_test)
add_executable(flrig_test tests/flrig_test.cpp)
target_link_libraries(flrig_test PRIVATE app_settings)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    target_link_libraries(flrig_test PRIVATE util)
endif()
target_compile_options(flrig_test PRIVATE -Wall -Wextra -Wpedantic)
add_test(NAME flrig_test COMMAND flrig_test)
add_test(NAME flrig_ui_test COMMAND flrig_test --ui
    $<TARGET_FILE:rx_startup_fixture> $<TARGET_FILE:tx_tuning_fixture>)
set_tests_properties(flrig_ui_test PROPERTIES TIMEOUT 45)
add_executable(adif_log_test tests/adif_log_test.cpp)
target_link_libraries(adif_log_test PRIVATE app_settings modem_catalog)
target_compile_options(adif_log_test PRIVATE -Wall -Wextra -Wpedantic)
add_test(NAME adif_log_test COMMAND adif_log_test)

add_executable(psk_reporter_test tests/psk_reporter_test.cpp)
target_link_libraries(psk_reporter_test PRIVATE psk_reporter)
target_compile_options(psk_reporter_test PRIVATE -Wall -Wextra -Wpedantic)
add_test(NAME psk_reporter_test COMMAND psk_reporter_test)

add_executable(squelch_test tests/squelch_test.cpp)
target_include_directories(squelch_test PRIVATE include)
target_compile_options(squelch_test PRIVATE -Wall -Wextra -Wpedantic)
target_link_libraries(squelch_test PRIVATE Threads::Threads)
add_test(NAME squelch_test COMMAND squelch_test)

add_executable(rx_startup_fixture
    src/audio_capture.cpp
    src/audio_spectrum.cpp
    src/main.cpp
    tests/rx_startup_fake_audio.cpp
)
target_include_directories(rx_startup_fixture PRIVATE
    ${MODEMY_RX_CURSES_INCLUDES} ${PORTAUDIO_INCLUDE_DIRS}
)
target_compile_options(rx_startup_fixture PRIVATE -Wall -Wextra -Wpedantic)
if(MODEMY_CURSES_HAS_WIDE OR MODEMY_NCURSESW_HAS_WIDE)
    target_compile_definitions(rx_startup_fixture PRIVATE _XOPEN_SOURCE_EXTENDED=1 MODEMY_WIDE_CURSES=1)
endif()
target_link_libraries(rx_startup_fixture PRIVATE
    modem_catalog app_settings psk_reporter audio_wav Threads::Threads ${MODEMY_RX_CURSES_LIBRARIES}
)

add_executable(rx_startup_test tests/rx_startup_test.cpp)
target_compile_options(rx_startup_test PRIVATE -Wall -Wextra -Wpedantic)
if(MODEMY_CURSES_HAS_WIDE OR MODEMY_NCURSESW_HAS_WIDE)
    target_compile_definitions(rx_startup_test PRIVATE MODEMY_WIDE_CURSES=1)
endif()
target_link_libraries(rx_startup_test PRIVATE audio_wav)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    target_link_libraries(rx_startup_test PRIVATE util)
endif()
add_test(NAME rx_startup_test COMMAND rx_startup_test $<TARGET_FILE:rx_startup_fixture>)
set_tests_properties(rx_startup_test PROPERTIES TIMEOUT 30)
add_test(NAME rx_display_test COMMAND rx_startup_test --rx-display $<TARGET_FILE:rx_startup_fixture>)
set_tests_properties(rx_display_test PROPERTIES TIMEOUT 30)
add_test(NAME waterfall_styles_test
    COMMAND rx_startup_test --waterfall-styles $<TARGET_FILE:rx_startup_fixture>)
set_tests_properties(waterfall_styles_test PROPERTIES TIMEOUT 30)
add_test(NAME rx_reporting_ui_test
    COMMAND rx_startup_test --rx-reporting $<TARGET_FILE:rx_startup_fixture>)
set_tests_properties(rx_reporting_ui_test PROPERTIES TIMEOUT 30)

add_executable(tx_tuning_fixture
    src/audio_playback.cpp
    src/ptt.cpp
    src/tx_main.cpp
    tests/rx_startup_fake_audio.cpp
)
target_include_directories(tx_tuning_fixture PRIVATE
    ${CURSES_INCLUDE_DIRS} ${PORTAUDIO_INCLUDE_DIRS}
)
target_compile_options(tx_tuning_fixture PRIVATE -Wall -Wextra -Wpedantic)
target_link_libraries(tx_tuning_fixture PRIVATE
    modem_catalog app_settings audio_wav Threads::Threads ${CURSES_LIBRARIES}
)
add_test(NAME tx_tuning_test
    COMMAND rx_startup_test --tx-tuning $<TARGET_FILE:tx_tuning_fixture>)
set_tests_properties(tx_tuning_test PROPERTIES TIMEOUT 30)
add_executable(tx_ptt_ui_fixture
    src/audio_playback.cpp
    src/tx_main.cpp
    tests/rx_startup_fake_audio.cpp
    tests/tx_ui_fake_ptt.cpp
)
target_include_directories(tx_ptt_ui_fixture PRIVATE
    ${CURSES_INCLUDE_DIRS} ${PORTAUDIO_INCLUDE_DIRS}
)
target_compile_options(tx_ptt_ui_fixture PRIVATE -Wall -Wextra -Wpedantic)
target_link_libraries(tx_ptt_ui_fixture PRIVATE
    modem_catalog app_settings audio_wav Threads::Threads ${CURSES_LIBRARIES}
)
add_test(NAME tx_ptt_ui_test
    COMMAND rx_startup_test --tx-ptt-ui $<TARGET_FILE:tx_ptt_ui_fixture>)
set_tests_properties(tx_ptt_ui_test PROPERTIES TIMEOUT 30)
add_test(NAME tx_contact_ui_test
    COMMAND rx_startup_test --tx-contact $<TARGET_FILE:tx_tuning_fixture>)
set_tests_properties(tx_contact_ui_test PROPERTIES TIMEOUT 30)
add_test(NAME tx_closing_ui_test
    COMMAND rx_startup_test --tx-closing $<TARGET_FILE:tx_tuning_fixture>)
set_tests_properties(tx_closing_ui_test PROPERTIES TIMEOUT 30)
add_test(NAME tx_beacon_ui_test
    COMMAND rx_startup_test --tx-beacon $<TARGET_FILE:tx_tuning_fixture>)
set_tests_properties(tx_beacon_ui_test PROPERTIES TIMEOUT 30)
add_test(NAME tx_wspr_ui_test
    COMMAND rx_startup_test --tx-wspr $<TARGET_FILE:tx_tuning_fixture>)
set_tests_properties(tx_wspr_ui_test PROPERTIES TIMEOUT 30)
add_test(NAME tx_audio_test
    COMMAND rx_startup_test --tx-audio $<TARGET_FILE:tx_tuning_fixture>)
set_tests_properties(tx_audio_test PROPERTIES TIMEOUT 30)
add_test(NAME cw_ui_test
    COMMAND rx_startup_test --cw-ui
        $<TARGET_FILE:rx_startup_fixture> $<TARGET_FILE:tx_tuning_fixture>)
set_tests_properties(cw_ui_test PROPERTIES TIMEOUT 30)
add_test(NAME tx_adif_ui_test
    COMMAND rx_startup_test --tx-log $<TARGET_FILE:tx_tuning_fixture>)
set_tests_properties(tx_adif_ui_test PROPERTIES TIMEOUT 30)
add_test(NAME common_settings_ui_test
    COMMAND rx_startup_test --common-config
        $<TARGET_FILE:rx_startup_fixture> $<TARGET_FILE:tx_tuning_fixture>)
set_tests_properties(common_settings_ui_test PROPERTIES TIMEOUT 30)
add_test(NAME tx_wav_ui_test
    COMMAND rx_startup_test --tx-wav $<TARGET_FILE:tx_tuning_fixture>)
add_test(NAME rx_wav_ui_test
    COMMAND rx_startup_test --rx-wav $<TARGET_FILE:rx_startup_fixture>)
set_tests_properties(tx_wav_ui_test rx_wav_ui_test PROPERTIES TIMEOUT 60)
