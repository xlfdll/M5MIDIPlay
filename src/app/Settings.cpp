// SPDX-License-Identifier: GPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Xlfdll Workstation
#include "Settings.h"

#include <Preferences.h>
#include <string.h>

#include "../board/BoardConfig.h"
#include "../synth/Banks.h"
#include "../synth/Emulators.h"

namespace m5mp {

const uint32_t kSampleRates[] = {22050, 32000, 44100, 49716};
const uint8_t kSampleRateCount = sizeof(kSampleRates) / sizeof(kSampleRates[0]);

namespace {
const char* kNs = "m5midiplay";
}

void Settings::load() {
    Preferences p;
    if (!p.begin(kNs, true)) {
        // First boot: nothing stored yet.
        emulator = defaultEmulator();
        sampleRate = board().defaultSampleRate;
        return;
    }
    output = (OutputKind)p.getUChar("out", (uint8_t)output);
    emulator = p.getInt("emu", defaultEmulator());
    volumeModel = p.getInt("volmodel", volumeModel);
    sampleRate = p.getUInt("rate", board().defaultSampleRate);
    volume = p.getUChar("vol", volume);
    playMode = (PlayMode)p.getUChar("mode", (uint8_t)playMode);
    midiTxPinIndex = p.getChar("txpin", 0);
    builtinBank = p.getUChar("bank", 0);
    p.getString("bankpath", bankPath, sizeof(bankPath));
    p.getString("lastdir", lastDir, sizeof(lastDir));
    p.end();

    // Sanitize values from older firmware or a different board.
    if (emulatorIndexOf(emulator) < 0) emulator = defaultEmulator();
    if (volumeModelIndexOf(volumeModel) < 0) volumeModel = 5;
    bool rateOk = false;
    for (uint8_t i = 0; i < kSampleRateCount; ++i) rateOk |= kSampleRates[i] == sampleRate;
    if (!rateOk) sampleRate = board().defaultSampleRate;
    if ((uint8_t)output > 1) output = OutputKind::Opl3;
    if ((uint8_t)playMode > 3) playMode = PlayMode::Folder;
    if (midiTxPinIndex < 0 || midiTxPinIndex >= board().midiTxPinCount) midiTxPinIndex = 0;
    if (builtinBank >= builtinBankCount()) builtinBank = 0;
}

void Settings::save() const {
    Preferences p;
    if (!p.begin(kNs, false)) return;
    p.putUChar("out", (uint8_t)output);
    p.putInt("emu", emulator);
    p.putInt("volmodel", volumeModel);
    p.putUInt("rate", sampleRate);
    p.putUChar("vol", volume);
    p.putUChar("mode", (uint8_t)playMode);
    p.putChar("txpin", midiTxPinIndex);
    p.putUChar("bank", builtinBank);
    p.putString("bankpath", bankPath);
    p.putString("lastdir", lastDir);
    p.end();
}

}  // namespace m5mp
