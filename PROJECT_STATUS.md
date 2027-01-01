# Project Development Status

Modemy is a C++17 terminal-based receiver and transmitter for interactive
digital communication over radio or audio. It runs on Linux and macOS, with
separate RX and TX applications using PortAudio.

The [README](README.md) is the authoritative reference for installation,
controls, configuration, mode details, and interoperability limitations.

## Current functionality

- RX and TX support for RTTY, RTTY WX, MFSK16/32, BPSK31/63, PSK125R,
  SCAMPFSK, DominoEX11, THOR16/22, Olivia 8/250 and 8/500, Contestia 8/250 and
  8/500, and MT63-1000L. Some modes remain experimental; see below.
- RX-only FT8 monitor across 200-3000 Hz, with approximate SNR and
  previous-slot decode counts; FT8 RX has been used on air.
- RX-only FT4 monitor across 200-3000 Hz, with 7.5-second slots; FT4 RX has
  been tested on air.
- Experimental RX-only WSPR-2 monitor with UTC-aligned slot decoding.
- Experimental WSPR-2 TX with UTC-aligned alternate-slot transmission and an
  intervening receive slot; real-radio and on-air tests remain outstanding.
- Optional PSK Reporter uploads for FT8, FT4 and WSPR-2, including approximate FT8
  SNR when available. FT8 and FT4 reporting has been checked with a real radio;
  live WSPR-2 delivery has not been independently verified.
- Audio device selection, RX level and waterfall displays, and adjustable TX
  audio level.
- RX/TX WAV recording and WAV playback, with RX file input and PTT-aware TX.
- Optional serial RTS PTT and flrig XML-RPC VFO A/B frequency and radio-mode
  readouts. Direct CAT control and flrig-based PTT or tuning are not implemented.
- RTTY tuning aid and optional AFC for RTTY and PSK, plus adjustable RX squelch.
- Shared settings with independent RX and TX overrides, and RX text export.
- Manual remote-contact callsign entry in TX, retained for the current session.
- Editable back-to-you (`Ctrl+P`), sign-off (`Ctrl+B`) and CQ (`Ctrl+A`) QSO
  templates in TX, with callsign substitution and queued transmission finish; see the
  [README](README.md#qso-templates).
- Session-enabled periodic TX beacon (`Ctrl+X`) with an editable template and
  configurable interval; see the [README](README.md#beacon-transmission).
- TX-only CW keyed audio with adjustable WPM and beacon support; on-air CW
  interoperability remains unverified.
- Manual ADIF contact logging in TX (`Ctrl+D`), with a review screen and
  USB-assumed frequency calculated from the manual or flrig dial and TX audio center.
- Optional TX RSID for supported modes, plus tuned-center RX detection and
  text-pane notifications.
- Modular modem interfaces, centralized mode selection, and automated tests.

## Limitations and ongoing work

- MFSK, BPSK, THOR16, Olivia, and Contestia have been tested with fldigi in
  both directions and appear to work. Olivia has also been used on air.
  Further weak-signal, noisy-channel, and radio testing is useful; Contestia
  remains experimental.
- PSK125R has been tested with fldigi in both directions and has fldigi-derived
  FEC-vector coverage. Acquisition, AFC, noisy-channel, and radio behavior need
  further testing.
- SCAMPFSK remains experimental: it has had preliminary testing and synthetic audio and
  reference-vector coverage; it needs more interoperability and radio testing.
  Other SCAMP variants and TX RSID are not supported; the TX app reports and
  skips RSID for SCAMPFSK.
- DominoEX11 has worked in both directions with fldigi, following an acquisition
  fix; further reliability testing is useful. DominoEX FEC is not implemented.
- THOR16/22 support the primary ASCII channel, not secondary text or images.
  THOR22 has worked with fldigi and has fldigi-derived reference-vector
  coverage; further interoperability and radio testing is useful.
- MT63-1000L remains experimental. It has clean-audio cross-tests with a
  fldigi-derived modem, but still needs full application, noisy-signal, and
  radio tests; its receiver requires accurate tuning and has no AFC.
- AFC is limited to RTTY and PSK modes; PSK AFC still needs radio and fldigi
  testing. Squelch can suppress delayed decoded text.
- RTS PTT has worked in a user radio test, but behavior depends on the radio,
  serial device, and driver. See the README for operating precautions.
- flrig VFO input has fake-server tests; A/B frequency and mode readouts were
  checked against a running flrig using test audio. RX, TX and PTT worked in a
  real-radio setup, with displayed VFO frequency and mode matching the radio.
  Further rig and logging tests are useful. Some flrig drivers may return cached
  VFO B values; polling also cannot detect every brief frequency change between reads.
- Audio input is mono at 48 kHz. Windows support is not currently provided.
- FT8 currently decodes after each receive slot and does not provide the full
  weak-signal and compound-callsign recovery of WSJT-X.
- FT4 has synthetic-audio coverage, decoded a WSJT-X sample recording, and has
  been tested on air; comparative testing is still useful. It does not estimate SNR.
- WSPR-2 has synthetic audio coverage and has decoded signals received from a
  radio. An initial WSJT-X comparison produced matching decoded results, with
  frequency-reporting differences of
  approximately 1-2 Hz; further testing across signals and conditions is
  needed. It scans lowest-tone frequencies of approximately 1250-1750 Hz and
  does not measure SNR, correct drift, subtract signals, or resolve hashed
  callsigns. Decoded dBm is the transmitter's advertised power, not RX SNR.
- WSPR-2 TX supports standard callsign/grid/power messages only. Its encoder has
  independent-vector and synthetic-audio coverage; output timing, PTT, and
  interoperability have not been verified with a real radio or on air.
- WAV input is not supported for the FT8, FT4 and WSPR-2 slot monitors yet.

Development priorities are stability, preserving existing functionality, and
incremental improvements to modem performance and interoperability. See
[AGENTS.md](AGENTS.md) for development guidelines.

## Todo

1. Add receive SNR in dB to WSPR-2 decodes.
2. Test SCAMPFSK more extensively.
3. Improve SCAMPFSK as needed based on that testing.
4. Expand PSK Reporter support to additional modes.
5. Implement and test PSK125RC5 and investigate other RC variants.
6. Test THOR22 further, including over radio.
7. Add further QSO templates as needed.
8. Extend contact logging with additional QSO details as needed.
9 Add and display release and build version information. CMake already
   declares a project version; user-visible version support remains to do.

## Recently done

- Added manual remote-contact callsign entry in TX; automatic capture from
  received text is not implemented.
- Added an editable closing QSO template with configured and contact callsigns.
- Added manual append-only ADIF contact logging; frequency uses the configured
  dial and TX audio center with an assumed USB radio setting.
- Added THOR22 RX/TX with fldigi-derived reference-vector coverage; it has
  worked with fldigi, with further interoperability and radio testing needed.
- Added SCAMPFSK; preliminary testing is done, with more testing and possible
  improvements still needed.
- Added approximate FT8 SNR display and reporting to PSK Reporter; public
  service delivery still needs verification.
- Added the previous slot's decode count to FT8 cycle headers.

## Build and tests

Run `./build.sh` to build and `./test.sh` to build and run the test suite.
The [README](README.md#build) lists dependencies and platform setup.
