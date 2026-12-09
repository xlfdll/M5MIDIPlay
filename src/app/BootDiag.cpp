// SPDX-License-Identifier: GPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Xlfdll Workstation
#include "BootDiag.h"

#include <esp_attr.h>
#include <esp_system.h>

namespace m5mp {

namespace {
constexpr uint32_t kMagic = 0x4D354D50;  // "M5MP"
RTC_NOINIT_ATTR uint32_t rtcMagic;
RTC_NOINIT_ATTR uint8_t rtcStage;
RTC_NOINIT_ATTR uint8_t rtcDetail;
RTC_NOINIT_ATTR uint8_t rtcCrashCount;

const char* reasonName(esp_reset_reason_t r) {
    switch (r) {
    case ESP_RST_POWERON: return "power on";
    case ESP_RST_SW: return "software reset";
    case ESP_RST_PANIC: return "crash (panic)";
    case ESP_RST_INT_WDT: return "interrupt watchdog";
    case ESP_RST_TASK_WDT: return "task watchdog";
    case ESP_RST_WDT: return "watchdog";
    case ESP_RST_BROWNOUT: return "brownout (low power)";
    case ESP_RST_DEEPSLEEP: return "deep sleep";
    case ESP_RST_EXT: return "reset pin";
    default: return "other";
    }
}
}  // namespace

void setStage(Stage s, uint8_t detail) {
    rtcStage = (uint8_t)s;
    rtcDetail = detail;
}

BootReport bootReportInit() {
    const esp_reset_reason_t r = esp_reset_reason();
    const bool valid = rtcMagic == kMagic;
    const bool crashed = r == ESP_RST_PANIC || r == ESP_RST_INT_WDT || r == ESP_RST_TASK_WDT ||
                         r == ESP_RST_WDT || r == ESP_RST_BROWNOUT;
    BootReport rep{};
    rep.crashed = crashed;
    rep.reason = reasonName(r);
    rep.stage = valid ? (Stage)rtcStage : Stage::None;
    rep.detail = valid ? rtcDetail : 0;
    rep.crashCount = crashed ? (uint8_t)((valid ? rtcCrashCount : 0) + 1) : 0;

    rtcMagic = kMagic;
    rtcCrashCount = rep.crashCount;
    setStage(Stage::M5Begin);
    return rep;
}

const char* stageName(Stage s) {
    switch (s) {
    case Stage::None: return "unknown";
    case Stage::M5Begin: return "board init";
    case Stage::SdInit: return "SD card init";
    case Stage::SettingsLoad: return "settings";
    case Stage::EngineStart: return "engine start";
    case Stage::UiInit: return "UI init";
    case Stage::Idle: return "idle";
    case Stage::SynthInit: return "OPL3 synth init";
    case Stage::AudioInit: return "audio output init";
    case Stage::FileLoad: return "MIDI file load";
    case Stage::Playing: return "playing (OPL3)";
    case Stage::ExternalMidi: return "playing (MIDI out)";
    case Stage::Benchmark: return "benchmark";
    }
    return "?";
}

}  // namespace m5mp
