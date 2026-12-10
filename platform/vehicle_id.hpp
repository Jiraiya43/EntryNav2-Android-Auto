// Copyright (c) 2026 Jiraiya43
// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The id the phone files this car under (ServiceDiscoveryResponse field 5, core/sdr_builder.cpp): each installation
// its own, drawn at random once and kept on the data partition (contract::kVehicleIdFile), then sent unchanged at every
// session. Until then every installation sent the same id, and a phone used in two equipped cars took them for one.
//
// Why drawn and not read from the car. The car does say who it is: the Vehicle block's ChassisNumber (05.00, function
// 0xC75; libhmil6services CPxyVehicle::init @0x4718f2 gives it that number, its proxy reads a Status of 7 bytes
// @0x463702), the last seven characters of the VIN, which HmiMain3D keeps as its "user.vehicle.vin"
// (CHmiAppProcUnit::onStatusChassisNumber @0x2528c30, software 202111011321). But an id computed from those seven
// characters alone, by any public recipe, gives them back to whoever tries them all: letters and digits, at most 33^7,
// a few minutes on a PC, and far fewer as BMW numbers its cars. The phone would hold the VIN. Mixing in a secret kept
// here protects it, but that id is lost with its secret, as the drawn one is: the car would add nothing. It is never
// read.
#ifndef ENTRY_AAD_PLATFORM_VEHICLE_ID_HPP
#define ENTRY_AAD_PLATFORM_VEHICLE_ID_HPP

#include <stddef.h>
#include <stdint.h>

namespace evo {

const size_t kVehicleIdSize = 37;  // 36 characters and the NUL

// A UUID as formatVehicleId writes it: 8-4-4-4-12 lowercase hex digits, an end of line allowed. False otherwise (out
// unchanged). out holds kVehicleIdSize bytes.
bool parseVehicleId(const char* text, char* out);
// 16 random bytes as a version 4 UUID (RFC 9562): its version and variant bits set, lowercase.
void formatVehicleId(const uint8_t bytes[16], char* out);

enum class VehicleIdOrigin {
    kKept,      // read from the file
    kMade,      // no file: a new id, written there
    kReplaced,  // the file held no id: a new one in its place
    kNone,      // nothing read nor kept: out empty, the session sends the shared id
};
// This installation's id into out (kVehicleIdSize bytes). The one kept in path; without a file, a new one from 16 bytes
// of randomSource, written there before it is used (flushed to the flash, renamed into place, the folder synced): an id
// that could not be kept is never sent, it would change at each start and the phone would meet a new car every time.
// A file that cannot be read (anything but its absence) is left as it is, for the same reason.
VehicleIdOrigin loadVehicleId(const char* path, char* out, const char* randomSource = "/dev/urandom");

}  // namespace evo

#endif  // ENTRY_AAD_PLATFORM_VEHICLE_ID_HPP
