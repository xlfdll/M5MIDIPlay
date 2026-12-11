// SPDX-License-Identifier: GPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Xlfdll Workstation
#pragma once

#include <M5GFX.h>
#include <WString.h>

#include <functional>
#include <vector>

#include "../app/BootDiag.h"
#include "../app/Settings.h"
#include "../engine/PlaybackEngine.h"
#include "../midi/SmfSource.h"
#include "Input.h"

namespace m5mp {

class Ui {
public:
    void begin(PlaybackEngine& engine, Settings& settings, bool sdOk, const BootReport& boot, bool safeMode);
    void loop();

private:
    struct Entry {
        String name;
        enum Kind : uint8_t { NowPlaying, SettingsItem, Parent, Dir, File } kind;
    };

    // Browser
    void openDir(const String& path, const String& select = String());
    void activateEntry();
    bool playFile(const String& dir, const std::vector<String>& list, size_t index);
    void stepSong(int delta, bool wrap);
    void onSongEnded();

    // Settings
    enum SettingItem : uint8_t {
        SetOutput, SetEmulator, SetBank, SetVolumeModel, SetSampleRate, SetPlayMode, SetTxPin,
        SetBenchmark, SetAbout, SetCount
    };
    void scanSdBanks();
    void changeSetting(int item, int delta);
    void applyBankSelection();
    String settingValue(int item) const;
    static const char* settingLabel(int item);

    // Actions and drawing
    void handle(Action a);
    void draw();
    void drawHeader(const char* title);
    int drawBattery(int right, int y);  // returns the left edge of what it drew
    void pollBattery();
    void drawList(int count, int selected, int& top, const std::function<void(int, int, bool)>& drawRow);
    void drawBrowser();
    void drawPlayer();
    void drawSettings();
    void drawBenchmark();
    void drawHelp();
    void drawFooter(const char* text);
    void stepMeters(bool playing);
#if defined(M5MP_BOARD_FIRE)
    // Hints for the three buttons below the screen, each placed above its button.
    void drawButtonHints(const char* a, const char* b, const char* c);
    void drawMetersDirect();
#endif
    void showMessage(const String& msg, uint32_t ms = 2500);
    void scheduleSave();
    void setNowPlayingEntry(bool on);

    uint8_t* readFile(const char* path, size_t& size, String& error);
    SmfSource* readSong(const char* path, String& error);
    SmfSource* readSongImpl(const char* path, String& error, bool& outOfMemory);
    uint8_t* readFileImpl(const char* path, size_t& size, String& error);

    PlaybackEngine* engine_ = nullptr;
    Settings* settings_ = nullptr;
    Input input_;
    M5Canvas canvas_;
    Screen screen_ = Screen::Browser;
    Screen helpReturn_ = Screen::Browser;
    bool sdOk_ = false;
    bool dirty_ = true;
    uint32_t lastDraw_ = 0;
    uint32_t lastStatusSerial_ = 0;
    uint32_t saveAt_ = 0;

    // Battery, read every few seconds (an I2C read of the power chip on the Fire).
    int batteryLevel_ = -1;  // 0-100, -1 = unknown
    bool charging_ = false;
    uint32_t batteryAt_ = 0;
    // Header play time shown outside the player screen, to redraw when the second changes.
    int32_t headerSec_ = -1;

    String cwd_ = "/";
    std::vector<Entry> entries_;
    int sel_ = 0;
    int top_ = 0;

    std::vector<String> playlist_;
    String playlistDir_;
    int playIndex_ = -1;
    String songName_;
    bool hasSong_ = false;

    int settingSel_ = 0;
    int settingTop_ = 0;
    std::vector<String> sdBanks_;

    float meter_[16] = {};
#if defined(M5MP_BOARD_FIRE)
    // Player screen: between full redraws only the meters are drawn, straight to the display
    // (the full canvas lives in PSRAM; redrawing it every frame slows the synth).
    bool meterLayoutValid_ = false;
    int meterY_ = 0, meterH_ = 0, barW_ = 0;
    int meterDrawn_[16] = {};
    uint32_t lastFullDraw_ = 0;
    // A message box is drawn once when it appears and once when it goes, never every frame.
    bool messageOnScreen_ = false;
    int messageTop_ = 0;  // top edge of the box on screen
#endif
    String message_;
    uint32_t messageUntil_ = 0;

    // Layout
    const lgfx::IFont* font_ = nullptr;
    const lgfx::IFont* bigFont_ = nullptr;
    int rowH_ = 12;
};

}  // namespace m5mp
