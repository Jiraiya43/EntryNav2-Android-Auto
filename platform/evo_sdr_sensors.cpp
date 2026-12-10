// Copyright (c) 2026 Jiraiya43
// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Trims the Android Auto sensor list to the sensors this port feeds.

// The core sends Google's DHU ServiceDiscovery template, whose sensor channel (channel 1) declares 13 sensors
// (LOCATION, COMPASS, SPEED, ODOMETER, FUEL, PARKING_BRAKE, GEAR, NIGHT_MODE, DRIVING_STATUS and others). Only the
// implemented ones are announced: day/night, driving status, and LOCATION and COMPASS when the BMW GNSS ring exists.
// They send measured values and transient error/recovery events: the compass stays unavailable until the car first
// drives forward with a fix (core/car_heading.hpp); without the ring the phone keeps its own GPS and compass. The
// car's own readings (ODOMETER, FUEL, PARKING_BRAKE, GEAR, and ENVIRONMENT, which the template lacks and which is
// added) are announced only once the car gave a value for them (platform/car_vehicle.hpp): never without the
// controller reader, nor in the PC's fake-phone test.
#include "evo_sdr_sensors.hpp"

#include <cstddef>
#include <cstdio>
#include <string>
#include <utility>

#include "car_sensors.hpp"
#include "evo_gps.hpp"
#include "pb.hpp"
#include "sdr_builder.hpp"

namespace evo {
namespace {

namespace pb = aa::pb;
typedef std::vector<uint8_t> Bytes;

// Service {1 id, 2 SensorSourceService {1 repeated Sensor {1 type}}}.
const uint32_t kServiceField = 1;
const uint32_t kSensorSourceField = 2;
const uint32_t kSensorField = 1;
const uint32_t kSensorTypeField = 1;

bool hasSensorSource(const pb::Field& service) {
    pb::FieldReader reader(service.data, service.size);
    pb::Field field;
    while (reader.next(field)) {
        if (pb::isMessage(field, kSensorSourceField)) {
            return true;
        }
    }
    return false;
}

bool kept(const pb::Field& sensor, const std::vector<int>& keep) {
    uint64_t type = 0;
    pb::findVarint(sensor.data, sensor.size, kSensorTypeField, type);
    for (size_t i = 0; i < keep.size(); ++i) {
        if (static_cast<uint64_t>(keep[i]) == type) {
            return true;
        }
    }
    return false;
}

// Every program linking this file announces the trimmed list: the core calls the trim once its own steps are done.
struct Registration {
    Registration() { aa::setDiscoveryTrim(trimDiscoverySensors); }
};
const Registration kRegistration;

// The car's readings among carSensors, in ascending type; the compass apart, declared with the ring (keptSensorTypes).
std::vector<int> carSensorTypes(uint32_t carSensors) {
    carSensors &= ~(1u << aa::sensor::kCompass);
    std::vector<int> types;
    for (size_t i = 0; i < aa::kCarSensorCount; ++i) {
        if (carSensors & (1u << aa::kCarSensorTypes[i])) {
            types.push_back(static_cast<int>(aa::kCarSensorTypes[i]));
        }
    }
    return types;
}

}  // namespace

std::vector<int> keptSensorTypes(bool carGps, uint32_t carSensors) {
    // A supported native GNSS ring can acquire a fix after discovery, and the compass its first heading later still;
    // transient errors cover that interval.
    std::vector<int> keep;
    if (carGps) {
        keep.push_back(static_cast<int>(aa::sensor::kLocation));
        keep.push_back(static_cast<int>(aa::sensor::kCompass));
    }
    const std::vector<int> car = carSensorTypes(carSensors);
    for (size_t i = 0; i < car.size(); ++i) {
        if (car[i] < 10) {
            keep.push_back(car[i]);
        }
    }
    keep.push_back(10);
    for (size_t i = 0; i < car.size(); ++i) {
        if (car[i] > 10) {
            keep.push_back(car[i]);  // ENVIRONMENT (11), before DRIVING_STATUS
        }
    }
    keep.push_back(13);
    return keep;
}

int filterSdrSensors(std::vector<uint8_t>& sdr, const std::vector<int>& keep) {
    if (keep.empty() || sdr.empty()) {
        return 0;
    }
    int removed = 0;
    bool innerParsed = true;
    Bytes out;
    // The sensor service of the sensor channel, its sensors not kept dropped; everything else copied.
    const auto dropSensors = [&](const pb::Field& sensor, Bytes&) -> bool {
        const bool drop = pb::isMessage(sensor, kSensorField) && !kept(sensor, keep);
        removed += drop ? 1 : 0;
        return drop;
    };
    const auto filterSource = [&](const pb::Field& part, Bytes& into) -> bool {
        if (!pb::isMessage(part, kSensorSourceField)) {
            return false;
        }
        Bytes source;
        innerParsed = pb::rewriteMessage(part.data, part.size, source, dropSensors) && innerParsed;
        pb::appendMessage(into, kSensorSourceField, source);
        return true;
    };
    const bool parsed = pb::rewriteMessage(&sdr[0], sdr.size(), out, [&](const pb::Field& service, Bytes& to) -> bool {
        if (!pb::isMessage(service, kServiceField) || !hasSensorSource(service)) {
            return false;
        }
        Bytes rebuilt;
        innerParsed = pb::rewriteMessage(service.data, service.size, rebuilt, filterSource) && innerParsed;
        pb::appendMessage(to, kServiceField, rebuilt);
        return true;
    });
    if (!parsed || !innerParsed) {
        return 0;  // unparsable: left as it was
    }
    if (removed) {
        sdr.swap(out);
    }
    return removed;
}

int addSdrSensors(std::vector<uint8_t>& sdr, const std::vector<int>& add) {
    if (add.empty() || sdr.empty()) {
        return 0;
    }
    int added = 0;
    bool innerParsed = true;
    Bytes out;
    // The sensor source rebuilt: its sensors, each missing one of `add` before the first of a higher type, then the
    // rest of its fields as they were.
    const auto rebuildSource = [&](const pb::Field& part, Bytes& into) -> bool {
        if (!pb::isMessage(part, kSensorSourceField)) {
            return false;
        }
        std::vector<std::pair<uint64_t, Bytes>> sensors;
        Bytes others;
        innerParsed =
            pb::rewriteMessage(part.data, part.size, others,
                               [&](const pb::Field& field, Bytes&) -> bool {
                                   if (!pb::isMessage(field, kSensorField)) {
                                       return false;
                                   }
                                   uint64_t type = 0;
                                   pb::findVarint(field.data, field.size, kSensorTypeField, type);
                                   sensors.push_back(std::make_pair(type, Bytes(field.data, field.data + field.size)));
                                   return true;
                               }) &&
            innerParsed;
        for (size_t i = 0; i < add.size(); ++i) {
            const uint64_t type = static_cast<uint64_t>(add[i]);
            size_t at = 0;
            bool present = false;
            for (size_t j = 0; j < sensors.size(); ++j) {
                present = present || sensors[j].first == type;
                at += sensors[j].first < type ? 1 : 0;
            }
            if (!present) {
                Bytes sensor;
                pb::appendUint(sensor, kSensorTypeField, type);
                sensors.insert(sensors.begin() + static_cast<std::ptrdiff_t>(at), std::make_pair(type, sensor));
                ++added;
            }
        }
        Bytes source;
        for (size_t j = 0; j < sensors.size(); ++j) {
            pb::appendMessage(source, kSensorField, sensors[j].second);
        }
        source.insert(source.end(), others.begin(), others.end());
        pb::appendMessage(into, kSensorSourceField, source);
        return true;
    };
    const bool parsed = pb::rewriteMessage(&sdr[0], sdr.size(), out, [&](const pb::Field& service, Bytes& to) -> bool {
        if (!pb::isMessage(service, kServiceField) || !hasSensorSource(service)) {
            return false;
        }
        Bytes rebuilt;
        innerParsed = pb::rewriteMessage(service.data, service.size, rebuilt, rebuildSource) && innerParsed;
        pb::appendMessage(to, kServiceField, rebuilt);
        return true;
    });
    if (!parsed || !innerParsed) {
        return 0;  // unparsable: left as it was
    }
    if (added) {
        sdr.swap(out);
    }
    return added;
}

int trimDiscoverySensors(std::vector<uint8_t>& sdr, uint32_t carSensors) {
    const bool carGps = carGpsPresent();
    const int removed = filterSdrSensors(sdr, keptSensorTypes(carGps, carSensors));
    const std::vector<int> car = carSensorTypes(carSensors);
    std::vector<int> add = car;
    if (carGps) {
        add.push_back(static_cast<int>(aa::sensor::kCompass));  // in the template: kept, nothing added
    }
    const int added = addSdrSensors(sdr, add);
    const char* gps = carGps ? "available: position and compass" : "missing (phone GPS)";
    if (removed && car.empty()) {
        printf("[SDR] sensors: %d removed, day/night + driving status; car GPS %s\n", removed, gps);
    } else if (removed || added) {
        std::string names;
        for (size_t i = 0; i < car.size(); ++i) {
            names += (i ? ", " : "") + std::string(aa::carSensorName(static_cast<uint32_t>(car[i])));
        }
        printf("[SDR] sensors: %d removed, %d added, day/night + driving status + the car's %s; car GPS %s\n", removed,
               added, names.c_str(), gps);
    }
    return removed;
}

}  // namespace evo
