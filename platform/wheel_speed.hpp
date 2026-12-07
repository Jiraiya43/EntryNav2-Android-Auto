// Copyright (c) 2026 Jiraiya43
// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The car's wheel speed as one CarSpeed2 status gives it (Vehicle 0x05.00, read by platform/car_vehicle.hpp).

// BMW's CarPlay gives the iPhone the car's own speed with its position (the PASCD sentence): CARPLAY (software
// 202111011321) keeps the last CarSpeed2 status (onCarSpeed2StatusCallback @0x18d1c4) and every 100 ms (navTimPascd
// @0x1c0d4c) converts it: value / 64 (a fixed-point conversion, 6 bits) * 1000 / 3600, so the status is in 1/64 km/h,
// sent in m/s; 0xFFFF is no value. How the fixes use it: evo_gps.hpp (StandstillHold). Pure: no I/O.
#ifndef ENTRY_AAD_PLATFORM_WHEEL_SPEED_HPP
#define ENTRY_AAD_PLATFORM_WHEEL_SPEED_HPP

#include <stdint.h>

namespace evo {

const uint16_t kCarSpeedInvalid = 0xFFFF;  // CarSpeed2's "no value"
// A speed older than this says nothing: a block gone silent must never hold the position of a moving car.
const uint32_t kWheelSpeedFreshMs = 1000;

// One CarSpeed2 status as the controller reader's thread received it.
struct WheelSpeed {
    uint16_t raw;   // 1/64 km/h; kCarSpeedInvalid: the car does not know it
    uint32_t atMs;  // evo::monoMs() when it came
    bool seen;      // a status came
    WheelSpeed() : raw(kCarSpeedInvalid), atMs(0), seen(false) {}
    WheelSpeed(uint16_t value, uint32_t ms) : raw(value), atMs(ms), seen(true) {}
    // A valid speed that came less than kWheelSpeedFreshMs before nowMs. A status stored on the other thread just
    // after nowMs was read counts as fresh.
    bool fresh(uint32_t nowMs) const {
        const int32_t age = static_cast<int32_t>(nowMs - atMs);
        const int32_t limit = static_cast<int32_t>(kWheelSpeedFreshMs);
        return seen && raw != kCarSpeedInvalid && age > -limit && age < limit;
    }
    double kmh() const { return raw / 64.0; }
    double mps() const { return raw / 64.0 / 3.6; }
};

}  // namespace evo

#endif  // ENTRY_AAD_PLATFORM_WHEEL_SPEED_HPP
