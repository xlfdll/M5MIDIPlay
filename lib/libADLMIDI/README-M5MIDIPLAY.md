# Vendored libADLMIDI

- Upstream: https://github.com/Wohlstand/libADLMIDI
- Commit: `117a2d7506ec379e0f26732f010082908bb83965` (2026-12-01), version 1.6.3
- License: GPL-3.0-or-later as a whole (LGPL-2.1+ parts kept with their notices). See `LICENSE.txt`.

## Local changes

Files were removed, and one source file has a small patch:

- `src/adlmidi_midiplay.cpp`: the `MIDIplay` constructor honors `ADLMIDI_DEFAULT_EMULATOR` and
  `ADLMIDI_DEFAULT_NUM_CHIPS`. Upstream starts with two chips of the first available emulator
  (Nuked: 2 x 36 KB), which is too much on a board without PSRAM.
- `src/adlmidi_midiplay.hpp`: the preallocated note lists (128 entries per MIDI channel and per
  chip channel, about 330 KB) are sized by `ADLMIDI_MAX_CHANNEL_NOTES` and
  `ADLMIDI_MAX_CHIP_CHANNEL_USERS` (defaults unchanged).
- `src/adlmidi_arr.hpp`: `resize()` / `resize_fill()` count only constructed elements and throw
  `std::bad_alloc` when `malloc` fails. Upstream set the size first, so an out-of-memory
  exception during construction made the destructor free uninitialized pointers (crash).
- `src/wopl/wopl_file.c`: `WOPL_Init()` checks its bank allocations (8.7 KB each) and returns
  NULL, which callers already report as out of memory. Upstream wrote through a null pointer.

Removed:

- Embedded bank database (`src/inst_db*.cpp`): this project loads WOPL banks instead
  (`DISABLE_EMBEDDED_BANKS`).
- DOS, serial-port, Win9x-proxy and VPC hardware back ends.
- Emulators not used on ESP32: Java OPL3, ESFMu, MAME OPL2, Nuked LLE (OPL2/OPL3).

The MIDI sequencer sources (`src/midiseq`) are kept for header completeness but are not
compiled (`ADLMIDI_DISABLE_MIDI_SEQUENCER`); M5MIDIPlay has its own low-memory sequencer
and drives the synthesizer through the real-time `adl_rt_*` API.

`library.json` is project-specific (PlatformIO build description).

To update, copy upstream `include/` and `src/` over this folder and delete the same files again.
