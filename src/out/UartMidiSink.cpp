// SPDX-License-Identifier: GPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Xlfdll Workstation
#include "UartMidiSink.h"

namespace m5mp {

bool UartMidiSink::begin(int txPin) {
    end();
    serial_.setTxBufferSize(2048);  // about 0.6 s of MIDI at full wire speed
    serial_.begin(31250, SERIAL_8N1, -1, txPin);
    started_ = true;
    runningStatus_ = 0;
    resetState();
    return true;
}

void UartMidiSink::end() {
    if (started_) {
        serial_.flush();
        serial_.end();
        started_ = false;
    }
}

void UartMidiSink::write(uint8_t b) { serial_.write(b); }

void UartMidiSink::writeStatus(uint8_t status) {
    // Running status roughly halves the bytes of dense note data on a 3 KB/s wire.
    if (status != runningStatus_) {
        write(status);
        runningStatus_ = status;
    }
}

void UartMidiSink::shortMessage(uint8_t status, uint8_t d1, uint8_t d2) {
    if (!started_) return;
    writeStatus(status);
    write(d1);
    if ((status & 0xE0) != 0xC0) write(d2);
}

void UartMidiSink::sysEx(const uint8_t* body, size_t len) {
    if (!started_) return;
    write(0xF0);
    serial_.write(body, len);
    runningStatus_ = 0;  // system messages cancel running status
}

void UartMidiSink::rawBytes(const uint8_t* data, size_t len) {
    if (!started_) return;
    serial_.write(data, len);
    runningStatus_ = 0;
}

void UartMidiSink::allNotesOff() {
    if (!started_) return;
    for (uint8_t ch = 0; ch < 16; ++ch) {
        shortMessage(0xB0 | ch, 64, 0);   // sustain off
        shortMessage(0xB0 | ch, 120, 0);  // all sound off
        shortMessage(0xB0 | ch, 123, 0);  // all notes off
    }
}

void UartMidiSink::resetState() {
    if (!started_) return;
    allNotesOff();
    static const uint8_t kGmOn[] = {0x7E, 0x7F, 0x09, 0x01, 0xF7};
    sysEx(kGmOn, sizeof(kGmOn));
    for (uint8_t ch = 0; ch < 16; ++ch) shortMessage(0xB0 | ch, 121, 0);  // reset controllers
    setVolume(volume_);  // GM System On may reset the master volume
}

void UartMidiSink::setVolume(uint8_t volume) {
    volume_ = volume;
    if (!started_) return;
    // Universal real-time master volume, 14-bit.
    uint16_t v = (uint16_t)((uint32_t)volume * 16383 / 255);
    const uint8_t msg[] = {0x7F, 0x7F, 0x04, 0x01, (uint8_t)(v & 0x7F), (uint8_t)(v >> 7), 0xF7};
    sysEx(msg, sizeof(msg));
}

}  // namespace m5mp
