// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 lyra XE1POC
// Copyright (c) 2026 David Behnke
// Stubs for the MMDVMHost oracle (test_ysf_mmdvm.cc): the YSF
// classes use CUtils::countBits / bitsToByteBE and the Log() function. The
// CUtils functions are copied from MMDVMHost's Utils.cpp; Log is a no-op
// (the oracle never logs).
//
// From lyra XE1POC's fork (tests/ysf/stubs/mmdvm_stubs.cc, commit a0469917; CREDITS.md). Changed here: countBits is
// left out, since utils_count.cc already gives it to the NXDN test and both link the same objects.
#include "Utils.h"
#include "Log.h"
#include <cstdarg>
#include <cassert>

void CUtils::bitsToByteBE(const bool* bits, unsigned char& byte)
{
    assert(bits != nullptr);

    byte  = bits[0U] ? 0x80U : 0x00U;
    byte |= bits[1U] ? 0x40U : 0x00U;
    byte |= bits[2U] ? 0x20U : 0x00U;
    byte |= bits[3U] ? 0x10U : 0x00U;
    byte |= bits[4U] ? 0x08U : 0x00U;
    byte |= bits[5U] ? 0x04U : 0x00U;
    byte |= bits[6U] ? 0x02U : 0x00U;
    byte |= bits[7U] ? 0x01U : 0x00U;
}

void Log(unsigned int /*level*/, const char* /*fmt*/, ...)
{
}

void LogInitialise(unsigned int /*displayLevel*/, unsigned int /*mqttLevel*/)
{
}

void LogFinalise()
{
}
