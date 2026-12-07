// Copyright (c) 2026 Jiraiya43
// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The car's wheel speed and engine type (Vehicle 0x05.00, platform/car_vehicle.hpp) on a fake vMOST connection: the
// statuses as CARPLAY decodes them, what is asked of the bus (one copy, one Get per function, nothing else), the
// speed's freshness and scale, and the fuel told to the phone. Runs on the PC and on ARM under QEMU.
#include <stdio.h>
#include <string.h>

#include <vector>

#include "car_vehicle.hpp"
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
};
struct Shadow {
    uint8_t fblock, inst;
    bool on;
};
class FakePort : public evo::VmostPort {
public:
    FakePort() : shadowRc(0), sendRc(0), up(true) {}
    int send(evo::VmostMsgOut& m) override {
        Sent s = {m.fblock, m.inst, m.fkt, m.op, m.len};
        sent.push_back(s);
        return sendRc;
    }
    int shadow(uint8_t fblock, uint8_t inst, bool on) override {
        Shadow s = {fblock, inst, on};
        shadows.push_back(s);
        return shadowRc;
    }
    void pump(int) override {}
    bool linked() override { return up; }
    int shadowRc, sendRc;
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
    return true;
}

bool speedScaleAndFreshness() {
    // 1/64 km/h, as navTimPascd converts it: value / 64 * 1000 / 3600 m/s.
    const evo::WheelSpeed s36(2304, 1000);  // 36 km/h
    CHECK(s36.kmh() == 36.0 && s36.mps() == 10.0);
    const evo::WheelSpeed s50(3200, 1000);
    CHECK(s50.kmh() == 50.0 && s50.mps() > 13.888 && s50.mps() < 13.889);
    CHECK(evo::WheelSpeed(1, 0).kmh() == 1.0 / 64);
    // Fresh: a valid value that came less than a second ago.
    CHECK(s36.fresh(1000) && s36.fresh(1999) && !s36.fresh(2000) && !s36.fresh(90000));
    CHECK(s36.fresh(990));  // stored on the reader's thread just after the main loop read its clock
    CHECK(!s36.fresh(1000 - 1000));
    CHECK(!evo::WheelSpeed(evo::kCarSpeedInvalid, 1000).fresh(1000));     // no value is never fresh
    CHECK(!evo::WheelSpeed().fresh(0) && !evo::WheelSpeed().fresh(500));  // nothing came yet
    evo::WheelSpeed unseen;
    unseen.raw = 0;
    unseen.atMs = 1000;
    CHECK(!unseen.fresh(1000));                      // a value that never came, whatever it holds
    const evo::WheelSpeed wrapping(0, 0xFFFFFF00u);  // the 32-bit clock wraps
    CHECK(wrapping.fresh(0xFFFFFF00u + 999) && wrapping.fresh(0x000002E0u) && !wrapping.fresh(0x000002E8u));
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

bool onTheBus() {
    // At the first tick: a copy of 05.00, then one plain read of each function, and nothing more ever after.
    FakePort port;
    evo::CarVehicle vehicle;
    vehicle.readWheelSpeed(true);
    CHECK(vehicle.dueInMs(0) == 0);
    vehicle.tick(0, port);
    CHECK(port.shadows.size() == 1 && port.shadows[0].fblock == 0x05 && port.shadows[0].inst == 0x00 &&
          port.shadows[0].on);
    CHECK(port.sent.size() == 2);
    CHECK(port.sent[0].fblock == 0x05 && port.sent[0].inst == 0x00 && port.sent[0].fkt == 0x621 &&
          port.sent[0].op == evo::kMostOpGet && port.sent[0].len == 0);
    CHECK(port.sent[1].fblock == 0x05 && port.sent[1].inst == 0x00 && port.sent[1].fkt == 0x701 &&
          port.sent[1].op == evo::kMostOpGet && port.sent[1].len == 0);
    CHECK(vehicle.dueInMs(0) > 100);
    vehicle.tick(100, port);
    vehicle.tick(5000, port);
    CHECK(port.sent.size() == 2 && port.shadows.size() == 1);
    // Its messages only: the block's instance 0.
    CHECK(vehicle.wants(message(0x05, 0x00, 0x621, 0xC, nullptr, 0)) &&
          vehicle.wants(message(0x05, 0x00, 0xC31, 0xC, nullptr, 0)));
    CHECK(!vehicle.wants(message(0x05, 0x01, 0x621, 0xC, nullptr, 0)) &&
          !vehicle.wants(message(0x15, 0x00, 0x621, 0xC, nullptr, 0)) &&
          !vehicle.wants(message(0x03, 0x00, 0xC03, 0xC, nullptr, 0)));
    // The wheel speed as it comes, and the fuel the phone is told.
    CHECK(!vehicle.wheelSpeed().seen);
    aa::FuelType fuel = aa::FuelType::kUnleaded;
    CHECK(!evo::CarVehicle::fuelQuery(&fuel, &vehicle) && fuel == aa::FuelType::kUnleaded);
    const uint8_t stopped[] = {0x00, 0x00};
    const uint32_t before = evo::monoMs();
    vehicle.onMessage(message(0x05, 0x00, 0x621, 0xC, stopped, 2));
    evo::WheelSpeed w = vehicle.wheelSpeed();
    CHECK(w.seen && w.raw == 0 && w.fresh(evo::monoMs()) && w.atMs - before < 1000);
    const uint8_t moving[] = {0x0C, 0x80};
    vehicle.onMessage(message(0x05, 0x00, 0x621, 0xC, moving, 2));
    CHECK(vehicle.wheelSpeed().raw == 3200);
    const uint8_t gone[] = {0xFF, 0xFF};
    vehicle.onMessage(message(0x05, 0x00, 0x621, 0xC, gone, 2));
    w = vehicle.wheelSpeed();
    CHECK(w.seen && w.raw == evo::kCarSpeedInvalid && !w.fresh(evo::monoMs()));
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
    // The end: the copy given back while the connection holds; nothing else sent.
    vehicle.finish(port);
    CHECK(port.shadows.size() == 2 && port.shadows[1].fblock == 0x05 && port.shadows[1].inst == 0x00 &&
          !port.shadows[1].on && port.sent.size() == 2);
    vehicle.summary();
    return true;
}

bool withoutWheelSpeed() {
    // The car's position does not go to the phone (no GNSS ring, the phone's GPS box): the engine type alone.
    FakePort port;
    evo::CarVehicle vehicle;
    vehicle.tick(0, port);
    CHECK(port.shadows.size() == 1 && port.sent.size() == 1 && port.sent[0].fkt == 0x701);
    const uint8_t moving[] = {0x0C, 0x80};
    vehicle.onMessage(message(0x05, 0x00, 0x621, 0xC, moving, 2));  // let through by another read's filter bit
    CHECK(!vehicle.wheelSpeed().seen);
    // vmostd refuses the copy: nothing is read, nothing given back.
    FakePort refusing;
    refusing.shadowRc = 5;
    evo::CarVehicle unread;
    unread.readWheelSpeed(true);
    unread.tick(0, refusing);
    CHECK(refusing.shadows.size() == 1 && refusing.sent.empty());
    unread.finish(refusing);
    CHECK(refusing.shadows.size() == 1);
    // The connection lost: nothing more can be asked, the copy is not given back.
    FakePort lost;
    evo::CarVehicle cut;
    cut.readWheelSpeed(true);
    cut.tick(0, lost);
    cut.connectionLost();
    cut.finish(lost);
    CHECK(lost.shadows.size() == 1 && lost.sent.size() == 2);
    // The connection gone before the end: the copy is not given back either.
    FakePort down;
    evo::CarVehicle closing;
    closing.tick(0, down);
    down.up = false;
    closing.finish(down);
    CHECK(down.shadows.size() == 1);
    return true;
}

}  // namespace

int main() {
    if (!decoders() || !speedScaleAndFreshness() || !engineTypes() || !onTheBus() || !withoutWheelSpeed()) {
        return 1;
    }
    puts(
        "PASS car vehicle: CarSpeed2 and VehiclePartType as CARPLAY decodes them, 1/64 km/h, fresh under 1 s only, "
        "engine types as CarPlay names them, one copy and one Get per function, given back at the end");
    return 0;
}
