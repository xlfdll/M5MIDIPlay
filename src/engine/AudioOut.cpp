// SPDX-License-Identifier: GPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Xlfdll Workstation
#include "AudioOut.h"

#include <M5Unified.h>
#include <esp_heap_caps.h>

namespace m5mp {

namespace {
constexpr uint8_t kChannel = 0;
}

bool AudioOut::begin(uint32_t sampleRate, uint8_t oversample, uint8_t speakerCore) {
    end();
    for (auto& b : buffers_) {
        // Internal RAM: the I2S/DAC path reads these while the synth writes the next one.
        b = (int16_t*)heap_caps_malloc(kBlockFrames * 2 * sizeof(int16_t), MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
        if (!b) {
            end();
            return false;
        }
    }

    auto cfg = M5.Speaker.config();
    cfg.sample_rate = sampleRate * (oversample ? oversample : 1);
    cfg.task_pinned_core = speakerCore;
    cfg.task_priority = 3;
    cfg.dma_buf_len = 256;
    cfg.dma_buf_count = 8;
    M5.Speaker.config(cfg);
    if (!M5.Speaker.begin()) {
        end();
        return false;
    }
    M5.Speaker.setChannelVolume(kChannel, 255);

    rate_ = sampleRate;
    index_ = 0;
    submitted_ = 0;
    underruns_ = 0;
    running_ = true;
    return true;
}

void AudioOut::end() {
    if (running_) {
        M5.Speaker.stop();
        M5.Speaker.end();
        running_ = false;
    }
    for (auto& b : buffers_) {
        if (b) heap_caps_free(b);
        b = nullptr;
    }
}

void AudioOut::submit(size_t frames) {
    if (!running_) return;
    // Nothing queued while we were rendering: the listener heard a gap.
    if (submitted_ > kBuffers && M5.Speaker.isPlaying(kChannel) == 0) ++underruns_;
    // With an explicit channel playRaw() waits for a free queue slot.
    while (!M5.Speaker.playRaw(buffers_[index_], frames * 2, rate_, true, 1, kChannel, false)) vTaskDelay(1);
    ++submitted_;
    index_ = (index_ + 1) % kBuffers;
}

void AudioOut::flush() {
    if (running_) M5.Speaker.stop(kChannel);
    submitted_ = 0;
}

void AudioOut::setVolume(uint8_t volume) { M5.Speaker.setVolume(volume); }

}  // namespace m5mp
