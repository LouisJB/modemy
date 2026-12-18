# RTTY RX/TX

A small cross-platform RTTY audio receiver and transmitter for Linux and macOS.
Both are terminal applications using PortAudio and share ITA2/Baudot coding.
The receiver uses a two-tone Goertzel detector; the transmitter generates
audio tones directly.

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
./install-deps-debs.sh
```

Build and run tests with the convenience scripts:

```sh
./build.sh
./test.sh
```

`run.sh` and `run-rx.sh` build the executable first if it is missing, then start
the receiver:

```sh
./run.sh
```

On first launch the receiver opens PortAudio input device 0 and starts listening.
If device 0 has no input, select another device with `--device INDEX`.
Press `F4` to choose another input or `F2` to stop and restart listening.
Grant microphone access if macOS asks.

The transmitter runs independently, so RX and TX can be opened in separate
terminal windows or `tmux` panes:

```sh
./run-tx.sh
```

Type a message and press `F2` or `Ctrl+T` to open the audio output and send the
buffer. While it is transmitting, additional typed characters are queued and
sent live. `Ctrl+R` finishes the text already queued, then closes the audio
output after a short mark tail and clears the TX buffer. Pressing `F2` during
transmission stops without draining the queue and retains unsent text. Press
`F2` again to send the remaining text rather than replaying the whole buffer.
`F4` selects an output device. `F10` exits. Optional serial RTS PTT can be
configured with `F11`; otherwise TX sends audio only.
In the TX text view, bright green indicates text whose audio has been written
to the output device; dim text has not yet reached it. Audio buffering can
delay playback, and this indicator does not confirm reception by another station.
An interrupted character or buffered audio can cause repetition or omission
around the restart boundary, especially in interleaved modes.
The top-right TX timer shows elapsed seconds while transmitting, then holds the
final count for three seconds after the audio output closes.

## Controls

On color-capable terminals, received text is rendered in CRT green, with
distinct colors for receiver state, signal detection, controls, and status.
The interface remains readable in monochrome terminals.
Tuning values are highlighted in green; TX output level changes to amber near
full scale and red at 100%.
The 10-segment RMS meter spans -40 to 0 dBFS; upper segments turn amber near
full scale, and a red `CLIP` indicator latches until capture is restarted.

- `F1`: Toggle AFC for RTTY and RTTY WX
- `F2`: Start or stop audio capture
- `F3`: Clear decoded text
- `F4`: Select an audio input device
- `F5`: Cycle RTTY baud rates (45.45, 50, 75)
- `F6`: Toggle RTTY reverse polarity
- `F7` / `F8`: Decrease/increase audio center by 10 Hz
- Left / Right arrows: Decrease/increase audio center by 10 Hz
- Shift + Left / Right: Decrease/increase audio center by 1 Hz
- Ctrl + Left / Right: Decrease/increase audio center by 100 Hz
- `F9`: Copy decoded text to the system clipboard
- `F10`: Quit
- `F11`: Save the current RX buffer to a timestamped text file
- `F12`: Select RTTY, RTTY WX, MFSK16, MFSK32, BPSK31, BPSK63, DominoEX11, Olivia 8/250, or Olivia 8/500

## Transmitter controls

- `F2`: Start or stop transmission (retain unsent text for the next start)
- `Ctrl+T`: Start transmission
- `Ctrl+R`: Finish queued text, then stop transmission and clear the buffer
- `F3`: Clear the composed buffer (while stopped)
- `F4`: Select an audio output device (while stopped)
- `F5`: Cycle baud rates (45.45, 50, 75) (while stopped)
- `F6`: Toggle reverse polarity (while stopped)
- `F7` / `F8`: Decrease/increase audio center by 10 Hz (while stopped)
- `F1` / `F9`: Decrease/increase TX output level by 5% (live, 0-100%)
- `F10`: Quit
- `F11`: Configure an optional serial device for RTS PTT (while stopped)
- `F12`: Select RTTY, RTTY WX, MFSK16, MFSK32, BPSK31, BPSK63, DominoEX11, Olivia 8/250, or Olivia 8/500 (while stopped)

Press Enter to add a line break; it is transmitted as carriage return plus
line feed. RTTY supports ASCII characters representable in ITA2 and sends
lowercase letters as uppercase. MFSK16, MFSK32, BPSK31, BPSK63, DominoEX11, and Olivia
preserve printable ASCII case. Unsupported characters are reported rather than
silently substituted.

Backspace edits the unsent TX buffer in every mode. During transmission,
MFSK16/32, BPSK31/63, and DominoEX11 queue a backspace after any already queued
text; RTTY/ITA2 and the experimental Olivia implementation do not support it.
When stopped, editing already transmitted text queues a backspace for the next
start in the supported modes; RTTY and Olivia cannot erase transmitted text.
Backspace cannot cross a transmitted line break.
The receiver applies supported backspaces to the current displayed line.

The TX output level defaults to 35% and is applied after modulation. 100% is
full-scale audio and may clip depending on the output device. Each mode
implements the shared receive/transmit interfaces, independently of
PortAudio. Mode metadata and construction are centralized in the modem
catalog; modem implementations and mode-specific coding live under
`include/rtty/modems/` and `src/modems/`.

### Serial RTS PTT

PTT is disabled by default. In TX, press `F11` and enter an absolute serial
device path, such as `/dev/cu.usbserial-...` on macOS or
`/dev/serial/by-id/...` on Linux. `Ctrl+U` clears the field; an empty path
disables PTT. The setting is saved in `~/.modemy/tx.conf` on normal exit.
For a radio with separate enhanced and standard USB serial ports, select the
standard port and configure the radio to use USB RTS for PTT. Consult the
radio's documentation for its specific settings; CAT is not implemented.

TX asserts RTS, waits 200 ms, sends audio, then releases RTS after the audio
stream drains. PTT setup errors prevent audio transmission. If releasing RTS
fails, an error is displayed and further transmission is blocked until the app
is restarted; check that the radio has returned to receive first. The indicator
reflects the software command, not confirmation from the radio.

The app does not intentionally change baud rate, DTR, or flow-control settings,
and rejects a port configured for hardware RTS/CTS flow control. Sharing is
driver-dependent: another program changing the serial settings or RTS can
interfere, and opening or closing a serial port can change control lines on
some drivers. Crashes, disconnection, or a stuck audio driver can also prevent
normal PTT release. Test first with a dummy load and verify that the radio
returns to receive; RTS PTT has not yet been verified with a physical radio.

RTTY WX is an HF weather-RTTY preset using 50 baud, 450 Hz tone shift, 5-bit
ITA2 and 1.5 stop bits. Select it with F12; F6 reverses tone polarity when
needed. F5 does not change the preset's baud rate. The regular RTTY mode keeps
its existing adjustable baud rate and configured shift. RX detects the first
stop bit but does not validate the full 1.5-stop-bit duration.

For RTTY and RTTY WX, the RX detector row shows a tuning scale and estimated
frequency error in Hz: a positive error means the signal is above the displayed
center. The estimate requires a sufficiently clear tone within approximately
40 Hz of the tuned frequency; interference can also affect it. Use F7/F8 to
bring the marker toward the center.
F1 enables or disables AFC, initially off. `WAIT` means AFC is waiting for
consistent mark and space estimates, `TRACK` means it is correcting, and
`LIMIT` means it has reached its +/-40 Hz correction range or an audio limit.
The center and tone range include the correction; `corr` shows its size. AFC holds its last
correction when a reliable estimate is unavailable. Manual tuning, stopping
capture, changing modes, or disabling AFC retains the corrected center and
starts a new correction range there. AFC affects RX audio tuning only.

The RX waterfall shows a 0-3000 Hz overview and a 500 Hz detail view around
the current audio center. On color terminals, weak signals are cyan, followed
by green, yellow, and red as the level increases. Character intensity also
indicates signal level on monochrome terminals. `|`
marks the center and `[` / `]` mark the modem's displayed range. Newest rows
are at the top. Use Ctrl+arrows for coarse tuning, arrows for 10 Hz steps,
Shift+arrows for 1 Hz steps, then optionally F1 for RTTY/RTTY WX AFC.
Modified arrow keys require a terminal that forwards them distinctly; F7/F8
remain available for 10 Hz tuning. The overview covers the voice band,
not the entire audio device range; the detail view follows the selected center
even outside that band. The waterfall is hidden on terminals smaller than
40 columns by 22 rows and while capture is stopped shows no history.

MFSK16 uses 16 tones at 15.625 baud with 15.625 Hz tone spacing, Gray mapping,
the MFSK varicode, a rate-1/2 constraint-length-7 convolutional code,
10-stage diagonal interleaving, and soft-decision Viterbi decoding. Its baud
rate and spacing are fixed by the mode. MFSK32 uses the same protocol and
coding at 31.25 baud with 31.25 Hz tone spacing. Tune the displayed center
frequency to the middle of the 16-tone range. MFSK16 uses fldigi's
convolutional-code polynomials and text framing, with an 18-symbol
lowest-tone preamble for acquisition. Reception acquires symbol timing from
this preamble. Both MFSK modes share the parameterized implementation; F5 baud
and F6 polarity controls apply only to RTTY. MFSK32 has been verified with
clean application loopback, but has not yet been cross-tested against fldigi.

BPSK31 and BPSK63 use differential binary phase-shift keying at 31.25 and
62.5 baud respectively, raised-cosine phase transitions, and PSK31 Varicode
with two zero delimiter bits per character. Their receiver acquires timing
from the alternating-phase preamble and detects the shaped transitions.
Neither mode has forward-error correction. Both have application loopback and
synthetic tuning/clock-offset coverage; external fldigi interoperability
still needs testing.

DominoEX11 uses fldigi-compatible 18-tone IFK+ frequency-step modulation at
11025/1024 symbols per second, with matching tone spacing and DominoEX
Varicode. The receiver automatically acquires normal or reversed tone order
from the startup sequence, tolerates up to two clipped initial header symbols,
and tracks symbol timing from tone transitions.
DominoEX FEC is not implemented; leave fldigi's optional FEC setting off. It
has synthetic and application-loopback coverage; external fldigi audio testing
is still needed.

Olivia 8/250 and 8/500 are experimental clean-signal RX/TX implementations
with eight tones. 8/250 uses 31.25 baud and three ASCII characters per
2.048-second FEC block; 8/500 uses 62.5 baud and a 1.024-second block.
Partial blocks are padded, so text may appear in bursts after a few seconds.
The receiver searches for block synchronization near the selected center
frequency; it has no AFC or clock-drift tracking and is not yet optimized for
weak or noisy signals. Start RX before TX to avoid missing the first block.
The block coder was checked against a public-domain Olivia 16/500 recording;
audio interoperability for either mode with fldigi has **not** yet been verified.

Set the initial TX level from the command line if desired:

```sh
./build/rtty-tx --output-level 25
```

The RX text view ends with a `|` marker showing where the next decoded
character will appear. The marker is display-only and is not copied or saved.
F11 saves the current RX buffer (up to its most recent 8192 characters) to a
new timestamped `~/.modemy/rx-*.txt` file. It does not clear the buffer; repeated
saves create separate files.

On a normal F10 exit, RX and TX separately save their selected audio device,
mode, RTTY baud, audio center, shift, and polarity to `~/.modemy/rx.conf` and
`~/.modemy/tx.conf`. TX also saves its output level. These settings are restored
on the next launch; transmitted and received text is not restored automatically.
RX also saves whether RTTY AFC is enabled.
If multiple instances of the same app run at once, the last one to exit saves
its settings. If a saved device is unavailable or ambiguous, the app reports
the problem instead of silently choosing another; use `--list-devices` and
`--device INDEX` to select a replacement. Invalid settings files are reported
and left unchanged.

Without saved settings, the initial configuration is 45.45 baud, 2210 Hz audio
center, 170 Hz shift, and normal polarity. This produces tones at 2125 Hz and
2295 Hz.

Command-line options override saved baud, audio center, shift, polarity, output
level, or device settings for that run; the resulting settings are saved on
exit. Use `--normal` to override a saved reverse polarity:

```sh
./build/rtty-rx --list-devices
./build/rtty-rx --device 2 --baud 50 --center 2210 --shift 170 --reverse
```

`--device` uses the index printed by `--list-devices`. The application also
provides an interactive device picker. The legacy `--mark` option remains
available and derives the center frequency from the mark tone and shift.

The transmitter has corresponding output-device and modulation options:

```sh
./build/rtty-tx --list-devices
./build/rtty-tx --device 2 --baud 50 --center 2210 --shift 170 --reverse
```

## Initial limitations

- Mono audio input at 48 kHz
- ITA2 text with letters/figures shifts
- RTTY symbol timing does not have continuous timing recovery; AFC is RTTY-only
- No filtering controls or graphical interface yet

Use a radio's audio output or a virtual audio cable as the selected input.
Keep the input level high enough for a clear tone discriminator without
clipping.
