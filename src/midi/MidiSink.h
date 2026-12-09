// SPDX-License-Identifier: GPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Xlfdll Workstation
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace m5mp {

// Destination of MIDI events coming from the sequencer.
//
// A sink either synthesizes audio itself (OPL3 emulation, producesAudio() == true and the
// engine pulls PCM through render()), or forwards events to external hardware such as the
// SAM2695 synthesizer (producesAudio() == false and the engine paces events in real time).
//
// All methods are called from the synth task only.
class IMidiSink {
public:
    virtual ~IMidiSink() = default;

    virtual const char* name() const = 0;
    virtual bool producesAudio() const = 0;

    // Channel voice message. status is 0x80..0xEF; d2 is ignored for 2-byte messages.
    virtual void shortMessage(uint8_t status, uint8_t d1, uint8_t d2) = 0;

    // System exclusive message. body excludes the leading 0xF0 and normally ends with 0xF7.
    virtual void sysEx(const uint8_t* body, size_t len) = 0;

    // SMF 0xF7 "escape" packet: raw bytes sent as-is. Ignored by synthesizers by default.
    virtual void rawBytes(const uint8_t* data, size_t len) { (void)data; (void)len; }

    // Silence everything immediately (stop, pause on external devices).
    virtual void allNotesOff() = 0;

    // Return to the power-on MIDI state (programs, controllers, pitch bend) and silence.
    virtual void resetState() = 0;

    // Output volume 0..255.
    virtual void setVolume(uint8_t volume) = 0;

    // Render interleaved stereo 16-bit PCM. Only used when producesAudio() is true.
    virtual void render(int16_t* stereo, size_t frames) { (void)stereo; (void)frames; }
};

}  // namespace m5mp
