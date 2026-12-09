// SPDX-License-Identifier: GPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Xlfdll Workstation
#pragma once

#include <stdint.h>

namespace m5mp {

enum class Action : uint8_t {
    None,
    Up,
    Down,
    Left,       // settings: previous value / player: seek back
    Right,      // settings: next value / player: seek forward
    Ok,
    Back,
    PlayPause,
    Stop,
    Next,
    Prev,
    VolUp,
    VolDown,
    Settings,
    NowPlaying,
    Help,
};

enum class Screen : uint8_t { Browser, Player, Settings, Benchmark, Help };

// Maps board input (Cardputer keyboard, Fire's three buttons) to actions. Fire button
// meaning depends on the current screen, so the screen is passed in.
class Input {
public:
    void begin();
    // Call once per UI loop after M5.update(). Returns at most one action per call.
    Action poll(Screen screen);
};

}  // namespace m5mp
