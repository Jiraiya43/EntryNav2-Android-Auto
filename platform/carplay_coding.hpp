// Copyright (c) 2026 Jiraiya43
// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Whether BMW's CarPlay is activated in this car, as iDrive knows it: without it, nobody serves the source behind
// CarPlay's sound routes, and the service may serve it at once (platform/carplay_source.hpp).
//
// iDrive keeps the activation in its registry (CHMISWTService, IDREG_CARPLAY_ENABLED) and hands it to its variant
// server at its own start, before it creates its screens and any app (CHmiMainProcess::init, the unit's software
// 202111011321). Variant 0x9C66 is then that activation, for iDrive's main role only (0x9C41): libhmicoding.so run
// under QEMU says so for each role and value. The iDrive app asks for both (hmiapp/idrive_coding.cpp) and writes
// contract::kCarPlayFile, "on" or "off"; the service reads it at start. Without it, not known. Pure: no I/O.
// tests/test_evo_sdr.cpp.
#ifndef ENTRY_AAD_PLATFORM_CARPLAY_CODING_HPP
#define ENTRY_AAD_PLATFORM_CARPLAY_CODING_HPP

#include <stdint.h>
#include <string.h>

namespace aa {

const unsigned kVariantMainRole = 0x9C41;
const unsigned kVariantCarPlay = 0x9C66;

enum class CarPlayActivation { kUnknown, kOff, kOn };

// What iDrive's two variants say: its other roles never have CarPlay, so they say nothing.
inline CarPlayActivation carPlayActivation(bool mainRole, bool carPlay) {
    if (!mainRole) {
        return CarPlayActivation::kUnknown;
    }
    return carPlay ? CarPlayActivation::kOn : CarPlayActivation::kOff;
}

// The service may serve CarPlay's source: nothing came from it for silentMs since it was read, uptimeMs after the
// unit's start. unitStartsCarPlay: the unit starts BMW's CARPLAY program, which it does only with Wi-Fi.
// - CarPlay activated in such a unit: never, the source is CARPLAY's, late or stopped.
// - Not activated: after a second, or 3 where the program runs all the same. The coding might be wrong, and CARPLAY
// then
//   needs the time to be there: vmostd refuses a source that has an owner. On the reference G20 it had answered within
//   0.6 s of the read at each of 19 starts, from 21 s after the unit's.
// - Otherwise (not known, or activated in a unit without Wi-Fi): not before the unit's first minute either.
inline bool mayServeCarPlaySource(CarPlayActivation a, bool unitStartsCarPlay, uint32_t silentMs, uint32_t uptimeMs) {
    if (unitStartsCarPlay && a == CarPlayActivation::kOn) {
        return false;
    }
    if (silentMs < (unitStartsCarPlay ? 3000u : 1000u)) {
        return false;
    }
    return a == CarPlayActivation::kOff || uptimeMs >= 60000u;
}

// As the file holds it; null when there is nothing to write.
inline const char* carPlayActivationName(CarPlayActivation a) {
    return a == CarPlayActivation::kOn ? "on" : a == CarPlayActivation::kOff ? "off" : nullptr;
}

// The file's line, an end of line allowed; kUnknown for anything else.
inline CarPlayActivation parseCarPlayActivation(const char* text) {
    const size_t len = text ? strcspn(text, "\r\n") : 0;
    if (len == 2 && !strncmp(text, "on", 2)) {
        return CarPlayActivation::kOn;
    }
    if (len == 3 && !strncmp(text, "off", 3)) {
        return CarPlayActivation::kOff;
    }
    return CarPlayActivation::kUnknown;
}

}  // namespace aa

#endif  // ENTRY_AAD_PLATFORM_CARPLAY_CODING_HPP
