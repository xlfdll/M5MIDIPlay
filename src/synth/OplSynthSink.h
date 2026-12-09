// SPDX-License-Identifier: GPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Xlfdll Workstation
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "../midi/MidiSink.h"

struct ADL_MIDIPlayer;

namespace m5mp {

// OPL3 FM synthesizer sink built on libADLMIDI's real-time API.
// The chip emulator is switchable at runtime: see Emulators.h.
class OplSynthSink : public IMidiSink {
public:
    ~OplSynthSink() override;

    // Create the synthesizer. bank is a WOPL image (copied by libADLMIDI).
    bool begin(uint32_t sampleRate, int emulator, const uint8_t* bank, size_t bankSize, int volumeModel);
    void end();
    bool ready() const { return dev_ != nullptr; }

    bool setEmulator(int emulator);
    int emulator() const { return emulator_; }
    const char* emulatorName() const;

    bool loadBank(const uint8_t* bank, size_t size);
    void setVolumeModel(int model);
    uint32_t sampleRate() const { return rate_; }
    const char* lastError() const;

    // IMidiSink
    const char* name() const override { return "OPL3"; }
    bool producesAudio() const override { return true; }
    void shortMessage(uint8_t status, uint8_t d1, uint8_t d2) override;
    void sysEx(const uint8_t* body, size_t len) override;
    void allNotesOff() override;
    void resetState() override;
    void setVolume(uint8_t volume) override;
    void render(int16_t* stereo, size_t frames) override;

private:
    bool beginImpl(uint32_t sampleRate, int emulator, const uint8_t* bank, size_t bankSize, int volumeModel);

    ADL_MIDIPlayer* dev_ = nullptr;
    uint32_t rate_ = 0;
    int emulator_ = -1;
    uint8_t sysexBuf_[256];
};

}  // namespace m5mp
