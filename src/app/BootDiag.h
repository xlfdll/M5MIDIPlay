// SPDX-License-Identifier: GPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Xlfdll Workstation
#pragma once

#include <stdint.h>

namespace m5mp {

// Crash diagnostics without a serial console: the current step is kept in RTC memory,
// which survives a panic or watchdog reset, and reported on the next boot.
enum class Stage : uint8_t {
    None = 0,
    M5Begin,
    SdInit,
    SettingsLoad,
    EngineStart,
    UiInit,
    Idle,
    SynthInit,
    AudioInit,
    FileLoad,
    Playing,
    ExternalMidi,
    Benchmark,
};

void setStage(Stage s, uint8_t detail = 0);

struct BootReport {
    bool crashed;          // previous run ended in a panic, watchdog or brownout
    const char* reason;    // reset reason
    Stage stage;           // last step reached before the reset
    uint8_t detail;        // e.g. emulator id
    uint8_t crashCount;    // consecutive crash resets
};

// Call once, first thing in setup().
BootReport bootReportInit();
const char* stageName(Stage s);

}  // namespace m5mp
