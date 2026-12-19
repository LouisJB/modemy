# Project Development Status

Modemy is a C++17 terminal-based receiver and transmitter for interactive
digital communication over radio or audio. It runs on Linux and macOS, with
separate RX and TX applications using PortAudio.

The [README](README.md) is the authoritative reference for installation,
controls, configuration, mode details, and interoperability limitations.

## Current functionality

- RX and TX support for RTTY, RTTY WX, MFSK16, MFSK32, BPSK31, BPSK63,
  DominoEX11, Olivia 8/250, Olivia 8/500, and Contestia 8/250.
- Audio device selection, RX level and waterfall displays, and adjustable TX
  audio level.
- Optional serial RTS PTT, disabled by default; CAT control is not implemented.
- RTTY tuning aid and optional AFC, plus adjustable RX squelch based on overall
  input level.
- Independent RX and TX settings, saved as named properties, and RX text export.
- Modular modem interfaces, centralized mode selection, and automated tests.

## Limitations and ongoing work

- Olivia modes are experimental and have not yet been audio cross-tested with
  fldigi. They are not yet optimized for weak or noisy signals.
- Contestia 8/250 is experimental and needs full fldigi application and radio
  interoperability testing.
- MFSK32, BPSK31/63, and DominoEX11 have application-loopback coverage but
  still need external fldigi interoperability testing. DominoEX FEC is not
  implemented.
- AFC is limited to RTTY and RTTY WX. Squelch uses overall input RMS rather
  than tuned signal level or SNR and can suppress delayed decoded text.
- RTS PTT has worked in a user radio test, but behavior depends on the radio,
  serial device, and driver. See the README for operating precautions.
- Audio input is mono at 48 kHz. Windows support is not currently provided.

Development priorities are stability, preserving existing functionality, and
incremental improvements to modem performance and interoperability. See
[AGENTS.md](AGENTS.md) for development guidelines.

## Build and tests

Run `./build.sh` to build and `./test.sh` to build and run the test suite.
The [README](README.md#build) lists dependencies and platform setup.
