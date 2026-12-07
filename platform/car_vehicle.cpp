// Copyright (c) 2026 Jiraiya43
// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The car's wheel speed and engine type, read from the Vehicle block over vMOST (see car_vehicle.hpp).
#include "car_vehicle.hpp"

#include <stdio.h>

#include "evo_log.hpp"
#include "mutex_lock.hpp"

namespace evo {

bool decodeCarSpeed(const VmostMsgView& m, uint16_t& raw) {
    if (m.fblock != kVehicleFblock || m.inst != kVehicleInstance || m.fkt != kCarSpeedFkt || m.op != kMostOpStatus ||
        !m.data || m.len < 2) {
        return false;
    }
    raw = static_cast<uint16_t>((m.data[0] << 8) | m.data[1]);
    return true;
}

int decodeEngineType(const VmostMsgView& m) {
    if (m.fblock != kVehicleFblock || m.inst != kVehicleInstance || m.fkt != kPartTypeFkt || m.op != kMostOpStatus ||
        !m.data || m.len < 4 || m.data[3] > 15) {
        return -1;
    }
    return m.data[3];
}

bool engineFuel(int typeEngine, aa::FuelType& fuel) {
    switch (typeEngine) {
        case 0:
        case 4:
        case 5:
            fuel = aa::FuelType::kUnleaded;
            return true;
        case 6:
        case 7:
            fuel = aa::FuelType::kDiesel;
            return true;
        case 8:
        case 9:
            fuel = aa::FuelType::kElectric;
            return true;
        default:
            return false;
    }
}

const char* fuelName(aa::FuelType fuel) {
    return fuel == aa::FuelType::kDiesel ? "diesel" : fuel == aa::FuelType::kElectric ? "electric" : "petrol";
}

CarVehicle::CarVehicle()
    : engine_(-1),
      speeds_(0),
      longestGapMs_(0),
      wheelWanted_(false),
      asked_(false),
      shadowed_(false),
      lastSpeedMs_(0),
      errorLogged_(false) {
    pthread_mutex_init(&mu_, nullptr);
}

CarVehicle::~CarVehicle() {
    pthread_mutex_destroy(&mu_);
}

WheelSpeed CarVehicle::wheelSpeed() const {
    aa::MutexLock lock(mu_);
    return speed_;
}

bool CarVehicle::fuelQuery(aa::FuelType* fuel, void* self) {
    aa::FuelType known;
    if (!self || !fuel || !engineFuel(static_cast<CarVehicle*>(self)->engine_.load(), known)) {
        return false;
    }
    *fuel = known;
    return true;
}

void CarVehicle::summary() const {
    ELOG("Vehicle", "summary: wheel_speeds=%u longest_gap_ms=%u engine_type=%d", speeds_.load(), longestGapMs_.load(),
         engine_.load());
}

bool CarVehicle::wants(const VmostMsgView& m) const {
    return m.fblock == kVehicleFblock && m.inst == kVehicleInstance;
}

void CarVehicle::onMessage(const VmostMsgView& m) {
    uint16_t raw = kCarSpeedInvalid;
    if (wheelWanted_ && decodeCarSpeed(m, raw)) {
        const uint32_t now = monoMs();
        {
            aa::MutexLock lock(mu_);
            speed_ = WheelSpeed(raw, now);
        }
        if (speeds_++ == 0) {
            if (raw == kCarSpeedInvalid) {
                ELOG("Vehicle", "first wheel speed: none (0xffff), the receiver's speed is sent");
            } else {
                ELOG("Vehicle", "first wheel speed: 0x%04x = %.1f km/h, sent with the car's position", raw, raw / 64.0);
            }
        } else if (now - lastSpeedMs_ > longestGapMs_.load()) {
            longestGapMs_ = now - lastSpeedMs_;
        }
        lastSpeedMs_ = now;
        return;
    }
    const int engine = decodeEngineType(m);
    if (engine >= 0) {
        if (engine_.exchange(engine) != engine) {
            aa::FuelType fuel;
            if (engineFuel(engine, fuel)) {
                ELOG("Vehicle", "engine type %d: %s, told to the phone unless the vehicle file says fuel=", engine,
                     fuelName(fuel));
            } else {
                ELOG("Vehicle",
                     "engine type %d: no fuel CarPlay names, petrol unless the vehicle file says fuel=", engine);
            }
        }
        return;
    }
    if (m.op == 0xF && !errorLogged_ && (m.fkt == kCarSpeedFkt || m.fkt == kPartTypeFkt)) {
        errorLogged_ = true;
        ELOG("Vehicle", "05.00 function 0x%03x answered an error: %u byte(s), first 0x%02x 0x%02x", m.fkt, m.len,
             m.data && m.len > 0 ? m.data[0] : 0, m.data && m.len > 1 ? m.data[1] : 0);
    }
}

int CarVehicle::dueInMs(uint32_t) const {
    return asked_ ? 1000 : 0;
}

void CarVehicle::tick(uint32_t, VmostPort& port) {
    if (asked_) {
        return;
    }
    asked_ = true;
    // A copy of the block's messages, then one plain read of each function, which opens vmostd's filter for it.
    const int sr = port.shadow(kVehicleFblock, kVehicleInstance, true);
    shadowed_ = sr == 0;
    static const uint8_t none[1] = {0};
    int speedRc = -1, typeRc = -1;
    if (shadowed_ && wheelWanted_) {
        VmostMsgOut m;
        buildVmostGet(m, kVehicleFblock, kVehicleInstance, kCarSpeedFkt, none);
        speedRc = port.send(m);
    }
    if (shadowed_) {
        VmostMsgOut m;
        buildVmostGet(m, kVehicleFblock, kVehicleInstance, kPartTypeFkt, none);
        typeRc = port.send(m);
    }
    char speed[64];
    if (wheelWanted_) {
        snprintf(speed, sizeof(speed), "%s (%d)", speedRc == 0 ? "sent" : "not sent", speedRc);
    } else {
        snprintf(speed, sizeof(speed), "not needed (no car position for the phone)");
    }
    ELOG("Vehicle", "05.00: shadow %s (%d); read (Get) of 0x%03x wheel speed %s, 0x%03x engine type %s (%d)",
         shadowed_ ? "OK" : "refused", sr, kCarSpeedFkt, speed, kPartTypeFkt, typeRc == 0 ? "sent" : "not sent",
         typeRc);
}

void CarVehicle::finish(VmostPort& port) {
    if (shadowed_ && port.linked()) {
        port.shadow(kVehicleFblock, kVehicleInstance, false);
    }
    shadowed_ = false;
}

void CarVehicle::connectionLost() {
    shadowed_ = false;  // gone with the link
}

}  // namespace evo
