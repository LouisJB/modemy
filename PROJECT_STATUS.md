# Project Development Status

## Project Overview

A lightweight TUI / CLI based MODEM and terminal interface
supporting digital communication modes such as RTTY, MSFK,
radio and audio AFSK modes.

Designed primarily for interactive communication, including
over-the-air chat and terminal-based operation. Keyboard to Keyboard.

## Current Status

### Implemented

- TUI design, layout and ANSI colour
- RX and TX functionality
- Audio device selection
- Audio level monitoring (with basic RX VU meter)
- TX audio out level control
- Mode selection and support
- Audio start and stop controls
- Clear screen
- Key controls ctrl-r receive and ctrl-t transmit for tx side
- Modular modem support

### Working Modems

- RTTY
- MSFK16

Additional modem implementations are planned.

### Known Limitations / Outstanding Work

- TX has a PTT-enabled concept, but no actual PTT
  hardware or software mechanism is implemented yet.
- PTT implementation deferred for future development.
- Additional modem modes to follow.

## Design Philosophy

Designed to be:

- Simple and intuitive
- Lightweight and efficient
- Low dependency footprint
- Modular and extensible
- Portable where reasonably practical
- Suitable for interactive communication sessions

## Initial Design Goals

1. Modular architecture.
2. Lightweight implementation.
3. Terminal-based TUI with ANSI colour.
4. Intuitive operation.
5. Minimal-fuss audio setup.
6. Primary platform support: Linux and macOS.
7. Windows and other platforms may follow later.
8. Easy one-liner start, stop, build and install deps scripts.
9. Sensible defaults to work out of the box.
10. New modem implementations should require
   minimal changes to existing code.
11. Suitable for interactive chat sessions,
   including radio communications.

## Architecture / Design Decisions

- C++ core implementation.
- General terminal-based CLI/TUI interface.
- Low external dependency footprint.
- Separate TX and RX applications for versatility.
- Potential combined wrapper/interface in future (TBD).
- Modem implementations should be modular and
  independent wherever practical.
- Existing working modem implementations should
  remain unaffected by new modem additions.
- Round trip tests for modems

## Development Priorities

1. Stability and reliability.
2. Preserve existing working functionality.
3. Maintain modularity and extensibility.
4. Keep implementation lightweight.
5. Cross-platform compatibility.
6. Add new modem implementations incrementally.

## Development Guidelines for AI Assistants

- Inspect existing code before proposing changes.
- Understand existing architecture and interfaces.
- Do not unnecessarily refactor working code.
- Avoid introducing dependencies without justification.
- Preserve existing modem functionality.
- Keep changes focused and incremental.
- Explain significant architectural changes before
  implementing them.
- Build and test after modifications.
- Do not commit or push changes without permission.

## Build and Testing

To be documented:

- Build system and commands.
- Required dependencies.
- Test procedures.
- Known-good test samples and expected results.

## Current Development Stage

Initial working implementation established.
Core TX/RX functionality and initial modem support
operational.
Further development and modem expansion
in progress.
Support for other platforms deferred, may come on request (Windows being the main remaining choice)
