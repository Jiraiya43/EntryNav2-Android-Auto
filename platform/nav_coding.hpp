// Copyright (c) 2026 Jiraiya43
// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Whether the car has BMW's factory navigation, read in its coding the way BMW's CarPlay reads it.
//
// CARPLAY (software 202111011321) decides at start whether to power the GPS receiver itself (SetGPSOn @0x1be7f0): it
// reads the persistence key "coding/NAVIGATION" (pclKeyReadData(0, key, 0, 0, buffer, 100): the public database, the
// same one iDrive reads its own coding blocks from, libhmicoding's CPclBinaryStream), takes byte 9, low nibble: the
// navigation variant. 1, 2, 4, 6, 7 and 9 (mask 0x2D6 @0x1bea64) are a car whose navigation already powers the
// receiver ("= GPS ALREADY ON ="); any other value is a car without BMW navigation ("= Navi Invalid =", "= GPS Power
// ON ="), where CARPLAY switches the receiver on through the DSP's GPIO 3 (SUP_AUDIO_DSP 0xF3.03). Nothing here writes
// anything: the receiver is CARPLAY's business. Such a car may have no GPS antenna at all (#265), and the driver may
// then prefer the phone's GPS (the menu's box), never chosen for them.
//
// The iDrive app reads the key inside iDrive (hmiapp/idrive_coding.cpp) and writes the variant to
// contract::kNavigationFile; the service logs it at start (evo_gps.hpp) and aa-supervisor --compat shows it. Only that
// nibble is kept, never the rest of the block. Pure: no I/O. tests/test_evo_sdr.cpp.
#ifndef ENTRY_AAD_PLATFORM_NAV_CODING_HPP
#define ENTRY_AAD_PLATFORM_NAV_CODING_HPP

#include <stdint.h>
#include <string.h>

namespace aa {

const char kNavigationCodingKey[] = "coding/NAVIGATION";
const int kNavigationCodingRead = 100;      // bytes asked, as CARPLAY asks
const int kNavigationVariantByte = 9;       // its low nibble
const unsigned kFactoryNavigation = 0x2D6;  // variants 1, 2, 4, 6, 7, 9

// The variant in a block as pclKeyReadData returned it (size: what it read, or its negative error); -1 when the read
// failed or the block is too short.
inline int navigationVariant(const uint8_t* block, int size) {
    return block && size > kNavigationVariantByte ? block[kNavigationVariantByte] & 0x0F : -1;
}

// True for a variant CARPLAY takes as BMW's factory navigation.
inline bool factoryNavigation(int variant) {
    return variant >= 0 && variant <= 15 && ((kFactoryNavigation >> variant) & 1) != 0;
}

// The file's line: the variant in decimal, 0 to 15, an end of line allowed; false otherwise (variant unchanged).
inline bool parseNavigationVariant(const char* text, int& variant) {
    if (!text) {
        return false;
    }
    const size_t len = strcspn(text, "\r\n");
    if (len < 1 || len > 2 || text[0] < '0' || text[0] > '9' || (len == 2 && (text[1] < '0' || text[1] > '9'))) {
        return false;
    }
    const int value = len == 1 ? text[0] - '0' : (text[0] - '0') * 10 + (text[1] - '0');
    if (value > 15 || (len == 2 && text[0] == '0')) {
        return false;
    }
    variant = value;
    return true;
}

}  // namespace aa

#endif  // ENTRY_AAD_PLATFORM_NAV_CODING_HPP
