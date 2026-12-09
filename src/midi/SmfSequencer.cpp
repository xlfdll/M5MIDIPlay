// SPDX-License-Identifier: GPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Xlfdll Workstation
#include "SmfSequencer.h"

#include <math.h>
#include <string.h>

#include <new>

#include <Arduino.h>
#include <esp_timer.h>

#include "../app/InternalRam.h"

namespace m5mp {

namespace {

// Read cache per track: whole SD sectors, about kCacheBudget per buffer set (two sets with
// read-ahead). Songs with very many tracks fall back to smaller, unaligned pieces to bound
// memory.
constexpr uint32_t kSector = 512;
constexpr uint32_t kCacheBudget = 8192;
constexpr uint32_t kMaxTrackCache = 2048;
constexpr uint32_t kMaxSectorTracks = 24;  // up to 24 KB of cache with read-ahead
constexpr uint32_t kSmallTrackCache = 128;
constexpr uint32_t kSlowReadUs = 20000;    // log reads slower than this
constexpr uint32_t kReadAheadStack = 4096;
constexpr UBaseType_t kReadAheadPriority = 2;  // above the UI loop, below the speaker task
// SysEx messages longer than this are skipped (bulk dumps; GM/GS/XG resets are tiny).
constexpr uint32_t kMaxSysEx = 512;

uint32_t be32(const uint8_t* p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }
uint16_t be16(const uint8_t* p) { return (uint16_t)(p[0] << 8 | p[1]); }
uint32_t le32(const uint8_t* p) { return (uint32_t)p[3] << 24 | (uint32_t)p[2] << 16 | (uint32_t)p[1] << 8 | p[0]; }

bool readAt(SmfSource& src, size_t off, uint8_t* dst, size_t n) { return src.read(off, dst, n) == n; }

}  // namespace

void SmfSequencer::ChannelChase::clear() {
    memset(ccSet, 0, sizeof(ccSet));
    memset(cc, 0, sizeof(cc));
    program = 0xFF;
    pressure = 0xFF;
    bend = 0xFFFF;
    rpnMsb = rpnLsb = 0x7F;
    bendRangeMsb = bendRangeLsb = 0xFF;
}

SmfSequencer::LoadError SmfSequencer::load(SmfSource& src) {
    PreferInternalRam ram;  // the read caches are used for every event
    try {
        LoadError e = loadImpl(src);
        if (e != LoadError::None) unload();
        return e;
    } catch (const std::bad_alloc&) {
        unload();
        return LoadError::NoMemory;
    }
}

SmfSequencer::LoadError SmfSequencer::loadImpl(SmfSource& src) {
    unload();
    const size_t fileSize = src.size();
    uint8_t hdr[14];

    // Unwrap a RIFF RMID file to the SMF inside its "data" chunk.
    size_t base = 0, limit = fileSize;
    if (fileSize >= 12 && readAt(src, 0, hdr, 12) && memcmp(hdr, "RIFF", 4) == 0 && memcmp(hdr + 8, "RMID", 4) == 0) {
        bool found = false;
        size_t off = 12;
        while (off + 8 <= fileSize && readAt(src, off, hdr, 8)) {
            size_t len = le32(hdr + 4);
            if (len > fileSize - off - 8) len = fileSize - off - 8;  // truncated or bogus length
            if (memcmp(hdr, "data", 4) == 0) {
                base = off + 8;
                limit = base + len;
                found = true;
                break;
            }
            off += 8 + len + (len & 1);
        }
        if (!found) return LoadError::NotMidi;
    }
    if (limit - base < 14 || !readAt(src, base, hdr, 14) || memcmp(hdr, "MThd", 4) != 0) return LoadError::NotMidi;

    const uint32_t hdrLen = be32(hdr + 4);
    if (hdrLen < 6 || hdrLen > limit - base - 8) return LoadError::Corrupt;
    const uint16_t format = be16(hdr + 8);
    const uint16_t division = be16(hdr + 12);
    if (format > 1) return LoadError::Unsupported;  // format 2 (independent patterns) is very rare
    if (division == 0) return LoadError::Corrupt;

    if (division & 0x8000) {
        int fps = -(int8_t)(division >> 8);
        int tpf = division & 0xFF;
        if (fps <= 0 || tpf == 0) return LoadError::Corrupt;
        double realFps = (fps == 29) ? 29.97 : fps;
        smpte_ = true;
        usPerTick_ = 1000000.0 / (realFps * tpf);
    } else {
        smpte_ = false;
        usPerTick_ = 500000.0 / division;  // 120 BPM until the first tempo event
    }
    division_ = division;

    // Collect MTrk chunks, tolerating truncated files and unknown chunks.
    size_t off = base + 8 + hdrLen;
    while (off + 8 <= limit) {
        uint8_t ch[8];
        if (!readAt(src, off, ch, 8)) break;
        const size_t len = be32(ch + 4);
        const size_t avail = limit - (off + 8);
        const size_t use = len < avail ? len : avail;
        if (memcmp(ch, "MTrk", 4) == 0 && use > 0 && initialTracks_.size() < 0xFFFF) {
            Track t{(uint32_t)(off + 8), (uint32_t)(off + 8 + use), 0, (uint16_t)initialTracks_.size(), 0, false};
            initialTracks_.push_back(t);
        }
        if (len >= avail) break;
        off += 8 + len;
    }
    if (initialTracks_.empty()) return LoadError::Corrupt;

    const uint32_t trackCount = (uint32_t)initialTracks_.size();
    uint32_t per = (kCacheBudget / trackCount) / kSector * kSector;
    if (per > kMaxTrackCache) per = kMaxTrackCache;
    if (per < kSector) per = trackCount <= kMaxSectorTracks ? kSector : kSmallTrackCache;
    const uint8_t bufCount = src.slow() ? 2 : 1;
    std::vector<uint8_t> mem((size_t)per * bufCount * trackCount, 0);
    std::unique_ptr<Cache[]> caches(new Cache[trackCount]);
    scratch_.assign(kMaxSysEx, 0);

    if (!ioLock_) {
        ioLock_ = xSemaphoreCreateMutex();
        if (!ioLock_) return LoadError::NoMemory;
    }
    if (bufCount == 2 && !readAheadTask_) {
        // On the other core: the read-ahead task mostly waits for the card.
        const BaseType_t core = 1 - xPortGetCoreID();
        if (xTaskCreatePinnedToCore(readAheadEntry, "readahead", kReadAheadStack, this, kReadAheadPriority,
                                    &readAheadTask_, core) != pdPASS) {
            readAheadTask_ = nullptr;
            return LoadError::NoMemory;
        }
    }
    xSemaphoreTake(ioLock_, portMAX_DELAY);
    cacheSize_ = per;
    bufCount_ = bufCount;
    cacheMem_.swap(mem);
    caches_.swap(caches);
    cacheCount_ = trackCount;
    src_ = &src;
    xSemaphoreGive(ioLock_);

    for (Track& t : initialTracks_) readDelta(t);
    initialUsPerTick_ = usPerTick_;
    tracks_ = initialTracks_;
    scan();
    rewind();
    return LoadError::None;
}

void SmfSequencer::unload() {
    tracks_.clear();
    tracks_.shrink_to_fit();
    initialTracks_.clear();
    initialTracks_.shrink_to_fit();
    loopStart_ = Snapshot();
    releaseCaches();
    scratch_.clear();
    scratch_.shrink_to_fit();
    lengthUs_ = 0;
    hasLoopPoint_ = false;
    title_[0] = 0;
}

void SmfSequencer::rewind() {
    tracks_ = initialTracks_;
    curTick_ = 0;
    curUs_ = 0;
    loopOffsetUs_ = 0;
    usPerTick_ = initialUsPerTick_;
    for (auto& a : activity) a = 0;
}

uint64_t SmfSequencer::position(uint64_t songUs) const {
    double p = (double)songUs - loopOffsetUs_;
    if (p < 0) p = 0;
    if (p > (double)lengthUs_) p = (double)lengthUs_;
    return (uint64_t)p;
}

int SmfSequencer::nextTrack() const {
    int best = -1;
    uint64_t bestTick = UINT64_MAX;
    for (size_t i = 0; i < tracks_.size(); ++i) {
        const Track& t = tracks_[i];
        if (!t.done && t.nextTick < bestTick) {
            bestTick = t.nextTick;
            best = (int)i;
        }
    }
    return best;
}

// One byte of the track, through its cache. False at the end of the track or on a read error.
bool SmfSequencer::readByte(Track& t, uint8_t& b) {
    if (t.pos >= t.end || !src_) return false;
    Cache& c = caches_[t.cache];
    const Buf* buf = &c.buf[c.cur];
    if (t.pos < buf->start || t.pos - buf->start >= buf->len) {
        if (!refill(t)) return false;
        buf = &c.buf[c.cur];
    }
    b = bufMem(t.cache, c.cur)[t.pos - buf->start];
    ++t.pos;
    return true;
}

// Makes the track's current buffer cover t.pos: switches to the read-ahead buffer when it
// already holds the data, otherwise reads it now.
bool SmfSequencer::refill(Track& t) {
    Cache& c = caches_[t.cache];
    if (bufCount_ == 2) {
        Buf& other = c.buf[c.cur ^ 1];
        for (;;) {
            uint8_t st = other.state.load(std::memory_order_acquire);
            if (st == Busy) {  // being read right now: it is probably the part we need
                vTaskDelay(1);
                continue;
            }
            if (st == Pending) {  // not started: take it back
                if (!other.state.compare_exchange_strong(st, Idle, std::memory_order_acquire)) continue;
                break;
            }
            if (st == Ready) {
                other.state.store(Idle, std::memory_order_relaxed);
                if (t.pos >= other.start && t.pos - other.start < other.len) {
                    c.cur ^= 1;
                    // Read the part after it into the buffer just finished with.
                    requestAhead(t.cache, other.start + other.len, t.end);
                    return true;
                }
            }
            break;
        }
    }

    // Whole sectors (cacheSize_ is a multiple of the alignment), so the file system reads
    // them straight from the card. Bytes outside the track are never used.
    Buf& cur = c.buf[c.cur];
    const uint32_t align = cacheSize_ < kSector ? cacheSize_ : kSector;
    cur.start = t.pos - t.pos % align;
    cur.len = (uint32_t)lockedRead(cur.start, bufMem(t.cache, c.cur), cacheSize_);
    if (t.pos - cur.start >= cur.len) {
        cur.len = 0;
        return false;
    }
    if (bufCount_ == 2) requestAhead(t.cache, cur.start + cur.len, t.end);
    return true;
}

size_t SmfSequencer::lockedRead(uint32_t offset, uint8_t* dst, uint32_t n) {
    xSemaphoreTake(ioLock_, portMAX_DELAY);
    const int64_t t0 = esp_timer_get_time();
    const size_t got = src_ ? src_->read(offset, dst, n) : 0;
    const int64_t us = esp_timer_get_time() - t0;
    xSemaphoreGive(ioLock_);
    if (us > kSlowReadUs && bufCount_ == 2 && prefetch_)
        Serial.printf("[sd] synth waited %u ms for %u bytes at %u\n", (unsigned)(us / 1000), (unsigned)n,
                      (unsigned)offset);
    return got;
}

// Queue a background read of the track from `from` into the buffer not in use.
void SmfSequencer::requestAhead(size_t cache, uint32_t from, uint32_t end) {
    if (!prefetch_ || from >= end || !readAheadTask_) return;
    Cache& c = caches_[cache];
    Buf& b = c.buf[c.cur ^ 1];
    if (b.state.load(std::memory_order_acquire) != Idle) return;
    b.start = from;
    b.len = 0;
    b.state.store(Pending, std::memory_order_release);
    xTaskNotifyGive(readAheadTask_);
}

void SmfSequencer::releaseCaches() {
    // Holding the lock: the read-ahead task is not in the middle of a read into them.
    if (ioLock_) xSemaphoreTake(ioLock_, portMAX_DELAY);
    src_ = nullptr;
    caches_.reset();
    cacheCount_ = 0;
    cacheMem_.clear();
    cacheMem_.shrink_to_fit();
    bufCount_ = 1;
    if (ioLock_) xSemaphoreGive(ioLock_);
}

void SmfSequencer::readAheadEntry(void* arg) { static_cast<SmfSequencer*>(arg)->readAheadLoop(); }

void SmfSequencer::readAheadLoop() {
    for (;;) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        // The lock is taken per track, so a read the synth has to do itself waits for at
        // most one background read.
        for (size_t i = 0;; ++i) {
            xSemaphoreTake(ioLock_, portMAX_DELAY);
            if (i >= cacheCount_ || !src_ || bufCount_ != 2) {
                xSemaphoreGive(ioLock_);
                break;
            }
            for (int b = 0; b < 2; ++b) {
                Buf& buf = caches_[i].buf[b];
                uint8_t expected = Pending;
                if (!buf.state.compare_exchange_strong(expected, Busy, std::memory_order_acquire)) continue;
                const int64_t t0 = esp_timer_get_time();
                buf.len = (uint32_t)src_->read(buf.start, bufMem(i, b), cacheSize_);
                const int64_t us = esp_timer_get_time() - t0;
                buf.state.store(Ready, std::memory_order_release);
                if (us > kSlowReadUs)
                    Serial.printf("[sd] read-ahead took %u ms (track %u), audio unaffected\n", (unsigned)(us / 1000),
                                  (unsigned)i);
            }
            xSemaphoreGive(ioLock_);
        }
    }
}

bool SmfSequencer::readBytes(Track& t, uint8_t* dst, uint32_t n) {
    for (uint32_t i = 0; i < n; ++i)
        if (!readByte(t, dst[i])) return false;
    return true;
}

bool SmfSequencer::readVarLen(Track& t, uint32_t& value) {
    value = 0;
    for (int i = 0; i < 4; ++i) {
        uint8_t b;
        if (!readByte(t, b)) return false;
        value = (value << 7) | (b & 0x7F);
        if (!(b & 0x80)) return true;
    }
    return false;
}

void SmfSequencer::readDelta(Track& t) {
    uint32_t delta;
    if (t.pos >= t.end || !readVarLen(t, delta)) {
        t.done = true;
        return;
    }
    t.nextTick += delta;
}

void SmfSequencer::processEvent(Track& t, IMidiSink* sink, Mode mode) {
    uint8_t status;
    if (!readByte(t, status)) {
        t.done = true;
        return;
    }
    if (!(status & 0x80)) {
        --t.pos;  // a data byte: running status, read it again below
        status = t.runningStatus;
        if (status < 0x80) {
            t.done = true;  // data byte without status: corrupt track
            return;
        }
    }

    if (status < 0xF0) {
        t.runningStatus = status;
        const int n = ((status & 0xE0) == 0xC0) ? 1 : 2;
        uint8_t d[2] = {0, 0};
        if (!readBytes(t, d, (uint32_t)n)) {
            t.done = true;
            return;
        }
        const uint8_t d1 = d[0] & 0x7F;
        const uint8_t d2 = d[1] & 0x7F;
        const uint8_t type = status & 0xF0;

        switch (mode) {
        case Mode::Play:
            if (type == 0x90 && d2 > 0) {
                uint8_t ch = status & 0x0F;
                if (d2 > activity[ch]) activity[ch] = d2;
            }
            sink->shortMessage(status, d1, d2);
            break;
        case Mode::Chase:
            if (type != 0x80 && type != 0x90 && type != 0xA0) chaseMessage(status, d1, d2);
            break;
        case Mode::Scan:
            if (type == 0xB0 && d1 == 111 && !hasLoopPoint_) pendingLoopMark_ = true;
            break;
        }
        return;
    }

    if (status == 0xF0 || status == 0xF7) {
        uint32_t len;
        if (!readVarLen(t, len) || len > t.end - t.pos) {
            t.done = true;
            return;
        }
        if (mode == Mode::Scan || len > scratch_.size()) {
            t.pos += len;  // not needed, or too long to send (bulk dump)
            return;
        }
        if (!readBytes(t, scratch_.data(), len)) {
            t.done = true;
            return;
        }
        if (status == 0xF0)
            sink->sysEx(scratch_.data(), len);
        else if (mode == Mode::Play)
            sink->rawBytes(scratch_.data(), len);
        return;
    }

    if (status == 0xFF) {
        uint8_t type;
        uint32_t len;
        if (!readByte(t, type) || !readVarLen(t, len) || len > t.end - t.pos) {
            t.done = true;
            return;
        }
        switch (type) {
        case 0x2F:  // end of track
            t.done = true;
            return;
        case 0x51:  // tempo
            if (len >= 3) {
                uint8_t b[3];
                const uint32_t start = t.pos;
                if (!readBytes(t, b, 3)) {
                    t.done = true;
                    return;
                }
                t.pos = start;
                uint32_t tempo = (uint32_t)b[0] << 16 | (uint32_t)b[1] << 8 | b[2];
                if (tempo > 0 && !smpte_) usPerTick_ = (double)tempo / division_;
            }
            break;
        case 0x03:  // sequence / track name: title from the first track
            if (mode == Mode::Scan && &t == &tracks_[0] && title_[0] == 0) {
                // Non-ASCII titles are usually Shift-JIS or Latin-1, which the UI fonts
                // cannot show: leave the title empty and let the UI use the file name.
                const uint32_t start = t.pos;
                size_t n = 0;
                for (uint32_t i = 0; i < len && n + 1 < sizeof(title_); ++i) {
                    uint8_t c;
                    if (!readByte(t, c)) break;
                    if (c >= 0x80) {
                        n = 0;
                        break;
                    }
                    if (c >= 0x20 && c < 0x7F) title_[n++] = (char)c;
                }
                while (n > 0 && title_[n - 1] == ' ') --n;
                title_[n] = 0;
                t.pos = start;
            }
            break;
        default:
            break;
        }
        t.pos += len;
        return;
    }

    // 0xF1..0xFE do not belong in a file: treat the track as corrupt.
    t.done = true;
}

void SmfSequencer::scan() {
    prefetch_ = false;
    rewind();
    hasLoopPoint_ = false;
    pendingLoopMark_ = false;
    loopStart_ = Snapshot();
    title_[0] = 0;

    // Pass 1: length, title and the tick of the first CC111 loop start.
    uint64_t loopTick = 0;
    for (;;) {
        int i = nextTrack();
        if (i < 0) break;
        Track& t = tracks_[i];
        curUs_ += (double)(t.nextTick - curTick_) * usPerTick_;
        curTick_ = t.nextTick;
        processEvent(t, nullptr, Mode::Scan);
        if (!t.done) readDelta(t);
        if (pendingLoopMark_) {
            pendingLoopMark_ = false;
            hasLoopPoint_ = true;
            loopTick = curTick_;
        }
    }
    lengthUs_ = (uint64_t)curUs_;
    if (!hasLoopPoint_) return;

    // Pass 2: snapshot before the first event of the loop tick, so events on other tracks
    // at that same tick are replayed on every loop.
    rewind();
    for (;;) {
        int i = nextTrack();
        if (i < 0 || tracks_[i].nextTick >= loopTick) break;
        Track& t = tracks_[i];
        curUs_ += (double)(t.nextTick - curTick_) * usPerTick_;
        curTick_ = t.nextTick;
        processEvent(t, nullptr, Mode::Scan);
        if (!t.done) readDelta(t);
    }
    loopStart_.tracks = tracks_;
    loopStart_.tick = curTick_;
    loopStart_.us = curUs_;
    loopStart_.usPerTick = usPerTick_;
    loopStart_.valid = true;
}

uint64_t SmfSequencer::dispatchUntil(uint64_t songUs, IMidiSink& sink) {
    prefetch_ = true;
    for (;;) {
        int i = nextTrack();
        if (i < 0) {
            if (!looping_) return kEnd;
            double endUs = curUs_;
            if (hasLoopPoint_ && loopStart_.valid) {
                tracks_ = loopStart_.tracks;
                curTick_ = loopStart_.tick;
                curUs_ = loopStart_.us;
                usPerTick_ = loopStart_.usPerTick;
            } else {
                tracks_ = initialTracks_;
                curTick_ = 0;
                curUs_ = 0;
                usPerTick_ = initialUsPerTick_;
            }
            if (endUs - curUs_ < 1000.0) return kEnd;  // nothing to loop
            loopOffsetUs_ += endUs - curUs_;
            continue;
        }
        Track& t = tracks_[i];
        double evUs = curUs_ + (double)(t.nextTick - curTick_) * usPerTick_;
        double evSong = evUs + loopOffsetUs_;
        if (evSong > (double)songUs) return (uint64_t)ceil(evSong);
        curUs_ = evUs;
        curTick_ = t.nextTick;
        processEvent(t, &sink, Mode::Play);
        if (!t.done) readDelta(t);
    }
}

void SmfSequencer::chaseMessage(uint8_t status, uint8_t d1, uint8_t d2) {
    ChannelChase& c = chase_[status & 0x0F];
    switch (status & 0xF0) {
    case 0xB0:
        switch (d1) {
        case 101: c.rpnMsb = d2; break;
        case 100: c.rpnLsb = d2; break;
        case 99:
        case 98: c.rpnMsb = c.rpnLsb = 0x7F; break;  // NRPN: not chased
        case 6:
            if (c.rpnMsb == 0 && c.rpnLsb == 0) c.bendRangeMsb = d2;
            break;
        case 38:
            if (c.rpnMsb == 0 && c.rpnLsb == 0) c.bendRangeLsb = d2;
            break;
        case 121: {  // reset all controllers: keeps bank, volume, pan and effect depths (GM RP-15)
            static const uint8_t kKeep[] = {0, 32, 7, 10, 91, 93};
            uint32_t keep[4] = {};
            for (uint8_t n : kKeep) keep[n >> 5] |= 1u << (n & 31);
            for (int k = 0; k < 4; ++k) c.ccSet[k] &= keep[k];
            c.pressure = 0xFF;
            c.bend = 0xFFFF;
            break;
        }
        default:
            if (d1 < 120) {
                c.cc[d1] = d2;
                c.ccSet[d1 >> 5] |= 1u << (d1 & 31);
            }
            break;
        }
        break;
    case 0xC0: c.program = d1; break;
    case 0xD0: c.pressure = d1; break;
    case 0xE0: c.bend = (uint16_t)(d1 | (d2 << 7)); break;
    default: break;
    }
}

void SmfSequencer::emitChase(IMidiSink& sink) {
    for (uint8_t ch = 0; ch < 16; ++ch) {
        const ChannelChase& c = chase_[ch];
        const uint8_t cc = 0xB0 | ch;
        auto isSet = [&](uint8_t n) { return (c.ccSet[n >> 5] >> (n & 31)) & 1u; };
        if (isSet(0)) sink.shortMessage(cc, 0, c.cc[0]);
        if (isSet(32)) sink.shortMessage(cc, 32, c.cc[32]);
        if (c.program != 0xFF) sink.shortMessage(0xC0 | ch, c.program, 0);
        for (uint8_t n = 1; n < 120; ++n) {
            if (n == 32 || n == 6 || n == 38 || (n >= 96 && n <= 101)) continue;
            if (isSet(n)) sink.shortMessage(cc, n, c.cc[n]);
        }
        if (c.bendRangeMsb != 0xFF) {
            sink.shortMessage(cc, 101, 0);
            sink.shortMessage(cc, 100, 0);
            sink.shortMessage(cc, 6, c.bendRangeMsb);
            if (c.bendRangeLsb != 0xFF) sink.shortMessage(cc, 38, c.bendRangeLsb);
            sink.shortMessage(cc, 101, 127);
            sink.shortMessage(cc, 100, 127);
        }
        if (c.pressure != 0xFF) sink.shortMessage(0xD0 | ch, c.pressure, 0);
        if (c.bend != 0xFFFF) sink.shortMessage(0xE0 | ch, c.bend & 0x7F, c.bend >> 7);
    }
}

uint64_t SmfSequencer::seek(uint64_t positionUs, IMidiSink& sink) {
    prefetch_ = false;
    rewind();
    sink.resetState();
    if (positionUs == 0) return 0;

    chase_ = new (std::nothrow) ChannelChase[16];
    if (!chase_) return 0;
    for (int ch = 0; ch < 16; ++ch) chase_[ch].clear();

    for (;;) {
        int i = nextTrack();
        if (i < 0) break;
        Track& t = tracks_[i];
        double evUs = curUs_ + (double)(t.nextTick - curTick_) * usPerTick_;
        if (evUs >= (double)positionUs) break;  // events at the target play normally
        curUs_ = evUs;
        curTick_ = t.nextTick;
        processEvent(t, &sink, Mode::Chase);
        if (!t.done) readDelta(t);
    }
    emitChase(sink);
    delete[] chase_;
    chase_ = nullptr;
    return positionUs < lengthUs_ ? positionUs : lengthUs_;
}

}  // namespace m5mp
