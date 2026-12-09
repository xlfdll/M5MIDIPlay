// SPDX-License-Identifier: GPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Xlfdll Workstation
#include "BoardConfig.h"

namespace m5mp {

#if defined(M5MP_BOARD_CARDPUTER_ADV)

// Grove port: G2 (yellow) / G1 (white). Unit Synth listens on the yellow line.
static const int8_t kTxPins[] = {2, 1};
static const BoardConfig kBoard = {
    "Cardputer ADV", 44100, 1, 0, true, kTxPins, sizeof(kTxPins), "Grove",
};

#elif defined(M5MP_BOARD_FIRE)

// Port B: G26 (yellow) / G36 (input only, unusable for TX). Port C (G16/G17) is taken by
// PSRAM on the Fire and Port A (G21/G22) is the internal I2C bus.
static const int8_t kTxPins[] = {26};
static const BoardConfig kBoard = {
    "Fire", 32000, 2, 0, false, kTxPins, sizeof(kTxPins), "Port B",
};

#else
#error "Define M5MP_BOARD_CARDPUTER_ADV or M5MP_BOARD_FIRE"
#endif

const BoardConfig& board() { return kBoard; }

}  // namespace m5mp
