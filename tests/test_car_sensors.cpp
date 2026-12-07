// Copyright (c) 2026 Jiraiya43
// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The car's gear, parking brake, outside temperature, odometer and fuel for the phone (core/car_sensors.hpp): their
// sensor messages byte for byte with their units, what goes once the phone started each (a change only, a transient
// error while the car gives none, OK once it is back), what is declared, and the session's inbox around them
// (core/car_inbox.cpp). Runs on the PC and on ARM under QEMU.
#include <stdio.h>
#include <stdlib.h>

#include <string>
#include <vector>

#include "car_inbox.hpp"
#include "car_sensors.hpp"

#define CHECK(x)                                                \
    do {                                                        \
        if (!(x)) {                                             \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); \
            exit(1);                                            \
        }                                                       \
    } while (0)

namespace {

typedef std::vector<uint8_t> Bytes;

std::string hex(const Bytes& b) {
    static const char digits[] = "0123456789abcdef";
    std::string s;
    for (size_t i = 0; i < b.size(); ++i) {
        s += digits[b[i] >> 4];
        s += digits[b[i] & 15];
    }
    return s;
}

// Messages joined with '|', as hex.
std::string joined(const std::vector<Bytes>& messages) {
    std::string s;
    for (size_t i = 0; i < messages.size(); ++i) {
        s += (i ? "|" : "") + hex(messages[i]);
    }
    return s;
}

aa::CarReadings everything() {
    aa::CarReadings r;
    r.hasGear = true;
    r.gear = aa::kGearPark;
    r.hasParkingBrake = true;
    r.parkingBrake = true;
    r.hasTemperature = true;
    r.temperatureE3 = -5500;
    r.hasOdometer = true;
    r.odometerKm = 12345;
    r.hasFuelRange = true;
    r.fuelRangeKm = 523;
    r.hasLowFuel = true;
    r.lowFuel = false;
    return r;
}

void events() {
    using aa::carSensorEvent;
    namespace sensor = aa::sensor;
    // SensorEventIndication 0x8003, the sensor's data under its own type.
    const aa::CarReadings r = everything();
    CHECK(hex(carSensorEvent(sensor::kGear, r)) == "800342020865");  // GEAR {1: PARK 101}
    CHECK(hex(carSensorEvent(sensor::kParkingBrake, r)) == "80033a020801");
    CHECK(hex(carSensorEvent(sensor::kOdometer, r)) == "80032a0408bac407");  // 12345 km: 123450 tenths
    CHECK(hex(carSensorEvent(sensor::kFuel, r)) == "8003320610f8f51f1800");  // 523 km: 523000 m, no reserve
    // -5.5 C: -5500 thousandths, a negative int32 as its 10-byte varint.
    CHECK(hex(carSensorEvent(sensor::kEnvironment, r)) == "80035a0b0884d5ffffffffffffff01");
    aa::CarReadings other = r;
    other.gear = aa::kGearReverse;
    other.parkingBrake = false;
    other.temperatureE3 = 21500;
    other.lowFuel = true;
    other.hasFuelRange = false;
    CHECK(hex(carSensorEvent(sensor::kGear, other)) == "800342020866");
    CHECK(hex(carSensorEvent(sensor::kParkingBrake, other)) == "80033a020800");
    CHECK(hex(carSensorEvent(sensor::kEnvironment, other)) == "80035a0408fca701");
    CHECK(hex(carSensorEvent(sensor::kFuel, other)) == "800332021801");  // the reserve alone
    other.gear = aa::kGearNeutral;
    CHECK(hex(carSensorEvent(sensor::kGear, other)) == "800342020800");
    other.gear = aa::kGearDrive;
    CHECK(hex(carSensorEvent(sensor::kGear, other)) == "800342020864");
    other.hasLowFuel = false;
    other.hasFuelRange = true;
    other.fuelRangeKm = 0;
    CHECK(hex(carSensorEvent(sensor::kFuel, other)) == "800332021000");  // the range alone, even 0
    // Nothing known: no event at all.
    const aa::CarReadings none;
    for (size_t i = 0; i < aa::kCarSensorCount; ++i) {
        CHECK(carSensorEvent(aa::kCarSensorTypes[i], none).empty());
    }
    CHECK(aa::carSensorMask(none) == 0);
    CHECK(aa::carSensorMask(r) == ((1u << 5) | (1u << 6) | (1u << 7) | (1u << 8) | (1u << 11)));
    CHECK(carSensorEvent(sensor::kNightMode, r).empty() && carSensorEvent(sensor::kLocation, r).empty());
    // The odometer in tenths of a km must fit a signed 32-bit field.
    aa::CarReadings far;
    far.hasOdometer = true;
    far.odometerKm = aa::kMaxOdometerKm;
    CHECK(hex(carSensorEvent(sensor::kOdometer, far)) == "80032a0608f8ffffff07");  // 2147483640
    far.odometerKm = aa::kMaxOdometerKm + 1;
    CHECK(carSensorEvent(sensor::kOdometer, far).empty() && aa::carSensorMask(far) == 0);
    // SensorError 0x8004 {1 type, 2 OK (1) or TRANSIENT (2)}.
    CHECK(hex(aa::sensorState(sensor::kGear, false)) == "800408081002");
    CHECK(hex(aa::sensorState(sensor::kEnvironment, true)) == "8004080b1001");
    CHECK(aa::carSensorIndex(sensor::kEnvironment) == aa::kCarSensorCount - 1 &&
          aa::carSensorIndex(sensor::kNightMode) == aa::kCarSensorCount &&
          aa::carSensorIndex(0) == aa::kCarSensorCount);
    CHECK(std::string(aa::carSensorName(sensor::kFuel)) == "fuel" && std::string(aa::carSensorName(3)) == "?");
}

void feed() {
    aa::CarSensorFeed f;
    // Nothing started: nothing goes, whatever the car says.
    CHECK(!f.update(everything()) && f.take().empty());
    CHECK(f.everGiven == aa::carSensorMask(everything()));
    CHECK(!f.start(aa::sensor::kNightMode) && !f.start(aa::sensor::kLocation) && !f.start(99));
    // Started with a value: the value at once, then only a change.
    CHECK(f.start(aa::sensor::kGear) && f.due());
    CHECK(joined(f.take()) == "800342020865" && f.take().empty() && !f.due());
    aa::CarReadings r = everything();
    CHECK(!f.update(r) && f.take().empty());  // the same value again
    r.odometerKm = 12346;
    CHECK(!f.update(r) && f.take().empty());  // a sensor the phone did not start
    r.gear = aa::kGearReverse;
    CHECK(f.update(r) && joined(f.take()) == "800342020866" && f.take().empty());
    // The value goes: one transient error, the phone keeps no stale gear; back: OK, then the value.
    r.hasGear = false;
    CHECK(f.update(r) && joined(f.take()) == "800408081002" && f.take().empty());
    CHECK(!f.update(r) && f.take().empty());
    CHECK(f.everGiven & (1u << aa::sensor::kGear));  // still declared at the next discovery
    r.hasGear = true;
    CHECK(f.update(r) && joined(f.take()) == "800408081001|800342020866");
    // Two sensors change at once: both, in the order of their types.
    CHECK(f.start(aa::sensor::kEnvironment) && joined(f.take()) == "80035a0b0884d5ffffffffffffff01");
    r.gear = aa::kGearDrive;
    r.temperatureE3 = 21500;
    CHECK(f.update(r) && joined(f.take()) == "800342020864|80035a0408fca701");
    // Started again in the same session: its value again.
    CHECK(f.start(aa::sensor::kGear) && f.due() && joined(f.take()) == "800342020864" && f.take().empty());
    // A new session: nothing started, the latest values kept and sent at the next start, without an OK first.
    f.reset();
    CHECK(f.take().empty() && !f.update(r));
    CHECK(f.start(aa::sensor::kGear) && joined(f.take()) == "800342020864");
    // Started while the car gives nothing: the transient error alone, once.
    aa::CarSensorFeed empty;
    CHECK(empty.start(aa::sensor::kFuel) && empty.due() && joined(empty.take()) == "800408061002");
    CHECK(empty.take().empty() && !empty.due() && empty.everGiven == 0);
    aa::CarReadings reserve;
    reserve.hasLowFuel = true;
    reserve.lowFuel = true;
    CHECK(empty.update(reserve) && joined(empty.take()) == "800408061001|800332021801");
    CHECK(empty.everGiven == (1u << aa::sensor::kFuel));
}

void inbox() {
    aa::CarInbox box;
    CHECK(box.carSensorsGiven() == 0 && box.takeCarSensors().empty());
    // The session is woken only when a sensor the phone started has something new.
    box.postCarReadings(everything());
    CHECK(!box.hasPending() && box.carSensorsGiven() == aa::carSensorMask(everything()));
    CHECK(box.startCarSensor(aa::sensor::kParkingBrake) && !box.startCarSensor(aa::sensor::kNightMode));
    CHECK(joined(box.takeCarSensors()) == "80033a020801");
    aa::CarReadings r = everything();
    box.postCarReadings(r);
    CHECK(!box.hasPending());
    r.parkingBrake = false;
    box.postCarReadings(r);
    CHECK(box.hasPending());
    box.emptyWake();
    CHECK(joined(box.takeCarSensors()) == "80033a020800" && box.takeCarSensors().empty());
    // The session ends: no more wake-up; a new phone starts from nothing but the car's values and what it gave.
    box.stopSensors();
    r.parkingBrake = true;
    box.postCarReadings(r);
    CHECK(!box.hasPending() && box.takeCarSensors().empty());
    box.reset();
    CHECK(box.carSensorsGiven() == aa::carSensorMask(everything()));
    CHECK(box.startCarSensor(aa::sensor::kParkingBrake) && joined(box.takeCarSensors()) == "80033a020801");
}

}  // namespace

int main() {
    events();
    feed();
    inbox();
    puts(
        "PASS car sensors: gear, parking brake, outside temperature (e3), odometer (km x10) and fuel (range in m, "
        "reserve) byte for byte, a change only, a transient error while the car gives none, OK once back, declared "
        "once given");
    return 0;
}
