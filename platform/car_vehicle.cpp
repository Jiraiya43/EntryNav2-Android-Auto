// Copyright (c) 2026 Jiraiya43
// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The car's wheel speed, engine type, gear, parking brake, odometer, outside temperature and tank, read from the
// Vehicle, Climate and cluster blocks over vMOST (see car_vehicle.hpp).
#include "car_vehicle.hpp"

#include <stdio.h>
#include <string.h>

#include "evo_log.hpp"
#include "mutex_lock.hpp"

namespace evo {
namespace {

// Every function read: its block, and what it says in the log.
struct Read {
    uint8_t fblock, inst;
    uint16_t fkt;
    const char* what;
};
const Read kReads[] = {
    {kVehicleFblock, kVehicleInstance, kCarSpeedFkt, "wheel speed"},
    {kVehicleFblock, kVehicleInstance, kPartTypeFkt, "engine type"},
    {kVehicleFblock, kVehicleInstance, kGearBoxFkt, "gear"},
    {kVehicleFblock, kVehicleInstance, kReverseGearFkt, "reverse gear"},
    {kVehicleFblock, kVehicleInstance, kHandBrakeFkt, "hand brake"},
    {kVehicleFblock, kVehicleInstance, kStandstillFkt, "standstill functions"},
    {kVehicleFblock, kVehicleInstance, kMileageFkt, "odometer"},
    {kClimateFblock, kClimateInstance, kOutsideTemperatureFkt, "outside temperature"},
    {kKombiFblock, kKombiInstance, kRangeTankFkt, "tank"},
};
const size_t kReadCount = sizeof(kReads) / sizeof(kReads[0]);

// The kinds of value with a line of their own.
enum Kind { kGearKind, kBrakeKind, kTemperatureKind, kOdometerKind, kTankKind, kKindCount };
const char* const kKindNames[kKindCount] = {"gear", "parking brake", "outside temperature", "odometer", "tank"};
const unsigned kChangesLogged = 200;

bool isStatus(const VmostMsgView& m, uint8_t fblock, uint8_t inst, uint16_t fkt, uint16_t len) {
    return m.fblock == fblock && m.inst == inst && m.fkt == fkt && m.op == kMostOpStatus && m.data && m.len >= len;
}

// The first byte of a status of the Vehicle block, up to max; -1 otherwise.
int vehicleByte(const VmostMsgView& m, uint16_t fkt, uint8_t max) {
    if (!isStatus(m, kVehicleFblock, kVehicleInstance, fkt, 1) || m.data[0] > max) {
        return -1;
    }
    return m.data[0];
}

const char* gearName(int32_t gear) {
    switch (gear) {
        case aa::kGearNeutral:
            return "neutral";
        case aa::kGearDrive:
            return "drive";
        case aa::kGearPark:
            return "park";
        default:
            return "reverse";
    }
}

// A raw value as the log shows it: "none" before its first status.
const char* rawText(int value, char* buf, size_t size) {
    if (value < 0) {
        return "none";
    }
    snprintf(buf, size, "%d", value);
    return buf;
}

}  // namespace

bool decodeCarSpeed(const VmostMsgView& m, uint16_t& raw) {
    if (!isStatus(m, kVehicleFblock, kVehicleInstance, kCarSpeedFkt, 2)) {
        return false;
    }
    raw = static_cast<uint16_t>((m.data[0] << 8) | m.data[1]);
    return true;
}

int decodeEngineType(const VmostMsgView& m) {
    if (!isStatus(m, kVehicleFblock, kVehicleInstance, kPartTypeFkt, 4) || m.data[3] > 15) {
        return -1;
    }
    return m.data[3];
}

int decodeGearBox(const VmostMsgView& m) {
    return vehicleByte(m, kGearBoxFkt, 15);
}

int decodeReverseGear(const VmostMsgView& m) {
    return vehicleByte(m, kReverseGearFkt, 3);
}

int decodeHandBrake(const VmostMsgView& m) {
    return vehicleByte(m, kHandBrakeFkt, 3);
}

int decodeStandstillParkingBrake(const VmostMsgView& m) {
    return vehicleByte(m, kStandstillFkt, 15);
}

bool decodeMileage(const VmostMsgView& m, uint32_t& km) {
    if (!isStatus(m, kVehicleFblock, kVehicleInstance, kMileageFkt, 4)) {
        return false;
    }
    km = (static_cast<uint32_t>(m.data[0]) << 24) | (static_cast<uint32_t>(m.data[1]) << 16) |
         (static_cast<uint32_t>(m.data[2]) << 8) | m.data[3];
    return true;
}

int decodeOutsideTemperature(const VmostMsgView& m) {
    if (!isStatus(m, kClimateFblock, kClimateInstance, kOutsideTemperatureFkt, 1)) {
        return -1;
    }
    return m.data[0];
}

bool decodeTankStatus(const VmostMsgView& m, TankStatus& tank) {
    if (!isStatus(m, kKombiFblock, kKombiInstance, kRangeTankFkt, 9)) {
        return false;
    }
    const uint16_t range = static_cast<uint16_t>((m.data[7] << 8) | m.data[8]);
    if (m.data[2] > 3 || m.data[6] > 3 || range > kTankRangeNone) {
        return false;  // past what iDrive's proxy reads: it drops the whole status
    }
    tank.level = m.data[3];
    tank.reserve = m.data[6];
    tank.rangeKm = range;
    return true;
}

bool carGear(int gearBox, int reverseGear, int32_t& gear) {
    if (gearBox == 2 || reverseGear == 2) {
        gear = aa::kGearReverse;
    } else if (gearBox == 1) {
        gear = aa::kGearNeutral;
    } else if (gearBox == 3) {
        gear = aa::kGearPark;
    } else if (gearBox >= 4 && gearBox <= 14) {
        gear = aa::kGearDrive;
    } else {
        return false;
    }
    return true;
}

bool parkingBrakeApplied(int handBrake, int standstillParkingBrake, bool& applied) {
    if (handBrake == 1 || handBrake == 2) {
        applied = handBrake == 2;
        return true;
    }
    if (standstillParkingBrake < 0) {
        return false;
    }
    applied = standstillParkingBrake == 1;
    return true;
}

bool outsideTemperatureE3(int raw, int32_t& e3) {
    if (raw < 0 || raw > 250) {
        return false;
    }
    e3 = raw * 500 - 40000;
    return true;
}

void tankReadings(const TankStatus& tank, aa::CarReadings& readings) {
    readings.hasLowFuel = readings.hasFuelRange = false;
    if (tank.reserve > 1) {
        return;
    }
    readings.hasLowFuel = true;
    readings.lowFuel = tank.reserve == 1;
    if (tank.rangeKm != kTankRangeNone) {
        readings.hasFuelRange = true;
        readings.fuelRangeKm = tank.rangeKm;
    }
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

CarVehicle::Raw::Raw()
    : gearBox(-1),
      reverseGear(-1),
      handBrake(-1),
      standstill(-1),
      temperature(-1),
      hasMileage(false),
      hasTank(false),
      mileageKm(0) {
    tank.level = tank.reserve = 0;
    tank.rangeKm = kTankRangeNone;
}

CarVehicle::CarVehicle()
    : engine_(-1),
      speeds_(0),
      statuses_(0),
      longestGapMs_(0),
      wheelWanted_(false),
      keepLogs_(false),
      asked_(false),
      shadowed_(false),
      climateShadowed_(false),
      kombiShadowed_(false),
      lastSpeedMs_(0),
      errorsLogged_(0),
      kindsSeen_(0),
      changesLogged_(0) {
    static_assert(sizeof(lastNoted_) / sizeof(lastNoted_[0]) == kKindCount, "one last line per kind of value");
    memset(lastNoted_, 0, sizeof(lastNoted_));
    pthread_mutex_init(&mu_, nullptr);
}

CarVehicle::~CarVehicle() {
    pthread_mutex_destroy(&mu_);
}

WheelSpeed CarVehicle::wheelSpeed() const {
    aa::MutexLock lock(mu_);
    return speed_;
}

aa::CarReadings CarVehicle::readings() const {
    aa::CarReadings r;
    aa::MutexLock lock(mu_);
    r.hasGear = carGear(raw_.gearBox, raw_.reverseGear, r.gear);
    r.hasParkingBrake = parkingBrakeApplied(raw_.handBrake, raw_.standstill, r.parkingBrake);
    r.hasTemperature = outsideTemperatureE3(raw_.temperature, r.temperatureE3);
    if (raw_.hasMileage && raw_.mileageKm <= aa::kMaxOdometerKm) {
        r.hasOdometer = true;
        r.odometerKm = raw_.mileageKm;
    }
    if (raw_.hasTank) {
        tankReadings(raw_.tank, r);
    }
    return r;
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
    Raw raw;
    {
        aa::MutexLock lock(mu_);
        raw = raw_;
    }
    ELOG("Vehicle",
         "summary: wheel_speeds=%u longest_gap_ms=%u engine_type=%d statuses=%u gear_box=%d reverse_gear=%d "
         "hand_brake=%d standstill_brake=%d outside_raw=%d odometer_km=%lld tank_level=%d reserve=%d range_km=%d",
         speeds_.load(), longestGapMs_.load(), engine_.load(), statuses_.load(), raw.gearBox, raw.reverseGear,
         raw.handBrake, raw.standstill, raw.temperature, raw.hasMileage ? static_cast<long long>(raw.mileageKm) : -1LL,
         raw.hasTank ? raw.tank.level : -1, raw.hasTank ? raw.tank.reserve : -1,
         raw.hasTank && raw.tank.rangeKm != kTankRangeNone ? raw.tank.rangeKm : -1);
}

bool CarVehicle::wants(const VmostMsgView& m) const {
    return (m.fblock == kVehicleFblock && m.inst == kVehicleInstance) ||
           (m.fblock == kClimateFblock && m.inst == kClimateInstance) ||
           (m.fblock == kKombiFblock && m.inst == kKombiInstance);
}

void CarVehicle::note(int kind, const Raw& raw) {
    char text[128];
    char a[12], b[12];
    switch (kind) {
        case kGearKind: {
            int32_t gear = 0;
            const bool known = carGear(raw.gearBox, raw.reverseGear, gear);
            char said[32] = "no information, nothing sent";
            if (known) {
                snprintf(said, sizeof(said), "%s (%d)", gearName(gear), static_cast<int>(gear));
            }
            snprintf(text, sizeof(text), "GearBox %s, ReverseGear %s = %s", rawText(raw.gearBox, a, sizeof(a)),
                     rawText(raw.reverseGear, b, sizeof(b)), said);
            break;
        }
        case kBrakeKind: {
            bool applied = false;
            const bool known = parkingBrakeApplied(raw.handBrake, raw.standstill, applied);
            snprintf(text, sizeof(text), "HandBrake %s, StandstillFunctions %s = %s",
                     rawText(raw.handBrake, a, sizeof(a)), rawText(raw.standstill, b, sizeof(b)),
                     !known    ? "no information, nothing sent"
                     : applied ? "applied"
                               : "released");
            break;
        }
        case kTemperatureKind: {
            int32_t e3 = 0;
            if (outsideTemperatureE3(raw.temperature, e3)) {
                snprintf(text, sizeof(text), "0x%02x = %.1f C", raw.temperature, e3 / 1000.0);
            } else {
                snprintf(text, sizeof(text), "0x%02x = no value, nothing sent", raw.temperature);
            }
            break;
        }
        case kOdometerKind:
            snprintf(text, sizeof(text), "%lu km%s", static_cast<unsigned long>(raw.mileageKm),
                     raw.mileageKm <= aa::kMaxOdometerKm ? "" : ", too large: nothing sent");
            break;
        default: {
            aa::CarReadings r;
            tankReadings(raw.tank, r);
            char range[24] = "none";
            if (r.hasFuelRange) {
                snprintf(range, sizeof(range), "%u km", static_cast<unsigned>(r.fuelRangeKm));
            }
            snprintf(text, sizeof(text), "reserve %u (%s), range %s, level %u (no unit known: not sent)",
                     raw.tank.reserve,
                     !r.hasLowFuel ? "no information, nothing sent"
                     : r.lowFuel   ? "reserve"
                                   : "no",
                     range, raw.tank.level);
            break;
        }
    }
    if (!(kindsSeen_ & (1u << kind))) {
        kindsSeen_ |= 1u << kind;
        ELOG("Vehicle", "first %s: %s, for the phone's sensor", kKindNames[kind], text);
    } else if (keepLogs_ && strcmp(lastNoted_[kind], text) != 0 && changesLogged_ < kChangesLogged) {
        ++changesLogged_;
        ELOG("Vehicle", "%s: %s", kKindNames[kind], text);
    }
    snprintf(lastNoted_[kind], sizeof(lastNoted_[kind]), "%s", text);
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
                ELOG("Vehicle", "engine type %d: %s, told to the phone", engine, fuelName(fuel));
            } else {
                ELOG("Vehicle", "engine type %d: no fuel CarPlay names, petrol for the phone", engine);
            }
        }
        return;
    }
    int kind = -1;
    Raw now;
    {
        aa::MutexLock lock(mu_);
        int value;
        uint32_t km = 0;
        TankStatus tank;
        if ((value = decodeGearBox(m)) >= 0) {
            raw_.gearBox = value;
            kind = kGearKind;
        } else if ((value = decodeReverseGear(m)) >= 0) {
            raw_.reverseGear = value;
            kind = kGearKind;
        } else if ((value = decodeHandBrake(m)) >= 0) {
            raw_.handBrake = value;
            kind = kBrakeKind;
        } else if ((value = decodeStandstillParkingBrake(m)) >= 0) {
            raw_.standstill = value;
            kind = kBrakeKind;
        } else if ((value = decodeOutsideTemperature(m)) >= 0) {
            raw_.temperature = value;
            kind = kTemperatureKind;
        } else if (decodeMileage(m, km)) {
            raw_.hasMileage = true;
            raw_.mileageKm = km;
            kind = kOdometerKind;
        } else if (decodeTankStatus(m, tank)) {
            raw_.hasTank = true;
            raw_.tank = tank;
            kind = kTankKind;
        }
        now = raw_;
    }
    if (kind >= 0) {
        ++statuses_;
        note(kind, now);
        return;
    }
    if (m.op != 0xF) {
        return;
    }
    for (size_t i = 0; i < kReadCount; ++i) {
        if (m.fblock == kReads[i].fblock && m.inst == kReads[i].inst && m.fkt == kReads[i].fkt &&
            !(errorsLogged_ & (1u << i))) {
            errorsLogged_ |= 1u << i;
            ELOG("Vehicle", "%02x.%02x function 0x%03x (%s) answered an error: %u byte(s), first 0x%02x 0x%02x",
                 m.fblock, m.inst, m.fkt, kReads[i].what, m.len, m.data && m.len > 0 ? m.data[0] : 0,
                 m.data && m.len > 1 ? m.data[1] : 0);
        }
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
    // A copy of each block's messages, then one plain read of each function, which opens vmostd's filter for it.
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
    // The phone's other sensors: the gear, the brake and the odometer on the same copy, the outside temperature on
    // the Climate block's, the tank on the cluster's (its read names position 0, as iDrive's car data asks it).
    static const uint16_t vehicle[] = {kGearBoxFkt, kReverseGearFkt, kHandBrakeFkt, kStandstillFkt, kMileageFkt};
    int vehicleRc = -1;
    for (size_t i = 0; shadowed_ && i < sizeof(vehicle) / sizeof(vehicle[0]); ++i) {
        VmostMsgOut m;
        buildVmostGet(m, kVehicleFblock, kVehicleInstance, vehicle[i], none);
        const int rc = port.send(m);
        vehicleRc = vehicleRc <= 0 ? rc : vehicleRc;
    }
    const int cr = port.shadow(kClimateFblock, kClimateInstance, true);
    climateShadowed_ = cr == 0;
    int climateRc = -1;
    if (climateShadowed_) {
        VmostMsgOut m;
        buildVmostGet(m, kClimateFblock, kClimateInstance, kOutsideTemperatureFkt, none);
        climateRc = port.send(m);
    }
    const int kr = port.shadow(kKombiFblock, kKombiInstance, true);
    kombiShadowed_ = kr == 0;
    int kombiRc = -1;
    if (kombiShadowed_) {
        static const uint8_t position0[2] = {0x00, 0x00};
        VmostMsgOut m;
        buildVmostGet(m, kKombiFblock, kKombiInstance, kRangeTankFkt, position0, sizeof(position0));
        kombiRc = port.send(m);
    }
    ELOG("Vehicle",
         "car data: 05.00 read (Get) of 0x%03x 0x%03x 0x%03x 0x%03x 0x%03x %s (%d); 71.00 shadow %s (%d), read of "
         "0x%03x %s (%d); e0.00 shadow %s (%d), read of 0x%03x %s (%d)",
         kGearBoxFkt, kReverseGearFkt, kHandBrakeFkt, kStandstillFkt, kMileageFkt, vehicleRc == 0 ? "sent" : "not sent",
         vehicleRc, climateShadowed_ ? "OK" : "refused", cr, kOutsideTemperatureFkt,
         climateRc == 0 ? "sent" : "not sent", climateRc, kombiShadowed_ ? "OK" : "refused", kr, kRangeTankFkt,
         kombiRc == 0 ? "sent" : "not sent", kombiRc);
}

void CarVehicle::finish(VmostPort& port) {
    if (port.linked()) {
        if (shadowed_) {
            port.shadow(kVehicleFblock, kVehicleInstance, false);
        }
        if (climateShadowed_) {
            port.shadow(kClimateFblock, kClimateInstance, false);
        }
        if (kombiShadowed_) {
            port.shadow(kKombiFblock, kKombiInstance, false);
        }
    }
    shadowed_ = climateShadowed_ = kombiShadowed_ = false;
    aa::MutexLock lock(mu_);
    speed_ = WheelSpeed();  // no new speed can come: the last one no longer holds anything
}

void CarVehicle::connectionLost() {
    shadowed_ = climateShadowed_ = kombiShadowed_ = false;  // gone with the link
    aa::MutexLock lock(mu_);
    raw_ = Raw();           // nothing more will come: the phone is told none
    speed_ = WheelSpeed();  // nor the receiver's position held on the last speed
}

}  // namespace evo
