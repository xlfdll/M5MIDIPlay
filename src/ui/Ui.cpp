// SPDX-License-Identifier: GPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Xlfdll Workstation
#include "Ui.h"

#include <Arduino.h>
#include <SD.h>
#include <esp_heap_caps.h>
#include <string.h>
#include <strings.h>

#include <new>

#include <algorithm>
#include <functional>

#include "../app/AppInfo.h"
#include "../midi/FileSmfSource.h"
#include "../board/BoardConfig.h"
#include "../synth/Banks.h"
#include "../synth/Emulators.h"

#if defined(M5MP_BOARD_CARDPUTER_ADV)
#include <M5Cardputer.h>
#else
#include <M5Unified.h>
#endif

namespace m5mp {

namespace {

// RGB888 colors (uint32_t is taken as RGB888 by M5GFX)
constexpr uint32_t kBg = 0x101418u;
constexpr uint32_t kFg = 0xE8E8E8u;
constexpr uint32_t kDim = 0x8890A0u;
constexpr uint32_t kAccent = 0x40A0FFu;
constexpr uint32_t kHeaderBg = 0x203048u;
constexpr uint32_t kSelBg = 0x2C5A8Cu;
constexpr uint32_t kGood = 0x50D070u;
constexpr uint32_t kWarn = 0xF0C040u;
constexpr uint32_t kBad = 0xF05050u;
constexpr uint32_t kDir = 0xF0D080u;

constexpr uint32_t kMaxFileSize = 4 * 1024 * 1024;
constexpr size_t kMaxEntries = 1000;
constexpr uint32_t kFrameMs = 66;
constexpr uint32_t kBatteryPollMs = 5000;
#if defined(M5MP_BOARD_FIRE)
constexpr uint32_t kFullRedrawMs = 1000;
#endif

bool isMidiName(const char* name) {
    const char* dot = strrchr(name, '.');
    if (!dot) return false;
    return !strcasecmp(dot, ".mid") || !strcasecmp(dot, ".midi") || !strcasecmp(dot, ".rmi") ||
           !strcasecmp(dot, ".kar") || !strcasecmp(dot, ".smf");
}

String joinPath(const String& dir, const String& name) { return dir == "/" ? "/" + name : dir + "/" + name; }

String parentOf(const String& path) {
    int slash = path.lastIndexOf('/');
    return slash <= 0 ? String("/") : path.substring(0, slash);
}

String baseName(const String& path) { return path.substring(path.lastIndexOf('/') + 1); }

String fmtTime(uint32_t ms) {
    char buf[16];
    uint32_t s = ms / 1000;
    snprintf(buf, sizeof(buf), "%u:%02u", (unsigned)(s / 60), (unsigned)(s % 60));
    return buf;
}

const char* playModeName(PlayMode m) {
    switch (m) {
    case PlayMode::Single: return "Single";
    case PlayMode::RepeatOne: return "Repeat one";
    case PlayMode::Folder: return "Folder";
    case PlayMode::FolderRepeat: return "Folder repeat";
    }
    return "";
}

// reserve: internal RAM that must stay free afterwards (boards without PSRAM).
uint8_t* allocFileBuffer(size_t size, size_t reserve) {
#if defined(BOARD_HAS_PSRAM)
    if (psramFound()) {
        uint8_t* p = (uint8_t*)heap_caps_malloc(size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (p) return p;
    }
#endif
    if (size + reserve > heap_caps_get_largest_free_block(MALLOC_CAP_8BIT)) return nullptr;
    return (uint8_t*)malloc(size);
}

}  // namespace

// ---------------------------------------------------------------------------------------

void Ui::begin(PlaybackEngine& engine, Settings& settings, bool sdOk, const BootReport& boot, bool safeMode) {
    engine_ = &engine;
    settings_ = &settings;
    sdOk_ = sdOk;
    input_.begin();

    auto& lcd = M5.Display;
    // Landscape on every board, whatever the panel's default rotation is.
    if (lcd.width() < lcd.height()) lcd.setRotation((lcd.getRotation() + 1) & 3);
#if defined(M5MP_BOARD_CARDPUTER_ADV)
    canvas_.setColorDepth(8);  // no PSRAM: 32 KB instead of 64 KB
    font_ = &fonts::efontJA_12;
    bigFont_ = &fonts::Font2;
#else
    // 8-bit like the Cardputer: half the PSRAM traffic of a full redraw (75 KB instead of
    // 150 KB), which the synth competes with for the shared PSRAM cache.
    canvas_.setColorDepth(8);
    canvas_.setPsram(true);
    font_ = &fonts::efontJA_16;
    bigFont_ = &fonts::Font4;
#endif
    canvas_.createSprite(lcd.width(), lcd.height());
    canvas_.setFont(font_);
    canvas_.setTextWrap(false);
    rowH_ = canvas_.fontHeight() + 2;
    pollBattery();

    String start = settings.lastDir[0] ? String(settings.lastDir) : String("/");
    if (sdOk_ && start != "/" && !SD.exists(start)) start = "/";
    if (sdOk_ && start == "/" && SD.exists("/MIDI")) start = "/MIDI";
    openDir(start);

    // A bank file chosen earlier lives on the SD card: load it now.
    if (settings.bankPath[0] && !safeMode) applyBankSelection();
    showMessage(String(kAppName) + " v" + M5MP_VERSION + "\n" + kCopyright, 3000);
    if (!sdOk_) showMessage("No SD card", 4000);
    if (boot.crashed) {
        String msg = String(safeMode ? "Safe mode. " : "") + "Reset: " + boot.reason + " in " + stageName(boot.stage);
        if (boot.stage == Stage::SynthInit || boot.stage == Stage::Playing || boot.stage == Stage::Benchmark) {
            int i = emulatorIndexOf(boot.detail);
            if (i >= 0) msg += String(" (") + emulatorAt(i).name + ")";
        }
        showMessage(msg, 15000);
    }
}

void Ui::loop() {
    const Action a = input_.poll(screen_);
    if (a != Action::None) {
        handle(a);
        dirty_ = true;
    }

    const PlaybackEngine::Status st = engine_->status();
    if (st.serial != lastStatusSerial_) {
        lastStatusSerial_ = st.serial;
        if (st.state == PlaybackEngine::State::Ended) onSongEnded();
        if (st.message[0]) showMessage(st.message, st.state == PlaybackEngine::State::Error ? 4000 : 2500);
        dirty_ = true;
    }

    const uint32_t now = millis();
    if (now - batteryAt_ >= kBatteryPollMs) pollBattery();
    // Outside the player screen the header shows the play time: redraw when it changes.
    const bool timeInHeader = hasSong_ && screen_ != Screen::Player &&
                              (st.state == PlaybackEngine::State::Playing ||
                               st.state == PlaybackEngine::State::Paused ||
                               st.state == PlaybackEngine::State::Loading);
    const int32_t sec = timeInHeader ? (int32_t)(st.positionMs / 1000) : -1;
    if (sec != headerSec_) {
        headerSec_ = sec;
        dirty_ = true;
    }
    if (saveAt_ && now >= saveAt_) {
        saveAt_ = 0;
        settings_->save();
    }
    const bool messageShown = messageUntil_ && now < messageUntil_ + kFrameMs;
    const bool animated = screen_ == Screen::Player || screen_ == Screen::Benchmark || messageShown;
#if defined(M5MP_BOARD_FIRE)
    (void)animated;
    // Redrawing the whole screen goes through the PSRAM canvas, which slows the synth: only
    // when something changed, once a second on the player screen (time, progress, CPU), and
    // every frame only on the benchmark screen (nothing plays then). The player's meters are
    // drawn straight to the display in between.
    const bool messageGone = messageOnScreen_ && now >= messageUntil_;
    const bool frameDue = now - lastDraw_ >= kFrameMs;
    bool full = dirty_ || messageGone || (screen_ == Screen::Benchmark && frameDue);
    bool meters = false;
    if (!full && screen_ == Screen::Player && frameDue) {
        if (now - lastFullDraw_ >= kFullRedrawMs)
            full = true;
        else
            meters = meterLayoutValid_ && (!messageOnScreen_ || messageTop_ > meterY_ + meterH_);
    }
    if (full) {
        draw();
        lastFullDraw_ = now;
        lastDraw_ = now;
        dirty_ = false;
    } else if (meters) {
        drawMetersDirect();
        lastDraw_ = now;
    }
#else
    if (dirty_ || (animated && now - lastDraw_ >= kFrameMs)) {
        draw();
        lastDraw_ = now;
        dirty_ = false;
    }
#endif
}

void Ui::showMessage(const String& msg, uint32_t ms) {
    message_ = msg;
    messageUntil_ = millis() + ms;
    dirty_ = true;
}

void Ui::scheduleSave() { saveAt_ = millis() + 3000; }

// Keep the "[Now Playing]" shortcut at the top of the file list in sync with hasSong_.
void Ui::setNowPlayingEntry(bool on) {
    const bool present = !entries_.empty() && entries_[0].kind == Entry::NowPlaying;
    if (on && !present) {
        entries_.insert(entries_.begin(), {"[Now Playing]", Entry::NowPlaying});
        ++sel_;
    } else if (!on && present) {
        entries_.erase(entries_.begin());
        if (sel_ > 0) --sel_;
    }
}

// ---------------------------------------------------------------------------------------
// Files
// ---------------------------------------------------------------------------------------

uint8_t* Ui::readFile(const char* path, size_t& size, String& error) {
    setStage(Stage::FileLoad);
    uint8_t* data = readFileImpl(path, size, error);
    setStage(Stage::Idle);
    return data;
}

uint8_t* Ui::readFileImpl(const char* path, size_t& size, String& error) {
    File f = SD.open(path, FILE_READ);
    if (!f || f.isDirectory()) {
        error = "Cannot open file";
        return nullptr;
    }
    size = f.size();
    if (size == 0 || size > kMaxFileSize) {
        error = size ? "File too large" : "Empty file";
        return nullptr;
    }
    // Before the OPL3 synth has started, keep room for it (about 24 KB in one piece).
    // Once it runs it allocates nothing more, so a small safety margin is enough.
    const bool synthPending = settings_->output == OutputKind::Opl3 && !engine_->synthReady();
    const size_t reserve = synthPending ? 24 * 1024 : 4 * 1024;
    uint8_t* buf = allocFileBuffer(size, reserve);
    if (!buf && hasSong_) {
        // Free the current song first and retry.
        engine_->unload();
        hasSong_ = false;
        setNowPlayingEntry(false);
        for (int i = 0; i < 50 && !buf; ++i) {
            delay(10);
            buf = allocFileBuffer(size, reserve);
        }
    }
    if (!buf) {
        error = "Not enough memory: file " + String((unsigned)((size + 1023) / 1024)) + " KB, free " +
                String((unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_8BIT) / 1024)) + " KB";
        return nullptr;
    }
    size_t got = 0;
    while (got < size) {
        int n = f.read(buf + got, size - got);
        if (n <= 0) break;
        got += (size_t)n;
    }
    if (got != size) {
        free(buf);
        error = "Read error";
        return nullptr;
    }
    return buf;
}

void Ui::openDir(const String& path, const String& select) {
    entries_.clear();
    if (hasSong_) entries_.push_back({"[Now Playing]", Entry::NowPlaying});
    entries_.push_back({"[Settings]", Entry::SettingsItem});
    if (sdOk_) {
        if (path != "/") entries_.push_back({"..", Entry::Parent});
        File dir = SD.open(path);
        if (dir && dir.isDirectory()) {
            const size_t first = entries_.size();
            for (File f = dir.openNextFile(); f && entries_.size() < kMaxEntries; f = dir.openNextFile()) {
                const char* name = f.name();
                const char* slash = strrchr(name, '/');
                if (slash) name = slash + 1;
                if (name[0] == '.') continue;
                if (f.isDirectory())
                    entries_.push_back({name, Entry::Dir});
                else if (isMidiName(name))
                    entries_.push_back({name, Entry::File});
            }
            std::sort(entries_.begin() + first, entries_.end(), [](const Entry& x, const Entry& y) {
                if (x.kind != y.kind) return x.kind < y.kind;  // folders first
                return strcasecmp(x.name.c_str(), y.name.c_str()) < 0;
            });
        }
    }
    cwd_ = path;
    top_ = 0;
    sel_ = 0;
    for (size_t i = 0; i < entries_.size(); ++i) {
        if (select.length() ? entries_[i].name == select : (entries_[i].kind >= Entry::Dir)) {
            sel_ = (int)i;
            break;
        }
    }
    dirty_ = true;
}

void Ui::activateEntry() {
    if (sel_ < 0 || sel_ >= (int)entries_.size()) return;
    const Entry& e = entries_[sel_];
    switch (e.kind) {
    case Entry::NowPlaying: screen_ = Screen::Player; break;
    case Entry::SettingsItem:
        scanSdBanks();
        screen_ = Screen::Settings;
        break;
    case Entry::Parent: openDir(parentOf(cwd_), baseName(cwd_)); break;
    case Entry::Dir: openDir(joinPath(cwd_, e.name)); break;
    case Entry::File: {
        std::vector<String> list;
        size_t index = 0;
        for (const Entry& x : entries_) {
            if (x.kind != Entry::File) continue;
            if (&x == &e) index = list.size();
            list.push_back(x.name);
        }
        if (playFile(cwd_, list, index)) screen_ = Screen::Player;
        break;
    }
    }
}

SmfSource* Ui::readSong(const char* path, String& error) {
    setStage(Stage::FileLoad);
    // Let the OPL3 synth claim its memory before the song does (boards without PSRAM).
    if (settings_->output == OutputKind::Opl3 && !engine_->synthReady()) {
        const uint32_t n = engine_->prepareCount();
        engine_->prepareSynth();
        for (int i = 0; i < 300 && engine_->prepareCount() == n; ++i) delay(10);
    }
    bool oom = false;
    SmfSource* song = readSongImpl(path, error, oom);
    if (!song && oom && hasSong_) {
        // Free the current song and try again.
        engine_->unload();
        hasSong_ = false;
        setNowPlayingEntry(false);
        delay(100);
        error = "";
        song = readSongImpl(path, error, oom);
    }
    setStage(Stage::Idle);
    return song;
}

// Boards with PSRAM read the whole file into it. Boards without PSRAM stream the file from
// the SD card while it plays, so any size fits in a few KB of RAM. The sequencer checks the
// format when the engine loads it.
SmfSource* Ui::readSongImpl(const char* path, String& error, bool& outOfMemory) {
    outOfMemory = false;
    File f = SD.open(path, FILE_READ);
    if (!f || f.isDirectory()) {
        error = "Cannot open file";
        return nullptr;
    }
    const size_t size = f.size();
    if (size == 0 || size > kMaxFileSize) {
        error = size ? "File too large" : "Empty file";
        return nullptr;
    }
#if defined(BOARD_HAS_PSRAM)
    if (psramFound()) {
        uint8_t* buf = (uint8_t*)heap_caps_malloc(size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (buf) {
            size_t got = 0;
            while (got < size) {
                int n = f.read(buf + got, size - got);
                if (n <= 0) break;
                got += (size_t)n;
            }
            f.close();
            if (got != size) {
                free(buf);
                error = "Read error";
                return nullptr;
            }
            SmfSource* src = new (std::nothrow) MemorySmfSource(buf, size);
            if (!src) {
                free(buf);
                error = "Not enough memory";
                outOfMemory = true;
            }
            return src;
        }
    }
#endif
    f.close();
    FileSmfSource* src = new (std::nothrow) FileSmfSource((String("/sd") + path).c_str());
    if (!src) {
        error = "Not enough memory";
        outOfMemory = true;
        return nullptr;
    }
    if (!src->ok()) {
        delete src;
        error = "Cannot open file";
        return nullptr;
    }
    return src;
}

// The playlist is only replaced once the file was loaded, so a failed load keeps the
// current playlist consistent with playIndex_.
bool Ui::playFile(const String& dir, const std::vector<String>& list, size_t index) {
    if (index >= list.size()) return false;
    const String path = joinPath(dir, list[index]);
    String error;
    // Opening the file (and on the Fire reading it into PSRAM) blocks the UI: show why now.
    showMessage("Loading " + list[index] + "...", 10000);
    draw();
    SmfSource* song = readSong(path.c_str(), error);
    messageUntil_ = 0;  // from here the player header says "Loading" until the song starts
    dirty_ = true;
    if (!song) {
        showMessage(error);
        return false;
    }
    const bool queued = engine_->play(song);
    if (!queued) {
        showMessage("Player busy, try again");
        return false;
    }
    if (&list != &playlist_) {
        playlist_ = list;
        playlistDir_ = dir;
    }
    playIndex_ = (int)index;
    songName_ = playlist_[index];
    for (auto& m : meter_) m = 0;
    hasSong_ = true;
    setNowPlayingEntry(true);
    strlcpy(settings_->lastDir, playlistDir_.c_str(), sizeof(settings_->lastDir));
    scheduleSave();
    return true;
}

void Ui::stepSong(int delta, bool wrap) {
    if (playlist_.empty()) return;
    int n = (int)playlist_.size();
    int next = playIndex_ + delta;
    if (next < 0 || next >= n) {
        if (!wrap) return;
        next = (next % n + n) % n;
    }
    playFile(playlistDir_, playlist_, (size_t)next);
}

void Ui::onSongEnded() {
    switch (settings_->playMode) {
    case PlayMode::Single:
    case PlayMode::RepeatOne: break;
    case PlayMode::Folder: stepSong(1, false); break;
    case PlayMode::FolderRepeat: stepSong(1, true); break;
    }
}

// ---------------------------------------------------------------------------------------
// Settings
// ---------------------------------------------------------------------------------------

void Ui::scanSdBanks() {
    sdBanks_.clear();
    if (!sdOk_) return;
    File dir = SD.open("/banks");
    if (!dir || !dir.isDirectory()) return;
    for (File f = dir.openNextFile(); f && sdBanks_.size() < 100; f = dir.openNextFile()) {
        const char* name = f.name();
        const char* slash = strrchr(name, '/');
        if (slash) name = slash + 1;
        const char* dot = strrchr(name, '.');
        if (!f.isDirectory() && name[0] != '.' && dot && !strcasecmp(dot, ".wopl")) sdBanks_.push_back(name);
    }
    std::sort(sdBanks_.begin(), sdBanks_.end(),
              [](const String& a, const String& b) { return strcasecmp(a.c_str(), b.c_str()) < 0; });
}

const char* Ui::settingLabel(int item) {
    switch (item) {
    case SetOutput: return "Output";
    case SetEmulator: return "OPL3 core";
    case SetBank: return "FM bank";
    case SetVolumeModel: return "Volume model";
    case SetSampleRate: return "Sample rate";
    case SetPlayMode: return "Play mode";
    case SetTxPin: return "MIDI out pin";
    case SetBenchmark: return "Benchmark";
    case SetAbout: return "About";
    }
    return "";
}

String Ui::settingValue(int item) const {
    const Settings& s = *settings_;
    switch (item) {
    case SetOutput: return s.output == OutputKind::Opl3 ? "OPL3 emulation" : "External MIDI (SAM2695)";
    case SetEmulator: {
        int i = emulatorIndexOf(s.emulator);
        return i >= 0 ? emulatorAt(i).name : "?";
    }
    case SetBank: return s.bankPath[0] ? baseName(s.bankPath) : String(builtinBankAt(s.builtinBank).name);
    case SetVolumeModel: {
        int i = volumeModelIndexOf(s.volumeModel);
        return i >= 0 ? volumeModelAt(i).name : "?";
    }
    case SetSampleRate: return String((unsigned)s.sampleRate) + " Hz";
    case SetPlayMode: return playModeName(s.playMode);
    case SetTxPin: return String(board().midiPortName) + " G" + String((int)board().midiTxPins[s.midiTxPinIndex]);
    case SetBenchmark: return "Run";
    case SetAbout: {
        char buf[64];
        snprintf(buf, sizeof(buf), "v%s %s, %u KB free", M5MP_VERSION, board().name,
                 (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024));
        return buf;
    }
    }
    return "";
}

void Ui::applyBankSelection() {
    Settings& s = *settings_;
    if (!s.bankPath[0]) {
        const BuiltinBank& b = builtinBankAt(s.builtinBank);
        engine_->setBank(b.data, b.size, false);
        return;
    }
    size_t size = 0;
    String error;
    uint8_t* data = sdOk_ ? readFile(s.bankPath, size, error) : nullptr;
    if (!data) {
        showMessage("Bank: " + (error.length() ? error : String("no SD card")));
        s.bankPath[0] = 0;
        const BuiltinBank& b = builtinBankAt(s.builtinBank);
        engine_->setBank(b.data, b.size, false);
        return;
    }
    engine_->setBank(data, size, true);
}

void Ui::changeSetting(int item, int delta) {
    Settings& s = *settings_;
    auto cycle = [](int value, int delta, int count) { return ((value + delta) % count + count) % count; };
    switch (item) {
    case SetOutput:
        s.output = s.output == OutputKind::Opl3 ? OutputKind::ExternalMidi : OutputKind::Opl3;
        engine_->setOutput(s.output, board().midiTxPins[s.midiTxPinIndex]);
        break;
    case SetEmulator: {
        int i = cycle(emulatorIndexOf(s.emulator), delta, (int)emulatorCount());
        s.emulator = emulatorAt(i).id;
        engine_->setEmulator(s.emulator);
        break;
    }
    case SetBank: {
        const int builtin = (int)builtinBankCount();
        const int total = builtin + (int)sdBanks_.size();
        int cur = s.builtinBank;
        if (s.bankPath[0]) {
            const String name = baseName(s.bankPath);
            for (size_t i = 0; i < sdBanks_.size(); ++i)
                if (sdBanks_[i] == name) cur = builtin + (int)i;
        }
        int next = cycle(cur, delta, total);
        if (next < builtin) {
            s.builtinBank = (uint8_t)next;
            s.bankPath[0] = 0;
        } else {
            strlcpy(s.bankPath, ("/banks/" + sdBanks_[next - builtin]).c_str(), sizeof(s.bankPath));
        }
        applyBankSelection();
        break;
    }
    case SetVolumeModel: {
        int i = cycle(volumeModelIndexOf(s.volumeModel), delta, (int)volumeModelCount());
        s.volumeModel = volumeModelAt(i).id;
        engine_->setVolumeModel(s.volumeModel);
        break;
    }
    case SetSampleRate: {
        int cur = 0;
        for (int i = 0; i < kSampleRateCount; ++i)
            if (kSampleRates[i] == s.sampleRate) cur = i;
        s.sampleRate = kSampleRates[cycle(cur, delta, kSampleRateCount)];
        engine_->setSampleRate(s.sampleRate);
        break;
    }
    case SetPlayMode:
        s.playMode = (PlayMode)cycle((int)s.playMode, delta, 4);
        engine_->setLooping(s.playMode == PlayMode::RepeatOne);
        break;
    case SetTxPin:
        s.midiTxPinIndex = (int8_t)cycle(s.midiTxPinIndex, delta, board().midiTxPinCount);
        if (s.output == OutputKind::ExternalMidi) engine_->setOutput(s.output, board().midiTxPins[s.midiTxPinIndex]);
        break;
    case SetBenchmark:
        engine_->runBenchmark();
        screen_ = Screen::Benchmark;
        return;
    case SetAbout:
        showMessage(String(kAppName) + " v" + M5MP_VERSION + "\n" + kCopyright, 5000);
        return;
    default: return;
    }
    scheduleSave();
}

// ---------------------------------------------------------------------------------------
// Input
// ---------------------------------------------------------------------------------------

void Ui::handle(Action a) {
    // Actions that work on every screen
    switch (a) {
    case Action::Help:
        if (screen_ != Screen::Help) {
            helpReturn_ = screen_;
            screen_ = Screen::Help;
        }
        return;
    case Action::Settings:
        scanSdBanks();
        screen_ = Screen::Settings;
        return;
    case Action::NowPlaying:
        if (hasSong_) screen_ = screen_ == Screen::Player ? Screen::Browser : Screen::Player;
        return;
    case Action::VolUp:
    case Action::VolDown: {
        int v = settings_->volume + (a == Action::VolUp ? 16 : -16);
        settings_->volume = (uint8_t)std::max(0, std::min(255, v));
        engine_->setVolume(settings_->volume);
        showMessage("Volume " + String((unsigned)settings_->volume * 100 / 255) + "%", 1000);
        scheduleSave();
        return;
    }
    case Action::PlayPause:
        if (hasSong_) engine_->togglePause();
        return;
    case Action::Stop:
        if (hasSong_) engine_->stop();
        return;
    case Action::Next: stepSong(1, true); return;
    case Action::Prev: stepSong(-1, true); return;
    default: break;
    }

    switch (screen_) {
    case Screen::Browser: {
        const int n = (int)entries_.size();
        const int page = std::max(1, ((int)canvas_.height() - 2 * (rowH_ + 2)) / rowH_);
        if (n == 0) break;
        if (a == Action::Up) sel_ = (sel_ + n - 1) % n;
        if (a == Action::Down) sel_ = (sel_ + 1) % n;
        if (a == Action::Left) sel_ = std::max(0, sel_ - page);
        if (a == Action::Right) sel_ = std::min(n - 1, sel_ + page);
        if (a == Action::Ok) activateEntry();
        if (a == Action::Back && cwd_ != "/") openDir(parentOf(cwd_), baseName(cwd_));
        break;
    }
    case Screen::Player:
        if (a == Action::Left) engine_->seekBy(-5000);
        if (a == Action::Right) engine_->seekBy(5000);
        if (a == Action::Up) handle(Action::VolUp);
        if (a == Action::Down) handle(Action::VolDown);
        if (a == Action::Ok) engine_->togglePause();
        if (a == Action::Back) screen_ = Screen::Browser;
        break;
    case Screen::Settings:
        if (a == Action::Up) settingSel_ = (settingSel_ + SetCount - 1) % SetCount;
        if (a == Action::Down) settingSel_ = (settingSel_ + 1) % SetCount;
        if (a == Action::Left) changeSetting(settingSel_, -1);
        if (a == Action::Right || a == Action::Ok) changeSetting(settingSel_, 1);
        if (a == Action::Back) {
            settings_->save();
            saveAt_ = 0;
            screen_ = Screen::Browser;
        }
        break;
    case Screen::Benchmark:
        if (a == Action::Ok && engine_->status().state != PlaybackEngine::State::Benchmark) engine_->runBenchmark();
        if (a == Action::Back) screen_ = Screen::Settings;
        break;
    case Screen::Help:
        if (a == Action::Back || a == Action::Ok) screen_ = helpReturn_;
        break;
    }
}

// ---------------------------------------------------------------------------------------
// Drawing
// ---------------------------------------------------------------------------------------

void Ui::draw() {
#if defined(M5MP_BOARD_FIRE)
    meterLayoutValid_ = false;  // drawPlayer() sets it again
#endif
    canvas_.fillScreen(kBg);
    canvas_.setFont(font_);
    canvas_.setTextDatum(textdatum_t::top_left);
    switch (screen_) {
    case Screen::Browser: drawBrowser(); break;
    case Screen::Player: drawPlayer(); break;
    case Screen::Settings: drawSettings(); break;
    case Screen::Benchmark: drawBenchmark(); break;
    case Screen::Help: drawHelp(); break;
    }

    if (messageUntil_ && millis() < messageUntil_) {
        const int w = (int)canvas_.width(), h = (int)canvas_.height();
        // Word-wrap the message into as many lines as it needs; '\n' starts a new line.
        std::vector<String> lines;
        String line, word;
        const int maxW = w - 20;
        const String text = message_ + " ";
        for (size_t i = 0; i < text.length(); ++i) {
            const char c = text[i];
            if (c != ' ' && c != '\n') {
                word += c;
                continue;
            }
            const String candidate = line.length() ? line + " " + word : word;
            if (line.length() && canvas_.textWidth(candidate) > maxW) {
                lines.push_back(line);
                line = word;
            } else {
                line = candidate;
            }
            word = "";
            if (c == '\n') {
                lines.push_back(line);
                line = "";
            }
        }
        if (line.length()) lines.push_back(line);
        const int bh = (int)lines.size() * rowH_ + 6;
        canvas_.fillRoundRect(4, h - bh - 4, w - 8, bh, 4, kHeaderBg);
        canvas_.drawRoundRect(4, h - bh - 4, w - 8, bh, 4, kAccent);
        canvas_.setTextColor(kFg);
        for (size_t i = 0; i < lines.size(); ++i) canvas_.drawString(lines[i], 10, h - bh - 1 + (int)i * rowH_);
#if defined(M5MP_BOARD_FIRE)
        messageOnScreen_ = true;
        messageTop_ = h - bh - 4;
#endif
    } else {
        messageUntil_ = 0;
#if defined(M5MP_BOARD_FIRE)
        messageOnScreen_ = false;
#endif
    }
    canvas_.pushSprite(&M5.Display, 0, 0);
}

void Ui::pollBattery() {
    batteryAt_ = millis();
    int level = M5.Power.getBatteryLevel();  // negative: no battery or read error
    level = level < 0 ? -1 : std::min(level, 100);
    const bool charging = M5.Power.isCharging();  // always false where it cannot be read
    if (level != batteryLevel_ || charging != charging_) {
        batteryLevel_ = level;
        charging_ = charging;
        dirty_ = true;
    }
}

// Battery icon and percentage, right-aligned at `right`; a bolt in front while charging.
int Ui::drawBattery(int right, int y) {
    if (batteryLevel_ < 0) return right;
    const int level = batteryLevel_;
    const uint32_t color = charging_ ? kGood : (level <= 15 ? kBad : (level <= 30 ? kWarn : kFg));
    const String pct = String(level) + "%";
    canvas_.setTextColor(color);
    canvas_.setTextDatum(textdatum_t::top_right);
    canvas_.drawString(pct, right, y);
    canvas_.setTextDatum(textdatum_t::top_left);

    const int ih = std::max(7, rowH_ - 6);  // body height
    const int iw = ih * 2;
    const int nub = 2;
    const int iy = y + (rowH_ - 2 - ih) / 2;
    const int bx = right - canvas_.textWidth(pct) - 3 - nub - iw;
    canvas_.drawRect(bx, iy, iw, ih, color);
    canvas_.fillRect(bx + iw, iy + ih / 4, nub, ih - 2 * (ih / 4), color);
    const int fill = (iw - 4) * level / 100;
    if (fill > 0) canvas_.fillRect(bx + 2, iy + 2, fill, ih - 4, color);
    int left = bx;

    if (charging_) {
        const int bw = ih * 3 / 5 + 1;
        const int lx = bx - 2 - bw;
        const int mid = iy + ih / 2;
        canvas_.fillTriangle(lx + bw - 1, iy, lx, mid + 1, lx + bw / 2, mid + 1, kWarn);
        canvas_.fillTriangle(lx + bw / 2, mid - 1, lx + bw - 1, mid - 1, lx, iy + ih - 1, kWarn);
        left = lx;
    }
    return left;
}

// Title on the left. On the right: battery, and outside the player screen (which shows the
// time in large type) the play state and time in front of it.
void Ui::drawHeader(const char* title) {
    const int w = (int)canvas_.width();
    canvas_.fillRect(0, 0, w, rowH_ + 2, kHeaderBg);

    int right = drawBattery(w - 3, 1);
    if (screen_ != Screen::Player && hasSong_) {
        const PlaybackEngine::Status st = engine_->status();
        const char* icon = nullptr;
        if (st.state == PlaybackEngine::State::Playing) icon = ">";
        if (st.state == PlaybackEngine::State::Paused) icon = "||";
        if (st.state == PlaybackEngine::State::Loading) icon = "...";
        if (icon) {
            const String s = String(icon) + " " + fmtTime(st.positionMs);
            const int x = right < w - 3 ? right - 8 : w - 3;
            canvas_.setTextColor(kAccent);
            canvas_.setTextDatum(textdatum_t::top_right);
            canvas_.drawString(s, x, 1);
            canvas_.setTextDatum(textdatum_t::top_left);
            right = x - canvas_.textWidth(s);
        }
    }

    // Keep a long title (a deep folder path) from running under the right side.
    canvas_.setClipRect(0, 0, std::max(0, right - 4), rowH_ + 2);
    canvas_.setTextColor(kFg);
    canvas_.drawString(title, 3, 1);
    canvas_.clearClipRect();
}

void Ui::drawList(int count, int selected, int& top, const std::function<void(int, int, bool)>& drawRow) {
    const int y0 = rowH_ + 4;
    const int visible = std::max(1, ((int)canvas_.height() - y0 - rowH_) / rowH_);
    if (selected < top) top = selected;
    if (selected >= top + visible) top = selected - visible + 1;
    if (top > std::max(0, count - visible)) top = std::max(0, count - visible);
    for (int i = 0; i < visible && top + i < count; ++i) {
        const int idx = top + i;
        const int y = y0 + i * rowH_;
        const bool sel = idx == selected;
        if (sel) canvas_.fillRect(0, y, (int)canvas_.width() - 4, rowH_, kSelBg);
        drawRow(idx, y + 1, sel);
    }
    // Scroll bar
    if (count > visible) {
        const int h = visible * rowH_;
        const int barH = std::max(6, h * visible / count);
        const int barY = y0 + (h - barH) * top / std::max(1, count - visible);
        canvas_.fillRect((int)canvas_.width() - 3, y0, 3, h, kHeaderBg);
        canvas_.fillRect((int)canvas_.width() - 3, barY, 3, barH, kAccent);
    }
}

void Ui::drawFooter(const char* text) {
    // Keys are separated by " | "; drop the spaces around it when the line would not fit.
    String line(text);
    if (canvas_.textWidth(line) > (int)canvas_.width() - 6) line.replace(" | ", "|");
    canvas_.setTextColor(kDim);
    canvas_.drawString(line, 3, (int)canvas_.height() - rowH_);
}

// Channel meters: take the peaks the sequencer recorded, then let them fall.
void Ui::stepMeters(bool playing) {
    volatile uint8_t* act = const_cast<volatile uint8_t*>(engine_->activity());
    for (int ch = 0; ch < 16; ++ch) {
        const uint8_t v = act[ch];
        if (v) {
            act[ch] = 0;
            if (v / 127.0f > meter_[ch]) meter_[ch] = v / 127.0f;
        }
        if (playing) meter_[ch] *= 0.85f;
    }
}

#if defined(M5MP_BOARD_FIRE)
void Ui::drawButtonHints(const char* a, const char* b, const char* c) {
    // Fire buttons sit at about x = 65, 160 and 255 of the 320-pixel-wide screen.
    const int w = (int)canvas_.width();
    const int y = (int)canvas_.height() - rowH_;
    const char* hints[3] = {a, b, c};
    const int centers[3] = {w * 65 / 320, w / 2, w * 255 / 320};
    canvas_.fillRect(0, y - 1, w, rowH_ + 1, kHeaderBg);
    canvas_.setTextColor(kFg);
    canvas_.setTextDatum(textdatum_t::top_center);
    for (int i = 0; i < 3; ++i)
        if (hints[i] && hints[i][0]) canvas_.drawString(hints[i], centers[i], y);
    canvas_.setTextDatum(textdatum_t::top_left);
}

// Draw only what changed in each meter bar, straight to the display.
void Ui::drawMetersDirect() {
    stepMeters(engine_->status().state == PlaybackEngine::State::Playing);
    auto& lcd = M5.Display;
    lcd.startWrite();
    for (int ch = 0; ch < 16; ++ch) {
        const int bh = (int)(meter_[ch] * meterH_);
        const int old = meterDrawn_[ch];
        if (bh == old) continue;
        const int x = 4 + ch * barW_ + 1;
        const int bottom = meterY_ + meterH_;
        if (bh > old)
            lcd.fillRect(x, bottom - bh, barW_ - 2, bh - old, ch == 9 ? kWarn : kGood);
        else
            lcd.fillRect(x, bottom - old, barW_ - 2, old - bh, kBg);
        meterDrawn_[ch] = bh;
    }
    lcd.endWrite();
}
#endif

void Ui::drawBrowser() {
    drawHeader(cwd_ == "/" ? kAppName : cwd_.c_str());
    drawList((int)entries_.size(), sel_, top_, [this](int idx, int y, bool) {
        const Entry& e = entries_[idx];
        uint32_t color = kFg;
        String label = e.name;
        switch (e.kind) {
        case Entry::NowPlaying:
        case Entry::SettingsItem: color = kAccent; break;
        case Entry::Parent: color = kDim; break;
        case Entry::Dir:
            color = kDir;
            label += "/";
            break;
        case Entry::File:
            if (hasSong_ && playlistDir_ == cwd_ && playIndex_ >= 0 && playlist_[playIndex_] == e.name) color = kGood;
            break;
        }
        canvas_.setTextColor(color);
        canvas_.drawString(label, 4, y);
    });
#if defined(M5MP_BOARD_CARDPUTER_ADV)
    drawFooter("`: up | s: settings | h: help");
#else
    drawButtonHints("up", "open (hold: back)", "down");
#endif
}

void Ui::drawPlayer() {
    const PlaybackEngine::Status st = engine_->status();
    const char* stateName = "Stopped";
    switch (st.state) {
    case PlaybackEngine::State::Loading: stateName = "Loading"; break;
    case PlaybackEngine::State::Playing: stateName = "Playing"; break;
    case PlaybackEngine::State::Paused: stateName = "Paused"; break;
    case PlaybackEngine::State::Ended: stateName = "Ended"; break;
    case PlaybackEngine::State::Error: stateName = "Error"; break;
    case PlaybackEngine::State::Benchmark: stateName = "Benchmark"; break;
    default: break;
    }
    String header = String(stateName);
    if (playIndex_ >= 0) header += "  " + String(playIndex_ + 1) + "/" + String((unsigned)playlist_.size());
    drawHeader(header.c_str());

    const int w = (int)canvas_.width(), h = (int)canvas_.height();
    int y = rowH_ + 5;

    // Title, file name
    canvas_.setTextColor(kFg);
    canvas_.drawString(st.title[0] ? String(st.title) : songName_, 4, y);
    y += rowH_;
    canvas_.setTextColor(kDim);
    if (st.title[0]) canvas_.drawString(songName_, 4, y);
    y += rowH_ + 2;

    // Time and progress
    canvas_.setFont(bigFont_);
    canvas_.setTextColor(kAccent);
    String t = fmtTime(st.positionMs) + " / " + fmtTime(st.lengthMs);
    canvas_.drawString(t, 4, y);
    // Play / pause icon at the right end of the time line, lined up with the progress bar.
    const int fh = canvas_.fontHeight();
    const int ih = fh * 3 / 5;
    const int iy = y + (fh - ih) / 2;
    const int iw = ih * 4 / 5;
    const int ix = w - 4 - iw;
    if (st.state == PlaybackEngine::State::Playing) {
        canvas_.fillTriangle(ix, iy, ix, iy + ih - 1, ix + iw, iy + ih / 2, kAccent);
    } else if (st.state == PlaybackEngine::State::Paused) {
        const int bar = std::max(2, iw / 3);
        canvas_.fillRect(ix, iy, bar, ih, kAccent);
        canvas_.fillRect(ix + iw - bar, iy, bar, ih, kAccent);
    }
    y += canvas_.fontHeight() + 2;
    canvas_.setFont(font_);
    canvas_.drawRect(4, y, w - 8, 6, kDim);
    if (st.lengthMs) canvas_.fillRect(5, y + 1, (int)((int64_t)(w - 10) * st.positionMs / st.lengthMs), 4, kAccent);
    y += 10;

    // Channel meters
    const int infoLines = 2;
    const int meterH = std::max(10, h - y - infoLines * rowH_ - 4);
    const int barW = (w - 8) / 16;
    stepMeters(st.state == PlaybackEngine::State::Playing);
    for (int ch = 0; ch < 16; ++ch) {
        const int bh = (int)(meter_[ch] * meterH);
        const int x = 4 + ch * barW;
        canvas_.fillRect(x + 1, y + meterH - bh, barW - 2, bh, ch == 9 ? kWarn : kGood);
        canvas_.drawFastHLine(x + 1, y + meterH, barW - 2, kHeaderBg);
#if defined(M5MP_BOARD_FIRE)
        meterDrawn_[ch] = bh;
#endif
    }
#if defined(M5MP_BOARD_FIRE)
    meterY_ = y;
    meterH_ = meterH;
    barW_ = barW;
    meterLayoutValid_ = true;
#endif
    y += meterH + 3;

    // Synth info
    canvas_.setTextColor(kDim);
    String line1;
    if (st.output == OutputKind::Opl3) {
        line1 = String(st.emulatorName) + "  " + String((unsigned)st.sampleRate) + "Hz";
    } else {
        line1 = String("MIDI out ") + board().midiPortName + " G" +
                String((int)board().midiTxPins[settings_->midiTxPinIndex]);
    }
    canvas_.drawString(line1, 4, y);
    y += rowH_;
    String line2 = "Vol " + String((unsigned)settings_->volume * 100 / 255) + "%  " + playModeName(settings_->playMode);
    if (st.output == OutputKind::Opl3) {
        canvas_.setTextColor(st.cpuPeak >= 100 ? kBad : (st.cpuPeak >= 80 ? kWarn : kDim));
        line2 += "  CPU " + String((unsigned)st.cpuLoad) + "% (" + String((unsigned)st.cpuPeak) + ")";
        if (st.underruns) line2 += " xrun " + String((unsigned)st.underruns);
    }
    canvas_.drawString(line2, 4, y);
}

void Ui::drawSettings() {
    drawHeader("Settings");
    const int valueX = (int)canvas_.width() * 2 / 5;
    drawList(SetCount, settingSel_, settingTop_, [this, valueX](int idx, int y, bool sel) {
        canvas_.setTextColor(sel ? kFg : kDim);
        canvas_.drawString(settingLabel(idx), 4, y);
        canvas_.setTextColor(sel ? kFg : kAccent);
        canvas_.drawString(settingValue(idx), valueX, y);
    });
#if defined(M5MP_BOARD_CARDPUTER_ADV)
    drawFooter(", /: change | Enter: next | `: back");
#else
    drawButtonHints("up", "change (hold: back)", "down");
#endif
}

void Ui::drawBenchmark() {
    const PlaybackEngine::Status st = engine_->status();
    String header = "Benchmark @ " + String((unsigned)settings_->sampleRate) + " Hz";
    drawHeader(header.c_str());

    PlaybackEngine::BenchResult results[PlaybackEngine::kMaxBenchResults];
    const size_t n = engine_->benchResults(results, PlaybackEngine::kMaxBenchResults);
    const int w = (int)canvas_.width();
    const int barX = w * 9 / 20;
    const int barW = w - barX - 6;
    int y = rowH_ + 5;
    for (size_t i = 0; i < emulatorCount(); ++i) {
        const EmulatorInfo& e = emulatorAt(i);
        canvas_.setTextColor(kFg);
        canvas_.drawString(e.name, 4, y);
        if (i < n) {
            const float load = results[i].loadPercent;
            const uint32_t color = load < 70 ? kGood : (load < 100 ? kWarn : kBad);
            const int bw = (int)(std::min(load, 200.0f) / 200.0f * barW);
            canvas_.fillRect(barX, y + 2, bw, rowH_ - 5, color);
            canvas_.drawFastVLine(barX + barW / 2, y, rowH_ - 1, kDim);  // 100% mark
            canvas_.setTextColor(kFg);
            canvas_.drawString(String(load, 0) + "%", barX + 2, y);
        } else if (st.state == PlaybackEngine::State::Benchmark && i == n) {
            canvas_.setTextColor(kWarn);
            canvas_.drawString("running...", barX, y);
        }
        y += rowH_;
    }
    canvas_.setTextColor(kDim);
    y += 2;
    canvas_.drawString("CPU time per real time. < 100% is OK;", 4, y);
    canvas_.drawString("keep headroom for dense songs.", 4, y + rowH_);
#if defined(M5MP_BOARD_CARDPUTER_ADV)
    drawFooter("Enter: run again | `: back");
#else
    drawButtonHints("", "run again (hold: back)", "");
#endif
}

void Ui::drawHelp() {
    drawHeader("Help");
    static const char* const kLines[] = {
#if defined(M5MP_BOARD_CARDPUTER_ADV)
        "; . up/down    , / left/right",
        "Enter open/ok  ` or Del back",
        "Space play/pause   x stop",
        "[ ] prev/next song  - = volume",
        "Player: , / seek 5 s",
        "s settings  Tab now playing",
#else
        "Lists: A/C move (hold = fast)",
        "  B open/change, hold B back",
        "Player: B play/pause",
        "  A/C volume -/+",
        "  hold A/C prev/next song",
        "  hold B back to files",
#endif
        "MIDI files: SD card (/MIDI)",
        "FM banks: SD /banks/*.wopl",
    };
    int y = rowH_ + 5;
    canvas_.setTextColor(kFg);
    for (const char* l : kLines) {
        canvas_.drawString(l, 4, y);
        y += rowH_;
    }
}

}  // namespace m5mp
