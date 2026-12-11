# M5MIDIPlay (M5Stack MIDI Player)

A Standard MIDI File player for **M5Stack Cardputer ADV** and **M5Stack Fire v1.0** that sounds
like a 90s PC with a Sound Blaster 16: General MIDI rendered by an emulated Yamaha OPL3 FM
chip. It can also drive an external **SAM2695** General MIDI synth (M5Stack Unit Synth).

- OPL3 emulation by [libADLMIDI](https://github.com/Wohlstand/libADLMIDI) using the DOSBox
  OPL3 core. Nuked OPL3, ymfm and Opal are also supported; they are left out of the
  Cardputer ADV and Fire builds because they are too slow there (see [OPL3 cores](#opl3-cores))
- Default sound: **The Fat Man 2-op GM bank** (the patch set of the Windows 9x OPL3 FM
  driver, MIT licensed) with the Win9x volume model
- More banks from the SD card (`/banks/*.wopl`)
- Low-memory SMF sequencer: format 0/1 and RMID, tempo maps, SMPTE timing, seeking with
  controller chase, CC111 loop points. On the Cardputer ADV (no PSRAM) songs are streamed
  from the SD card while they play (a background task reads ahead, so slow card reads don't interrupt the
  audio), so file size doesn't matter; the Fire loads them into PSRAM
- Benchmark screen that measures how much CPU time each emulator needs on your board

## Install

Every build writes two images to `dist/`, plus a `.elf` with debug symbols for decoding crash
backtraces. Older versions of the same board's files are removed from `dist/`.

| File | Use |
|---|---|
| `M5MIDIPlay-<board>-<version>.bin` | App only. Install with a launcher (M5Launcher, Bruce, ...) or OTA. |
| `M5MIDIPlay-<board>-<version>-merged.bin` | Bootloader + partition table + app. Flash at `0x0`, e.g. `esptool write-flash 0x0 <file>`. |

Boards: `cardputer-adv`, `fire`. The Cardputer image should also run on the original Cardputer (untested).

## SD card

```
/MIDI/            your .mid / .midi / .rmi / .kar files (subfolders are fine)
/banks/*.wopl     optional extra FM banks
```

The browser opens `/MIDI` if it exists, and remembers the last folder.
WOPL banks can be made with Wohlstand's
[OPL3 Bank Editor](https://github.com/Wohlstand/OPL3BankEditor), which imports most other
bank formats (IBK, BNK, OP2, TMB, AIL, ...).

## Controls

### Cardputer ADV

| Key | Action |
|---|---|
| `;` `.` | up / down |
| `,` `/` | left / right: page in lists, seek 5 s in the player, change a setting |
| Enter | open / OK |
| `` ` `` or Del | back |
| Space | play / pause |
| `x` | stop |
| `[` `]` (or `p` `n`) | previous / next song |
| `-` `=` | volume |
| `s` | settings |
| Tab | now playing |
| `h` | help |

### Fire

| Screen | A | B | C |
|---|---|---|---|
| File list, settings | up (hold: scroll) | open / change, **hold: back** | down (hold: scroll) |
| Player | volume − (hold: previous song) | play / pause, **hold: back** | volume + (hold: next song) |

`[Settings]` and `[Now Playing]` are at the top of the file list.

## Settings

| Setting | Notes |
|---|---|
| Output | OPL3 emulation (speaker / headphones) or external MIDI (SAM2695) |
| OPL3 core | The emulator in use. Both builds have only DOSBox (see [OPL3 cores](#opl3-cores)). |
| FM bank | Built in: Win9x FM (Fat Man 2-op), Fat Man 4-op, DMXOPL3. Plus `/banks/*.wopl`. |
| Volume model | How MIDI volume/velocity maps to OPL levels. *Win9x SB16* matches the Windows driver. |
| Sample rate | 22050 / 32000 / 44100 / 49716 Hz. Lower is cheaper. |
| Play mode | Single, Repeat one, Folder, Folder repeat |
| MIDI out pin | UART TX pin for the external synth |
| Benchmark | Renders a dense passage with every built-in core and shows CPU time per real time. Under 100% plays in real time; leave headroom for dense songs. |

The player shows the current and peak CPU load and counts audio underruns ("xrun"), so you
can tell when a core is too heavy for a song.

## External synth (SAM2695 / Unit Synth)

MIDI is sent at 31250 baud on one pin; nothing is received.

| Board | Port | TX pin |
|---|---|---|
| Cardputer ADV | Grove | G2 (G1 selectable) |
| Fire | Port B | G26 |

On the Fire, Port C (G16/G17) is used by the PSRAM and Port A (G21/G22) is the internal
I2C bus, so Port B is the only usable one.

## Build

PlatformIO:

```
pio run                  # both boards
pio run -e cardputer-adv
pio run -e fire
```

PlatformIO itself can be installed with uv: `uv tool install platformio`.

## Code layout

```
src/midi/      SmfSequencer (in-place SMF parser), IMidiSink interface
src/synth/     OplSynthSink (libADLMIDI real-time API), emulator and bank tables
src/out/       UartMidiSink (SAM2695 / serial MIDI)
src/engine/    PlaybackEngine (synth task, command queue), AudioOut (M5.Speaker streaming)
src/ui/        screens and per-board input mapping
src/board/     per-board constants (pins, sample rate, cores)
lib/libADLMIDI vendored libADLMIDI, see README-M5MIDIPLAY.md there
data/banks/    built-in WOPL banks (embedded into the firmware)
tools/         build helpers (dist/ images)
```

### OPL3 cores

CPU time per real time, from the benchmark screen. Cardputer ADV: ESP32-S3 at 240 MHz,
44.1 kHz. Fire v1.0: ESP32 at 240 MHz.

| Core | Cardputer ADV | Fire | In the builds |
|---|---|---|---|
| DOSBox OPL3 | 65% | 101% | yes |
| Opal | 128% | 203% | no |
| ymfm OPL3 | 153% | 230% | no |
| Nuked OPL3 Fast | 164% | 302% | no |
| Nuked OPL3 1.8 | 212% | 384% | no |

Anything over 100% cannot play in real time. DOSBox on the Fire is right at the limit:
if a dense song underruns ("xrun" on the player screen), lower the sample rate.

Nuked and ymfm always run the chip at its native 49716 Hz, so a lower output sample rate
doesn't help them. To build a core back in (for a faster board, or to compare), delete its
`-DADLMIDI_DISABLE_..._EMULATOR` line in the board's section of `platformio.ini`; it then
appears in Settings and in the benchmark.

### Adding things

- **Another OPL3 emulator:** add the chip class to libADLMIDI's chip factory
  (`lib/libADLMIDI/src/adlmidi_opl3.cpp`) and list it in `src/synth/Emulators.cpp`.
- **Another MIDI output** (USB MIDI, BLE MIDI, another synth module): implement
  `IMidiSink` (`src/midi/MidiSink.h`) and add it to `PlaybackEngine`.
- **Another built-in bank:** put the `.wopl` in `data/banks/`, add it to
  `board_build.embed_files` in `platformio.ini` and to `src/synth/Banks.cpp`.
- **Another board:** add an environment to `platformio.ini`, its constants to
  `src/board/BoardConfig.cpp` and its input mapping to `src/ui/Input.cpp`.

## License

(C) 2026 Xlfdll Workstation

Licensed under GPL-3.0-or-later (see `LICENSE`).

Third-party parts keep their own licenses: libADLMIDI and its emulators
(`lib/libADLMIDI`, GPL/LGPL/BSD per file), The Fat Man GM banks (MIT,
`data/banks/LICENSE-TheFatMan.txt`), DMXOPL3 by Sneakernets (MIT,
`data/banks/LICENSE-DMXOPL.txt`).
