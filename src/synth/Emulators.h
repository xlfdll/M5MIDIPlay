// SPDX-License-Identifier: GPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Xlfdll Workstation
#pragma once

#include <stddef.h>

namespace m5mp {

// OPL3 emulator cores compiled into this firmware. To add a core, add it to libADLMIDI's
// chip factory (src/adlmidi_opl3.cpp) and list it here.
struct EmulatorInfo {
    int id;  // ADLMIDI_EMU_*
    const char* name;
    const char* note;
};

size_t emulatorCount();
const EmulatorInfo& emulatorAt(size_t index);
int emulatorIndexOf(int id);  // -1 when not compiled in
int defaultEmulator();

// Volume models (ADLMIDI_VolumeModel_*), in display order.
struct VolumeModelInfo {
    int id;
    const char* name;
};

size_t volumeModelCount();
const VolumeModelInfo& volumeModelAt(size_t index);
int volumeModelIndexOf(int id);

}  // namespace m5mp
