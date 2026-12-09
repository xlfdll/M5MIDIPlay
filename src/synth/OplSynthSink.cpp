// SPDX-License-Identifier: GPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Xlfdll Workstation
#include "OplSynthSink.h"

#include <adlmidi.h>
#include <string.h>

#include <new>

#include "../app/InternalRam.h"

namespace m5mp {

OplSynthSink::~OplSynthSink() { end(); }

// Out of memory inside libADLMIDI throws std::bad_alloc: report a failure instead of crashing.
bool OplSynthSink::begin(uint32_t sampleRate, int emulator, const uint8_t* bank, size_t bankSize, int volumeModel) {
    PreferInternalRam ram;  // the synth's working memory, read for every sample
    try {
        return beginImpl(sampleRate, emulator, bank, bankSize, volumeModel);
    } catch (const std::bad_alloc&) {
        end();
        return false;
    }
}

bool OplSynthSink::beginImpl(uint32_t sampleRate, int emulator, const uint8_t* bank, size_t bankSize, int volumeModel) {
    end();
    dev_ = adl_init((long)sampleRate);
    if (!dev_) return false;
    rate_ = sampleRate;

    adl_setNumChips(dev_, 1);
    adl_setSoftPanEnabled(dev_, 0);  // hard left/center/right panning, like a real OPL3
    if (!setEmulator(emulator) || !loadBank(bank, bankSize)) {
        end();
        return false;
    }
    setVolumeModel(volumeModel);
    adl_rt_resetState(dev_);
    return true;
}

void OplSynthSink::end() {
    if (dev_) {
        adl_close(dev_);
        dev_ = nullptr;
    }
    emulator_ = -1;
}

bool OplSynthSink::setEmulator(int emulator) {
    if (!dev_) return false;
    PreferInternalRam ram;
    try {
        if (adl_switchEmulator(dev_, emulator) != 0) return false;
    } catch (const std::bad_alloc&) {
        return false;
    }
    emulator_ = emulator;
    return true;
}

const char* OplSynthSink::emulatorName() const { return dev_ ? adl_chipEmulatorName(dev_) : "-"; }

bool OplSynthSink::loadBank(const uint8_t* bank, size_t size) {
    if (!dev_ || !bank || size == 0) return false;
    PreferInternalRam ram;
    try {
        if (adl_openBankData(dev_, bank, (unsigned long)size) < 0) return false;
    } catch (const std::bad_alloc&) {
        return false;
    }
    adl_setNumFourOpsChn(dev_, -1);  // let the bank decide how many 4-op voices it needs
    return true;
}

void OplSynthSink::setVolumeModel(int model) {
    if (dev_) adl_setVolumeRangeModel(dev_, model);
}

const char* OplSynthSink::lastError() const { return dev_ ? adl_errorInfo(dev_) : adl_errorString(); }

void OplSynthSink::shortMessage(uint8_t status, uint8_t d1, uint8_t d2) {
    const uint8_t ch = status & 0x0F;
    switch (status & 0xF0) {
    case 0x80: adl_rt_noteOff(dev_, ch, d1); break;
    case 0x90:
        if (d2)
            adl_rt_noteOn(dev_, ch, d1, d2);
        else
            adl_rt_noteOff(dev_, ch, d1);
        break;
    case 0xA0: adl_rt_noteAfterTouch(dev_, ch, d1, d2); break;
    case 0xB0: adl_rt_controllerChange(dev_, ch, d1, d2); break;
    case 0xC0: adl_rt_patchChange(dev_, ch, d1); break;
    case 0xD0: adl_rt_channelAfterTouch(dev_, ch, d1); break;
    case 0xE0: adl_rt_pitchBendML(dev_, ch, d2, d1); break;
    default: break;
    }
}

void OplSynthSink::sysEx(const uint8_t* body, size_t len) {
    if (len + 1 > sizeof(sysexBuf_)) return;  // GM/GS/XG resets and the like are short
    sysexBuf_[0] = 0xF0;
    memcpy(sysexBuf_ + 1, body, len);
    adl_rt_systemExclusive(dev_, sysexBuf_, len + 1);
}

void OplSynthSink::allNotesOff() {
    if (dev_) adl_panic(dev_);
}

void OplSynthSink::resetState() {
    if (!dev_) return;
    adl_panic(dev_);
    adl_rt_resetState(dev_);
}

void OplSynthSink::setVolume(uint8_t) {
    // Output volume is applied by the audio output stage.
}

void OplSynthSink::render(int16_t* stereo, size_t frames) {
    // adl_generate counts individual samples (both channels).
    while (frames > 0) {
        int chunk = frames > 1024 ? 1024 : (int)frames;
        adl_generate(dev_, chunk * 2, stereo);
        stereo += chunk * 2;
        frames -= chunk;
    }
}

}  // namespace m5mp
