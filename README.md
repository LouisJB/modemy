# RTTY RX

A small cross-platform RTTY audio receiver for Linux and macOS. The first
version is a terminal interface with PortAudio input, a two-tone Goertzel
detector, and an ITA2/Baudot decoder.

## Build

Dependencies:

- C++17 compiler
- CMake and pkg-config
- PortAudio
- ncurses

On macOS with Homebrew:

```sh
brew install cmake pkg-config portaudio ncurses
```

On Debian or Ubuntu:

```sh
sudo apt install build-essential cmake pkg-config portaudio19-dev libncurses-dev
```

Build and run tests:

```sh
cmake -S . -B build
cmake --build build
ctest --test-dir build --output-on-failure
```

Start the receiver:

```sh
./build/rtty-rx
```

The receiver opens the default input device. Press `d` to choose another input
and `s` to start or stop listening. Grant microphone access if macOS asks.

## Controls

- `s`: Start or stop audio capture
- `d`: Select an audio input device
- `b`: Cycle baud rates (45.45, 50, 75)
- `r`: Toggle reverse polarity
- `c`: Clear decoded text
- `y`: Copy decoded text to the system clipboard
- `q`: Quit

The RX text view ends with a `|` marker showing where the next decoded
character will appear. The marker is display-only and is not copied.

The shared initial configuration is 45.45 baud, 2125 Hz mark, 170 Hz shift,
and normal polarity. Space is assumed to be `mark + shift`.

Command-line options can override the initial baud, mark, shift, polarity, or
input device:

```sh
./build/rtty-rx --list-devices
./build/rtty-rx --device 2 --baud 50 --mark 2125 --shift 170 --reverse
```

`--device` uses the index printed by `--list-devices`. The application also
provides an interactive device picker.

## Initial limitations

- Mono audio input at 48 kHz
- ITA2 text with letters/figures shifts
- Fixed Goertzel mark/space frequencies and symbol timing
- No AFC, filtering controls, or graphical interface yet

Use a radio's audio output or a virtual audio cable as the selected input.
Keep the input level high enough for a clear tone discriminator without
clipping.
