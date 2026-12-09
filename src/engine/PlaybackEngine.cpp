// SPDX-License-Identifier: GPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Xlfdll Workstation
#include "PlaybackEngine.h"

#include <Arduino.h>
#include <M5Unified.h>
#include <esp_heap_caps.h>
#include <esp_timer.h>
#include <string.h>

#include "../app/BootDiag.h"
#include "../board/BoardConfig.h"
#include "../synth/Banks.h"
#include "../synth/Emulators.h"

namespace m5mp {

namespace {

// libADLMIDI builds 5 KB instrument-bank objects on the stack while loading a bank.
constexpr uint32_t kTaskStack = 32768;
constexpr UBaseType_t kTaskPriority = 5;

}  // namespace

// ---------------------------------------------------------------------------------------
// UI side
// ---------------------------------------------------------------------------------------

bool PlaybackEngine::begin(const Settings& s) {
    output_ = s.output;
    emulator_ = s.emulator;
    volumeModel_ = s.volumeModel;
    sampleRate_ = s.sampleRate;
    volume_ = s.volume;
    looping_ = s.playMode == PlayMode::RepeatOne;
    txPin_ = board().midiTxPins[s.midiTxPinIndex];
    const BuiltinBank& b = builtinBankAt(s.builtinBank);
    bank_ = b.data;
    bankSize_ = b.size;

    queue_ = xQueueCreate(16, sizeof(Command));
    if (!queue_) return false;
    return xTaskCreatePinnedToCore(taskEntry, "synth", kTaskStack, this, kTaskPriority, &task_,
                                   board().synthCore) == pdPASS;
}

// The synth task can be busy for seconds (benchmark): never block the UI for long.
// A dropped command is harmless except for buffers we hand over, which are freed here.
bool PlaybackEngine::post(const Command& c) {
    if (xQueueSend(queue_, &c, pdMS_TO_TICKS(100)) == pdTRUE) return true;
    if (c.cmd == Cmd::Play) delete (SmfSource*)c.ptr;
    if (c.cmd == Cmd::SetBank && c.a) free((void*)c.ptr);
    return false;
}

bool PlaybackEngine::play(SmfSource* song) { return post({Cmd::Play, 0, 0, (const uint8_t*)song, 0}); }
void PlaybackEngine::prepareSynth() { post({Cmd::Prepare, 0, 0, nullptr, 0}); }
void PlaybackEngine::stop() { post({Cmd::Stop, 0, 0, nullptr, 0}); }
void PlaybackEngine::unload() { post({Cmd::Unload, 0, 0, nullptr, 0}); }
void PlaybackEngine::togglePause() { post({Cmd::TogglePause, 0, 0, nullptr, 0}); }
void PlaybackEngine::seekBy(int32_t deltaMs) { post({Cmd::SeekBy, deltaMs, 0, nullptr, 0}); }
void PlaybackEngine::setOutput(OutputKind o, int txPin) { post({Cmd::SetOutput, (int32_t)o, txPin, nullptr, 0}); }
void PlaybackEngine::setEmulator(int e) { post({Cmd::SetEmulator, e, 0, nullptr, 0}); }
void PlaybackEngine::setVolumeModel(int m) { post({Cmd::SetVolumeModel, m, 0, nullptr, 0}); }
void PlaybackEngine::setSampleRate(uint32_t r) { post({Cmd::SetSampleRate, (int32_t)r, 0, nullptr, 0}); }
void PlaybackEngine::setBank(const uint8_t* d, size_t n, bool owned) { post({Cmd::SetBank, owned, 0, d, n}); }
void PlaybackEngine::setVolume(uint8_t v) { post({Cmd::SetVolume, v, 0, nullptr, 0}); }
void PlaybackEngine::setLooping(bool on) { post({Cmd::SetLooping, on, 0, nullptr, 0}); }
void PlaybackEngine::runBenchmark() { post({Cmd::Benchmark, 0, 0, nullptr, 0}); }

PlaybackEngine::Status PlaybackEngine::status() const {
    portENTER_CRITICAL(&mux_);
    Status s = status_;
    portEXIT_CRITICAL(&mux_);
    return s;
}

size_t PlaybackEngine::benchResults(BenchResult* out, size_t max) const {
    portENTER_CRITICAL(&mux_);
    size_t n = benchCount_ < max ? benchCount_ : max;
    memcpy(out, bench_, n * sizeof(BenchResult));
    portEXIT_CRITICAL(&mux_);
    return n;
}

// ---------------------------------------------------------------------------------------
// Synth task
// ---------------------------------------------------------------------------------------

void PlaybackEngine::taskEntry(void* arg) { static_cast<PlaybackEngine*>(arg)->run(); }

void PlaybackEngine::run() {
    // The OPL3 synth and the audio output are started on first use (play / benchmark), so a
    // problem there cannot stop the player from booting.
    if (output_ == OutputKind::ExternalMidi) {
        uart_.begin(txPin_);
        uart_.setVolume(volume_);
    }
    publish();

    for (;;) {
        TickType_t wait = portMAX_DELAY;
        const bool playing = state_ == State::Playing;
        if (playing) wait = (output_ == OutputKind::Opl3) ? 0 : uartStep();

        Command c;
        while (xQueueReceive(queue_, &c, wait) == pdTRUE) {
            handle(c);
            wait = 0;
        }

        if (state_ == State::Playing && output_ == OutputKind::Opl3) renderBlock();
        publish();
    }
}

bool PlaybackEngine::startOpl() {
    audio_.end();
    setStage(Stage::SynthInit, (uint8_t)emulator_);
    Serial.printf("[engine] OPL3 init: emulator %d, %u Hz, free internal %u, largest block %u\n", emulator_,
                  (unsigned)sampleRate_, (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
                  (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL));
    if (!opl_.begin(sampleRate_, emulator_, bank_, bankSize_, volumeModel_)) {
        // A bad bank file from the SD card: fall back to the default bank.
        const BuiltinBank& b = builtinBankAt(0);
        free(ownedBank_);
        ownedBank_ = nullptr;
        bank_ = b.data;
        bankSize_ = b.size;
        if (!opl_.begin(sampleRate_, emulator_, bank_, bankSize_, volumeModel_)) {
            char msg[64];
            snprintf(msg, sizeof(msg), "OPL3 init failed (%u KB free)",
                     (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_8BIT) / 1024));
            setState(State::Error, msg);
            return false;
        }
        setState(state_, "Bank load failed, using default");
    }
    setStage(Stage::AudioInit);
    if (!audio_.begin(sampleRate_, board().speakerOversample, board().synthCore == 0 ? 1 : 0)) {
        opl_.end();
        setState(State::Error, "Audio output init failed");
        return false;
    }
    audio_.setVolume(volume_);
    setStage(Stage::Idle);
    Serial.printf("[engine] OPL3 ready, free internal %u, largest block %u, synth stack left %u\n",
                  (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
                  (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL),
                  (unsigned)uxTaskGetStackHighWaterMark(nullptr));
    return true;
}

void PlaybackEngine::setState(State s, const char* message) {
    state_ = s;
    if (s == State::Playing)
        setStage(output_ == OutputKind::Opl3 ? Stage::Playing : Stage::ExternalMidi, (uint8_t)emulator_);
    else if (s != State::Benchmark)
        setStage(Stage::Idle);
    portENTER_CRITICAL(&mux_);
    status_.state = s;
    strlcpy(status_.message, message ? message : "", sizeof(status_.message));
    status_.serial++;
    portEXIT_CRITICAL(&mux_);
}

void PlaybackEngine::publish() {
    const uint64_t song = nowSongUs();
    const uint32_t pos = seq_.loaded() ? (uint32_t)(seq_.position(song) / 1000) : 0;
    const uint32_t len = (uint32_t)(seq_.lengthUs() / 1000);
    const int emuIndex = emulatorIndexOf(emulator_);
    const char* emu = (output_ == OutputKind::Opl3 && emuIndex >= 0) ? emulatorAt(emuIndex).name : "";
    portENTER_CRITICAL(&mux_);
    status_.positionMs = pos;
    status_.lengthMs = len;
    status_.cpuLoad = (uint8_t)(loadAvg_ > 255 ? 255 : loadAvg_);
    status_.cpuPeak = (uint8_t)(loadPeak_ > 255 ? 255 : loadPeak_);
    status_.underruns = audio_.underruns();
    status_.output = output_;
    status_.sampleRate = sampleRate_;
    status_.emulatorName = emu;
    memcpy(status_.title, seq_.title(), sizeof(status_.title));
    status_.title[sizeof(status_.title) - 1] = 0;
    portEXIT_CRITICAL(&mux_);
}

uint64_t PlaybackEngine::nowSongUs() const {
    if (output_ == OutputKind::Opl3) return samplePos_ * 1000000ull / sampleRate_;
    if (state_ == State::Paused) return (uint64_t)(pausedAtUs_ - uartStartUs_);
    if (state_ != State::Playing) return 0;
    return (uint64_t)(esp_timer_get_time() - uartStartUs_);
}

void PlaybackEngine::setSongUs(uint64_t us) {
    tailFrames_ = 0;
    samplePos_ = us * sampleRate_ / 1000000ull;
    const int64_t now = esp_timer_get_time();
    uartStartUs_ = now - (int64_t)us;
    pausedAtUs_ = now;
}

void PlaybackEngine::stopPlayback(State newState) {
    sink()->allNotesOff();
    if (output_ == OutputKind::Opl3) audio_.flush();
    loadAvg_ = loadPeak_ = 0;
    tailFrames_ = 0;
    setState(newState);
}

// Re-send the MIDI state for the current position, after the synth was rebuilt or switched.
void PlaybackEngine::resync() {
    if (!seq_.loaded() || (state_ != State::Playing && state_ != State::Paused)) return;
    const uint64_t pos = seq_.position(nowSongUs());
    setSongUs(seq_.seek(pos, *sink()));
}

void PlaybackEngine::handle(const Command& c) {
    switch (c.cmd) {
    case Cmd::Play: {
        // A newer song was already requested (keys pressed quickly): skip loading this one.
        Command next;
        if (xQueuePeek(queue_, &next, 0) == pdTRUE && next.cmd == Cmd::Play) {
            delete (SmfSource*)c.ptr;
            break;
        }
        if (state_ == State::Playing || state_ == State::Paused) stopPlayback(State::Idle);
        // Scanning a large file from the SD card takes a moment: let the UI say so.
        setState(State::Loading);
        publish();
        seq_.unload();
        delete song_;
        song_ = (SmfSource*)c.ptr;
        if (output_ == OutputKind::Opl3 && !opl_.ready() && !startOpl()) return;
        const SmfSequencer::LoadError err = seq_.load(*song_);
        switch (err) {
        case SmfSequencer::LoadError::None: break;
        case SmfSequencer::LoadError::NotMidi: setState(State::Error, "Not a MIDI file"); return;
        case SmfSequencer::LoadError::Unsupported: setState(State::Error, "SMF format 2 not supported"); return;
        case SmfSequencer::LoadError::Corrupt: setState(State::Error, "Corrupt MIDI file"); return;
        case SmfSequencer::LoadError::NoMemory: setState(State::Error, "Not enough memory"); return;
        }
        seq_.setLooping(looping_);
        if (output_ == OutputKind::Opl3) {
            audio_.rearm();  // the gap between songs is not an underrun
            audio_.resetStats();
        }
        setSongUs(seq_.seek(0, *sink()));
        loadAvg_ = loadPeak_ = 0;
        setState(State::Playing);
        break;
    }
    case Cmd::Stop:
        if (state_ == State::Playing || state_ == State::Paused) stopPlayback(State::Idle);
        seq_.rewind();
        setSongUs(0);
        break;
    case Cmd::Unload:
        if (state_ == State::Playing || state_ == State::Paused) stopPlayback(State::Idle);
        seq_.unload();
        delete song_;
        song_ = nullptr;
        setSongUs(0);
        setState(State::Idle);
        break;
    case Cmd::TogglePause:
        if (state_ == State::Playing) {
            pausedAtUs_ = esp_timer_get_time();
            if (output_ == OutputKind::ExternalMidi) uart_.allNotesOff();
            setState(State::Paused);
        } else if (state_ == State::Paused) {
            uartStartUs_ += esp_timer_get_time() - pausedAtUs_;
            audio_.rearm();
            setState(State::Playing);
        } else if ((state_ == State::Idle || state_ == State::Ended) && seq_.loaded()) {
            setSongUs(seq_.seek(0, *sink()));
            setState(State::Playing);
        }
        break;
    case Cmd::SeekBy: {
        if (state_ != State::Playing && state_ != State::Paused) break;
        int64_t pos = (int64_t)seq_.position(nowSongUs()) + (int64_t)c.a * 1000;
        if (pos < 0) pos = 0;
        if (pos >= (int64_t)seq_.lengthUs()) pos = seq_.lengthUs() > 1000000 ? seq_.lengthUs() - 1000000 : 0;
        const bool paused = state_ == State::Paused;
        if (output_ == OutputKind::Opl3) audio_.flush();
        setSongUs(seq_.seek((uint64_t)pos, *sink()));
        if (paused) pausedAtUs_ = esp_timer_get_time();
        break;
    }
    case Cmd::SetOutput: {
        OutputKind o = (OutputKind)c.a;
        if (o == output_ && c.b == txPin_) break;
        sink()->allNotesOff();
        if (output_ == OutputKind::Opl3) {
            audio_.end();
            opl_.end();  // frees the emulator memory while the external synth is used
        } else {
            uart_.end();
        }
        const uint64_t pos = seq_.loaded() ? seq_.position(nowSongUs()) : 0;
        output_ = o;
        txPin_ = c.b;
        if (output_ == OutputKind::Opl3) {
            if ((state_ == State::Playing || state_ == State::Paused) && !startOpl()) return;
        } else {
            uart_.begin(txPin_);
            uart_.setVolume(volume_);
        }
        if (state_ == State::Playing || state_ == State::Paused) {
            setSongUs(seq_.seek(pos, *sink()));
            if (state_ == State::Paused) pausedAtUs_ = esp_timer_get_time();
        }
        break;
    }
    case Cmd::SetEmulator:
        emulator_ = c.a;
        if (opl_.ready()) {
            opl_.setEmulator(emulator_);
            resync();
        }
        loadAvg_ = loadPeak_ = 0;
        break;
    case Cmd::SetVolumeModel:
        volumeModel_ = c.a;
        if (opl_.ready()) opl_.setVolumeModel(volumeModel_);
        break;
    case Cmd::SetSampleRate:
        if ((uint32_t)c.a == sampleRate_) break;
        if (output_ == OutputKind::Opl3 && opl_.ready()) {
            const uint64_t pos = seq_.loaded() ? seq_.position(nowSongUs()) : 0;
            sampleRate_ = (uint32_t)c.a;
            if (!startOpl()) return;
            if (state_ == State::Playing || state_ == State::Paused) setSongUs(seq_.seek(pos, opl_));
        } else {
            sampleRate_ = (uint32_t)c.a;
        }
        if (state_ != State::Playing && state_ != State::Paused) setSongUs(0);
        break;
    case Cmd::SetBank:
        free(ownedBank_);
        ownedBank_ = c.a ? (uint8_t*)c.ptr : nullptr;
        bank_ = c.ptr;
        bankSize_ = c.size;
        if (opl_.ready()) {
            if (!opl_.loadBank(bank_, bankSize_)) {
                // Fall back to the default bank so the synth stays usable.
                const BuiltinBank& b = builtinBankAt(0);
                free(ownedBank_);
                ownedBank_ = nullptr;
                bank_ = b.data;
                bankSize_ = b.size;
                opl_.loadBank(bank_, bankSize_);
                setState(state_, "Bank load failed, using default");
            }
            opl_.setVolumeModel(volumeModel_);
            resync();
        }
        break;
    case Cmd::SetVolume:
        volume_ = (uint8_t)c.a;
        if (output_ == OutputKind::Opl3)
            audio_.setVolume(volume_);
        else
            uart_.setVolume(volume_);
        break;
    case Cmd::SetLooping:
        looping_ = c.a != 0;
        seq_.setLooping(looping_);
        break;
    case Cmd::Benchmark:
        benchmark();
        break;
    case Cmd::Prepare:
        if (output_ == OutputKind::Opl3 && !opl_.ready()) startOpl();
        prepareCount_ = prepareCount_ + 1;
        break;
    }
}

// ---------------------------------------------------------------------------------------
// OPL3 rendering: events are applied with sample accuracy inside each block.
// ---------------------------------------------------------------------------------------

void PlaybackEngine::renderBlock() {
    int16_t* buf = audio_.nextBuffer();
    const size_t frames = AudioOut::kBlockFrames;
    const int64_t t0 = esp_timer_get_time();

    size_t done = 0;
    bool ended = false;
    while (done < frames) {
        size_t n = frames - done;
        if (tailFrames_ == 0) {
            const uint64_t now = samplePos_ * 1000000ull / sampleRate_;
            const uint64_t next = seq_.dispatchUntil(now, opl_);
            if (next == SmfSequencer::kEnd) {
                tailFrames_ = sampleRate_ * 3 / 2;  // let release tails ring out
            } else {
                // First sample at or after the next event.
                const uint64_t nextSample = (next * sampleRate_ + 999999ull) / 1000000ull;
                if (nextSample > samplePos_ && nextSample - samplePos_ < n) n = (size_t)(nextSample - samplePos_);
                if (nextSample <= samplePos_) n = 1;  // rounding: advance one sample
            }
        }
        if (tailFrames_ > 0) {
            if (n > tailFrames_) n = tailFrames_;
            tailFrames_ -= n;
            if (tailFrames_ == 0) ended = true;
        }
        opl_.render(buf + done * 2, n);
        done += n;
        samplePos_ += n;
        if (ended) break;
    }
    if (done < frames) memset(buf + done * 2, 0, (frames - done) * 2 * sizeof(int16_t));

    const int64_t elapsed = esp_timer_get_time() - t0;
    const float budgetUs = (float)frames * 1000000.0f / (float)sampleRate_;
    const float load = (float)elapsed * 100.0f / budgetUs;
    loadAvg_ = loadAvg_ == 0 ? load : loadAvg_ * 0.9f + load * 0.1f;
    const uint32_t nowMs = millis();
    if (load > loadPeak_ || nowMs - peakResetAt_ > 3000) {
        loadPeak_ = load;
        peakResetAt_ = nowMs;
    }

    const uint32_t xrunsBefore = audio_.underruns();
    audio_.submit(frames);
    if (audio_.underruns() != xrunsBefore)
        Serial.printf("[audio] xrun %u: block rendered in %u ms (%u%% of real time)\n", (unsigned)audio_.underruns(),
                      (unsigned)(elapsed / 1000), (unsigned)load);

    // Overloaded: the speaker queue never blocks us, so give the idle task a chance to run
    // (otherwise the task watchdog resets the board).
    if (load > 90.0f) vTaskDelay(1);

    if (ended) setState(State::Ended);
}

// ---------------------------------------------------------------------------------------
// External MIDI: events are paced in real time. Returns how long to wait for the next one.
// ---------------------------------------------------------------------------------------

TickType_t PlaybackEngine::uartStep() {
    const uint64_t now = nowSongUs();
    const uint64_t next = seq_.dispatchUntil(now, uart_);
    if (next == SmfSequencer::kEnd) {
        setState(State::Ended);
        return 0;
    }
    // Always block at least one tick so lower-priority tasks (and the idle task the
    // watchdog checks) get to run, even for dense controller streams.
    const uint64_t waitUs = next > now ? next - now : 0;
    const TickType_t ticks = (TickType_t)(waitUs / 1000 / portTICK_PERIOD_MS);
    return ticks > 0 ? ticks : 1;
}

// ---------------------------------------------------------------------------------------
// Benchmark: render a dense passage on every compiled-in emulator and time it.
// ---------------------------------------------------------------------------------------

void PlaybackEngine::benchmark() {
    if (state_ == State::Playing || state_ == State::Paused) stopPlayback(State::Idle);
    const OutputKind prevOutput = output_;
    if (output_ != OutputKind::Opl3) {
        uart_.allNotesOff();
        uart_.end();
        output_ = OutputKind::Opl3;
    }
    if (!opl_.ready() && !startOpl()) {
        if (prevOutput != OutputKind::Opl3) {
            output_ = prevOutput;
            uart_.begin(txPin_);
            uart_.setVolume(volume_);
        }
        return;
    }
    setState(State::Benchmark, "Benchmark running");
    portENTER_CRITICAL(&mux_);
    benchCount_ = 0;
    portEXIT_CRITICAL(&mux_);
    benchProgress_ = 0;

    // 8 melodic channels x 2 notes + drums: about the full 18-voice 2-op polyphony.
    static const uint8_t kPrograms[8] = {0, 48, 61, 19, 25, 33, 89, 80};
    int16_t* buf = audio_.nextBuffer();
    const size_t blockFrames = AudioOut::kBlockFrames;
    const uint32_t totalFrames = sampleRate_ * 3;

    for (size_t e = 0; e < emulatorCount() && e < kMaxBenchResults; ++e) {
        const int emu = emulatorAt(e).id;
        setStage(Stage::Benchmark, (uint8_t)emu);
        opl_.setEmulator(emu);
        opl_.resetState();
        for (uint8_t ch = 0; ch < 8; ++ch) {
            opl_.shortMessage(0xC0 | ch, kPrograms[ch], 0);
            opl_.shortMessage(0xB0 | ch, 7, 100);
        }

        int64_t busyUs = 0;
        uint32_t frames = 0;
        uint32_t nextTrigger = 0;
        uint8_t step = 0;
        while (frames < totalFrames) {
            const int64_t t0 = esp_timer_get_time();
            if (frames >= nextTrigger) {  // retrigger notes every ~0.25 s to keep envelopes busy
                for (uint8_t ch = 0; ch < 8; ++ch) {
                    const uint8_t root = 48 + ch * 3 + (step & 3) * 2;
                    opl_.shortMessage(0x80 | ch, root, 0);
                    opl_.shortMessage(0x80 | ch, root + 7, 0);
                    const uint8_t newRoot = 48 + ch * 3 + ((step + 1) & 3) * 2;
                    opl_.shortMessage(0x90 | ch, newRoot, 100);
                    opl_.shortMessage(0x90 | ch, newRoot + 7, 90);
                }
                opl_.shortMessage(0x99, (step & 1) ? 38 : 36, 110);
                opl_.shortMessage(0x99, 42, 90);
                ++step;
                nextTrigger += sampleRate_ / 4;
            }
            opl_.render(buf, blockFrames);
            busyUs += esp_timer_get_time() - t0;
            frames += blockFrames;
            vTaskDelay(1);  // keep the watchdog fed; not part of the measurement
        }
        opl_.allNotesOff();

        const float audioUs = (float)frames * 1000000.0f / (float)sampleRate_;
        const BenchResult r{emu, (float)busyUs * 100.0f / audioUs};
        portENTER_CRITICAL(&mux_);
        bench_[benchCount_++] = r;
        portEXIT_CRITICAL(&mux_);
        benchProgress_ = (uint8_t)(e + 1);
        Serial.printf("[bench] %-18s %6.1f%% of real time @ %u Hz\n", emulatorAt(e).name, r.loadPercent,
                      (unsigned)sampleRate_);
    }

    opl_.setEmulator(emulator_);
    opl_.resetState();
    if (prevOutput != OutputKind::Opl3) {
        audio_.end();
        opl_.end();
        output_ = prevOutput;
        uart_.begin(txPin_);
        uart_.setVolume(volume_);
    }
    setState(State::Idle, "Benchmark done");
}

}  // namespace m5mp
