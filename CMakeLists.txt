cmake_minimum_required(VERSION 3.16)
project(rtty-rx VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

find_package(PkgConfig REQUIRED)
pkg_check_modules(PORTAUDIO REQUIRED IMPORTED_TARGET portaudio-2.0)
find_package(Curses REQUIRED)

add_library(rtty_decoder src/decoder.cpp)
target_include_directories(rtty_decoder PUBLIC include)
target_compile_options(rtty_decoder PRIVATE -Wall -Wextra -Wpedantic)

add_executable(rtty-rx
    src/audio_capture.cpp
    src/main.cpp
)
target_include_directories(rtty-rx PRIVATE ${CURSES_INCLUDE_DIRS})
target_compile_options(rtty-rx PRIVATE -Wall -Wextra -Wpedantic)
target_link_libraries(rtty-rx PRIVATE
    rtty_decoder
    PkgConfig::PORTAUDIO
    ${CURSES_LIBRARIES}
)

enable_testing()
add_executable(decoder_test tests/decoder_test.cpp)
target_link_libraries(decoder_test PRIVATE rtty_decoder)
target_compile_options(decoder_test PRIVATE -Wall -Wextra -Wpedantic)
add_test(NAME decoder_test COMMAND decoder_test)
