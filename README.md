# Modemy

Modemy is a cross-platform terminal-based receiver and transmitter for RTTY
and other digital radio modes. It runs on Linux and macOS and uses PortAudio
to exchange audio with a radio or virtual audio device.

## Supported modes

Select a mode with `F12`; RX and TX are configured independently. FT8 Monitor,
FT4 Monitor, and WSPR-2 Monitor are receive-only and appear only in the RX mode list.
CW and WSPR-2 TX are transmit-only and appear only in the TX mode list.

| Mode | Rate and characteristics |
| --- | --- |
| RTTY | `F5` selects 45.45, 50, or 75 baud; default 170 Hz shift; ITA2 |
| RTTY WX | 50 baud, 450 Hz shift; ITA2 weather preset |
| CW | TX-only Morse audio, 20 WPM by default |
| MFSK16 | 16 tones, 15.625 baud; FEC |
| MFSK32 | 16 tones, 31.25 baud; FEC |
| BPSK31 | 31.25 baud; PSK31 Varicode |
| BPSK63 | 62.5 baud; PSK31 Varicode |
| PSK125R | 125 baud; MFSK Varicode and interleaved FEC; experimental |
| SCAMPFSK | 33.33 baud; 66.67 Hz shift; Golay FEC; experimental |
| DominoEX11 | 18-tone IFK+, approximately 10.77 baud; no FEC |
| THOR16 | 18-tone IFK+, 15.625 baud; convolutional FEC |
| THOR22 | 18-tone IFK+, approximately 21.53 baud; convolutional FEC |
| Olivia 8/250 | 8 tones, 250 Hz bandwidth, 31.25 baud; FEC |
| Olivia 8/500 | 8 tones, 500 Hz bandwidth, 62.5 baud; FEC |
| Contestia 8/250 | 8 tones, 250 Hz bandwidth, 31.25 baud; experimental FEC |
| Contestia 8/500 | 8 tones, 500 Hz bandwidth, 62.5 baud; experimental FEC |
| MT63-1000L | 64 carriers, 1000 Hz bandwidth, long interleave; experimental FEC |
| FT8 Monitor | 8-GFSK; decodes standard FT8 messages across 200-3000 Hz |
| FT4 Monitor | 4-GFSK; receive-only FT4, 200-3000 Hz |
| WSPR-2 Monitor | 4-FSK; experimental two-minute WSPR reception, 1250-1750 Hz |
| WSPR-2 TX | 4-FSK; experimental, UTC-scheduled WSPR transmission |

See the mode notes below for implementation and interoperability limitations.

FT8 monitoring decodes each 15-second receive slot after it ends. It does not
transmit, tune to individual signals, or control a radio. The bundled MIT
licensed decoder supports common standard and free-text messages; callsigns
that require prior hash lookup may appear as `<...>`. Each decoded FT8 line
shows an approximate signal-to-noise ratio in dB relative to a 2500 Hz noise
bandwidth, alongside its audio frequency. The estimate can differ from WSJT-X,
especially with nearby signals or non-flat noise; `--` means unavailable.
Each sufficiently captured slot has a header, even with no decodes. Its
`last decodes` count is the number of decoded lines in the preceding slot; the
count is omitted if that slot was not observed.
FT8 RX has been used on air. Keep the computer clock synchronized and start
listening before the slot begins; performance can differ from WSJT-X,
particularly for weak signals and unresolved callsigns.

FT4 Monitor decodes each 7.5-second UTC slot after it ends, using the same
bundled decoder. Select it with `F12`; for example, use 14.080 MHz USB for
20 m FT4. Keep the computer clock synchronized and start listening before the
slot begins. It searches the full audio passband rather than the tuning cursor,
and does not transmit. FT4 SNR is not yet estimated and appears as `--`.
FT4 RX has been tested on air. It also has synthetic audio coverage and decoded
a WSJT-X sample recording; comparative testing with WSJT-X remains useful,
and weak-signal performance may differ.

FT8, FT4 and WSPR slot headers include the configured dial frequency when
available, labeled `VFO CFG`, or a polled flrig reading labeled `VFO A` or
`VFO B`. If flrig history cannot confirm a stable frequency for a slot, the
header shows its current reading as `VFO A NOW ...` or `VFO B NOW ...`; `NOW`
distinguishes that live value from a frequency verified across the slot. The
header shows `VFO ... N/A` when no frequency reading is available.
Their bracketed markers appear in magenta on supported color terminals.

WSPR-2 Monitor scans for signals whose lowest tone is between 1250 and
1750 Hz and shows decoded messages after each even-minute UTC slot ends.
For example, set the radio to 14.095600 MHz USB on 20 m; a 1500 Hz audio
signal is then at 14.097100 MHz RF. The displayed `dBm` is the power
advertised by the transmitting station, not the received SNR or signal level.
Keep the computer clock synchronized with NTP and start listening before the
slot begins; a partially captured slot may not decode. The tuning cursor does
not select individual WSPR signals. This experimental decoder has synthetic
audio tests and has decoded signals received from a radio. An initial
comparison with WSJT-X produced matching decoded
results, with frequency-reporting differences of approximately 1-2 Hz. Further
testing is needed across signals and operating conditions. It does not report
SNR, correct frequency drift, subtract strong signals,
or resolve hashed callsigns; type 3 calls appear as `<...>`.
Sensitivity and crowded-band performance may differ substantially from WSJT-X.
The decoder adapts MIT-licensed sdrkit code and uses a WsprSharp test vector;
their notices are in `third_party/`.

## Build

Dependencies:

- C++17 compiler
- CMake and pkg-config
- PortAudio
- ncurses
- libsndfile and libsamplerate
- libcurl with asynchronous DNS, and libxml2

On macOS with Homebrew:

```sh
brew install cmake pkg-config portaudio ncurses libsndfile libsamplerate curl libxml2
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
the receiver. Run `./build.sh` after updating the source; the run scripts do
not rebuild an existing executable automatically.

```sh
./run.sh
```

On first launch the receiver opens PortAudio input device 0 and starts listening.
If device 0 has no input, a device picker appears; choose an input with Up/Down
and Enter, or Esc to cancel startup. You can also list and select a device on
the command line:

```sh
./run-rx.sh --list-devices
./run-rx.sh --device INDEX
```

Replace `INDEX` with an input device number. Press `F4` to choose another
input; selection stops capture, so press `F2` to listen again. Grant microphone
access if macOS asks.

The transmitter runs independently, so RX and TX can be opened in separate
terminal windows or `tmux` panes:

```sh
./run-tx.sh
```

Type a message and press `F2` or `Ctrl+T` to open the audio output and send the
buffer. While it is transmitting, additional typed characters are queued and
sent live. `Ctrl+R` finishes the text already queued, closes the audio
output, and clears the TX buffer. Pressing `F2` during
transmission stops without draining the queue and retains unsent text. Press
`F2` again to send the remaining text rather than replaying the whole buffer.
`F4` selects an output device. `F10` exits. Optional serial RTS PTT can be
configured with `F11`; otherwise TX sends audio only.
In the TX text view, bright green indicates text whose audio has been written
to the output device; dim text has not yet reached it. Audio buffering can
delay playback, and this indicator does not confirm reception by another station.
TX requests at least 100 ms of output latency and submits a larger initial
block to help prevent audio underruns; actual buffering depends on the audio
system and can slightly delay live text. If the output stream
underruns, normal TX continues and displays a warning until the next
transmission; beacon mode stops and is disabled instead. The interruption can
corrupt transmitted text; repeat it if needed.
An interrupted character or buffered audio can cause repetition or omission
around the restart boundary, especially in interleaved modes.
The top-right TX timer shows elapsed seconds while transmitting, then holds the
final count for three seconds after the audio output closes.

### Silent TX audio test

To exercise the TX audio path without keying PTT, run:

```sh
./run-tx.sh --test-audio
```

The test uses the saved TX output device (or the default if none is saved),
generates CW internally, forces the output level to zero, and runs 20 short
open/play/close cycles. It does not open the configured PTT device, connect to
flrig, or start a beacon. Disconnect radio audio or disable transmission as an
additional precaution. The report identifies the device and PortAudio version,
and shows each cycle's underruns or playback errors. Its exit status is nonzero
if any cycle reports an underrun or error. A clean result does not guarantee
that a normal transmission will be underrun-free.

Use `--device INDEX` to select an output and optionally adjust repetitions and
the delay between cycles, for example:

```sh
./run-tx.sh --test-audio --device 24 --test-audio-cycles 10 --test-audio-interval 60
```

Audio test cycles accept 1-1000; the interval is 0-3600 seconds. The test
cannot be combined with WAV playback, recording, or `--list-devices`.

## WAV recording and playback

RX and TX can record audio to a new WAV file with `Ctrl+E`; press it again to
finish the recording. RX records its input; TX records the audio sent to the
output after the TX level control. On TX, start or stop recording while
transmission is stopped. Files are mono, 48 kHz, 16-bit PCM. Existing files
are never overwritten.

Press `Ctrl+L` in RX to enter a WAV path and decode it instead of live input.
At EOF, press `F2` to return to the selected live input. Choose the receive
mode before opening the file. WAV playback is not yet supported for the FT8,
FT4 or WSPR-2 slot monitors because recording UTC timing is not available.

Press `Ctrl+L` in TX to load a WAV while stopped, then `F2` or `Ctrl+T` to
transmit it. `F2` stops playback; load the file again to replay it. WAV TX
uses the configured PTT, output level, and time-on-transmit limit. Check the
radio frequency, audio level, and transmission permissions before starting.

WAV playback accepts common PCM and floating-point WAV files, converts sample
rates to 48 kHz, and averages multiple channels to mono. Playback is paced in
real time. Recording and playback can also be requested on the command line:

```sh
./run-rx.sh --play-wav received.wav
./run-rx.sh --record-wav received.wav
./run-tx.sh --play-wav audio.wav
./run-tx.sh --play-wav audio.wav --send-immediately
./run-tx.sh --record-wav transmitted.wav
```

TX `--play-wav` waits for `F2` by default; `--send-immediately` explicitly
starts transmission on launch. Command-line recording starts at launch and
continues until stopped with `Ctrl+E` or the application exits.

## PSK Reporter

RX can optionally upload live FT8, FT4 and WSPR-2 reception spots to
[PSK Reporter](https://pskreporter.info/). Reporting is **off by default**.
Set your receiver callsign, Maidenhead grid, and the radio's USB dial
frequency in Hz (or configure flrig as described below), then explicitly
enable it. For example, replacing the callsign and grid with your own:

```sh
./run-rx.sh --call-sign K1ABC --grid FN42 --dial-hz 14074000 --pskreporter
```

These settings and the enabled state are saved on normal exit. Use
`./run-rx.sh --no-pskreporter` to disable reporting. `PSKR ON` appears in the
RX title when enabled. The receiver reports only FT8, FT4 and WSPR-2 decodes, not
other modes. FT8 and FT4 reporting has been checked with a real radio. FT8
spots include the displayed approximate SNR when available; FT4 and WSPR-2
spots omit SNR. FT8 and FT4 free-text,
nonstandard message types, and unresolved callsigns are not reported.
The callsign, locator and dial frequency can instead be inherited from the
shared configuration described below; command-line values become RX overrides.

Without flrig, the `VFO CFG` row shows the manually configured dial frequency
in every RX mode, or `N/A` when none is set. Restart RX with an updated
`--dial-hz` whenever you change frequency, or spots will be wrong. For WSPR-2
on 20 m, for example, use `--dial-hz 14095600`. With flrig configured, RX
shows the selected VFO and radio mode instead; see
[flrig VFO input](#flrig-vfo-input).

Spots are sent to `report.pskreporter.info` over UDP port 4739 in batches
approximately five minutes apart, or sooner if a packet fills. Duplicate
callsigns are suppressed for at least five minutes. On exit, pending spots are
sent if the rate limit permits; otherwise RX warns that they were discarded.
Leave RX running long enough for batches to send. Network errors
are shown in the RX status line; UDP does not confirm delivery. Reporting
shares your callsign, locator, decoded stations, frequencies, times, and
available FT8 SNR estimates
publicly. Accurate system time is required.

While RX is listening to live audio in FT8, FT4 or WSPR-2, it also announces
your station as a monitor, even with nothing to report: first about 30 seconds
after startup (or when you first start monitoring, if later), then every five
minutes while there are no spots to send. Each upload identifies
the software as `Modemy (version-commit)`. With flrig configured, the rig is
sent as `FLRig` plus the transceiver name. To include an antenna description,
use `--antenna EFHW` or set `reporter_antenna="EFHW"` in `rx.conf` (at most 64
bytes). The antenna and rig descriptions are also public.

## Receiver controls

On color-capable terminals, received text is rendered in CRT green, with
the configured station callsign highlighted in cyan and distinct colors for
receiver state, signal detection, controls, and status. Callsign matching is
case-insensitive and ignores surrounding punctuation; the highlight is omitted
when no callsign is configured.
Bracketed FT8, FT4 and WSPR-2 timestamps and frequencies are magenta, and RSID
reports are yellow.
The interface remains readable in monochrome terminals.
Tuning values are highlighted in green; TX output level changes to amber near
full scale and red at 100%.
The 10-segment RMS meter spans -40 to 0 dBFS; upper segments turn amber near
full scale. A red `CLIP` indicator appears when an input sample reaches 99.9%
of full scale and clears three seconds after the last such sample. This flags
near-full-scale peaks, not necessarily confirmed distortion.

- `F1`: Toggle AFC for RTTY, RTTY WX, BPSK31, BPSK63, and PSK125R
- `F2`: Start or stop audio capture
- `F3`: Clear decoded text
- `F4`: Select an audio input device (stops capture; use `F2` to restart)
- `Ctrl+L`: Open a WAV file for RX (except FT8/FT4/WSPR-2)
- `Ctrl+E`: Start or stop WAV recording
- `F5`: Cycle baud rates in regular RTTY (45.45, 50, 75)
- `F6`: Toggle reverse polarity in RTTY or RTTY WX
- `F7` / `F8`: Decrease/increase audio center by 10 Hz
- Left / Right arrows: Decrease/increase audio center by 10 Hz
- Shift + Left / Right: Decrease/increase audio center by 1 Hz
- Ctrl + Left / Right: Decrease/increase audio center by 100 Hz
- `F9`: Copy decoded text to the system clipboard (requires `pbcopy`, `wl-copy`, `xclip`, or `xsel`)
- `F10`: Quit and save settings
- `F11`: Save the current RX buffer to a timestamped text file
- `F12`: Select a mode
- Page Up / Page Down: Scroll RX text by a page while reception continues
- Up / Down arrows: Scroll RX text by one line
- Home / End: Jump to the oldest retained text / resume live scrolling
- `s`: Toggle RX squelch
- `m`: Cycle squelch measurement mode
- `[` / `]`: Lower/raise the squelch threshold by 1 dB
- `w`: Toggle waterfall frequency, time, and level annotations
- `p`: Toggle waterfall peak markers
- `g`: Switch between classic and shaded waterfall styles
- `+` / `-`: Narrow/widen the waterfall display range by 5 dB; the selected
  dynamic range is saved when RX exits normally

### RX squelch

Squelch is initially off. It suppresses decoded text; it does not play or mute
a speaker. The `SQL` row shows `OFF`, `WAIT` (capture stopped or awaiting
measurement), `MUTED`, `OPEN`, or `NO REF` (no usable reference band), the
measurement mode, threshold `T`, and current level `L`. On color terminals,
`MUTED` is red and `OPEN` is green.

Press `m` to choose:

- `WIDE`: overall input RMS, as in previous versions.
- `BAND`: RMS around the modem's tuned frequency and tone range, with a margin
  for modulation. This reduces the influence of signals outside the range.
- `REL`: tuned-band power relative to nearby bands of equal total bandwidth,
  expressed in dB. This estimate can be more useful when radio AGC keeps the
  overall audio level constant. It is not a calibrated decoder SNR.

Each mode remembers its own threshold. `WIDE` and `BAND` use -80 to 0 dBFS
(default -40); `REL` uses 0 to 40 dB (default 6). Set the threshold above
the observed idle level and below the desired signal level. The top input
meter always shows overall input RMS, regardless of squelch mode.

The gate opens immediately at the threshold and closes after 300 ms below
3 dB beneath it. The decoder, level meter, and waterfall keep running while
muted. The band measurements use an approximately 171 ms analysis window at
48 kHz, so the start of a transmission may be missed. Nearby signals,
uneven receiver filtering, noise within the tuned band, or changing AGC can
still cause false openings or suppress weak signals. A signal already present
when squelch opens can yield
partial or stray characters. Some FEC modes output text in delayed blocks, so
closing the gate can also suppress a valid delayed block. Adjust or disable
squelch if it interferes with reception.

## Transmitter controls

- `F2`: Start or stop transmission (retain unsent text for the next start)
  or arm/stop repeated transmissions in WSPR-2 TX
- `Ctrl+T`: Start transmission
- `Ctrl+G`: Start or stop a steady tune tone
- `Ctrl+R`: Finish queued text, then stop transmission and clear the buffer
- `Ctrl+K`: Enter or edit the remote contact's callsign
- `Ctrl+P`: Add the closing QSO template; finish TX after sending if active
- `Ctrl+B`: Add the QSO sign-off template; finish TX after sending if active
- `Ctrl+A`: Add the CQ template; finish TX after sending if active
- `Ctrl+X`: Enable or disable periodic beacon transmission
- `Ctrl+D`: Review and append a QSO to the ADIF log
- `Ctrl+L`: Load a WAV file for transmission (while stopped)
- `Ctrl+E`: Start or stop WAV recording (while stopped)
- `F3`: Clear the composed buffer (while stopped)
- `F4`: Select an audio output device (while stopped)
- `F5`: Cycle regular RTTY baud rates (45.45, 50, 75) (while stopped)
  or CW speeds (10, 15, 20, 25, 30, 40 WPM)
- `F6`: Toggle RTTY or RTTY WX reverse polarity (while stopped)
- `F7` / `F8` or Left / Right arrows: Decrease/increase audio center by 10 Hz
  (while stopped)
- Shift + Left / Right: Decrease/increase audio center by 1 Hz (while stopped)
- Ctrl + Left / Right: Decrease/increase audio center by 100 Hz (while stopped)
- During tune mode, the tuning keys change the tone frequency live. The tone
  fades down on stop; the TX output level and optional PTT apply.
- `F1` / `F9` or Down / Up arrows: Decrease/increase TX output level by
  5 percentage points (live, 0-100%)
- `F10`: Quit and save settings
- `F11`: Configure an optional serial device for RTS PTT (while stopped)
- `F12`: Select a mode (while stopped)
- `Ctrl+N`: Toggle TX RSID for future transmissions (saved in `tx.conf`)

The TX `Contact` field is separate from your own configured callsign. Press
`Ctrl+K`, type the remote callsign, and press Enter to save it; Backspace edits
it, `Ctrl+U` clears the entry, and Esc cancels. Enter an empty value to clear
the contact. Letters are converted to uppercase; digits and `/` are also
accepted, up to 32 characters. The callsign is held only until changed or TX
exits: it is not saved to configuration or transmitted automatically. Entry is available while
transmitting, and F2 can still stop TX.

### QSO templates

`Ctrl+P` adds a closing message to the TX buffer. During text transmission it
queues the message and finishes TX after the queue drains, like `Ctrl+R`. While
stopped it only adds text to the buffer; use `F2` to transmit and `Ctrl+R` to
finish. It does not start TX automatically.

The default template is `btu $otherCallsign de $myCallsign k`. Modemy does
not create a template file automatically. To customize it, create
`~/.modemy/qso-templates.conf` with a text editor and enter the message
itself, for example:

```text
btu $otherCallsign
  de $myCallsign $myCallsign kn
```

For example, with your callsign set to `K1ABC` and the contact set to
`M0ABC`, this produces `btu M0ABC de K1ABC kn`. With no contact callsign,
it produces `btu de K1ABC kn`. `k` invites a reply; `kn` asks the addressed
station to reply.

`$myCallsign` uses your configured `call_sign` from TX or shared settings;
it must be set. `$otherCallsign` uses the session contact set with `Ctrl+K`
and may be empty. An empty contact omits one adjacent space where needed.
The file is read each time `Ctrl+P` is pressed; if absent, the built-in
default is used. It may contain multiple lines; one final line ending is
ignored. It accepts printable ASCII and the two variables above. Unknown
variables, unreadable files, and characters unsupported by the selected
modem are reported without starting or finishing TX. A space is added before
the template when needed to separate it from existing text.

`Ctrl+B` adds a separate sign-off template for the end of a QSO, with the
same queue and finish behavior as `Ctrl+P`. Its default is
`73 $otherCallsign de $myCallsign sk`; `sk` indicates the contact is finished.
To customize it, create `~/.modemy/qso-signoff.conf` containing the message,
for example:

```text
thanks $otherCallsign for the QSO
73 de $myCallsign sk
```

The sign-off file is read each time `Ctrl+B` is pressed, with the same variables,
validation and multiline rules as the `Ctrl+P` template. The two files are
independent. Sign-off does not automatically log the contact; use `Ctrl+D`.

`Ctrl+A` adds a CQ template, with the same queue and finish behavior as
`Ctrl+P`. Its default is:

```text
cq cq cq
cq cq cq

de $myCallsign $myCallsign pse k
```

To customize it, create `~/.modemy/qso-cq.conf` with the message. It is read
each time `Ctrl+A` is pressed, using the same variables, validation and
multiline rules as the other templates. The three files are independent.

### Beacon transmission

TX can periodically transmit a beacon using the selected modem, audio settings,
RSID and optional PTT. Configure the interval in seconds when starting TX,
for example:

```sh
./run-tx.sh --beacon-seconds 300
```

The default is 300 seconds; values from 1 to 86400 are accepted. This option
sets the interval for that run only; it does not enable the beacon. With TX
stopped, no WAV loaded and an empty TX buffer, press `Ctrl+X` to enable it.
The first beacon is sent immediately; subsequent beacons wait the configured
interval **after** the previous transmission and PTT release finish.

The default message is `beacon de $myCallsign $myCallsign`. To customize it,
create `~/.modemy/qso-beacon.conf` containing the message. It is read before
each transmission, with the same variables and validation as the QSO templates.
Your callsign must be configured.

`BEACON` appears in the TX state while enabled. Press `Ctrl+X` or `F2` to
disable it and stop any current beacon. During the wait, `BEACON WAIT` shows
the remaining seconds until the next transmission. Other controls are blocked
until the beacon is disabled. A TX, PTT, template or audio error, audio underrun, or
time-on-transmit limit disables it rather than retrying. It is always off on
startup; check the buffer after stopping an interrupted beacon.

**The beacon does not check whether the frequency is occupied and is not an
automatic safety system.** Monitor the frequency, confirm your radio and PTT
settings, SWR, duty cycle and applicable operating rules before enabling it.
The SWR display does not automatically stop TX.

### WSPR-2 transmission

WSPR-2 TX is experimental. It sends a standard callsign, four-character grid
and advertised RF power; compound callsigns and free text are not supported.
Configure a synchronized UTC clock with NTP, and select the WSPR dial
frequency in USB/data mode on the radio. For example, 20 m WSPR normally uses
14.095600 MHz USB and an audio center within 1400-1600 Hz.

Start TX with your own station details and actual RF power in dBm, for example:

```sh
./run-tx.sh --center 1500 --wspr-call K1ABC --wspr-grid FN42 --wspr-dbm 30
```

`--wspr-dbm` is required each run; allowed values are 0-60 ending in 0, 3 or
7. It advertises power but does **not** set or measure the radio's power.
`--wspr-call` and `--wspr-grid` can be omitted when the callsign and locator
are configured in shared settings; a configured six-character locator uses its
first four characters. Command-line grids must have exactly four characters.
These WSPR options are not saved.

Select `WSPR-2 TX` with `F12`, clear the text buffer with `F3` and unload any
WAV with `Ctrl+L`, then
press `F2` to arm. It starts at the next even-minute UTC slot with sufficient
lead time, transmits for about 111 seconds, releases configured RTS PTT and
leaves the following entire two-minute slot for reception. It then repeats
every four minutes until `F2`, `Ctrl+X` or `F10` stops it. `WSPR RX` shows
the countdown; the separate RX application must be running to decode received
signals. Other controls are locked while armed. WSPR does not send RSID or use
the text beacon, and arming is never saved across restarts.

Audio, PTT, underrun, missed-start, clock-jump, slot-overrun or TX time-limit
errors stop repeating. If RTS PTT is not configured, Modemy cannot control
external PTT; verify that your radio or VOX actually returns to receive.
Timing uses PortAudio's reported output latency, which may be inaccurate:
check the transmitted timing with an independent receiver. The implementation
has reference-vector, synthetic-audio and simulated PTT tests, but has **not**
been verified on air or against real radio hardware. Start into a dummy load.
Check the radio's power, duty-cycle capability, SWR and applicable rules;
this mode does not detect occupied frequencies or automatically stop for SWR.
To exercise two real-time slots with fake audio and no radio, run
`./build/rx_startup_test --tx-wspr-cycle ./build/tx_tuning_fixture` after
building; this optional test takes approximately four to six minutes.

### CW transmission

Select `CW` with `F12`. CW sends Morse as a keyed audio tone at the configured
audio center; it does not key the radio's CW key input. Use an appropriate
SSB/data setup and verify the actual RF frequency and audio levels. The
optional RTS PTT stays keyed for the transmission, including gaps.

The default speed is 20 WPM. Set a session's initial speed from 5 to 60 WPM
with `./run-tx.sh --cw-wpm 20`, or use `F5` while stopped to cycle presets.
The speed is not saved. Letters, digits and common Morse punctuation are
supported; unsupported characters produce an error. Spaces and line breaks
separate words. CW does not transmit RSID, and CW reception is not implemented.
The QSO and beacon templates work in CW. Audio timing is tested synthetically;
on-air interoperability has not yet been verified.

### QSO logging

Press `Ctrl+D` in TX to review a contact and press Enter to append it to
`~/.modemy/log.adi`; Esc cancels. If the contact callsign is empty, the app
first prompts for it. Otherwise, use `Ctrl+K` to change it before logging.
Logging is manual and does not transmit or stop TX. The date and time are UTC
at the moment the review is opened, not a measured QSO start time.

The frequency assumes **USB**, including for RTTY: the manual dial or selected
flrig VFO frequency plus the TX audio center, rounded to the nearest hertz.
Confirm this matches your radio. Without flrig, if no dial frequency is configured,
the frequency is omitted. For example, set the shared manual value in
`~/.modemy/common.conf` and restart TX:

```text
reporter_dial_hz=14074000
```

TX-specific settings can override the shared value. A value set only in RX
settings is not automatically shared with TX. ADIF records include the
contact, UTC date/time, ADIF mode and available submode, and your station
callsign if configured. The original Modemy mode and, when available, the
dial and audio frequencies are retained in application-specific
fields. SCAMPFSK uses the ADIF `FSK` mode; variants without a matching ADIF
submode use their parent mode. Save errors are displayed; if a write or sync
fails, inspect the log before retrying to avoid duplicate or partial records.

TX has a four-minute time-on-transmit limit by default. Set `--tot-minutes N`
to choose another limit; `--tot-minutes 0` disables it. The limit applies to
text transmission and tune mode and starts when audio begins or PTT keys. When
it expires, transmission stops and unsent text remains in the TX buffer. The
limit also applies to WAV transmission.

TX RSID is off by default. When enabled, a standard mode identifier is sent
before the modem's normal preamble for each supported mode. RX listens for
assigned RSIDs near the current audio center and adds a
`[RSID found: MODE @ frequency Hz]` line to the RX text. It reports the
detection without changing the selected modem or tuning frequency.

In device-selection menus, use Up/Down (or `j`/`k`) and Enter; Esc cancels.
The mode menu uses Up/Down and Enter; Esc cancels.

Press Enter to add a line break; it is transmitted as carriage return plus
line feed. RTTY supports ASCII characters representable in ITA2 and sends
lowercase letters as uppercase. SCAMPFSK also sends lowercase letters as
uppercase. MFSK16, MFSK32, BPSK31, BPSK63, PSK125R, DominoEX11,
THOR16/22, Olivia, and MT63-1000L
preserve printable ASCII case. Unsupported characters are reported rather than
silently substituted.
Contestia 8/250 converts lowercase letters to uppercase and supports spaces,
line breaks, and printable characters from `!` through `Z`; other characters
are rejected.

While stopped, Backspace edits the unsent TX buffer in every mode. During
transmission, MFSK16/32, BPSK31/63, PSK125R, SCAMPFSK, DominoEX11, and THOR16/22 queue a backspace after any
already queued text; RTTY/ITA2, Olivia, Contestia, and MT63 do not support it.
When stopped, editing already transmitted text queues a backspace for the next
start in the supported modes; RTTY, Olivia, Contestia, and MT63 cannot erase transmitted text.
Backspace cannot cross a transmitted line break.
The receiver applies supported backspaces to the current displayed line.

The TX output level defaults to 35% and is applied after modulation. 100% is
full-scale audio and may clip depending on the output device. Each mode
implements the shared receive/transmit interfaces, independently of
PortAudio. Mode metadata and construction are centralized in the modem
catalog; modem implementations and mode-specific coding live under
`include/rtty/modems/` and `src/modems/`.

Set the initial TX level from the command line if desired:

```sh
./build/modemy-tx --output-level 25
./build/modemy-tx --tot-minutes 6
```

### PTT modes

PTT is disabled by default. In TX, press `F11` and choose `O` for off, `T` for
serial RTS, or `F` for flrig XML-RPC. The `C` option is reserved for future CAT
PTT support and is not available yet. The selected mode is saved in
`~/.modemy/tx.conf` on normal exit.

### Serial RTS PTT

Choose `T` in the PTT mode selector and enter an absolute serial device path,
such as `/dev/cu.usbserial-...` on macOS or `/dev/serial/by-id/...` on Linux.
`Ctrl+U` clears the field; an empty path disables PTT.
For a radio with separate enhanced and standard USB serial ports, select the
standard port and configure the radio to use USB RTS for PTT. Consult the
radio's documentation for its specific settings; direct CAT control is not implemented.

TX asserts RTS, waits 200 ms, sends audio, then releases RTS after the audio
stream drains. PTT setup errors prevent audio transmission. If releasing RTS
fails, an error is displayed and further transmission is blocked until the app
is restarted; check that the radio has returned to receive first. The indicator
shows `PTT KEYED` in bold red while asserted and `PTT ERROR` in red on a
release fault; it reflects the software command, not confirmation from the radio.

The app does not intentionally change baud rate, DTR, or flow-control settings,
and rejects a port configured for hardware RTS/CTS flow control. Sharing is
driver-dependent: another program changing the serial settings or RTS can
interfere, and opening or closing a serial port can change control lines on
some drivers. Crashes, disconnection, or a stuck audio driver can also prevent
normal PTT release. RTS PTT has worked in a user radio test, but behavior may
vary by radio and driver. Test first with a dummy load and verify that the radio
returns to receive.

### flrig XML-RPC PTT

Configure `flrig_endpoint` as described in [flrig VFO input](#flrig-vfo-input),
then choose `F` in the PTT mode selector. TX sends `rig.set_ptt` requests to
flrig for key and release, so flrig remains the only program opening the rig's
CAT connection. A failed key request prevents transmission; a failed release
is reported as a PTT fault and blocks further transmission until restart.

## Mode details

### RTTY and RTTY WX

RTTY WX is an HF weather-RTTY preset using 50 baud, 450 Hz tone shift, 5-bit
ITA2 and 1.5 stop bits. Select it with F12; F6 reverses tone polarity when
needed. F5 does not change the preset's baud rate. The regular RTTY mode keeps
its existing adjustable baud rate and configured shift. RX detects the first
stop bit but does not validate the full 1.5-stop-bit duration.

While TX is active with no text queued, RTTY and RTTY WX transmit repeating
ITA2 letters-shift idle frames, which toggle the tones without printing text.
Text entered during an idle frame starts after that frame completes.

### Receiver tuning aid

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

For BPSK31, BPSK63, and experimental PSK125R, F1 uses the same AFC controls and correction limits.
The detector row shows `WAIT`, `TRACK`, or `LIMIT`, a residual frequency
estimate while tracking, and the correction. AFC uses PSK phase reversals
and requires evidence of a preamble or an acquired signal; it holds its
correction when that evidence is unavailable. The displayed center, waterfall,
and tuned squelch follow the correction. Interference and weak signals can
affect acquisition and tracking; tune close to the desired signal first.
The PSK estimate is shown only while AFC is tracking.

The RX waterfall shows a 0-3000 Hz overview and a 500 Hz detail view around
the current audio center. On 256-color terminals, filled cells progress from
dark blue through cyan and green to yellow, red, and white as the level
increases. Basic-color terminals use colored intensity characters;
monochrome terminals use the same characters without color. The fixed display
scale initially runs from -90 to -15 dBFS; `+` narrows the range for more
contrast and `-` widens it to show quieter signals, with the upper end fixed
at -15 dBFS. Press `w` to toggle frequency, time, and level annotations in the
waterfall headers. A separate top strip marks clear local peaks in the newest
frame using the same glyph and color scale as the waterfall; press `p` to
toggle it. `|` marks the center and `[` / `]` mark the modem's displayed range
on the bottom row. Newest history rows
are at the top; the annotated view shows frequency references and approximate
history age. Use Ctrl+arrows for coarse tuning, arrows for 10 Hz steps,
Shift+arrows for 1 Hz steps, then optionally F1 for RTTY or PSK AFC.
Modified arrow keys require a terminal that forwards them distinctly; F7/F8
remain available for 10 Hz tuning. The overview covers the voice band,
not the entire audio device range; the detail view follows the selected center
even outside that band. The waterfall is hidden on terminals smaller than
40 columns by 23 rows and while capture is stopped shows no history.

Press `g` to switch from the classic waterfall to shaded blocks and back. The
overview header identifies the current style. Shading uses Unicode blocks when
wide-character curses, a UTF-8 locale, and single-column glyphs are available;
otherwise it uses ASCII density characters. Both views and the peak strip use
the selected style. The style resets to classic on startup.

### MFSK

MFSK16 uses 16 tones at 15.625 baud with 15.625 Hz tone spacing, Gray mapping,
the MFSK varicode, a rate-1/2 constraint-length-7 convolutional code,
10-stage diagonal interleaving, and soft-decision Viterbi decoding. Its baud
rate and spacing are fixed by the mode. MFSK32 uses the same protocol and
coding at 31.25 baud with 31.25 Hz tone spacing. Tune the displayed center
frequency to the middle of the 16-tone range. MFSK16 uses fldigi's
convolutional-code polynomials and text framing, with an 18-symbol
lowest-tone preamble for acquisition. Reception acquires symbol timing from
this preamble. Both MFSK modes share the parameterized implementation; F5 baud
and F6 polarity controls apply only to RTTY. MFSK has been tested with fldigi
in both directions and appears to work.

### BPSK

BPSK31 and BPSK63 use differential binary phase-shift keying at 31.25 and
62.5 baud respectively, raised-cosine phase transitions, and PSK31 Varicode
with two zero delimiter bits per character. Their receiver acquires timing
from the alternating-phase preamble and detects the shaped transitions.
Neither mode has forward-error correction. BPSK has been tested with fldigi in
both directions and appears to work; synthetic tuning/clock-offset tests also
provide coverage.

PSK125R uses 125 symbols/s, MFSK Varicode, rate-1/2 convolutional coding,
and 40-pair interleaving. Its startup and FEC introduce several seconds of
latency, and stopping normally adds a roughly two-second flush. Leave TX
running while typing so idle symbols can carry delayed data. Clean loopback,
bidirectional fldigi operation, and a vector generated with fldigi's coding
components have been tested. Further noisy-channel and radio tests are needed.
PSK125R acquisition and AFC are experimental; interference and tuning offsets
may produce spurious characters. PSK125RC5 and other RC variants are
not implemented.

To regenerate a coded-symbol reference using a local fldigi source checkout
and a C++ compiler, run:

```sh
python3 tests/analysis/python/psk125r_fldigi_vector.py /path/to/fldigi 'PSK125R fldigi 123'
```

This compiles fldigi's locally supplied FEC components temporarily; it does not
run the fldigi application or validate its audio path.

### SCAMPFSK

SCAMPFSK uses two tones 66.67 Hz apart at 33.33 symbols per second. It sends
up to two common characters per Golay-protected frame, or one other ASCII
character per frame. Lowercase is sent as uppercase. RX recognizes either
tone order and displays `#` for an uncorrectable frame. Tune close to the
signal center; AFC is not implemented. Idle frames keep TX active while typing,
and normal finish sends the end-of-transmission frame. RX requires a
synchronization sequence, so tuning in mid-transmission may require waiting for
the next transmission or a sender's resynchronization.

The implementation is experimental. It has had preliminary testing and has
synthetic audio and protocol-vector coverage; more interoperability and radio
testing is needed. Other SCAMP speeds, OOK, and configurable repeat/resync are
not implemented. TX RSID is unavailable for this mode, so it is skipped with a
visible notice; the saved RSID setting remains unchanged for supported modes.

The SCAMP Golay matrix is adapted from Daniel Marks' zlib-licensed
[RFBitBanger](https://github.com/profdc9/RFBitBanger). To regenerate reference
frames with a local checkout and a C compiler:

```sh
python3 tests/analysis/python/scamp_reference_vectors.py /path/to/RFBitBanger 0x3c 0x8a5
```

### DominoEX

DominoEX11 uses fldigi-compatible 18-tone IFK+ frequency-step modulation at
11025/1024 symbols per second, with matching tone spacing and DominoEX
Varicode. The receiver automatically acquires normal or reversed tone order
from the startup sequence, tolerates up to two clipped initial header symbols,
and tracks symbol timing from tone transitions.
DominoEX FEC is not implemented; leave fldigi's optional FEC setting off.
Both directions have worked with fldigi after an acquisition fix; further
reliability testing is useful.

### THOR16 and THOR22

THOR16 and THOR22 use 18-tone IFK+ at 15.625 and approximately 21.53 baud,
respectively, with the MFSK varicode, rate 1/2 constraint-length-7 convolutional
FEC, and 4x10 diagonal interleaver. TX sends
the 16-symbol rising-tone acquisition preamble and primary text channel; RX
locks to that preamble and decodes primary ASCII text. The secondary text and
image channels are not implemented. THOR16 has been tested with fldigi in both
directions and appears to work. THOR22 has worked with fldigi and has
fldigi-derived reference-vector coverage; further interoperability and radio
testing is useful.

### Olivia

Olivia 8/250 and 8/500 are eight-tone RX/TX implementations. 8/250 uses
31.25 baud and three ASCII characters per
2.048-second FEC block; 8/500 uses 62.5 baud and a 1.024-second block.
Partial blocks are padded, so text may appear in bursts after a few seconds.
The receiver searches for block synchronization near the selected center
frequency; it has no AFC or clock-drift tracking and is not yet optimized for
weak or noisy signals. Start RX before TX to avoid missing the first block.
The block coder was checked against a public-domain Olivia 16/500 recording.
Olivia has been tested with fldigi in both directions and used on air;
further weak-signal and varied radio-condition testing is useful.

### Contestia

Contestia 8/250 and 8/500 are experimental eight-tone RX/TX modes. 8/250
uses 31.25 baud and three characters per 2.048-second FEC block; 8/500 uses
62.5 baud and a 1.024-second block. Partial blocks are padded.
The receiver shares Olivia's clean-signal acquisition limitations and has no
AFC or clock-drift tracking. Its block coding was checked against a reference
encoder, and RX decoded audio from a reference transmitter. TX RSID assignments
are available for both modes. A reference receiver recovered a TX test message
but also emitted stray characters. Contestia has been tested with fldigi in
both directions and appears to work; further weak-signal and radio testing is
needed.

### MT63-1000L

MT63-1000L is an experimental 64-carrier RX/TX mode with long interleaving
and 7-bit ASCII. It supports printable characters and line breaks. Clean
generated audio has been cross-tested in both directions with an independent
fldigi-derived modem; full fldigi application, noisy-signal, and radio tests
are still needed.

Tune the audio center accurately using the 1 Hz controls. This receiver does
not have AFC, and even a few hertz of error can corrupt text. The long
interleave delays reception by several seconds. TX sends an eight-second
preamble and continues transmitting for approximately eleven seconds after
the last character to drain the interleave and receiver buffering. Stopping
with `F2` interrupts that tail; use `Ctrl+R` to finish it. MT63 has a high
peak-to-average ratio, so its conservatively bounded audio may sound quieter
than other modes. Adjust output carefully and avoid radio overdrive.

## Settings and saved text

The live RX text view ends with a `|` marker showing where the next decoded
character will appear. Page Up/Down scrolls the display while reception
continues; Home jumps to the oldest retained text and End follows new text
again. The buffer retains up to 256 KiB of recent decoded text. F11 saves the
entire retained buffer to a new timestamped `~/.modemy/rx-*.txt` file. It does
not clear the buffer; repeated saves create separate files.

On a normal F10 exit, RX and TX separately save their selected audio device,
mode, RTTY baud, audio center, shift, and polarity to `~/.modemy/rx.conf` and
`~/.modemy/tx.conf`. TX also saves its output level and PTT device; RX saves
whether AFC and squelch are enabled, the squelch mode and its thresholds. These
settings are restored on the next launch;
transmitted and received text is not restored automatically. Ctrl+C does not
perform this save.
If multiple instances of the same app run at once, the last one to exit saves
its settings. If a saved device is unavailable or ambiguous, the app reports
the problem instead of silently choosing another; use `--list-devices` and
`--device INDEX` to select a replacement. Invalid settings files are reported
and left unchanged.

Settings files use named properties. For example, a TX configuration might be:

```text
modemy 13
device_index=3
device_label="USB Audio (ALSA)"
modem="RTTY"
baud_rate=45.45
center_frequency=2210
shift=170
reverse_polarity=0
output_level_percent=35
afc_enabled=0
ptt_port="/dev/ttyUSB5"
ptt_mode="tty"
squelch_enabled=0
squelch_threshold_dbfs=-40
squelch_mode=wideband
squelch_band_threshold_dbfs=-40
squelch_relative_threshold_db=6
waterfall_range_db=75
tx_rsid_enabled=0
call_sign=""
reporter_locator=""
reporter_dial_hz=0
flrig_endpoint=""
flrig_vfo="A"
psk_reporter_enabled=0
```

`reverse_polarity`, `afc_enabled`, and `squelch_enabled` use `0` for off and
`1` for on; `ptt_mode` is `off`, `tty`, `flrig`, or the reserved `cat` value.
`ptt_port` stores the serial device for `tty` mode. String values containing
spaces should be quoted.
`squelch_mode` is `wideband`, `band`, or `relative`.
Properties may be reordered, and `#` starts a comment. All properties are
required except the shared properties listed below and the optional
`reporter_antenna`; invalid, missing required,
duplicate, or unknown properties are reported instead of being silently
ignored. Edit the file while the application is closed: a normal exit replaces
it with the current settings, so custom comments and property ordering are not
preserved.

### Shared RX/TX settings

Optionally copy [common.conf.example](common.conf.example) to
`~/.modemy/common.conf`, then uncomment and edit the desired properties:

```text
modemy-common 1
call_sign="K1ABC"
reporter_locator="FN42"
reporter_dial_hz=14074000
# flrig_endpoint="127.0.0.1:12345"
# flrig_vfo="A"
modem="RTTY"
baud_rate=45.45
center_frequency=2210
shift=170
reverse_polarity=0
```

Only these ten properties are shared. Input/output devices, PTT, squelch,
TX level, RSID and PSK Reporter enablement remain RX/TX-specific. Reporting is
still disabled by default.

Precedence is command line, then `rx.conf` or `tx.conf`, then `common.conf`,
then built-in defaults. An explicitly empty value or zero is still an override.
Existing settings files may contain shared properties, including empty
values: remove the relevant lines from each app's file while it is closed to
inherit them from `common.conf`. Do not remove the other required properties.
Inherited values are not copied into the app-specific files on exit, so later
common changes take effect on restart. A command-line or interactive change
is saved as an app-specific override. Modemy never rewrites `common.conf`.
If the shared modem is receive-only, TX falls back to RTTY and displays a
notice.

### flrig VFO input

Set `flrig_endpoint="server:port"` in `common.conf` for both apps, or in an
individual app's settings to override it. Use the XML-RPC server address and
port shown in flrig, for example `127.0.0.1:12345`; bracket IPv6 addresses,
such as `[::1]:12345`. Start flrig, enable its XML-RPC server, and connect
its transceiver. An empty or omitted endpoint uses the manual
`reporter_dial_hz` as before.

Set `flrig_vfo="B"` to read VFO B instead of the default `flrig_vfo="A"`.
This selects which VFO Modemy reads; it does not switch the radio's active VFO.
Shared settings apply to both apps unless overridden in `rx.conf` or `tx.conf`.
Ensure the selected VFO is the one actually used for reception and transmission,
especially when operating split. Verify its displayed frequency against the
radio: some flrig radio drivers may report a cached VFO B value.

With an endpoint set, Modemy polls the selected VFO frequency and radio mode
(for example USB, LSB, or AM) in the background. The selected flrig frequency
takes precedence over the manual value, including RX `--dial-hz`; the manual
setting is not overwritten. Both RX and TX display the VFO and radio mode;
an unavailable mode is shown as `Rig: N/A` without discarding a valid frequency.
TX also shows the configured VFO when using manual input. On narrow TX terminals
the VFO appears beside the output device. A disconnected, offline, invalid, or expired
reading retains the last successful frequency in red with a `STALE` label
and an error; if no successful reading exists, it shows `FLRIG N/A`. It never
falls back to the manual value. Stale frequencies are display-only and are
not used for slot attribution, PSK Reporter, or QSO logging. TX refuses QSO
logging while the reading is unavailable, and asks for a new review if it
changes before confirmation. flrig's reported VFO still
needs to match the actual radio and USB operation.
The displayed radio mode is informational: logging and PSK Reporter still
calculate RF frequency assuming USB, even if flrig reports another mode.

FT8/FT4/WSPR decoding happens after a slot ends. Modemy uses fresh, stable VFO
readings from the interior of the slot, allowing short RX/TX switching at the
edges without invalidating the slot. Modemy skips a spot and omits the slot
frequency if readings in the slot interior are missing or change. A brief
change between polls cannot be detected. Slot output may wait briefly for
decoding to finish, but does not require a poll after the slot.
XML-RPC is unencrypted and unauthenticated: use localhost or a trusted
network. RX and TX A/B frequency and mode readouts were checked against a
running flrig using test audio. In a real-radio setup, RX, TX and PTT worked,
and the displayed VFO frequency and mode matched the radio. This does not
verify every VFO or rig driver; further logging and radio tests are useful.

#### S-meter, SWR and TX power

With flrig configured, RX shows the rig's S-meter (`S`) beside the RMS meter,
and TX shows SWR and `PWR` while it is transmitting. Power is the output-meter
reading divided by flrig's reported rig-specific scale, not the configured
power setting. A missing or invalid reading or scale is shown as `--`. Power
appears when the terminal is at least 66 columns wide. The meters are read
about once a second, so they lag the radio and can miss short peaks.
Narrow terminals show only the SWR value. TX turns the SWR yellow from 2:1, and
red with a status-line warning from 3:1. These displays **do not stop or reduce
transmission**, so keep watching the radio's own meter and protection.

flrig reports zero when a rig driver cannot read a meter, which can appear as
`S0`, an SWR of `1.0`, or `0.0W`; some unsupported power meters instead report
an unavailable scale. Before relying on a reading, check that it moves and agrees
with your radio or a calibrated external meter. RX shows `TX` instead of the
S-meter when flrig sees the rig transmitting; this depends on flrig's PTT setup.
These meters have only been tested against a simulated flrig, not a real radio.

Existing version 1-5 settings continue to load with squelch off; version 6
retains its wideband squelch setting and threshold. Older settings default PSK
Reporter to off and are rewritten as version 12 on the next normal exit.
Older Modemy builds cannot read
the new format, so keep a backup if you need to use them.

Without saved settings, the initial configuration is 45.45 baud, 2210 Hz audio
center, 170 Hz shift, and normal polarity. This produces tones at 2125 Hz and
2295 Hz.

Command-line options override saved baud, audio center, shift, polarity, output
level, or device settings for that run; the resulting settings are saved on
exit. Use `--normal` to override a saved reverse polarity:

```sh
./build/modemy-rx --list-devices
./build/modemy-rx --device 2 --baud 50 --center 2210 --shift 170 --reverse
```

`--device` uses the index printed by `--list-devices`. The application also
provides an interactive device picker. The legacy `--mark` option remains
available and derives the center frequency from the mark tone and shift.

The transmitter has corresponding output-device and modulation options:

```sh
./build/modemy-tx --list-devices
./build/modemy-tx --device 2 --baud 50 --center 2210 --shift 170 --reverse
```

## Limitations

- Mono audio input at 48 kHz
- RTTY uses ITA2 with letters/figures shifts and a limited character set
- RTTY symbol timing does not have continuous timing recovery; AFC is limited
  to RTTY and PSK modes
- No filtering controls or graphical interface yet

Use a radio's audio output or a virtual audio cable as the selected input.
Keep the input level high enough for a clear tone discriminator without
clipping.

## License

Modemy is released under the MIT License. See [LICENSE](LICENSE).
