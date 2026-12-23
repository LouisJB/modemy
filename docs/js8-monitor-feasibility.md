# JS8 receive monitor: feasibility notes

Status: idea for future work; no implementation has been started.

## Assessment

A receive-only JS8 monitor is feasible, but it is not just a new setting for
the FT8 decoder. JS8 Normal has an FT8-like 15-second slot and 79-symbol
structure, but uses different synchronization patterns, channel coding,
checksums, and message encoding. Longer messages can span multiple frames.

Modemy's [FT8 receiver](../src/modems/ft8/receive.cpp) provides useful
starting points for audio capture, UTC slot collection, background decoding,
frequency display, and FFT/spectrogram processing. The bundled
[FT8 library](../third_party/ft8_lib/ft8/constants.h) is MIT-licensed, but its
FT8-specific decoder and message unpacker cannot be used unchanged for JS8.
Modemy's current FT8 monitor also cannot read WAV input; offline JS8 fixture
testing would need an appropriate test path.

JS8 Normal uses 75 information bits plus a 12-bit CRC and a 174-bit coded
frame; the bundled FT8 implementation uses 77 information bits plus a
14-bit CRC and different coding. Symbol mapping and synchronization also
differ. See the upstream [JS8 parameters](https://github.com/js8call/js8call/blob/main/lib/js8/js8a_params.f90)
and [frame generator](https://github.com/js8call/js8call/blob/main/lib/js8/genjs8.f90).
Other JS8 speeds have different timing and synchronization parameters.

## Suggested initial scope

1. Implement a standalone **JS8 Normal, receive-only** monitor, initially
   showing decoded frames with UTC time and audio frequency.
2. Add message decoding and reassembly across slots, keeping partial and
   incomplete messages distinguishable.
3. Validate against independently generated vectors and recordings from
   JS8Call, including offsets, noise, overlapping signals, and incomplete
   messages.
4. Consider other speeds and richer message or station views later. TX,
   automatic replies, forwarding, and reporting are outside the initial scope.

The amount of decoder reuse and expected weak-signal performance need
investigation; do not assume parity with JS8Call from clean-signal tests.

## Licensing and alternative

[JS8Call](https://github.com/js8call/js8call) is GPLv3, whereas Modemy is
MIT-licensed. Copying or linking JS8Call code requires considering its license
and distribution obligations. Investigate independently implemented,
license-compatible decoding before choosing an approach; this is not a legal
opinion.

Another possible first step is to display decoded events from a separately
running JS8Call instance. That would be an integration rather than a standalone
audio receiver; API coverage and deployment details still need investigation.
