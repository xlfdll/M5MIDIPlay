// SPDX-License-Identifier: GPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Xlfdll Workstation
#include "Banks.h"

// Files listed in board_build.embed_files (platformio.ini) are linked in as binary blobs.
#define M5MP_EMBEDDED(sym)                                       \
    extern const uint8_t _binary_##sym##_start[] asm("_binary_" #sym "_start"); \
    extern const uint8_t _binary_##sym##_end[] asm("_binary_" #sym "_end");

M5MP_EMBEDDED(data_banks_fatman_2op_wopl)
M5MP_EMBEDDED(data_banks_fatman_4op_wopl)
M5MP_EMBEDDED(data_banks_dmxopl3_wopl)

namespace m5mp {

namespace {

#define M5MP_BANK(label, sym) \
    {label, _binary_##sym##_start, (size_t)(_binary_##sym##_end - _binary_##sym##_start)}

// The Fat Man's General MIDI set is what the Windows 9x OPL3 FM driver used (MIT license).
const BuiltinBank kBanks[] = {
    M5MP_BANK("Win9x FM (Fat Man 2-op)", data_banks_fatman_2op_wopl),
    M5MP_BANK("Fat Man 4-op", data_banks_fatman_4op_wopl),
    M5MP_BANK("DMXOPL3 (Sneakernets)", data_banks_dmxopl3_wopl),
};

}  // namespace

size_t builtinBankCount() { return sizeof(kBanks) / sizeof(kBanks[0]); }
const BuiltinBank& builtinBankAt(size_t index) { return kBanks[index < builtinBankCount() ? index : 0]; }

}  // namespace m5mp
