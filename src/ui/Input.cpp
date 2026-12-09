// SPDX-License-Identifier: GPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Xlfdll Workstation
#include "Input.h"

#include <Arduino.h>

#if defined(M5MP_BOARD_CARDPUTER_ADV)
#include <M5Cardputer.h>
#else
#include <M5Unified.h>
#endif

namespace m5mp {

namespace {
constexpr uint32_t kRepeatDelayMs = 400;
constexpr uint32_t kRepeatRateMs = 90;
}  // namespace

#if defined(M5MP_BOARD_CARDPUTER_ADV)

// Cardputer keyboard. The arrow keys are the ; . , / keys (Fn arrows also work).
//   ; .  up/down       , /  left/right (seek, change value, page)
//   Enter ok           Backspace or `  back
//   Space play/pause   x stop      [ ] or p n  previous/next song
//   - =  volume        s settings  Tab now playing   h help

namespace {
bool repeatable(Action a) {
    return a == Action::Up || a == Action::Down || a == Action::Left || a == Action::Right ||
           a == Action::VolUp || a == Action::VolDown;
}

uint16_t lastKey = 0;
uint32_t pressedAt = 0;
uint32_t repeatedAt = 0;

Action keyToAction(uint16_t k) {
    switch (k) {
    case ';': return Action::Up;
    case '.': return Action::Down;
    case ',': return Action::Left;
    case '/': return Action::Right;
    case 0x100 | KEY_ENTER: return Action::Ok;
    case 0x100 | KEY_BACKSPACE:
    case '`': return Action::Back;
    case ' ': return Action::PlayPause;
    case 'x': return Action::Stop;
    case ']':
    case 'n': return Action::Next;
    case '[':
    case 'p': return Action::Prev;
    case '=': return Action::VolUp;
    case '-': return Action::VolDown;
    case 's': return Action::Settings;
    case 0x100 | KEY_TAB: return Action::NowPlaying;
    case 'h': return Action::Help;
    default: return Action::None;
    }
}

uint16_t currentKey() {
    auto& ks = M5Cardputer.Keyboard.keysState();
    if (ks.enter) return 0x100 | KEY_ENTER;
    if (ks.del) return 0x100 | KEY_BACKSPACE;
    if (ks.tab) return 0x100 | KEY_TAB;
    if (ks.space) return ' ';
    for (char c : ks.word) {
        if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
        if (keyToAction((uint8_t)c) != Action::None) return (uint8_t)c;
    }
    return 0;
}
}  // namespace

void Input::begin() {}

Action Input::poll(Screen) {
    const uint16_t key = M5Cardputer.Keyboard.isPressed() ? currentKey() : 0;
    const uint32_t now = millis();
    if (key != lastKey) {
        lastKey = key;
        pressedAt = repeatedAt = now;
        return key ? keyToAction(key) : Action::None;
    }
    if (!key) return Action::None;
    Action a = keyToAction(key);
    if (repeatable(a) && now - pressedAt >= kRepeatDelayMs && now - repeatedAt >= kRepeatRateMs) {
        repeatedAt = now;
        return a;
    }
    return Action::None;
}

#elif defined(M5MP_BOARD_FIRE)

// Fire: three buttons, meaning depends on the screen.
//   Lists (browser, settings): A/C up/down (hold to scroll), B ok, hold B back
//   Player: A/C volume -/+, B play/pause, hold A/C previous/next, hold B back

namespace {
uint32_t repeatedAt = 0;

Action repeatHeld(m5::Button_Class& btn, Action a) {
    const uint32_t now = millis();
    if (btn.wasClicked()) return a;
    if (btn.pressedFor(kRepeatDelayMs) && now - repeatedAt >= kRepeatRateMs) {
        repeatedAt = now;
        return a;
    }
    return Action::None;
}
}  // namespace

void Input::begin() {
    M5.BtnA.setHoldThresh(600);
    M5.BtnB.setHoldThresh(600);
    M5.BtnC.setHoldThresh(600);
}

Action Input::poll(Screen screen) {
    if (screen == Screen::Player) {
        if (M5.BtnA.wasHold()) return Action::Prev;
        if (M5.BtnC.wasHold()) return Action::Next;
        if (M5.BtnB.wasHold()) return Action::Back;
        if (M5.BtnA.wasClicked()) return Action::VolDown;
        if (M5.BtnC.wasClicked()) return Action::VolUp;
        if (M5.BtnB.wasClicked()) return Action::PlayPause;
        return Action::None;
    }
    if (M5.BtnB.wasHold()) return Action::Back;
    if (M5.BtnB.wasClicked()) return screen == Screen::Settings ? Action::Right : Action::Ok;
    Action a = repeatHeld(M5.BtnA, Action::Up);
    if (a != Action::None) return a;
    return repeatHeld(M5.BtnC, Action::Down);
}

#endif

}  // namespace m5mp
