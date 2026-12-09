// Copyright (c) 2026 Jiraiya43
// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// What the car says of itself (platform/car_vehicle.hpp) on a fake vMOST connection: the wheel speed and engine type
// as CARPLAY decodes them, the gear, parking brake, odometer, outside temperature and tank as iDrive does, what is
// asked of the bus (one copy per block, one Get per function, nothing else), the speed's scale, the last speed kept as
// CARPLAY keeps it and the position held on it through a long stop until the car sends another or the connection goes,
// the fuel told to the phone, and the readings for its sensors: units, values that say nothing, none once the
// connection is lost. Runs on the PC and on ARM under QEMU.
#include <stdio.h>
#include <string.h>

#include <vector>

#include "car_vehicle.hpp"
#include "evo_gps.hpp"
#include "evo_log.hpp"

#define CHECK(c)                                                 \
    do {                                                         \
        if (!(c)) {                                              \
            fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #c); \
            return false;                                        \
        }                                                        \
    } while (0)

namespace {

// A status of the Vehicle block, or anything else.
evo::VmostMsgView message(uint8_t fblock, uint8_t inst, uint16_t fkt, uint32_t op, const uint8_t* data, uint16_t len) {
    evo::VmostMsgView m;
    m.addr = 0x0100;
    m.fblock = fblock;
    m.inst = inst;
    m.fkt = fkt;
    m.op = op;
    m.len = len;
    m.data = data;
    return m;
}

// The controller reader's connection as the peer sees it: every call recorded.
struct Sent {
    uint8_t fblock, inst;
    uint16_t fkt;
    uint32_t op;
    uint16_t len;
    uint8_t first, second;  // the first two bytes of the parameters, 0xEE when absent
};
struct Shadow {
    uint8_t fblock, inst;
    bool on;
};
class FakePort : public evo::VmostPort {
public:
    FakePort() : shadowRc(0), sendRc(0), refused(0), up(true) {}
    int send(evo::VmostMsgOut& m) override {
        Sent s = {m.fblock,
                  m.inst,
                  m.fkt,
                  m.op,
                  m.len,
                  static_cast<uint8_t>(m.len > 0 && m.data ? m.data[0] : 0xEE),
                  static_cast<uint8_t>(m.len > 1 && m.data ? m.data[1] : 0xEE)};
        sent.push_back(s);
        return sendRc;
    }
    int shadow(uint8_t fblock, uint8_t inst, bool on) override {
        Shadow s = {fblock, inst, on};
        shadows.push_back(s);
        return fblock == refused ? 7 : shadowRc;
    }
    void pump(int) override {}
    bool linked() override { return up; }
    int shadowRc, sendRc;
    uint8_t refused;  // a block whose copy vmostd refuses
    bool up;
    std::vector<Sent> sent;
    std::vector<Shadow> shadows;
};

bool decoders() {
    // CarSpeed2: one UWord, high byte first (libvmostcpp's readUInt16), in 1/64 km/h; 0xFFFF is no value.
    const uint8_t speed50[] = {0x0C, 0x80};  // 3200 / 64 = 50 km/h
    uint16_t raw = 0;
    CHECK(evo::decodeCarSpeed(message(0x05, 0x00, 0x621, 0xC, speed50, 2), raw) && raw == 3200);
    const uint8_t none[] = {0xFF, 0xFF};
    CHECK(evo::decodeCarSpeed(message(0x05, 0x00, 0x621, 0xC, none, 2), raw) && raw == evo::kCarSpeedInvalid);
    raw = 7;
    CHECK(!evo::decodeCarSpeed(message(0x05, 0x01, 0x621, 0xC, speed50, 2), raw));  // another instance
    CHECK(!evo::decodeCarSpeed(message(0x15, 0x00, 0x621, 0xC, speed50, 2), raw));  // another block
    CHECK(!evo::decodeCarSpeed(message(0x05, 0x00, 0x622, 0xC, speed50, 2), raw));  // the acceleration next to it
    CHECK(!evo::decodeCarSpeed(message(0x05, 0x00, 0x621, 0xF, speed50, 2), raw));  // an error
    CHECK(!evo::decodeCarSpeed(message(0x05, 0x00, 0x621, 0x1, speed50, 2), raw));  // a Get
    CHECK(!evo::decodeCarSpeed(message(0x05, 0x00, 0x621, 0xC, speed50, 1), raw));  // cut short
    CHECK(!evo::decodeCarSpeed(message(0x05, 0x00, 0x621, 0xC, nullptr, 2), raw) && raw == 7);
    // VehiclePartType: TypeBody, QuantityCylinder, QuantityGear, TypeEngine, TypeSteering, TypeGearbox, TypeCapacity.
    const uint8_t diesel[] = {0x21, 0x04, 0x08, 0x06, 0x01, 0x02, 0x14};
    CHECK(evo::decodeEngineType(message(0x05, 0x00, 0x701, 0xC, diesel, 7)) == 6);
    CHECK(evo::decodeEngineType(message(0x05, 0x00, 0x701, 0xC, diesel, 4)) == 6);
    CHECK(evo::decodeEngineType(message(0x05, 0x00, 0x701, 0xC, diesel, 3)) == -1);
    CHECK(evo::decodeEngineType(message(0x05, 0x00, 0x700, 0xC, diesel, 7)) == -1);
    CHECK(evo::decodeEngineType(message(0x05, 0x02, 0x701, 0xC, diesel, 7)) == -1);
    CHECK(evo::decodeEngineType(message(0x05, 0x00, 0x701, 0xF, diesel, 7)) == -1);
    CHECK(evo::decodeEngineType(message(0x05, 0x00, 0x701, 0xC, speed50, 2)) == -1);
    const uint8_t outOfRange[] = {0x21, 0x04, 0x08, 0x16, 0x01, 0x02, 0x14};  // past the 0..15 CARPLAY reads
    CHECK(evo::decodeEngineType(message(0x05, 0x00, 0x701, 0xC, outOfRange, 7)) == -1);
    // One-byte statuses of 05.00, each up to what iDrive's proxy reads.
    const uint8_t b0[] = {0x00}, b2[] = {0x02}, b3[] = {0x03}, b4[] = {0x04}, b15[] = {0x0F}, b16[] = {0x10};
    CHECK(evo::decodeGearBox(message(0x05, 0x00, 0x228, 0xC, b3, 1)) == 3);
    CHECK(evo::decodeGearBox(message(0x05, 0x00, 0x228, 0xC, b15, 1)) == 15);
    CHECK(evo::decodeGearBox(message(0x05, 0x00, 0x228, 0xC, b16, 1)) == -1);
    CHECK(evo::decodeGearBox(message(0x05, 0x00, 0x228, 0xC, b3, 0)) == -1);
    CHECK(evo::decodeGearBox(message(0x05, 0x00, 0x228, 0xC, nullptr, 1)) == -1);
    CHECK(evo::decodeGearBox(message(0x05, 0x00, 0x228, 0xF, b3, 1)) == -1);
    CHECK(evo::decodeGearBox(message(0x05, 0x01, 0x228, 0xC, b3, 1)) == -1);
    CHECK(evo::decodeGearBox(message(0x05, 0x00, 0x22C, 0xC, b3, 1)) == -1);
    CHECK(evo::decodeReverseGear(message(0x05, 0x00, 0x22C, 0xC, b2, 1)) == 2);
    CHECK(evo::decodeReverseGear(message(0x05, 0x00, 0x22C, 0xC, b4, 1)) == -1);
    CHECK(evo::decodeReverseGear(message(0x05, 0x00, 0x228, 0xC, b2, 1)) == -1);
    CHECK(evo::decodeHandBrake(message(0x05, 0x00, 0xCB5, 0xC, b3, 1)) == 3);
    CHECK(evo::decodeHandBrake(message(0x05, 0x00, 0xCB5, 0xC, b4, 1)) == -1);
    CHECK(evo::decodeHandBrake(message(0x05, 0x00, 0xCB6, 0xC, b2, 1)) == -1);
    const uint8_t standstill[] = {0x01, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0, 0, 0, 0, 0};  // then 5 enums and 3 UWords
    CHECK(evo::decodeStandstillParkingBrake(message(0x05, 0x00, 0xD01, 0xC, standstill, 11)) == 1);
    CHECK(evo::decodeStandstillParkingBrake(message(0x05, 0x00, 0xD01, 0xC, b15, 1)) == 15);
    CHECK(evo::decodeStandstillParkingBrake(message(0x05, 0x00, 0xD01, 0xC, b16, 1)) == -1);
    CHECK(evo::decodeStandstillParkingBrake(message(0x05, 0x00, 0x701, 0xC, b0, 1)) == -1);
    // MileageKM: one ULong, high byte first (libhmibase's readUInt32).
    const uint8_t mileage[] = {0x00, 0x01, 0xE2, 0x40};  // 123456 km
    uint32_t km = 7;
    CHECK(evo::decodeMileage(message(0x05, 0x00, 0xCA0, 0xC, mileage, 4), km) && km == 123456);
    const uint8_t wide[] = {0x12, 0x34, 0x56, 0x78};
    CHECK(evo::decodeMileage(message(0x05, 0x00, 0xCA0, 0xC, wide, 4), km) && km == 0x12345678u);
    km = 7;
    CHECK(!evo::decodeMileage(message(0x05, 0x00, 0xCA0, 0xC, mileage, 3), km) && km == 7);
    CHECK(!evo::decodeMileage(message(0x05, 0x00, 0xCA1, 0xC, mileage, 4), km));
    CHECK(!evo::decodeMileage(message(0x05, 0x00, 0xCA0, 0x1, mileage, 4), km));
    // TemperatureExterior of the Climate block 71.00: the raw byte, whatever it is.
    const uint8_t cold[] = {0x00}, warm[] = {0x6E}, noValue[] = {0xFF};
    CHECK(evo::decodeOutsideTemperature(message(0x71, 0x00, 0x256, 0xC, cold, 1)) == 0);
    CHECK(evo::decodeOutsideTemperature(message(0x71, 0x00, 0x256, 0xC, warm, 1)) == 0x6E);
    CHECK(evo::decodeOutsideTemperature(message(0x71, 0x00, 0x256, 0xC, noValue, 1)) == 0xFF);
    CHECK(evo::decodeOutsideTemperature(message(0x71, 0x00, 0x255, 0xC, warm, 1)) == -1);  // the inside one
    CHECK(evo::decodeOutsideTemperature(message(0x71, 0x01, 0x256, 0xC, warm, 1)) == -1);
    CHECK(evo::decodeOutsideTemperature(message(0x05, 0x00, 0x256, 0xC, warm, 1)) == -1);
    CHECK(evo::decodeOutsideTemperature(message(0x71, 0x00, 0x256, 0xC, warm, 0)) == -1);
    // RangeTankStatus of the cluster E0.00: Pos, coolant, level, left, right, reserve, range (UWord, up to 0xFFF).
    const uint8_t tank[] = {0x00, 0x00, 0x00, 0x2A, 0x15, 0x15, 0x01, 0x02, 0x0B};
    evo::TankStatus t = {9, 9, 9};
    CHECK(evo::decodeTankStatus(message(0xE0, 0x00, 0x512, 0xC, tank, 9), t));
    CHECK(t.level == 42 && t.reserve == 1 && t.rangeKm == 523);
    CHECK(!evo::decodeTankStatus(message(0xE0, 0x00, 0x512, 0xC, tank, 8), t));
    CHECK(!evo::decodeTankStatus(message(0xE0, 0x00, 0x511, 0xC, tank, 9), t));
    CHECK(!evo::decodeTankStatus(message(0xE0, 0x01, 0x512, 0xC, tank, 9), t));
    CHECK(!evo::decodeTankStatus(message(0xE0, 0x00, 0x512, 0xF, tank, 9), t));
    const uint8_t badReserve[] = {0x00, 0x00, 0x00, 0x2A, 0x15, 0x15, 0x04, 0x02, 0x0B};
    const uint8_t badCoolant[] = {0x00, 0x00, 0x04, 0x2A, 0x15, 0x15, 0x00, 0x02, 0x0B};
    const uint8_t badRange[] = {0x00, 0x00, 0x00, 0x2A, 0x15, 0x15, 0x00, 0x10, 0x00};
    const uint8_t noRange[] = {0x00, 0x00, 0x03, 0x2A, 0x15, 0x15, 0x03, 0x0F, 0xFF};
    CHECK(!evo::decodeTankStatus(message(0xE0, 0x00, 0x512, 0xC, badReserve, 9), t));
    CHECK(!evo::decodeTankStatus(message(0xE0, 0x00, 0x512, 0xC, badCoolant, 9), t));
    CHECK(!evo::decodeTankStatus(message(0xE0, 0x00, 0x512, 0xC, badRange, 9), t));
    CHECK(t.level == 42 && t.reserve == 1 && t.rangeKm == 523);
    CHECK(evo::decodeTankStatus(message(0xE0, 0x00, 0x512, 0xC, noRange, 9), t) && t.reserve == 3 &&
          t.rangeKm == evo::kTankRangeNone);
    return true;
}

// What the statuses say for the phone's sensors, as iDrive reads them.
bool meanings() {
    // The gear: 1 neutral, 2 reverse, 3 park, 4 to 14 forward, 0 and 15 nothing; ReverseGear 2 is reverse too.
    for (int box = -1; box <= 16; ++box) {
        int32_t gear = -7;
        const bool known = evo::carGear(box, 1, gear);
        if (box == 1) {
            CHECK(known && gear == aa::kGearNeutral);
        } else if (box == 2) {
            CHECK(known && gear == aa::kGearReverse);
        } else if (box == 3) {
            CHECK(known && gear == aa::kGearPark);
        } else if (box >= 4 && box <= 14) {
            CHECK(known && gear == aa::kGearDrive);
        } else {
            CHECK(!known && gear == -7);
        }
        int32_t reverse = -7;
        CHECK(evo::carGear(box, 2, reverse) && reverse == aa::kGearReverse);
    }
    int32_t gear = -7;
    CHECK(!evo::carGear(-1, -1, gear) && !evo::carGear(15, 0, gear) && !evo::carGear(15, 3, gear) && gear == -7);
    // The parking brake: the hand brake's contact, 2 applied and 1 released; when it says nothing (0, 3, none yet),
    // StateStandstillFunctions' ParkingBrake, 1 applied.
    bool applied = false;
    CHECK(evo::parkingBrakeApplied(2, -1, applied) && applied);
    CHECK(evo::parkingBrakeApplied(2, 0, applied) && applied);
    CHECK(evo::parkingBrakeApplied(1, 1, applied) && !applied);
    applied = true;
    CHECK(!evo::parkingBrakeApplied(0, -1, applied) && !evo::parkingBrakeApplied(3, -1, applied) &&
          !evo::parkingBrakeApplied(-1, -1, applied) && applied);
    CHECK(evo::parkingBrakeApplied(0, 1, applied) && applied);
    CHECK(evo::parkingBrakeApplied(3, 2, applied) && !applied);
    applied = true;
    CHECK(evo::parkingBrakeApplied(-1, 0, applied) && !applied);
    CHECK(evo::parkingBrakeApplied(-1, 15, applied) && !applied);
    // The outside temperature: value / 2 - 40 C, valid up to 250 (85 C).
    int32_t e3 = 7;
    CHECK(evo::outsideTemperatureE3(0, e3) && e3 == -40000);
    CHECK(evo::outsideTemperatureE3(1, e3) && e3 == -39500);
    CHECK(evo::outsideTemperatureE3(0x6E, e3) && e3 == 15000);
    CHECK(evo::outsideTemperatureE3(80, e3) && e3 == 0);
    CHECK(evo::outsideTemperatureE3(250, e3) && e3 == 85000);
    e3 = 7;
    CHECK(!evo::outsideTemperatureE3(251, e3) && !evo::outsideTemperatureE3(255, e3) &&
          !evo::outsideTemperatureE3(-1, e3) && e3 == 7);
    // The tank: its reserve 0 or 1 and its range unless 0xFFF; nothing at all when the reserve says nothing.
    aa::CarReadings r;
    evo::TankStatus t = {42, 0, 523};
    evo::tankReadings(t, r);
    CHECK(r.hasLowFuel && !r.lowFuel && r.hasFuelRange && r.fuelRangeKm == 523);
    t.reserve = 1;
    t.rangeKm = evo::kTankRangeNone;
    evo::tankReadings(t, r);
    CHECK(r.hasLowFuel && r.lowFuel && !r.hasFuelRange);
    t.rangeKm = 0;
    evo::tankReadings(t, r);
    CHECK(r.hasFuelRange && r.fuelRangeKm == 0);
    for (uint8_t reserve = 2; reserve <= 3; ++reserve) {
        t.reserve = reserve;
        t.rangeKm = 523;
        evo::tankReadings(t, r);
        CHECK(!r.hasLowFuel && !r.hasFuelRange);
    }
    return true;
}

bool speedScaleAndValidity() {
    // 1/64 km/h, as navTimPascd converts it: value / 64 * 1000 / 3600 m/s.
    const evo::WheelSpeed s36(2304, 1000);  // 36 km/h
    CHECK(s36.kmh() == 36.0 && s36.mps() == 10.0);
    const evo::WheelSpeed s50(3200, 1000);
    CHECK(s50.kmh() == 50.0 && s50.mps() > 13.888 && s50.mps() < 13.889);
    CHECK(evo::WheelSpeed(1, 0).kmh() == 1.0 / 64);
    // Valid: a value the car gave, however old, as CARPLAY samples its last one; its age for the log only.
    CHECK(s36.valid() && evo::WheelSpeed(0, 1000).valid());
    CHECK(s36.ageMs(1000) == 0 && s36.ageMs(1999) == 999 && s36.ageMs(71000) == 70000);
    CHECK(s36.ageMs(990) == 0);  // stored on the reader's thread just after the main loop read its clock
    CHECK(!evo::WheelSpeed(evo::kCarSpeedInvalid, 1000).valid());  // no value is never valid
    CHECK(!evo::WheelSpeed().valid());                             // nothing came yet
    evo::WheelSpeed unseen;
    unseen.raw = 0;
    unseen.atMs = 1000;
    CHECK(!unseen.valid());                          // a value that never came, whatever it holds
    const evo::WheelSpeed wrapping(0, 0xFFFFFF00u);  // the 32-bit clock wraps
    CHECK(wrapping.ageMs(0xFFFFFF00u + 999) == 999 && wrapping.ageMs(0x000002E8u) == 1000);
    return true;
}

bool engineTypes() {
    // As CARPLAY tells the iPhone (CConnection::GetUserFriendlyName): 0, 4, 5 gasoline, 6, 7 diesel, 8, 9 electric;
    // 15 and the values it leaves alone say nothing.
    for (int type = -1; type <= 16; ++type) {
        aa::FuelType fuel = aa::FuelType::kDiesel;
        const bool known = evo::engineFuel(type, fuel);
        if (type == 0 || type == 4 || type == 5) {
            CHECK(known && fuel == aa::FuelType::kUnleaded);
        } else if (type == 6 || type == 7) {
            CHECK(known && fuel == aa::FuelType::kDiesel);
        } else if (type == 8 || type == 9) {
            CHECK(known && fuel == aa::FuelType::kElectric);
        } else {
            CHECK(!known && fuel == aa::FuelType::kDiesel);
        }
    }
    CHECK(!strcmp(evo::fuelName(aa::FuelType::kUnleaded), "petrol") &&
          !strcmp(evo::fuelName(aa::FuelType::kDiesel), "diesel") &&
          !strcmp(evo::fuelName(aa::FuelType::kElectric), "electric"));
    return true;
}

// Each read: its block and instance, its function, a Get, and its parameters' length (and first two bytes).
bool isGet(const Sent& s, uint8_t fblock, uint16_t fkt, uint16_t len = 0) {
    return s.fblock == fblock && s.inst == 0x00 && s.fkt == fkt && s.op == evo::kMostOpGet && s.len == len;
}

bool onTheBus() {
    // At the first tick: a copy of 05.00, 71.00 and E0.00, then one plain read of each function, and nothing more ever
    // after.
    FakePort port;
    evo::CarVehicle vehicle;
    vehicle.readWheelSpeed(true);
    CHECK(vehicle.dueInMs(0) == 0);
    vehicle.tick(0, port);
    CHECK(port.shadows.size() == 3);
    CHECK(port.shadows[0].fblock == 0x05 && port.shadows[0].inst == 0x00 && port.shadows[0].on);
    CHECK(port.shadows[1].fblock == 0x71 && port.shadows[1].inst == 0x00 && port.shadows[1].on);
    CHECK(port.shadows[2].fblock == 0xE0 && port.shadows[2].inst == 0x00 && port.shadows[2].on);
    CHECK(port.sent.size() == 9);
    CHECK(isGet(port.sent[0], 0x05, 0x621) && isGet(port.sent[1], 0x05, 0x701));
    CHECK(isGet(port.sent[2], 0x05, 0x228) && isGet(port.sent[3], 0x05, 0x22C) && isGet(port.sent[4], 0x05, 0xCB5) &&
          isGet(port.sent[5], 0x05, 0xD01) && isGet(port.sent[6], 0x05, 0xCA0));
    CHECK(isGet(port.sent[7], 0x71, 0x256));
    // The tank's read names position 0, as iDrive's car data asks it (TSimpleProperty0: get(0)).
    CHECK(isGet(port.sent[8], 0xE0, 0x512, 2) && port.sent[8].first == 0x00 && port.sent[8].second == 0x00);
    CHECK(vehicle.dueInMs(0) > 100);
    vehicle.tick(100, port);
    vehicle.tick(5000, port);
    CHECK(port.sent.size() == 9 && port.shadows.size() == 3);
    // Its messages only: the three blocks' instance 0.
    CHECK(vehicle.wants(message(0x05, 0x00, 0x621, 0xC, nullptr, 0)) &&
          vehicle.wants(message(0x05, 0x00, 0xC31, 0xC, nullptr, 0)) &&
          vehicle.wants(message(0x71, 0x00, 0x256, 0xC, nullptr, 0)) &&
          vehicle.wants(message(0xE0, 0x00, 0x512, 0xC, nullptr, 0)));
    CHECK(!vehicle.wants(message(0x05, 0x01, 0x621, 0xC, nullptr, 0)) &&
          !vehicle.wants(message(0x15, 0x00, 0x621, 0xC, nullptr, 0)) &&
          !vehicle.wants(message(0x03, 0x00, 0xC03, 0xC, nullptr, 0)) &&
          !vehicle.wants(message(0x71, 0x01, 0x256, 0xC, nullptr, 0)) &&
          !vehicle.wants(message(0xE0, 0x01, 0x512, 0xC, nullptr, 0)) &&
          !vehicle.wants(message(0xE5, 0x00, 0x512, 0xC, nullptr, 0)));
    // The wheel speed as it comes, and the fuel the phone is told.
    CHECK(!vehicle.wheelSpeed().seen);
    aa::FuelType fuel = aa::FuelType::kUnleaded;
    CHECK(!evo::CarVehicle::fuelQuery(&fuel, &vehicle) && fuel == aa::FuelType::kUnleaded);
    const uint8_t stopped[] = {0x00, 0x00};
    const uint32_t before = evo::monoMs();
    vehicle.onMessage(message(0x05, 0x00, 0x621, 0xC, stopped, 2));
    evo::WheelSpeed w = vehicle.wheelSpeed();
    CHECK(w.seen && w.raw == 0 && w.valid() && w.atMs - before < 1000);
    const uint8_t moving[] = {0x0C, 0x80};
    vehicle.onMessage(message(0x05, 0x00, 0x621, 0xC, moving, 2));
    CHECK(vehicle.wheelSpeed().raw == 3200);
    const uint8_t gone[] = {0xFF, 0xFF};
    vehicle.onMessage(message(0x05, 0x00, 0x621, 0xC, gone, 2));
    w = vehicle.wheelSpeed();
    CHECK(w.seen && w.raw == evo::kCarSpeedInvalid && !w.valid());
    const uint8_t electric[] = {0x21, 0x00, 0x01, 0x08, 0x01, 0x05, 0x00};
    vehicle.onMessage(message(0x05, 0x00, 0x701, 0xC, electric, 7));
    CHECK(evo::CarVehicle::fuelQuery(&fuel, &vehicle) && fuel == aa::FuelType::kElectric);
    const uint8_t noType[] = {0x21, 0x00, 0x01, 0x0F, 0x01, 0x05, 0x00};
    vehicle.onMessage(message(0x05, 0x00, 0x701, 0xC, noType, 7));
    fuel = aa::FuelType::kDiesel;
    CHECK(!evo::CarVehicle::fuelQuery(&fuel, &vehicle) && fuel == aa::FuelType::kDiesel);
    CHECK(!evo::CarVehicle::fuelQuery(nullptr, &vehicle) && !evo::CarVehicle::fuelQuery(&fuel, nullptr));
    const uint8_t error[] = {0x01, 0x02};  // an error answer changes nothing
    vehicle.onMessage(message(0x05, 0x00, 0x621, 0xF, error, 2));
    CHECK(vehicle.wheelSpeed().raw == evo::kCarSpeedInvalid);
    vehicle.onMessage(message(0x05, 0x00, 0x621, 0xC, stopped, 2));
    CHECK(vehicle.wheelSpeed().valid());
    // The end: each copy given back while the connection holds; nothing else sent; the last speed forgotten.
    vehicle.finish(port);
    CHECK(port.shadows.size() == 6 && port.sent.size() == 9 && !vehicle.wheelSpeed().seen);
    CHECK(port.shadows[3].fblock == 0x05 && port.shadows[3].inst == 0x00 && !port.shadows[3].on);
    CHECK(port.shadows[4].fblock == 0x71 && port.shadows[4].inst == 0x00 && !port.shadows[4].on);
    CHECK(port.shadows[5].fblock == 0xE0 && port.shadows[5].inst == 0x00 && !port.shadows[5].on);
    vehicle.summary();
    return true;
}

// The statuses as they come, into the readings for the phone's sensors.
bool readingsForThePhone() {
    FakePort port;
    evo::CarVehicle vehicle;
    vehicle.keepLogs(true);
    vehicle.tick(0, port);
    aa::CarReadings r = vehicle.readings();
    CHECK(!r.hasGear && !r.hasParkingBrake && !r.hasTemperature && !r.hasOdometer && !r.hasFuelRange && !r.hasLowFuel);
    CHECK(aa::carSensorMask(r) == 0);
    // The gear.
    const uint8_t park[] = {0x03}, reverse[] = {0x02}, drive[] = {0x05}, unknown[] = {0x0F}, engaged[] = {0x02},
                  released[] = {0x01};
    vehicle.onMessage(message(0x05, 0x00, 0x228, 0xC, park, 1));
    r = vehicle.readings();
    CHECK(r.hasGear && r.gear == aa::kGearPark);
    vehicle.onMessage(message(0x05, 0x00, 0x228, 0xC, drive, 1));
    CHECK(vehicle.readings().gear == aa::kGearDrive);
    vehicle.onMessage(message(0x05, 0x00, 0x228, 0xC, unknown, 1));
    CHECK(!vehicle.readings().hasGear);  // no information: no stale gear either
    vehicle.onMessage(message(0x05, 0x00, 0x22C, 0xC, engaged, 1));
    r = vehicle.readings();
    CHECK(r.hasGear && r.gear == aa::kGearReverse);  // a manual gearbox's reverse
    vehicle.onMessage(message(0x05, 0x00, 0x22C, 0xC, released, 1));
    CHECK(!vehicle.readings().hasGear);  // the GearBox still says nothing
    vehicle.onMessage(message(0x05, 0x00, 0x228, 0xC, reverse, 1));
    CHECK(vehicle.readings().gear == aa::kGearReverse);
    // The parking brake: the hand brake's contact, else the standstill functions'.
    const uint8_t noContact[] = {0x03}, standstillOn[] = {0x01, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
    vehicle.onMessage(message(0x05, 0x00, 0xCB5, 0xC, noContact, 1));
    CHECK(!vehicle.readings().hasParkingBrake);
    vehicle.onMessage(message(0x05, 0x00, 0xD01, 0xC, standstillOn, 11));
    r = vehicle.readings();
    CHECK(r.hasParkingBrake && r.parkingBrake);
    vehicle.onMessage(message(0x05, 0x00, 0xCB5, 0xC, released, 1));
    r = vehicle.readings();
    CHECK(r.hasParkingBrake && !r.parkingBrake);
    // The outside temperature, in thousandths of a degree.
    const uint8_t minus5[] = {0x46}, none[] = {0xFF};
    vehicle.onMessage(message(0x71, 0x00, 0x256, 0xC, minus5, 1));
    r = vehicle.readings();
    CHECK(r.hasTemperature && r.temperatureE3 == -5000);
    vehicle.onMessage(message(0x71, 0x00, 0x256, 0xC, none, 1));
    CHECK(!vehicle.readings().hasTemperature);
    // The odometer in km.
    const uint8_t mileage[] = {0x00, 0x01, 0xE2, 0x40}, huge[] = {0xFF, 0xFF, 0xFF, 0xFF};
    vehicle.onMessage(message(0x05, 0x00, 0xCA0, 0xC, mileage, 4));
    r = vehicle.readings();
    CHECK(r.hasOdometer && r.odometerKm == 123456);
    vehicle.onMessage(message(0x05, 0x00, 0xCA0, 0xC, huge, 4));
    CHECK(!vehicle.readings().hasOdometer);  // past what the phone's field holds
    vehicle.onMessage(message(0x05, 0x00, 0xCA0, 0xC, mileage, 4));
    // The tank: range and reserve; a status whose reserve says nothing gives neither.
    const uint8_t tank[] = {0x00, 0x00, 0x00, 0x2A, 0x15, 0x15, 0x00, 0x02, 0x0B};
    const uint8_t silent[] = {0x00, 0x00, 0x00, 0x2A, 0x15, 0x15, 0x02, 0x02, 0x0B};
    vehicle.onMessage(message(0xE0, 0x00, 0x512, 0xC, tank, 9));
    r = vehicle.readings();
    CHECK(r.hasFuelRange && r.fuelRangeKm == 523 && r.hasLowFuel && !r.lowFuel);
    CHECK(aa::carSensorMask(r) == ((1u << 5) | (1u << 6) | (1u << 7) | (1u << 8)));
    vehicle.onMessage(message(0xE0, 0x00, 0x512, 0xC, silent, 9));
    r = vehicle.readings();
    CHECK(!r.hasFuelRange && !r.hasLowFuel);
    // Error answers change nothing.
    const uint8_t error[] = {0x01, 0x02};
    vehicle.onMessage(message(0x05, 0x00, 0x228, 0xF, error, 2));
    vehicle.onMessage(message(0x71, 0x00, 0x256, 0xF, error, 2));
    vehicle.onMessage(message(0xE0, 0x00, 0x512, 0xF, error, 2));
    r = vehicle.readings();
    CHECK(r.hasGear && r.gear == aa::kGearReverse && r.hasOdometer && r.hasParkingBrake);
    // The connection lost: every reading stale, none given to the phone any more.
    vehicle.connectionLost();
    r = vehicle.readings();
    CHECK(!r.hasGear && !r.hasParkingBrake && !r.hasTemperature && !r.hasOdometer && !r.hasFuelRange && !r.hasLowFuel);
    vehicle.summary();
    return true;
}

bool withoutWheelSpeed() {
    // The car's position does not go to the phone (no GNSS ring, the phone's GPS box): everything but the speed.
    FakePort port;
    evo::CarVehicle vehicle;
    vehicle.tick(0, port);
    CHECK(port.shadows.size() == 3 && port.sent.size() == 8 && port.sent[0].fkt == 0x701);
    for (size_t i = 0; i < port.sent.size(); ++i) {
        CHECK(port.sent[i].fkt != 0x621);
    }
    const uint8_t moving[] = {0x0C, 0x80};
    vehicle.onMessage(message(0x05, 0x00, 0x621, 0xC, moving, 2));  // let through by another read's filter bit
    CHECK(!vehicle.wheelSpeed().seen);
    // vmostd refuses the copies: nothing is read, nothing given back.
    FakePort refusing;
    refusing.shadowRc = 5;
    evo::CarVehicle unread;
    unread.readWheelSpeed(true);
    unread.tick(0, refusing);
    CHECK(refusing.shadows.size() == 3 && refusing.sent.empty());
    unread.finish(refusing);
    CHECK(refusing.shadows.size() == 3);
    // vmostd refuses one block's copy: that block alone is neither read nor given back.
    for (int which = 0; which < 3; ++which) {
        static const uint8_t blocks[] = {0x05, 0x71, 0xE0};
        FakePort partial;
        partial.refused = blocks[which];
        evo::CarVehicle some;
        some.tick(0, partial);
        CHECK(partial.shadows.size() == 3);
        for (size_t i = 0; i < partial.sent.size(); ++i) {
            CHECK(partial.sent[i].fblock != blocks[which]);
        }
        CHECK(partial.sent.size() == (which == 0 ? 2u : 7u));
        some.finish(partial);
        CHECK(partial.shadows.size() == 5);
        for (size_t i = 3; i < partial.shadows.size(); ++i) {
            CHECK(partial.shadows[i].fblock != blocks[which] && !partial.shadows[i].on);
        }
    }
    // The connection lost: nothing more can be asked, the copies are not given back.
    FakePort lost;
    evo::CarVehicle cut;
    cut.readWheelSpeed(true);
    cut.tick(0, lost);
    cut.connectionLost();
    cut.finish(lost);
    CHECK(lost.shadows.size() == 3 && lost.sent.size() == 9);
    // The connection gone before the end: the copies are not given back either.
    FakePort down;
    evo::CarVehicle closing;
    closing.tick(0, down);
    down.up = false;
    closing.finish(down);
    CHECK(down.shadows.size() == 3);
    return true;
}

// A CarSpeed2 status from the car.
void say(evo::CarVehicle& vehicle, uint16_t raw) {
    const uint8_t data[2] = {static_cast<uint8_t>(raw >> 8), static_cast<uint8_t>(raw & 0xFF)};
    vehicle.onMessage(message(0x05, 0x00, 0x621, 0xC, data, 2));
}

// The receiver's fix at t ms, drifting about a metre a second whatever the car does.
aa::CarLocation drifting(uint32_t t) {
    return evo::gpsDegrees(48.1 + (t / 1000) * 0.00001, 11.5, t);
}

// The position held on the last speed, as CARPLAY keeps it: a car that sends its speed only when it changes (70 s
// without a value at a stop, as the M2 F87 of #265) keeps the position where it stopped for the whole stop, with
// nothing asked of the bus but the one read at the start; the first speed that is not 0 lets it go. Then each end of
// the hold: 0xFFFF, the connection lost, the reader stopped, a new start of the service.
bool holdLikeCarPlay() {
    FakePort port;
    evo::CarVehicle vehicle;
    vehicle.readWheelSpeed(true);
    vehicle.tick(0, port);
    CHECK(port.sent.size() == 9);
    evo::StandstillHold hold;
    uint16_t last = evo::kCarSpeedInvalid;
    int32_t stoppedLat = 0;
    // The main loop's turns: 10 s driving at about 30 km/h, a 70 s stop, 5 s driving again.
    for (uint32_t t = 0; t < 85000; t += 100) {
        const bool still = t >= 10000 && t < 80000;
        const uint16_t speed = still ? 0 : static_cast<uint16_t>(1920 + (t / 100) % 8);
        if (speed != last) {
            say(vehicle, speed);  // the car's status, only when its speed changes
            last = speed;
        }
        vehicle.tick(t, port);
        const aa::CarLocation fix = drifting(t);
        const aa::CarLocation p = hold.apply(fix, vehicle.wheelSpeed());
        CHECK(p.valid);
        if (still) {
            stoppedLat = stoppedLat ? stoppedLat : p.latitudeE6;
            CHECK(hold.holding() && p.latitudeE6 == stoppedLat && p.hasSpeed && p.speedMps == 0 && !p.hasBearing);
        } else {
            CHECK(!hold.holding() && p.latitudeE6 == fix.latitudeE6 && p.hasSpeed && p.speedMps > 8);
        }
    }
    CHECK(stoppedLat == drifting(10000).latitudeE6 && stoppedLat != drifting(79900).latitudeE6);
    CHECK(port.sent.size() == 9);  // the one read of each function at the start, nothing more
    // Moving off: the first value that is not 0, however small, lets the position go.
    say(vehicle, 0);
    CHECK(hold.apply(drifting(90000), vehicle.wheelSpeed()).latitudeE6 == drifting(90000).latitudeE6);
    CHECK(hold.holding() && hold.apply(drifting(95000), vehicle.wheelSpeed()).latitudeE6 == drifting(90000).latitudeE6);
    say(vehicle, 1);  // 1/64 km/h
    aa::CarLocation p = hold.apply(drifting(95100), vehicle.wheelSpeed());
    CHECK(!hold.holding() && p.latitudeE6 == drifting(95100).latitudeE6 && p.hasSpeed && p.speedMps > 0);
    // 0xFFFF: the car no longer knows its speed, the receiver's fix as it is.
    say(vehicle, 0);
    hold.apply(drifting(96000), vehicle.wheelSpeed());
    say(vehicle, evo::kCarSpeedInvalid);
    p = hold.apply(drifting(99000), vehicle.wheelSpeed());
    CHECK(!hold.holding() && p.latitudeE6 == drifting(99000).latitudeE6 && !p.hasSpeed);
    // The connection lost: the last speed forgotten, the hold ends and nothing holds it again.
    say(vehicle, 0);
    hold.apply(drifting(100000), vehicle.wheelSpeed());
    CHECK(hold.holding());
    vehicle.connectionLost();
    CHECK(!vehicle.wheelSpeed().seen);
    p = hold.apply(drifting(103000), vehicle.wheelSpeed());
    CHECK(!hold.holding() && p.latitudeE6 == drifting(103000).latitudeE6);
    CHECK(port.sent.size() == 9);
    // The reader stopped: likewise.
    FakePort closing;
    evo::CarVehicle stopping;
    stopping.readWheelSpeed(true);
    stopping.tick(0, closing);
    say(stopping, 0);
    evo::StandstillHold held;
    held.apply(drifting(1000), stopping.wheelSpeed());
    CHECK(held.holding());
    stopping.finish(closing);
    p = held.apply(drifting(5000), stopping.wheelSpeed());
    CHECK(!held.holding() && p.latitudeE6 == drifting(5000).latitudeE6);
    // A new start of the service: no speed before the car sends one, nothing held.
    evo::CarVehicle restarted;
    evo::StandstillHold cold;
    p = cold.apply(drifting(7000), restarted.wheelSpeed());
    CHECK(!restarted.wheelSpeed().valid() && !cold.holding() && p.latitudeE6 == drifting(7000).latitudeE6);
    vehicle.summary();
    return true;
}

}  // namespace

int main() {
    if (!decoders() || !meanings() || !speedScaleAndValidity() || !engineTypes() || !onTheBus() ||
        !readingsForThePhone() || !withoutWheelSpeed() || !holdLikeCarPlay()) {
        return 1;
    }
    puts(
        "PASS car vehicle: CarSpeed2 and VehiclePartType as CARPLAY decodes them, 1/64 km/h, the last speed kept "
        "however old as CARPLAY keeps it, engine types as CarPlay names them; gear, parking brake, odometer, outside "
        "temperature and tank as iDrive reads them, none once the connection is lost; one copy per block and one Get "
        "per function, given back at the end; the position held through a 70 s stop of a car that sends its speed only "
        "when it changes, released at the first speed that is not 0, ended by 0xFFFF, a lost connection or the reader "
        "stopping");
    return 0;
}
