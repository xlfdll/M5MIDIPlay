// SPDX-License-Identifier: GPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Xlfdll Workstation
#pragma once

#include <HardwareSerial.h>

#include "../midi/MidiSink.h"

namespace m5mp {

// Sends MIDI over a UART at 31250 baud: M5Stack Unit Synth (SAM2695) or any MIDI device with
// a serial MIDI input. Only TX is used.
class UartMidiSink : public IMidiSink {
public:
    explicit UartMidiSink(HardwareSerial& serial) : serial_(serial) {}

    bool begin(int txPin);
    void end();
    bool ready() const { return started_; }

    const char* name() const override { return "SAM2695"; }
    bool producesAudio() const override { return false; }
    void shortMessage(uint8_t status, uint8_t d1, uint8_t d2) override;
    void sysEx(const uint8_t* body, size_t len) override;
    void rawBytes(const uint8_t* data, size_t len) override;
    void allNotesOff() override;
    void resetState() override;
    void setVolume(uint8_t volume) override;

private:
    void write(uint8_t b);
    void writeStatus(uint8_t status);
    void sendMasterVolume();
    void settleAfterReset();

    HardwareSerial& serial_;
    bool started_ = false;
    uint8_t runningStatus_ = 0;
    uint8_t volume_ = 255;
    // Master volume the song asked for (universal SysEx, 14-bit); the player's volume scales it.
    uint16_t songMaster_ = 16383;
};

}  // namespace m5mp
