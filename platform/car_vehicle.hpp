// Copyright (c) 2026 Jiraiya43
// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// What the car says of itself on MOST: its wheel speed and engine type, as BMW's CarPlay reads them, and its gear,
// parking brake, odometer, outside temperature and tank, as iDrive reads them, for the phone's sensors.
//
// CARPLAY (software 202111011321) reads two functions through its CPxyVehicle proxy (Vehicle block 0x05, instance 0):
//   0x621 CarSpeed2        Status: one UWord, big-endian (CCarSpeed2::onIncomingMessage @0x229a80: readSvcUWord over
//                          0..0xFFFF; libvmostcpp's readUInt16 reads the high byte first), in 1/64 km/h
//                          (wheel_speed.hpp). iDrive's speed lock reads the same status (libhmispeedlock).
//   0x701 VehiclePartType  Status: 7 bytes, TypeBody, QuantityCylinder, QuantityGear, TypeEngine, TypeSteering,
//                          TypeGearbox, TypeCapacity (CVehiclePartType::onIncomingMessage @0x22949c and its status*
//                          accessors; the same order in iDrive's car data, libhmiremoting's "partType").
// iDrive's proxies (libhmil6services: each proxy's init() gives its functions' numbers, its constructor their classes;
// each onIncomingMessage its Status, multi-byte values big-endian as libhmibase's readUInt32 reads them) and their
// users give the others:
//   05.00 0x228 GearBox    one byte, 0..15. 1 neutral and 3 park (libhmispeedlock getGearParkingStatus: "GearboxN",
//                          "GearboxP"), 2 reverse (HmiMain3D CParkingService::isReversing), 15 no information
//                          (HmiMain3D's readers start from it and skip it). The other values are not named in the
//                          car's files: 4 to 14 are taken as the forward positions (drive), 0 as nothing known.
//   05.00 0x22C ReverseGear one byte, 0..3: 2 engaged (isReversing, when the GearBox does not say reverse).
//   05.00 0xCB5 HandBrake  one byte, 0..3 (ContactHandBrake): 2 applied, 1 released, 0 and 3 no information; then
//   05.00 0xD01 StateStandstillFunctions  its first byte, ParkingBrake 0..15, says it: 1 applied (libhmispeedlock
//                          getHandBrakeStatus35up).
//   05.00 0xCA0 MileageKM  one ULong, the odometer in km (iDrive's car data "odometer"; HmiMain3D gives it to its
//                          KmIndicator as kilometres).
//   71.00 0x256 TemperatureExterior (Climate block 0x71, instance 0)  one byte: value / 2 - 40 degrees Celsius
//                          (libhmiremoting's "temperatureExterior"; CARPLAY's OutsideTemperature_calculate), valid up
//                          to 250 (HmiMain3D ignores 251 and above; 0xFF is no value).
//   E0.00 0x512 RangeTankStatus (KombiInterface block 0xE0, instance 0, the instrument cluster; Get with a UWord
//                          position, 0 as iDrive's car data reads it)  9 bytes: Pos (UWord), FluidLevelCoolantSpare,
//                          FluidLevelTank, FluidLevelTankLeft, FluidLevelTankRight, FluidLevelTankSpare (0..3: the
//                          reserve), TankRange (UWord, 0..0xFFF). iDrive's on-board computer takes a status only when
//                          its reserve byte is 0 (no) or 1 (reserve), and its range unless 0xFFF; the BMW navigation
//                          logs the range as "fuelrange=...[km]". The tank's level has no unit in the car's files (its
//                          car data passes it on as "tanklevel") and nothing on the head unit knows the tank's size:
//                          it is logged, never sent.
// The service registers as a shadow of each block (a copy of its messages: nothing is ever sent to them, iDrive and
// CARPLAY keep receiving everything) and sends one plain read (Get, OpType 1) of each function it needs, which opens
// vmostd's filter for it (evo_knob.hpp). Nothing else is sent. It runs on the controller reader's connection
// (VmostPeer): without that reader, nothing of this runs and the phone is told what it was told before.
#ifndef ENTRY_AAD_PLATFORM_CAR_VEHICLE_HPP
#define ENTRY_AAD_PLATFORM_CAR_VEHICLE_HPP

#include <pthread.h>
#include <stdint.h>

#include <atomic>

#include "car_sensors.hpp"
#include "sdr_builder.hpp"
#include "vmost_client.hpp"
#include "wheel_speed.hpp"

namespace evo {

const uint8_t kVehicleFblock = 0x05, kVehicleInstance = 0x00;
const uint16_t kCarSpeedFkt = 0x621, kPartTypeFkt = 0x701;
const uint16_t kGearBoxFkt = 0x228, kReverseGearFkt = 0x22C, kMileageFkt = 0xCA0, kHandBrakeFkt = 0xCB5,
               kStandstillFkt = 0xD01;
const uint8_t kClimateFblock = 0x71, kClimateInstance = 0x00;
const uint16_t kOutsideTemperatureFkt = 0x256;
const uint8_t kKombiFblock = 0xE0, kKombiInstance = 0x00;
const uint16_t kRangeTankFkt = 0x512;
// RangeTankStatus' range when the cluster has none.
const uint16_t kTankRangeNone = 0xFFF;

// A CarSpeed2 status: its value into raw (kCarSpeedInvalid included). False for any other message.
bool decodeCarSpeed(const VmostMsgView& m, uint16_t& raw);
// A VehiclePartType status: its TypeEngine, 0 to 15. -1 for any other message.
int decodeEngineType(const VmostMsgView& m);
// The one-byte statuses of the Vehicle block: GearBox (0..15), ReverseGear (0..3), HandBrake (0..3), and the
// ParkingBrake that opens StateStandstillFunctions (0..15). -1 for any other message, or a value past its range.
int decodeGearBox(const VmostMsgView& m);
int decodeReverseGear(const VmostMsgView& m);
int decodeHandBrake(const VmostMsgView& m);
int decodeStandstillParkingBrake(const VmostMsgView& m);
// A MileageKM status: the odometer in km. False for any other message.
bool decodeMileage(const VmostMsgView& m, uint32_t& km);
// A TemperatureExterior status of the Climate block: its raw byte, 0 to 255. -1 for any other message.
int decodeOutsideTemperature(const VmostMsgView& m);
// A RangeTankStatus of the cluster: its tank level, reserve and range. False for any other message, or a value past
// its range.
struct TankStatus {
    uint8_t level;     // FluidLevelTank, no unit known
    uint8_t reserve;   // FluidLevelTankSpare: 0 no, 1 reserve, 2 and 3 no information
    uint16_t rangeKm;  // TankRange, kTankRangeNone when the cluster has none
};
bool decodeTankStatus(const VmostMsgView& m, TankStatus& tank);

// What the car's statuses say for the phone, as iDrive reads them (top of this file). Each false when they say nothing:
// the gear in Android Auto's numbering (-1: not received yet);
bool carGear(int gearBox, int reverseGear, int32_t& gear);
// whether the parking brake is applied;
bool parkingBrakeApplied(int handBrake, int standstillParkingBrake, bool& applied);
// the outside temperature in thousandths of a degree Celsius.
bool outsideTemperatureE3(int raw, int32_t& e3);
// The tank's reserve and range into the readings: neither when the reserve byte says no information.
void tankReadings(const TankStatus& tank, aa::CarReadings& readings);

// The fuel BMW's CarPlay tells the iPhone for a TypeEngine (CConnection::GetUserFriendlyName @0x1b2ba4 maps it to
// iAP2's engine type: 0, 4, 5 and 15 gasoline, 6 and 7 diesel, 8 and 9 electric; any other value leaves CarPlay's
// unchanged). 15 is the field's top value, "no information" for a 4-bit field: CarPlay's gasoline is only its default
// there, so it says nothing here either. BMW's CarLife (CARLIFE, GetUserFriendlyName @0xda8a0) calls 8 alone electric
// and 9 fuel: 9 is a car with both, told electric as CarPlay does. False when the type says nothing.
bool engineFuel(int typeEngine, aa::FuelType& fuel);
const char* fuelName(aa::FuelType fuel);

class CarVehicle : public VmostPeer {
public:
    CarVehicle();
    ~CarVehicle();
    // Whether the wheel speed is read: only where the car's fix goes to the phone (its GNSS ring, the phone's GPS box
    // unticked). Before the reader starts.
    void readWheelSpeed(bool on) { wheelWanted_ = on; }
    // The maintenance profile: a line at each change of the gear, the parking brake, the temperature, the odometer
    // and the tank, 200 at most. Before the reader starts.
    void keepLogs(bool on) { keepLogs_ = on; }

    // ---- any thread ----
    // The last CarSpeed2 status, however old, as CARPLAY keeps it (wheel_speed.hpp); none before the first, nor once
    // the connection is lost or the reader stopped.
    WheelSpeed wheelSpeed() const;
    // The gear, parking brake, outside temperature, odometer and fuel as the last statuses say them, for the phone's
    // sensors; nothing known before the first status, nor once the connection is lost.
    aa::CarReadings readings() const;
    // AASession's CarFuelQuery: the fuel of the engine type the car gave, false before it or for a type that says
    // nothing.
    static bool fuelQuery(aa::FuelType* fuel, void* self);
    // One line: what came from the blocks, for the end of the service's log.
    void summary() const;

    // ---- VmostPeer (the controller reader's thread) ----
    bool wants(const VmostMsgView& m) const override;
    void onMessage(const VmostMsgView& m) override;
    int dueInMs(uint32_t nowMs) const override;
    void tick(uint32_t nowMs, VmostPort& port) override;
    void finish(VmostPort& port) override;
    void connectionLost() override;

private:
    // The last raw value of each of these functions, -1 before its first status. Under mu_.
    struct Raw {
        int gearBox, reverseGear, handBrake, standstill, temperature;
        bool hasMileage, hasTank;
        uint32_t mileageKm;
        TankStatus tank;
        Raw();
    };
    // One line for a kind of value: when it first comes, then at each change with the maintenance profile.
    void note(int kind, const Raw& raw);

    mutable pthread_mutex_t mu_;
    WheelSpeed speed_;                // under mu_
    Raw raw_;                         // under mu_
    std::atomic<int> engine_;         // TypeEngine, -1 before the first status
    std::atomic<unsigned> speeds_;    // CarSpeed2 statuses received
    std::atomic<unsigned> statuses_;  // statuses of the other functions received
    std::atomic<uint32_t> longestGapMs_;
    // The reader's thread only.
    bool wheelWanted_;
    bool keepLogs_;
    bool asked_;     // the copies and the reads were asked for
    bool shadowed_;  // vmostd took the copy of 05.00
    bool climateShadowed_, kombiShadowed_;
    uint32_t lastSpeedMs_;
    uint32_t errorsLogged_;  // the functions whose first error answer was logged (bit per kRead entry)
    unsigned kindsSeen_;     // bit per kind of value: its first line was written
    unsigned changesLogged_;
    char lastNoted_[5][128];  // per kind of value, its last line
};

}  // namespace evo

#endif  // ENTRY_AAD_PLATFORM_CAR_VEHICLE_HPP
