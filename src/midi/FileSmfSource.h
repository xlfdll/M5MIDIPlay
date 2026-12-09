// SPDX-License-Identifier: GPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Xlfdll Workstation
#pragma once

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include "SmfSource.h"

namespace m5mp {

// Streams a MIDI file from the SD card while it plays: memory use is only the sequencer's
// small per-track caches, whatever the file size. Used on boards without PSRAM, where the
// SD card has its own SPI bus (the synth task reads it while the UI draws).
//
// Uses POSIX I/O rather than Arduino's File: File goes through stdio, whose 4 KB buffer is
// thrown away on every seek, so each small per-track read pulled a whole 4 KB from the card.
// The sequencer reads whole 512-byte sectors, which FATFS copies straight from the card.
class FileSmfSource : public SmfSource {
public:
    // vfsPath: the path including the SD mount point, e.g. "/sd/MIDI/song.mid".
    explicit FileSmfSource(const char* vfsPath) {
        fd_ = open(vfsPath, O_RDONLY);
        if (fd_ >= 0) {
            struct stat st;
            if (fstat(fd_, &st) == 0 && st.st_size > 0) {
                size_ = (size_t)st.st_size;
            } else {
                const off_t end = lseek(fd_, 0, SEEK_END);
                size_ = end > 0 ? (size_t)end : 0;
            }
        }
    }
    ~FileSmfSource() override {
        if (fd_ >= 0) close(fd_);
    }
    FileSmfSource(const FileSmfSource&) = delete;
    FileSmfSource& operator=(const FileSmfSource&) = delete;

    bool ok() const { return fd_ >= 0 && size_ > 0; }
    size_t size() const override { return size_; }
    bool slow() const override { return true; }
    size_t read(size_t offset, uint8_t* dst, size_t n) override {
        if (fd_ < 0 || offset >= size_) return 0;
        if (pos_ != offset) {
            if (lseek(fd_, (off_t)offset, SEEK_SET) != (off_t)offset) {
                pos_ = (size_t)-1;
                return 0;
            }
            pos_ = offset;
        }
        size_t got = 0;
        while (got < n) {
            const ssize_t r = ::read(fd_, dst + got, n - got);
            if (r <= 0) break;
            got += (size_t)r;
        }
        pos_ += got;
        return got;
    }

private:
    int fd_ = -1;
    size_t size_ = 0;
    size_t pos_ = 0;  // current file position, to skip redundant seeks
};

}  // namespace m5mp
