# Project Development Status

Modemy is a C++17 terminal-based receiver and transmitter for interactive
digital communication over radio or audio. It runs on Linux and macOS, with
separate RX and TX applications using PortAudio.

The [README](README.md) is the authoritative reference for installation,
controls, configuration, mode details, and interoperability limitations.

## Current functionality

- RX and TX support for RTTY, RTTY WX, MFSK16, MFSK32, BPSK31, BPSK63, experimental PSK125R and SCAMPFSK,
  DominoEX11, THOR16, Olivia 8/250, Olivia 8/500, Contestia 8/250,
  Contestia 8/500, and experimental MT63-1000L.
- RX-only FT8 monitor with full audio passband detection and decoded text output.
- Experimental RX-only WSPR-2 monitor with UTC-aligned slot decoding.
- Audio device selection, RX level and waterfall displays, and adjustable TX
  audio level.
- RX/TX WAV recording and WAV playback, with RX file input and PTT-aware TX.
- Optional serial RTS PTT, disabled by default; CAT control is not implemented.
- RTTY tuning aid and optional AFC for RTTY and PSK, plus adjustable RX squelch.
- Independent RX and TX settings, saved as named properties, and RX text export.
- Optional TX RSID for supported modes, plus tuned-center RX detection and
  text-pane notifications.
- Modular modem interfaces, centralized mode selection, and automated tests.

## Limitations and ongoing work

- Olivia modes are experimental and have not yet been audio cross-tested with
  fldigi. They are not yet optimized for weak or noisy signals.
- Contestia 8/250 and 8/500 are experimental and need full fldigi application
  and radio interoperability testing.
- MFSK32, BPSK31/63, and DominoEX11 have application-loopback coverage but
  still need external fldigi interoperability testing. DominoEX FEC is not
  implemented.
- PSK125R has loopback and fldigi-derived FEC-vector coverage, but still needs
  full fldigi keyboard-to-keyboard, noisy-channel, and radio tests. Acquisition
  and AFC need further testing.
- SCAMPFSK has synthetic audio and reference-vector coverage but needs full
  fldigi and radio testing. Other SCAMP variants and TX RSID are not supported;
  the TX app reports and skips RSID for SCAMPFSK.
- THOR16 primary ASCII RX/TX has application-loopback coverage. Its secondary
  text and image channels are not implemented, and external fldigi
  interoperability still needs testing.
- MT63-1000L has clean-audio cross-tests with a fldigi-derived modem, but
  still needs full application, noisy-signal, and radio tests. Its receiver
  requires accurate tuning and has no AFC.
- AFC is limited to RTTY and PSK modes; PSK AFC still needs radio and fldigi
  testing. Squelch can suppress delayed decoded text.
- RTS PTT has worked in a user radio test, but behavior depends on the radio,
  serial device, and driver. See the README for operating precautions.
- Audio input is mono at 48 kHz. Windows support is not currently provided.
- FT8 currently decodes after each receive slot and does not provide the full
  weak-signal and compound-callsign recovery of WSJT-X.
- WSPR-2 has synthetic audio coverage but needs WSJT-X and radio testing. It
  scans 1250-1750 Hz and does not currently correct drift, subtract signals,
  measure SNR, or resolve hashed callsigns.
- WAV input is not supported for the FT8 and WSPR-2 slot monitors yet.

Development priorities are stability, preserving existing functionality, and
incremental improvements to modem performance and interoperability. See
[AGENTS.md](AGENTS.md) for development guidelines.

## Build and tests

Run `./build.sh` to build and `./test.sh` to build and run the test suite.
The [README](README.md#build) lists dependencies and platform setup.
