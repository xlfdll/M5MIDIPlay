// SPDX-License-Identifier: GPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Xlfdll Workstation
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace m5mp {

// Streams rendered PCM to the board speaker / headphone output through M5Unified.
// Single producer (the synth task). Rotates through kBuffers buffers so the one being
// filled is never still queued in the speaker driver.
class AudioOut {
public:
    // The speaker queues one block behind the one playing, so the next block must be ready
    // within one block time: 2048 frames = 46 ms at 44.1 kHz of slack for slow SD reads.
    static constexpr size_t kBlockFrames = 2048;
    static constexpr size_t kBuffers = 3;

    bool begin(uint32_t sampleRate, uint8_t oversample, uint8_t speakerCore);
    void end();
    bool running() const { return running_; }
    uint32_t sampleRate() const { return rate_; }

    // Buffer to render the next block into (kBlockFrames stereo frames).
    int16_t* nextBuffer() { return buffers_[index_]; }
    // Queue the buffer returned by nextBuffer(). Blocks while the queue is full.
    void submit(size_t frames);

    // Drop everything queued (stop / seek) and restart underrun detection.
    void flush();
    // Restart underrun detection after a deliberate gap (pause).
    void rearm() { submitted_ = 0; }
    // Start counting underruns from zero (a new song).
    void resetStats() { underruns_ = 0; }

    void setVolume(uint8_t volume);
    uint32_t underruns() const { return underruns_; }

private:
    int16_t* buffers_[kBuffers] = {};
    size_t index_ = 0;
    uint32_t rate_ = 0;
    uint32_t underruns_ = 0;
    uint32_t submitted_ = 0;
    bool running_ = false;
};

}  // namespace m5mp
