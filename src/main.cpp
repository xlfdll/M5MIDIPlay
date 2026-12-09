// SPDX-License-Identifier: GPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Xlfdll Workstation
//
// M5MIDIPlay - MIDI file player with OPL3 FM emulation (libADLMIDI) or an external
// SAM2695 synthesizer, for M5Stack Cardputer ADV and M5Stack Fire.

#include <Arduino.h>
#include <SD.h>
#include <SPI.h>

#if defined(M5MP_BOARD_CARDPUTER_ADV)
#include <M5Cardputer.h>
#else
#include <M5Unified.h>
#endif

#include "app/AppInfo.h"
#include "app/BootDiag.h"
#include "app/Settings.h"
#include "board/BoardConfig.h"
#include "engine/PlaybackEngine.h"
#include "synth/Emulators.h"
#include "ui/Ui.h"

using namespace m5mp;

namespace {

Settings settings;
PlaybackEngine engine;
Ui ui;

bool initSd() {
    const int sclk = M5.getPin(m5::pin_name_t::sd_spi_sclk);
    const int mosi = M5.getPin(m5::pin_name_t::sd_spi_mosi);
    const int miso = M5.getPin(m5::pin_name_t::sd_spi_miso);
    const int cs = M5.getPin(m5::pin_name_t::sd_spi_cs);
    if (sclk < 0 || sclk == 255 || cs < 0 || cs == 255) return false;
#if defined(M5MP_BOARD_CARDPUTER_ADV)
    // The display uses SPI3, so the SD card gets SPI2 to itself.
    static SPIClass sdSpi(FSPI);
    SPIClass& spi = sdSpi;
#else
    // Fire: the SD card shares the display's SPI bus. Only the UI task touches either.
    SPIClass& spi = SPI;
#endif
    spi.begin(sclk, miso, mosi, cs);
    // Some cards (or a card left mid-transfer by a reset) only answer at a lower clock.
    static const uint32_t kFreqs[] = {20000000, 10000000, 4000000};
    for (uint32_t f : kFreqs) {
        if (SD.begin(cs, spi, f)) {
            Serial.printf("SD card: ok at %u MHz\n", (unsigned)(f / 1000000));
            return true;
        }
        SD.end();
        delay(50);
    }
    return false;
}

}  // namespace

void setup() {
    const BootReport boot = bootReportInit();
    // Two crash resets in a row: start with default settings and nothing loaded from SD.
    const bool safeMode = boot.crashCount >= 2;

    auto cfg = M5.config();
    cfg.serial_baudrate = 115200;
    cfg.internal_imu = false;
    cfg.internal_mic = false;
#if defined(M5MP_BOARD_CARDPUTER_ADV)
    M5Cardputer.begin(cfg, true);
#else
    M5.begin(cfg);
#endif
    M5.Display.setBrightness(128);

    Serial.printf("\n%s %s on %s\n%s\n", kAppName, M5MP_VERSION, board().name, kCopyright);
    if (boot.crashed)
        Serial.printf("Previous reset: %s during '%s' (detail %u), %u crash(es) in a row%s\n", boot.reason,
                      stageName(boot.stage), boot.detail, boot.crashCount, safeMode ? " -> safe mode" : "");

    setStage(Stage::SdInit);
    const bool sdOk = initSd();
    if (!sdOk) Serial.println("SD card: not found");

    setStage(Stage::SettingsLoad);
    if (safeMode) {
        settings = Settings();
        settings.emulator = defaultEmulator();
        settings.sampleRate = board().defaultSampleRate;
    } else {
        settings.load();
    }

    setStage(Stage::EngineStart);
    if (!engine.begin(settings)) Serial.println("Synth task failed to start");
    setStage(Stage::UiInit);
    ui.begin(engine, settings, sdOk, boot, safeMode);
    setStage(Stage::Idle);

    Serial.printf("Free heap: internal %u KB, PSRAM %u KB\n", (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024),
                  (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024));
}

void loop() {
#if defined(M5MP_BOARD_CARDPUTER_ADV)
    M5Cardputer.update();
#else
    M5.update();
#endif
    ui.loop();
    delay(5);
}
