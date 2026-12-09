// SPDX-License-Identifier: GPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Xlfdll Workstation
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace m5mp {

// Compile-time differences between the supported boards.
struct BoardConfig {
    const char* name;
    uint32_t defaultSampleRate;
    // Speaker output rate = render rate * this (the Fire's 8-bit DAC benefits from 2x).
    uint8_t speakerOversample;
    // Core for the synth task. The Arduino loop (UI) and the speaker task run on the other.
    uint8_t synthCore;
    bool hasKeyboard;
    // Candidate UART TX pins for the external MIDI synth, first is the default.
    const int8_t* midiTxPins;
    uint8_t midiTxPinCount;
    const char* midiPortName;
};

const BoardConfig& board();

}  // namespace m5mp
