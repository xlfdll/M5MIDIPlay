// SPDX-License-Identifier: GPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Xlfdll Workstation
#pragma once

#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <freertos/task.h>
#include <stddef.h>
#include <stdint.h>

#include "../app/Settings.h"
#include "../midi/SmfSequencer.h"
#include "../out/UartMidiSink.h"
#include "../synth/OplSynthSink.h"
#include "AudioOut.h"

namespace m5mp {

// Owns the sequencer, the MIDI sinks and the audio output, and runs them in a dedicated
// FreeRTOS task. The UI talks to it only through queued commands and status snapshots,
// so nothing in the synth path needs locking.
class PlaybackEngine {
public:
    enum class State : uint8_t { Idle, Loading, Playing, Paused, Ended, Error, Benchmark };

    struct Status {
        State state = State::Idle;
        uint32_t positionMs = 0;
        uint32_t lengthMs = 0;
        uint8_t cpuLoad = 0;  // percent of real time spent rendering (OPL3 only)
        uint8_t cpuPeak = 0;
        uint32_t underruns = 0;
        OutputKind output = OutputKind::Opl3;
        uint32_t sampleRate = 0;
        char title[48] = {};
        char message[64] = {};
        const char* emulatorName = "";
        uint32_t serial = 0;  // increments on every state change
    };

    static constexpr size_t kMaxBenchResults = 8;
    struct BenchResult {
        int emulator;
        float loadPercent;  // < 100: real time capable
    };

    bool begin(const Settings& settings);

    // Commands (asynchronous). play() takes ownership of a heap buffer (freed with free()).
    // Takes ownership of song (also when the command cannot be queued).
    bool play(SmfSource* song);
    // Start the OPL3 synth now (if it is the output) so it claims its memory before a song
    // file is read. prepareCount() changes once the request has been handled.
    void prepareSynth();
    uint32_t prepareCount() const { return prepareCount_; }
    void stop();
    // Stop and free the song data (to make room before loading a large file).
    void unload();
    void togglePause();
    void seekBy(int32_t deltaMs);
    void setOutput(OutputKind output, int txPin);
    void setEmulator(int emulator);
    void setVolumeModel(int model);
    void setSampleRate(uint32_t rate);
    // ownedData: freed by the engine after loading; otherwise must stay valid (flash).
    void setBank(const uint8_t* data, size_t size, bool ownedData);
    void setVolume(uint8_t volume);
    void setLooping(bool on);
    void runBenchmark();

    Status status() const;
    const volatile uint8_t* activity() const { return seq_.activity; }
    size_t benchResults(BenchResult* out, size_t max) const;
    uint8_t benchProgress() const { return benchProgress_; }  // emulators finished
    bool synthReady() const { return opl_.ready(); }            // OPL3 synth allocated

private:
    enum class Cmd : uint8_t {
        Play, Stop, Unload, TogglePause, SeekBy, SetOutput, SetEmulator, SetVolumeModel, SetSampleRate,
        SetBank, SetVolume, SetLooping, Benchmark, Prepare
    };
    struct Command {
        Cmd cmd;
        int32_t a;
        int32_t b;
        const uint8_t* ptr;
        size_t size;
    };

    static void taskEntry(void* arg);
    void run();
    bool post(const Command& c);
    void handle(const Command& c);

    bool startOpl();
    void stopPlayback(State newState);
    void renderBlock();
    TickType_t uartStep();
    void resync();
    uint64_t nowSongUs() const;
    void setSongUs(uint64_t us);
    void benchmark();

    void setState(State s, const char* message = nullptr);
    void publish();

    IMidiSink* sink() { return output_ == OutputKind::Opl3 ? (IMidiSink*)&opl_ : (IMidiSink*)&uart_; }

    QueueHandle_t queue_ = nullptr;
    TaskHandle_t task_ = nullptr;

    SmfSequencer seq_;
    OplSynthSink opl_;
    UartMidiSink uart_{Serial1};
    AudioOut audio_;

    // Synth-task state
    OutputKind output_ = OutputKind::Opl3;
    int emulator_ = 0;
    int volumeModel_ = 0;
    uint32_t sampleRate_ = 44100;
    uint8_t volume_ = 160;
    int txPin_ = -1;
    bool looping_ = false;
    const uint8_t* bank_ = nullptr;  // builtin bank kept for re-creating the synth
    size_t bankSize_ = 0;
    uint8_t* ownedBank_ = nullptr;
    SmfSource* song_ = nullptr;
    volatile uint32_t prepareCount_ = 0;
    State state_ = State::Idle;
    uint64_t samplePos_ = 0;     // OPL3: song time in samples
    int64_t uartStartUs_ = 0;    // external: esp_timer time of song time 0
    int64_t pausedAtUs_ = 0;
    uint32_t tailFrames_ = 0;    // keep rendering after the last event so notes can release
    float loadAvg_ = 0;
    float loadPeak_ = 0;
    uint32_t peakResetAt_ = 0;

    // Shared with the UI
    mutable portMUX_TYPE mux_ = portMUX_INITIALIZER_UNLOCKED;
    Status status_;
    BenchResult bench_[kMaxBenchResults] = {};
    size_t benchCount_ = 0;
    volatile uint8_t benchProgress_ = 0;
};

}  // namespace m5mp
