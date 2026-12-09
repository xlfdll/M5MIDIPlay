// SPDX-License-Identifier: GPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Xlfdll Workstation
#pragma once

#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>

namespace m5mp {

// Random-access bytes of a MIDI file. The sequencer reads through small per-track caches,
// so a source can be a file on the SD card (streamed while playing) or a buffer in memory.
// read() calls never overlap: the sequencer serializes them (its read-ahead task reads
// slow sources in the background).
class SmfSource {
public:
    virtual ~SmfSource() = default;
    virtual size_t size() const = 0;
    // True if a read can take long enough to delay audio (the SD card): the sequencer then
    // reads ahead in the background.
    virtual bool slow() const { return false; }
    // Returns the number of bytes copied (less than n only at the end or on a read error).
    virtual size_t read(size_t offset, uint8_t* dst, size_t n) = 0;
};

// A whole file in memory (PSRAM on the Fire). Takes ownership of a malloc'ed buffer.
class MemorySmfSource : public SmfSource {
public:
    MemorySmfSource(uint8_t* data, size_t size) : data_(data), size_(size) {}
    ~MemorySmfSource() override { free(data_); }
    MemorySmfSource(const MemorySmfSource&) = delete;
    MemorySmfSource& operator=(const MemorySmfSource&) = delete;

    size_t size() const override { return size_; }
    size_t read(size_t offset, uint8_t* dst, size_t n) override {
        if (offset >= size_) return 0;
        if (n > size_ - offset) n = size_ - offset;
        for (size_t i = 0; i < n; ++i) dst[i] = data_[offset + i];
        return n;
    }

private:
    uint8_t* data_;
    size_t size_;
};

}  // namespace m5mp
