// SPDX-License-Identifier: GPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Xlfdll Workstation
#pragma once

#include <stddef.h>
#include <stdint.h>

#include <atomic>
#include <memory>
#include <vector>

#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>

#include "MidiSink.h"
#include "SmfSource.h"

namespace m5mp {

// Standard MIDI File (format 0/1, plus RIFF RMID wrapper) sequencer.
//
// Events are read from an SmfSource through a small cache per track, so a song can be
// streamed from the SD card while it plays: per-song memory is about 16 KB whatever the file
// size, which keeps large songs playable on boards without PSRAM.
//
// For a slow source (the SD card) each track has two buffers: the synth plays from one while
// a background task reads the next part of the track into the other. A slow card read then
// delays only the read-ahead, which is seconds ahead, never the audio.
//
// Time is "song time" in microseconds and only ever increases while playing; looping keeps
// adding to it. position() maps it back to the position inside the song.
class SmfSequencer {
public:
    static constexpr uint64_t kEnd = UINT64_MAX;

    enum class LoadError { None, NotMidi, Unsupported, Corrupt, NoMemory };

    SmfSequencer() = default;
    SmfSequencer(const SmfSequencer&) = delete;
    SmfSequencer& operator=(const SmfSequencer&) = delete;

    // source must stay valid until unload() or the next load(). Not owned.
    LoadError load(SmfSource& source);
    void unload();
    bool loaded() const { return !tracks_.empty(); }

    void rewind();

    // Send every event due at or before songUs to the sink. Returns the song time of the
    // next pending event, or kEnd once the song has finished (and looping is off).
    uint64_t dispatchUntil(uint64_t songUs, IMidiSink& sink);

    // Jump to a position inside the song: controllers, programs and pitch bend are chased
    // so the song sounds right from there. Returns the new song time.
    uint64_t seek(uint64_t positionUs, IMidiSink& sink);

    // Loop the song. Uses the CC111 loop start (RPG Maker convention) when the song has one.
    void setLooping(bool on) { looping_ = on; }

    uint64_t lengthUs() const { return lengthUs_; }
    uint64_t position(uint64_t songUs) const;
    const char* title() const { return title_; }
    uint16_t trackCount() const { return (uint16_t)tracks_.size(); }

    // Per-channel note-on velocity peaks for the UI meters. The UI decays them.
    volatile uint8_t activity[16] = {};

private:
    struct Track {
        uint32_t pos;  // file offsets
        uint32_t end;
        uint64_t nextTick;
        uint16_t cache;  // index of this track's read cache
        uint8_t runningStatus;
        bool done;
    };
    // A buffer is owned by the synth task (Idle, or the one being played from) unless it is
    // Pending/Busy: then the read-ahead task owns it until it is Ready.
    enum BufState : uint8_t { Idle, Pending, Busy, Ready };
    struct Buf {
        uint32_t start = 0;  // file offset of the first cached byte
        uint32_t len = 0;
        std::atomic<uint8_t> state{Idle};
    };
    struct Cache {
        Buf buf[2];
        uint8_t cur = 0;  // the buffer the synth reads from
    };

    struct Snapshot {
        std::vector<Track> tracks;
        uint64_t tick = 0;
        double us = 0;
        double usPerTick = 0;
        bool valid = false;
    };

    struct ChannelChase {
        uint32_t ccSet[4];
        uint8_t cc[128];
        uint8_t program;  // 0xFF: none
        uint8_t pressure;  // 0xFF: none
        uint16_t bend;  // 0xFFFF: none
        uint8_t rpnMsb, rpnLsb;
        uint8_t bendRangeMsb, bendRangeLsb;  // 0xFF: none
        void clear();
    };

    enum class Mode { Play, Scan, Chase };

    LoadError loadImpl(SmfSource& source);
    int nextTrack() const;
    bool readByte(Track& t, uint8_t& b);
    bool readBytes(Track& t, uint8_t* dst, uint32_t n);
    bool readVarLen(Track& t, uint32_t& value);
    void readDelta(Track& t);
    void processEvent(Track& t, IMidiSink* sink, Mode mode);
    void chaseMessage(uint8_t status, uint8_t d1, uint8_t d2);
    void emitChase(IMidiSink& sink);
    void scan();
    uint8_t* bufMem(size_t cache, int b) { return &cacheMem_[((size_t)cache * bufCount_ + b) * cacheSize_]; }
    bool refill(Track& t);
    size_t lockedRead(uint32_t offset, uint8_t* dst, uint32_t n);
    void requestAhead(size_t cache, uint32_t from, uint32_t end);
    void releaseCaches();
    static void readAheadEntry(void* arg);
    void readAheadLoop();

    SmfSource* src_ = nullptr;
    std::vector<uint8_t> cacheMem_;
    std::unique_ptr<Cache[]> caches_;
    size_t cacheCount_ = 0;
    uint32_t cacheSize_ = 0;
    uint8_t bufCount_ = 1;   // 2 with read-ahead
    bool prefetch_ = false;  // read ahead only while playing, not while scanning or seeking
    SemaphoreHandle_t ioLock_ = nullptr;  // source reads, and the caches against the read-ahead task
    TaskHandle_t readAheadTask_ = nullptr;
    std::vector<uint8_t> scratch_;  // SysEx and meta event bodies
    std::vector<Track> tracks_;
    std::vector<Track> initialTracks_;
    uint16_t division_ = 96;
    double usPerTick_ = 0;
    double initialUsPerTick_ = 0;
    uint64_t curTick_ = 0;
    double curUs_ = 0;           // position inside the song
    double loopOffsetUs_ = 0;    // song time minus position
    uint64_t lengthUs_ = 0;
    bool smpte_ = false;
    bool looping_ = false;
    bool hasLoopPoint_ = false;
    bool pendingLoopMark_ = false;
    Snapshot loopStart_;
    ChannelChase* chase_ = nullptr;
    char title_[48] = {};
};

}  // namespace m5mp
