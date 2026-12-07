// Copyright (c) 2026 Jiraiya43
// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The car's own readings for the phone's sensors besides its position and its day or night: the gear, the parking
// brake, the outside temperature, the odometer and the fuel (platform/car_vehicle.hpp reads them on the car's
// network), their sensor messages, and what goes to the phone once it started each.
#ifndef ENTRY_AAD_CORE_CAR_SENSORS_HPP
#define ENTRY_AAD_CORE_CAR_SENSORS_HPP

#include <stddef.h>
#include <stdint.h>

#include <vector>

#include "aa_protocol.hpp"
#include "pb.hpp"

namespace aa {

// Android Auto's gears (GearData): neutral, then its three positions of an automatic gearbox.
const int32_t kGearNeutral = 0, kGearDrive = 100, kGearPark = 101, kGearReverse = 102;
// The odometer goes in tenths of a kilometre, a signed 32-bit field.
const uint32_t kMaxOdometerKm = 214748364;

// What the car says now, each value with whether it is known. A value the car no longer gives (it said "no
// information", or the connection to it is gone) is not known.
struct CarReadings {
    bool hasGear;
    int32_t gear;  // Android Auto's numbering, above
    bool hasParkingBrake;
    bool parkingBrake;  // engaged
    bool hasTemperature;
    int32_t temperatureE3;  // outside, in thousandths of a degree Celsius
    bool hasOdometer;
    uint32_t odometerKm;
    bool hasFuelRange;
    uint32_t fuelRangeKm;
    bool hasLowFuel;
    bool lowFuel;  // the tank's reserve
    CarReadings()
        : hasGear(false),
          gear(0),
          hasParkingBrake(false),
          parkingBrake(false),
          hasTemperature(false),
          temperatureE3(0),
          hasOdometer(false),
          odometerKm(0),
          hasFuelRange(false),
          fuelRangeKm(0),
          hasLowFuel(false),
          lowFuel(false) {}
};

// The sensors the car's readings feed, in ascending type; a set of sensor types is a mask of bits 1 << type.
const uint32_t kCarSensorTypes[] = {sensor::kOdometer, sensor::kFuel, sensor::kParkingBrake, sensor::kGear,
                                    sensor::kEnvironment};
const size_t kCarSensorCount = sizeof(kCarSensorTypes) / sizeof(kCarSensorTypes[0]);

// Its index in kCarSensorTypes; kCarSensorCount for any other sensor.
inline size_t carSensorIndex(uint32_t type) {
    size_t i = 0;
    while (i < kCarSensorCount && kCarSensorTypes[i] != type) {
        ++i;
    }
    return i;
}

inline const char* carSensorName(uint32_t type) {
    switch (type) {
        case sensor::kOdometer:
            return "odometer";
        case sensor::kFuel:
            return "fuel";
        case sensor::kParkingBrake:
            return "parking brake";
        case sensor::kGear:
            return "gear";
        case sensor::kEnvironment:
            return "outside temperature";
        default:
            return "?";
    }
}

// SensorEventIndication 0x8003 {type: data}. The data of each, fields as Android Auto numbers them:
//   ODOMETER       {1 kms_e1: tenths of a kilometre}
//   FUEL           {2 range: metres, 3 low_fuel_warning}; its field 1, the level as a percentage of the tank, is left
//                  out: the car gives no percentage (platform/car_vehicle.hpp)
//   PARKING_BRAKE  {1 engaged}
//   GEAR           {1 gear}
//   ENVIRONMENT    {1 temperature_e3: thousandths of a degree Celsius}
// Empty when the readings give no value for that sensor (FUEL: neither its range nor its reserve).
inline std::vector<uint8_t> carSensorEvent(uint32_t type, const CarReadings& r) {
    std::vector<uint8_t> data;
    switch (type) {
        case sensor::kOdometer:
            if (r.hasOdometer && r.odometerKm <= kMaxOdometerKm) {
                pb::appendUint(data, 1, static_cast<uint64_t>(r.odometerKm) * 10);
            }
            break;
        case sensor::kFuel:
            if (r.hasFuelRange) {
                pb::appendUint(data, 2, static_cast<uint64_t>(r.fuelRangeKm) * 1000);
            }
            if (r.hasLowFuel) {
                pb::appendUint(data, 3, r.lowFuel ? 1 : 0);
            }
            break;
        case sensor::kParkingBrake:
            if (r.hasParkingBrake) {
                pb::appendUint(data, 1, r.parkingBrake ? 1 : 0);
            }
            break;
        case sensor::kGear:
            if (r.hasGear) {
                pb::appendUint(data, 1, static_cast<uint64_t>(static_cast<int64_t>(r.gear)));
            }
            break;
        case sensor::kEnvironment:
            if (r.hasTemperature) {
                pb::appendUint(data, 1, static_cast<uint64_t>(static_cast<int64_t>(r.temperatureE3)));
            }
            break;
        default:
            break;
    }
    std::vector<uint8_t> event;
    if (data.empty()) {
        return event;
    }
    event.push_back(static_cast<uint8_t>(msg::kSensorEvent >> 8));
    event.push_back(static_cast<uint8_t>(msg::kSensorEvent & 0xFF));
    pb::appendMessage(event, type, data);
    return event;
}

// The sensors these readings give a value for.
inline uint32_t carSensorMask(const CarReadings& r) {
    uint32_t mask = 0;
    for (size_t i = 0; i < kCarSensorCount; ++i) {
        mask |= carSensorEvent(kCarSensorTypes[i], r).empty() ? 0 : 1u << kCarSensorTypes[i];
    }
    return mask;
}

// SensorError 0x8004 {1 type, 2 SENSOR_OK (1) or SENSOR_ERROR_TRANSIENT (2)}.
inline std::vector<uint8_t> sensorState(uint32_t type, bool available) {
    std::vector<uint8_t> state;
    state.push_back(static_cast<uint8_t>(msg::kSensorError >> 8));
    state.push_back(static_cast<uint8_t>(msg::kSensorError & 0xFF));
    pb::appendUint(state, 1, type);
    pb::appendUint(state, 2, available ? 1 : 2);
    return state;
}

// What goes to the phone for each of these sensors once it started it: its event when the value changes, never the
// same one twice; a transient error when the value goes away (the phone keeps no stale one), OK before the first
// event once it is back. Guarded by the session's car input lock.
struct CarSensorFeed {
    CarReadings latest;
    uint32_t everGiven;  // the sensors the car gave a value for since the program started: declared to the phone
    bool started[kCarSensorCount];
    int told[kCarSensorCount];  // -1 nothing yet in this session, 0 unavailable, 1 an event
    std::vector<uint8_t> sent[kCarSensorCount];

    CarSensorFeed() : everGiven(0) { reset(); }
    // A new session: nothing started, the latest readings kept.
    void reset() {
        for (size_t i = 0; i < kCarSensorCount; ++i) {
            started[i] = false;
            told[i] = -1;
            sent[i].clear();
        }
    }
    // The phone started that sensor: its value, or its absence, goes at the next take. False for another sensor.
    bool start(uint32_t type) {
        const size_t i = carSensorIndex(type);
        if (i == kCarSensorCount) {
            return false;
        }
        started[i] = true;
        told[i] = -1;
        sent[i].clear();
        return true;
    }
    // New readings. True when take() has something to send.
    bool update(const CarReadings& r) {
        latest = r;
        everGiven |= carSensorMask(r);
        return due();
    }
    bool due() const {
        for (size_t i = 0; i < kCarSensorCount; ++i) {
            if (started[i]) {
                const std::vector<uint8_t> event = carSensorEvent(kCarSensorTypes[i], latest);
                if (event.empty() ? told[i] != 0 : event != sent[i]) {
                    return true;
                }
            }
        }
        return false;
    }
    std::vector<std::vector<uint8_t>> take() {
        std::vector<std::vector<uint8_t>> out;
        for (size_t i = 0; i < kCarSensorCount; ++i) {
            if (!started[i]) {
                continue;
            }
            const uint32_t type = kCarSensorTypes[i];
            const std::vector<uint8_t> event = carSensorEvent(type, latest);
            if (event.empty()) {
                if (told[i] != 0) {
                    out.push_back(sensorState(type, false));
                    told[i] = 0;
                    sent[i].clear();
                }
                continue;
            }
            if (event == sent[i]) {
                continue;
            }
            if (told[i] == 0) {
                out.push_back(sensorState(type, true));
            }
            out.push_back(event);
            told[i] = 1;
            sent[i] = event;
        }
        return out;
    }
};

}  // namespace aa

#endif  // ENTRY_AAD_CORE_CAR_SENSORS_HPP
