// Copyright (c) 2026 Jiraiya43
// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The car's gear, parking brake, outside temperature, odometer, fuel and heading for the phone (core/car_sensors.hpp):
// their sensor messages byte for byte with their units, what goes once the phone started each (a change only, the
// compass at each new fix too, a transient error while the car gives none, OK once it is back), what is declared, the
// heading the compass gets from the fixes (core/car_heading.hpp), and the session's inbox around them
// (core/car_inbox.cpp). Runs on the PC and on ARM under QEMU.
#include <stdio.h>
#include <stdlib.h>

#include <string>
#include <vector>

#include "car_heading.hpp"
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

aa::CarReadings headed(double degrees, uint64_t fixMs) {
    aa::CarReadings r;
    r.hasHeading = true;
    r.headingDeg = degrees;
    r.headingFixMs = fixMs;
    return r;
}

void compass() {
    using aa::carSensorEvent;
    namespace sensor = aa::sensor;
    // COMPASS {1: bearing_e6}, under its type 2: millionths of a degree clockwise from north; 360 is north again.
    CHECK(hex(carSensorEvent(sensor::kCompass, headed(271.25, 1000))) == "8003120608d0e4ab8101");  // 271250000
    CHECK(hex(carSensorEvent(sensor::kCompass, headed(359.99, 1000))) == "8003120608f085d4ab01");  // 359990000
    CHECK(hex(carSensorEvent(sensor::kCompass, headed(0, 1000))) == "800312020800");
    CHECK(carSensorEvent(sensor::kCompass, headed(360, 1000)) == carSensorEvent(sensor::kCompass, headed(0, 1000)));
    CHECK(aa::compassBearingE6(359.9999999) == 0 && aa::compassBearingE6(93.5) == 93500000);
    // Not known, or past a turn: no event, nothing given.
    aa::CarReadings unknown = headed(90, 1000);
    unknown.hasHeading = false;
    CHECK(carSensorEvent(sensor::kCompass, unknown).empty() && aa::carSensorMask(unknown) == 0);
    CHECK(carSensorEvent(sensor::kCompass, headed(-0.5, 1000)).empty());
    CHECK(carSensorEvent(sensor::kCompass, headed(360.5, 1000)).empty());
    CHECK(aa::carSensorMask(headed(90, 1000)) == (1u << sensor::kCompass));
    CHECK(aa::carSensorIndex(sensor::kCompass) == 0 && std::string(aa::carSensorName(sensor::kCompass)) == "compass");
    CHECK(aa::carSensorFix(sensor::kCompass, headed(90, 1234)) == 1234 &&
          aa::carSensorFix(sensor::kCompass, unknown) == 0);
    CHECK(aa::carSensorFix(sensor::kGear, headed(90, 1234)) == 0);
    CHECK(hex(aa::sensorState(sensor::kCompass, false)) == "800408021002");

    // Started before any heading: unavailable, once.
    aa::CarSensorFeed f;
    CHECK(f.start(sensor::kCompass) && f.due() && joined(f.take()) == "800408021002" && !f.due());
    // A heading: OK, then the heading; the same fix again sends nothing.
    CHECK(f.update(headed(271.25, 1000)) && joined(f.take()) == "800408021001|8003120608d0e4ab8101");
    CHECK(!f.update(headed(271.25, 1000)) && f.take().empty());
    CHECK(f.everGiven == (1u << sensor::kCompass));
    // Each new fix sends it again, unchanged: the phone takes a compass value as current for a short while only.
    CHECK(f.update(headed(271.25, 2000)) && joined(f.take()) == "8003120608d0e4ab8101" && f.take().empty());
    CHECK(f.update(headed(93.5, 3000)) && joined(f.take()) == "8003120508e0e4ca2c");
    // The other sensors still go on a change only, beside it.
    aa::CarReadings both = everything();
    both.hasHeading = true;
    both.headingDeg = 93.5;
    both.headingFixMs = 4000;
    CHECK(f.start(sensor::kGear) && f.update(both) && joined(f.take()) == "8003120508e0e4ca2c|800342020865");
    both.headingFixMs = 5000;
    CHECK(f.update(both) && joined(f.take()) == "8003120508e0e4ca2c");
    // Forgotten: one transient error, then nothing while it stays so, however many fixes come.
    both.hasHeading = false;
    CHECK(f.update(both) && joined(f.take()) == "800408021002");
    both.headingFixMs = 6000;
    CHECK(!f.update(both) && f.take().empty());
    // A new session: started again, the heading of the latest fix at once.
    f.reset();
    CHECK(!f.update(headed(10, 7000)) && f.take().empty());
    CHECK(f.start(sensor::kCompass) && joined(f.take()) == "800312050880ade204");

    // Through the inbox: given once known, the session woken at each new fix of a started compass.
    aa::CarInbox box;
    box.postCarReadings(headed(10, 7000));
    CHECK(!box.hasPending() && box.carSensorsGiven() == (1u << sensor::kCompass));
    CHECK(box.startCarSensor(sensor::kCompass) && joined(box.takeCarSensors()) == "800312050880ade204");
    box.postCarReadings(headed(10, 7000));
    CHECK(!box.hasPending());
    box.postCarReadings(headed(10, 8000));
    CHECK(box.hasPending() && joined(box.takeCarSensors()) == "800312050880ade204");
}

// A fix as the feed gives it: moving with a course, or not.
aa::CarLocation fixAt(uint64_t sampledMs, bool course, double degrees) {
    aa::CarLocation p;
    p.valid = true;
    p.latitudeE6 = 48100000;
    p.longitudeE6 = 11500000;
    p.sampledMs = sampledMs;
    p.hasSpeed = true;
    p.speedMps = course ? 8 : 0;
    p.hasBearing = course;
    p.bearingDeg = course ? degrees : 0;
    return p;
}

aa::CarReadings inGear(int32_t gear) {
    aa::CarReadings r = everything();
    r.gear = gear;
    return r;
}

void heading() {
    const int32_t drive = aa::kGearDrive, park = aa::kGearPark, reverse = aa::kGearReverse;
    aa::HeadingHold h;
    // Nothing yet: no heading; the other readings given back as they came.
    aa::CarReadings r = h.apply(fixAt(1000, false, 0), true, inGear(park));
    CHECK(!r.hasHeading && !h.known() && r.hasOdometer && r.odometerKm == 12345 && r.gear == park);
    // Driving forward: the course of each fix, with that fix.
    r = h.apply(fixAt(2000, true, 93.5), false, inGear(drive));
    CHECK(r.hasHeading && h.known() && r.headingDeg == 93.5 && r.headingFixMs == 2000 && r.gear == drive);
    // Stopped, the position held on the wheel speed: kept with each new fix, whatever the gear says now.
    r = h.apply(fixAt(3000, false, 0), true, inGear(park));
    CHECK(r.hasHeading && r.headingDeg == 93.5 && r.headingFixMs == 3000);
    r = h.apply(fixAt(4000, false, 0), true, inGear(reverse));
    CHECK(r.hasHeading && r.headingDeg == 93.5 && r.headingFixMs == 4000);
    // Moving off without a course yet: forgotten, the car may turn; stopped again, nothing to keep.
    r = h.apply(fixAt(5000, false, 0), false, inGear(drive));
    CHECK(!r.hasHeading && !h.known() && r.headingDeg == 0 && r.headingFixMs == 0);
    r = h.apply(fixAt(5500, false, 0), true, inGear(drive));
    CHECK(!r.hasHeading);
    r = h.apply(fixAt(6000, true, 181), false, inGear(drive));
    CHECK(r.hasHeading && r.headingDeg == 181);
    // In reverse the course points behind the car: never taken, and what was known goes; stopped after it, nothing.
    r = h.apply(fixAt(7000, true, 1), false, inGear(reverse));
    CHECK(!r.hasHeading);
    r = h.apply(fixAt(8000, false, 0), true, inGear(park));
    CHECK(!r.hasHeading);
    // Neutral, park or a gear not known while moving: no course taken either.
    CHECK(h.apply(fixAt(9000, true, 270), false, inGear(drive)).hasHeading);
    CHECK(!h.apply(fixAt(10000, true, 270), false, inGear(aa::kGearNeutral)).hasHeading);
    CHECK(h.apply(fixAt(11000, true, 270), false, inGear(drive)).hasHeading);
    CHECK(!h.apply(fixAt(12000, true, 270), false, inGear(park)).hasHeading);
    CHECK(h.apply(fixAt(13000, true, 270), false, inGear(drive)).hasHeading);
    aa::CarReadings noGear = everything();
    noGear.hasGear = false;
    CHECK(!h.apply(fixAt(14000, true, 270), false, noGear).hasHeading);
    // A fix lost forgets it, even standing still; the next fix has nothing to keep.
    CHECK(h.apply(fixAt(15000, true, 45), false, inGear(drive)).hasHeading);
    aa::CarLocation lost = fixAt(16000, false, 0);
    lost.valid = false;
    r = h.apply(lost, true, inGear(park));
    CHECK(!r.hasHeading && !h.known());
    CHECK(!h.apply(fixAt(17000, false, 0), true, inGear(park)).hasHeading);
    // Through the feed: what the phone gets at a stop, then moving off.
    aa::HeadingHold road;
    aa::CarSensorFeed f;
    CHECK(f.start(aa::sensor::kCompass));
    f.update(road.apply(fixAt(20000, true, 93.5), false, inGear(drive)));
    CHECK(joined(f.take()) == "8003120508e0e4ca2c");
    f.update(road.apply(fixAt(21000, false, 0), true, inGear(drive)));
    CHECK(joined(f.take()) == "8003120508e0e4ca2c");
    f.update(road.apply(fixAt(22000, false, 0), true, inGear(drive)));
    CHECK(joined(f.take()) == "8003120508e0e4ca2c");
    f.update(road.apply(fixAt(23000, false, 0), false, inGear(drive)));
    CHECK(joined(f.take()) == "800408021002");
    f.update(road.apply(fixAt(24000, true, 95), false, inGear(drive)));
    CHECK(joined(f.take()) == "800408021001|8003120508c0aba62d");
}

}  // namespace

int main() {
    events();
    feed();
    inbox();
    compass();
    heading();
    puts(
        "PASS car sensors: gear, parking brake, outside temperature (e3), odometer (km x10), fuel (range in m, "
        "reserve) and compass (bearing e6) byte for byte, a change only and the compass at each fix, a transient error "
        "while the car gives none, OK once back, declared once given; the heading taken from the course driving "
        "forward only, kept while the car stands still, forgotten otherwise");
    return 0;
}
