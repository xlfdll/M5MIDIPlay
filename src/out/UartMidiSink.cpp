// SPDX-License-Identifier: GPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Xlfdll Workstation
#include "UartMidiSink.h"

#include <Arduino.h>

namespace m5mp {

namespace {

// A synth may ignore messages while it resets; leave it this long before the next one.
constexpr uint32_t kResetSettleMs = 50;

// GM System On/Off, GS Reset (and GS system mode set), XG System On. These put the synth's
// master volume back to full. body excludes the leading 0xF0.
bool isResetSysEx(const uint8_t* b, size_t len) {
    if (len >= 4 && b[0] == 0x7E && b[2] == 0x09 && b[3] >= 0x01 && b[3] <= 0x03) return true;
    if (len >= 8 && b[0] == 0x41 && b[2] == 0x42 && b[3] == 0x12 && b[4] == 0x40 && b[5] == 0x00 &&
        b[6] == 0x7F)
        return true;
    if (len >= 7 && b[0] == 0x43 && (b[1] & 0xF0) == 0x10 && b[2] == 0x4C && b[3] == 0x00 && b[4] == 0x00 &&
        b[5] == 0x7E && b[6] == 0x00)
        return true;
    return false;
}

// Universal real-time Master Volume: 7F <dev> 04 01 <lsb> <msb> F7.
bool isMasterVolumeSysEx(const uint8_t* b, size_t len) {
    return len >= 6 && b[0] == 0x7F && b[2] == 0x04 && b[3] == 0x01;
}

}  // namespace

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
    if (isMasterVolumeSysEx(body, len)) {
        // Send the song's master volume scaled by the player's volume instead.
        songMaster_ = (uint16_t)((body[4] & 0x7F) | ((body[5] & 0x7F) << 7));
        sendMasterVolume();
        return;
    }
    write(0xF0);
    serial_.write(body, len);
    runningStatus_ = 0;  // system messages cancel running status
    if (isResetSysEx(body, len)) {
        // The song reset the synth, and with it the master volume: apply the player's again.
        songMaster_ = 16383;
        settleAfterReset();
        sendMasterVolume();
    }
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
    sysEx(kGmOn, sizeof(kGmOn));  // also waits for the synth and re-sends the master volume
    for (uint8_t ch = 0; ch < 16; ++ch) shortMessage(0xB0 | ch, 121, 0);  // reset controllers
}

void UartMidiSink::setVolume(uint8_t volume) {
    volume_ = volume;
    sendMasterVolume();
}

void UartMidiSink::sendMasterVolume() {
    if (!started_) return;
    // Universal real-time master volume, 14-bit.
    const uint16_t v = (uint16_t)((uint32_t)songMaster_ * volume_ / 255);
    const uint8_t msg[] = {0xF0, 0x7F, 0x7F, 0x04, 0x01, (uint8_t)(v & 0x7F), (uint8_t)(v >> 7), 0xF7};
    serial_.write(msg, sizeof(msg));
    runningStatus_ = 0;
}

// Wait until the reset has left the UART, then give the synth time to carry it out.
void UartMidiSink::settleAfterReset() {
    serial_.flush();
    delay(kResetSettleMs);
}

}  // namespace m5mp
