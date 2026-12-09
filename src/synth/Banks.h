// SPDX-License-Identifier: GPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Xlfdll Workstation
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace m5mp {

// FM instrument banks (WOPL format) built into the firmware. More banks can be put on the
// SD card in /banks/*.wopl (OPL3 Bank Editor can convert most other bank formats to WOPL).
struct BuiltinBank {
    const char* name;
    const uint8_t* data;
    size_t size;
};

size_t builtinBankCount();
const BuiltinBank& builtinBankAt(size_t index);

}  // namespace m5mp
