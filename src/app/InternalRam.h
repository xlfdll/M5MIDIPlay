// SPDX-License-Identifier: GPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Xlfdll Workstation
#pragma once

#if defined(M5MP_BOARD_FIRE)
#include <esp_heap_caps.h>
#include <sdkconfig.h>
#endif

namespace m5mp {

// While one of these exists, plain malloc/new prefers internal RAM over PSRAM.
//
// On the Fire, blocks over 4 KB normally go to PSRAM. The original ESP32 reaches PSRAM through
// one small cache shared by both cores, so when the UI draws its PSRAM canvas, a synth whose
// working memory is in PSRAM slows down and the audio stutters. Used around the synth's
// allocations; if internal RAM runs out they still fall back to PSRAM. Synth task only.
// No-op on boards without PSRAM.
class PreferInternalRam {
public:
#if defined(M5MP_BOARD_FIRE)
    PreferInternalRam() {
        if (depth_++ == 0) heap_caps_malloc_extmem_enable(kAnySize);
    }
    ~PreferInternalRam() {
        if (--depth_ == 0) heap_caps_malloc_extmem_enable(CONFIG_SPIRAM_MALLOC_ALWAYSINTERNAL);
    }
#else
    PreferInternalRam() = default;
    ~PreferInternalRam() {}  // user-provided: no "unused variable" warning where it does nothing
#endif
    PreferInternalRam(const PreferInternalRam&) = delete;
    PreferInternalRam& operator=(const PreferInternalRam&) = delete;

private:
#if defined(M5MP_BOARD_FIRE)
    // Larger than any allocation the synth makes. Not SIZE_MAX: that value turns off the
    // fallback to PSRAM entirely.
    static constexpr size_t kAnySize = 1024 * 1024;
    static inline int depth_ = 0;
#endif
};

}  // namespace m5mp
