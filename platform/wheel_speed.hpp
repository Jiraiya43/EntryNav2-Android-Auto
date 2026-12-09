// Copyright (c) 2026 Jiraiya43
// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The car's wheel speed as one CarSpeed2 status gives it (Vehicle 0x05.00, read by platform/car_vehicle.hpp).

// BMW's CarPlay gives the iPhone the car's own speed with its position (the PASCD sentence): CARPLAY (software
// 202111011321) keeps the last CarSpeed2 status (onCarSpeed2StatusCallback @0x18d1c4) and every 100 ms (navTimPascd
// @0x1c0d4c) converts it: value / 64 (a fixed-point conversion, 6 bits) * 1000 / 3600, so the status is in 1/64 km/h,
// sent in m/s; 0xFFFF is no value. How the fixes use it: evo_gps.hpp (StandstillHold). Pure: no I/O.
//
// CARPLAY never reads the speed (CCarSpeed2::get @0x235b60 has no caller): once the Vehicle block's proxy is up
// (onCarPlayVehicleActivationChangedCallback @0x194b70) it asks the block to notify it of 0x701, 0x621 and 0x228
// (CPxyBase::CNotification::set, never cleared), so the car sends the speed when it changes, and navTimPascd samples
// the last value with no age check while the iPhone takes location information (from StartLocationInformation
// @0x1c47b8 to StopLocationInformation @0x1c4a84 or the session's end). A car that sends the speed only when it
// changes (an M2 F87: 70 s without a value at a stop) thus keeps its 0 for the whole stop. The service keeps the last
// value the same way, however old, while the controller reader's connection holds: CarVehicle forgets it when the
// connection goes or the reader stops. It asks for no notification: the copy of the block and its one read only.
#ifndef ENTRY_AAD_PLATFORM_WHEEL_SPEED_HPP
#define ENTRY_AAD_PLATFORM_WHEEL_SPEED_HPP

#include <stdint.h>

namespace evo {

const uint16_t kCarSpeedInvalid = 0xFFFF;  // CarSpeed2's "no value"
// A 0 the car has not renewed for this long is still kept; the log says so once per stop (evo_gps.hpp: CarGpsFeed).
const uint32_t kWheelSpeedSilentMs = 1000;

// The last CarSpeed2 status as the controller reader's thread received it.
struct WheelSpeed {
    uint16_t raw;   // 1/64 km/h; kCarSpeedInvalid: the car does not know it
    uint32_t atMs;  // evo::monoMs() when it came
    bool seen;      // a status came
    WheelSpeed() : raw(kCarSpeedInvalid), atMs(0), seen(false) {}
    WheelSpeed(uint16_t value, uint32_t ms) : raw(value), atMs(ms), seen(true) {}
    // A speed the car gave, however old (CARPLAY's way): its last status, unless that one says none.
    bool valid() const { return seen && raw != kCarSpeedInvalid; }
    // How long ago it came; 0 for a status stored on the other thread just after nowMs was read.
    uint32_t ageMs(uint32_t nowMs) const {
        const int32_t age = static_cast<int32_t>(nowMs - atMs);
        return age > 0 ? static_cast<uint32_t>(age) : 0;
    }
    double kmh() const { return raw / 64.0; }
    double mps() const { return raw / 64.0 / 3.6; }
};

}  // namespace evo

#endif  // ENTRY_AAD_PLATFORM_WHEEL_SPEED_HPP
