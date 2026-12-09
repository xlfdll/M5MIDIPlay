// SPDX-License-Identifier: GPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Xlfdll Workstation
#pragma once

#include <stdint.h>

namespace m5mp {

enum class OutputKind : uint8_t { Opl3 = 0, ExternalMidi = 1 };
enum class PlayMode : uint8_t { Single = 0, RepeatOne = 1, Folder = 2, FolderRepeat = 3 };

// User settings, kept in NVS.
struct Settings {
    OutputKind output = OutputKind::Opl3;
    int emulator = -1;          // ADLMIDI_EMU_*, -1: board default
    int volumeModel = 5;        // ADLMIDI_VolumeModel_9X
    uint32_t sampleRate = 0;    // 0: board default
    uint8_t volume = 160;
    PlayMode playMode = PlayMode::Folder;
    int8_t midiTxPinIndex = 0;
    // Bank: builtin index, or a path on SD when bankPath is not empty.
    uint8_t builtinBank = 0;
    char bankPath[96] = {};
    char lastDir[128] = {};

    void load();
    void save() const;
};

extern const uint32_t kSampleRates[];
extern const uint8_t kSampleRateCount;

}  // namespace m5mp
