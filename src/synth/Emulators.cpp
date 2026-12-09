// SPDX-License-Identifier: GPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Xlfdll Workstation
#include "Emulators.h"

#include <adlmidi.h>

namespace m5mp {

namespace {

const EmulatorInfo kEmulators[] = {
#ifndef ADLMIDI_DISABLE_NUKED_EMULATOR
    {ADLMIDI_EMU_NUKED_FAST, "Nuked OPL3 Fast", "bit-exact, optimized"},
    {ADLMIDI_EMU_NUKED, "Nuked OPL3 1.8", "cycle-accurate, heaviest"},
#endif
#ifndef ADLMIDI_DISABLE_YMFM_EMULATOR
    {ADLMIDI_EMU_YMFM_OPL3, "ymfm OPL3", "accurate"},
#endif
#ifndef ADLMIDI_DISABLE_DOSBOX_EMULATOR
    {ADLMIDI_EMU_DOSBOX, "DOSBox OPL3", "fast, good"},
#endif
#ifndef ADLMIDI_DISABLE_OPAL_EMULATOR
    {ADLMIDI_EMU_OPAL, "Opal OPL3", "fastest, approximate"},
#endif
};

const VolumeModelInfo kVolumeModels[] = {
    {ADLMIDI_VolumeModel_AUTO, "Bank default"},
    {ADLMIDI_VolumeModel_9X, "Win9x SB16"},
    {ADLMIDI_VolumeModel_9X_GENERIC_FM, "Win9x Generic FM"},
    {ADLMIDI_VolumeModel_MS_ADLIB, "Win3.x MS AdLib"},
    {ADLMIDI_VolumeModel_Generic, "Generic"},
    {ADLMIDI_VolumeModel_NativeOPL3, "Native OPL3"},
    {ADLMIDI_VolumeModel_DMX, "DMX"},
    {ADLMIDI_VolumeModel_DMX_Fixed, "DMX (fixed)"},
    {ADLMIDI_VolumeModel_APOGEE, "Apogee"},
    {ADLMIDI_VolumeModel_APOGEE_Fixed, "Apogee (fixed)"},
    {ADLMIDI_VolumeModel_AIL, "AIL (Miles)"},
    {ADLMIDI_VolumeModel_HMI, "HMI SOS"},
    {ADLMIDI_VolumeModel_HMI_OLD, "HMI SOS (old)"},
    {ADLMIDI_VolumeModel_OConnell, "O'Connell FM"},
};

}  // namespace

size_t emulatorCount() { return sizeof(kEmulators) / sizeof(kEmulators[0]); }
const EmulatorInfo& emulatorAt(size_t index) { return kEmulators[index < emulatorCount() ? index : 0]; }

int emulatorIndexOf(int id) {
    for (size_t i = 0; i < emulatorCount(); ++i)
        if (kEmulators[i].id == id) return (int)i;
    return -1;
}

int defaultEmulator() {
#ifndef ADLMIDI_DISABLE_DOSBOX_EMULATOR
    // Safe default on every board; switch to Nuked after checking the benchmark.
    return ADLMIDI_EMU_DOSBOX;
#else
    return kEmulators[0].id;
#endif
}

size_t volumeModelCount() { return sizeof(kVolumeModels) / sizeof(kVolumeModels[0]); }
const VolumeModelInfo& volumeModelAt(size_t index) { return kVolumeModels[index < volumeModelCount() ? index : 0]; }

int volumeModelIndexOf(int id) {
    for (size_t i = 0; i < volumeModelCount(); ++i)
        if (kVolumeModels[i].id == id) return (int)i;
    return -1;
}

}  // namespace m5mp
