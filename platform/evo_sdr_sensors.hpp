// Copyright (c) 2026 Jiraiya43
// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Android Auto sensor list filter (see evo_sdr_sensors.cpp): keep only the sensors this port feeds.
#ifndef ENTRY_AAD_PLATFORM_EVO_SDR_SENSORS_HPP
#define ENTRY_AAD_PLATFORM_EVO_SDR_SENSORS_HPP

#include <stdint.h>

#include <vector>

namespace evo {
// Sensor types kept in the sensor channel, in ascending order: NIGHT_MODE (10) and DRIVING_STATUS (13), plus LOCATION
// (1) and COMPASS (2) when the car's GNSS ring is there (carGps), plus each of the car's readings in carSensors (bits
// 1 << type) among ODOMETER (5), FUEL (6), PARKING_BRAKE (7), GEAR (8) and ENVIRONMENT (11) (core/car_sensors.hpp).
std::vector<int> keptSensorTypes(bool carGps, uint32_t carSensors = 0);
// Removes from the ServiceDiscovery body every sensor whose type is not in keep. Returns the number removed;
// leaves the SDR untouched (returns 0) if it cannot be parsed or keep is empty.
int filterSdrSensors(std::vector<uint8_t>& sdr, const std::vector<int>& keep);
// Declares in the sensor source each type of `add` it does not declare yet, in ascending order among the others (the
// template has no ENVIRONMENT). Returns the number added; leaves the SDR untouched (returns 0) if it cannot be parsed
// or has no sensor source.
int addSdrSensors(std::vector<uint8_t>& sdr, const std::vector<int>& add);
// The trim every program linking this file registers with the core (aa::setDiscoveryTrim): the sensors of this car,
// LOCATION and COMPASS only when its GNSS ring is there, the car's readings only those it gave a value for
// (carSensors).
int trimDiscoverySensors(std::vector<uint8_t>& sdr, uint32_t carSensors = 0);
}  // namespace evo

#endif
