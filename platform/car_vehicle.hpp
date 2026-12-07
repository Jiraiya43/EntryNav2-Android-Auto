// Copyright (c) 2026 Jiraiya43
// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// What the car says of itself on MOST and BMW's CarPlay reads: its wheel speed and its engine type (Vehicle 0x05.00).
//
// CARPLAY (software 202111011321) reads both through its CPxyVehicle proxy (Vehicle block 0x05, instance 0):
//   0x621 CarSpeed2        Status: one UWord, big-endian (CCarSpeed2::onIncomingMessage @0x229a80: readSvcUWord over
//                          0..0xFFFF; libvmostcpp's readUInt16 reads the high byte first), in 1/64 km/h
//                          (wheel_speed.hpp). iDrive's speed lock reads the same status (libhmispeedlock).
//   0x701 VehiclePartType  Status: 7 bytes, TypeBody, QuantityCylinder, QuantityGear, TypeEngine, TypeSteering,
//                          TypeGearbox, TypeCapacity (CVehiclePartType::onIncomingMessage @0x22949c and its status*
//                          accessors; the same order in iDrive's car data, libhmiremoting's "partType").
// The service registers as a shadow of 05.00 (a copy of its messages: nothing is ever sent to the block, iDrive and
// CARPLAY keep receiving everything) and sends one plain read (Get, OpType 1) of each function it needs, which opens
// vmostd's filter for it (evo_knob.hpp). Nothing else is sent. It runs on the controller reader's connection
// (VmostPeer): without that reader, nothing of this runs and the phone is told what it was told before.
#ifndef ENTRY_AAD_PLATFORM_CAR_VEHICLE_HPP
#define ENTRY_AAD_PLATFORM_CAR_VEHICLE_HPP

#include <pthread.h>
#include <stdint.h>

#include <atomic>

#include "sdr_builder.hpp"
#include "vmost_client.hpp"
#include "wheel_speed.hpp"

namespace evo {

const uint8_t kVehicleFblock = 0x05, kVehicleInstance = 0x00;
const uint16_t kCarSpeedFkt = 0x621, kPartTypeFkt = 0x701;

// A CarSpeed2 status: its value into raw (kCarSpeedInvalid included). False for any other message.
bool decodeCarSpeed(const VmostMsgView& m, uint16_t& raw);
// A VehiclePartType status: its TypeEngine, 0 to 15. -1 for any other message.
int decodeEngineType(const VmostMsgView& m);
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

    // ---- any thread ----
    // The last CarSpeed2 status (WheelSpeed::fresh says whether it still counts).
    WheelSpeed wheelSpeed() const;
    // AASession's CarFuelQuery: the fuel of the engine type the car gave, false before it or for a type that says
    // nothing.
    static bool fuelQuery(aa::FuelType* fuel, void* self);
    // One line: what came from the block, for the end of the service's log.
    void summary() const;

    // ---- VmostPeer (the controller reader's thread) ----
    bool wants(const VmostMsgView& m) const override;
    void onMessage(const VmostMsgView& m) override;
    int dueInMs(uint32_t nowMs) const override;
    void tick(uint32_t nowMs, VmostPort& port) override;
    void finish(VmostPort& port) override;
    void connectionLost() override;

private:
    mutable pthread_mutex_t mu_;
    WheelSpeed speed_;              // under mu_
    std::atomic<int> engine_;       // TypeEngine, -1 before the first status
    std::atomic<unsigned> speeds_;  // CarSpeed2 statuses received
    std::atomic<uint32_t> longestGapMs_;
    // The reader's thread only.
    bool wheelWanted_;
    bool asked_;     // the copy and the reads were asked for
    bool shadowed_;  // and vmostd took the copy
    uint32_t lastSpeedMs_;
    bool errorLogged_;
};

}  // namespace evo

#endif  // ENTRY_AAD_PLATFORM_CAR_VEHICLE_HPP
