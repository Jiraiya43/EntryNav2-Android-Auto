// Copyright (c) 2026 Jiraiya43
// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Passive GNSS shared-memory reader with an existing SOME/IP NMEA stream as fallback.

// Record layouts as this car's libgnsssv.so.1.0.0 writes them. Read-only: no registration, semaphore or network write.
#ifndef ENTRY_AAD_PLATFORM_EVO_GPS_HPP
#define ENTRY_AAD_PLATFORM_EVO_GPS_HPP
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include <string>
#include <vector>

#include "car_location.hpp"
#include "evo_log.hpp"
#include "nav_coding.hpp"
#include "service_contract.hpp"
#include "someip_gps.hpp"
#include "wheel_speed.hpp"

namespace evo {
// Where the GNSS ring is read: the car's shared memory. Tests point it at a fixture (setCarGpsSourceForTest).
inline std::string& carGpsSourcePath() {
    static std::string path("/dev/shm/Shm_GnsssvGpsInfo");
    return path;
}
inline const char* carGpsSource() {
    return carGpsSourcePath().c_str();
}
inline void setCarGpsSourceForTest(const char* path) {
    carGpsSourcePath() = path;
    someipGpsEnabled() = false;
    someipGps().stop();
}
// Present = the driver chose the phone's own GPS (a car whose receiver stays poor). Tests point it elsewhere.
inline std::string& phoneGpsFilePath() {
    static std::string path(contract::kPhoneGps);
    return path;
}
inline bool phoneGpsChosen() {
    return access(phoneGpsFilePath().c_str(), F_OK) == 0;
}
inline std::string& telematicsGpsFilePath() {
    static std::string path(contract::kTelematicsGps);
    return path;
}
inline bool telematicsGpsChosen() {
    return !phoneGpsChosen() && someipGpsEnabled() && access(telematicsGpsFilePath().c_str(), F_OK) == 0;
}
inline bool gpsLayout(size_t n) {
    return n == 0x4258 || n == 0x6048;
}
inline bool carGpsPresent() {
    struct stat s;
    return !phoneGpsChosen() &&
           ((stat(carGpsSource(), &s) == 0 && S_ISREG(s.st_mode) && gpsLayout(static_cast<size_t>(s.st_size))) ||
            (telematicsGpsChosen() && someipGps().available(aa::locationClockMs())));
}
// The navigation variant the iDrive app read in the car's coding (nav_coding.hpp), or -1 without its file (an older
// app, a coding it could not read). Tests point it elsewhere.
inline std::string& navigationFilePath() {
    static std::string path(contract::kNavigationFile);
    return path;
}
inline int codedNavigationVariant() {
    FILE* f = fopen(navigationFilePath().c_str(), "re");
    char line[8] = {0};
    int variant = -1;
    if (f && fgets(line, sizeof(line), f) && !aa::parseNavigationVariant(line, variant)) {
        variant = -1;
    }
    if (f) {
        fclose(f);
    }
    return variant;
}
// What the line says of it, for the service's log and aa-supervisor --compat.
inline std::string navigationText(int variant) {
    char text[160];
    if (variant < 0) {
        snprintf(text, sizeof(text), "factory navigation not read");
    } else if (aa::factoryNavigation(variant)) {
        snprintf(text, sizeof(text), "BMW factory navigation (coding variant %d)", variant);
    } else {
        snprintf(text, sizeof(text),
                 "no BMW factory navigation (coding variant %d): if the position drifts, tick Use the phone's GPS",
                 variant);
    }
    return text;
}
inline bool preadFull(int fd, uint8_t* dst, size_t len) {
    size_t done = 0;
    while (done < len) {
        const ssize_t n = pread(fd, dst + done, len - done, static_cast<off_t>(done));
        if (n < 0 && errno == EINTR) {
            continue;
        }
        if (n <= 0) {
            return false;
        }
        done += static_cast<size_t>(n);
    }
    return true;
}
// Android Auto 17.9 stops using the speed of the car's fixes for the rest of the session once one says 70 m/s or more
// (found in its location code by Supra-iDrive6-Android-Auto, c2ad815). Every speed sent stays below it, once rounded
// to the mm/s it goes in; a faster one is left out, never clamped.
const double kGpsSpeedLimitMps = 70;
inline bool gpsSpeedSendable(double speed) {
    return speed >= 0 && speed < kGpsSpeedLimitMps - 0.0005;  // 69.9996 would go as 70000 mm/s
}
inline uint32_t gpsU32(const uint8_t* p) {
    uint32_t n;
    memcpy(&n, p, 4);
    return n;
}
inline aa::CarLocation gpsDegrees(double lat, double lon, uint64_t now) {
    aa::CarLocation p;
    if (!isfinite(lat) || !isfinite(lon) || lat < -90 || lat > 90 || lon < -180 || lon > 180) {
        return p;
    }
    p.latitudeE6 = static_cast<int32_t>(lat * 1000000 + (lat < 0 ? -0.5 : 0.5));
    p.longitudeE6 = static_cast<int32_t>(lon * 1000000 + (lon < 0 ? -0.5 : 0.5));
    p.sampledMs = now;
    p.valid = true;
    return p;
}
// Keep the latest record even if invalid: never resurrect an older fix.
// External slot: TGNSSPosition (32 bytes) then TGNSSCourse (24 bytes), the two structs libgnsssv hands to CarPlay
// (its SOME/IP data thread takes the position at +0x48 and the course at +0x68 of the slot's shared-memory address).
const size_t kGpsExternalRecord = 32 + 24;
inline std::vector<uint8_t> gpsRecord(const uint8_t* b, size_t size) {
    if (size == 0x4258) {
        const uint32_t next = gpsU32(b);
        if (next >= 64) {
            return std::vector<uint8_t>();
        }
        for (unsigned age = 1; age <= 63; ++age) {
            const uint8_t* r = b + 0x44 + ((next + 64 - age) % 64) * 0x108;
            const uint32_t len = gpsU32(r + 4);
            if (r[0] == 4 && r[1] == 0x11 && len >= 0x3a && len <= 256) {
                return std::vector<uint8_t>(r + 8, r + 8 + 0x3a);
            }
        }
    } else if (size == 0x6048) {
        const uint8_t* newest = nullptr;
        uint64_t stamp = 0;
        for (unsigned i = 0; i < 16; ++i) {
            const uint8_t* r = b + 0x48 + i * 0x600;
            uint64_t t;
            memcpy(&t, r, 8);
            if (t > stamp) {
                newest = r;
                stamp = t;
            }
        }
        if (newest) {
            return std::vector<uint8_t>(newest, newest + kGpsExternalRecord);
        }
    }
    return std::vector<uint8_t>();
}
inline aa::CarLocation decodeGpsRecord(const std::vector<uint8_t>& r, uint64_t now) {
    if (r.size() == kGpsExternalRecord) {
        if ((gpsU32(&r[28]) & 3) != 3) {
            return aa::CarLocation();
        }
        double lat, lon;
        memcpy(&lat, &r[8], 8);
        memcpy(&lon, &r[16], 8);
        aa::CarLocation p = gpsDegrees(lat, lon, now);
        if (!p.valid) {
            return p;
        }
        float altitude, speed, heading;
        memcpy(&altitude, &r[24], 4);
        memcpy(&speed, &r[32 + 8], 4);
        memcpy(&heading, &r[32 + 16], 4);
        const uint32_t courseFlags =
            gpsU32(&r[32 + 20]);  // CarPlay cbCourse/RMC: bit 0 speed (m/s), bit 2 heading (degrees)
        if ((courseFlags & 1) && isfinite(speed) && gpsSpeedSendable(speed)) {
            p.hasSpeed = true;
            p.speedMps = speed;
            if ((courseFlags & 4) && isfinite(heading) && heading >= 0 && heading < 360 && speed >= 0.5f) {
                p.hasBearing = true;
                p.bearingDeg = heading;
            }
        }
        if (isfinite(altitude) && altitude >= -500 && altitude <= 9000) {
            p.hasAltitude = true;
            p.altitudeM = altitude;
        }
        return p;
    }
    if (r.size() != 0x3a || (r[0] != 1 && r[0] != 2) || r[4] > 1 || r[5] > 1 || gpsU32(&r[8]) >= 6000000 ||
        gpsU32(&r[16]) >= 6000000) {
        return aa::CarLocation();
    }
    double lat = r[6] + gpsU32(&r[8]) / 6000000.0;
    double lon = r[12] + gpsU32(&r[16]) / 6000000.0;
    aa::CarLocation p = gpsDegrees(r[4] ? -lat : lat, r[5] ? -lon : lon, now);
    if (!p.valid) {
        return p;
    }
    // Same fields as libgnsssv case 0x11 -> CarPlay TGNSSCourse: speed/1000 in m/s (CarPlay's RMC: * 1.948 = knots),
    // course/100 in degrees (u16 at +44), altitude/10 in metres. Course means nothing when nearly stopped.
    const double speed = gpsU32(&r[28]) / 1000.0;
    uint16_t course;
    memcpy(&course, &r[44], 2);
    int32_t altitude;
    memcpy(&altitude, &r[20], 4);
    if (gpsSpeedSendable(speed)) {
        p.hasSpeed = true;
        p.speedMps = speed;
        if (speed >= 0.5 && course < 36000) {
            p.hasBearing = true;
            p.bearingDeg = course / 100.0;
        }
    }
    if (altitude >= -5000 && altitude <= 90000) {
        p.hasAltitude = true;
        p.altitudeM = altitude / 10.0;
    }
    return p;
}
// Fallback when the receiver gives no valid speed: two consecutive fixes. Coarse: the poll time is the only clock here,
// so a fix seen late makes a jump; one that would be too fast to send gives neither speed nor course.
inline void gpsDerive(const aa::CarLocation& prev, aa::CarLocation& cur) {
    if (cur.hasSpeed || !prev.valid || cur.sampledMs < prev.sampledMs + 400) {
        return;
    }
    const double dt = (cur.sampledMs - prev.sampledMs) / 1000.0;
    if (dt > 5) {
        return;
    }
    const double metresPerE6 = 0.111195;
    const double dy = (cur.latitudeE6 - prev.latitudeE6) * metresPerE6;
    const double dx =
        (cur.longitudeE6 - prev.longitudeE6) * metresPerE6 * cos(cur.latitudeE6 / 1000000.0 * M_PI / 180.0);
    const double d = sqrt(dx * dx + dy * dy);
    const double speed = d / dt;
    if (!gpsSpeedSendable(speed)) {
        return;
    }
    cur.hasSpeed = true;
    cur.speedMps = speed;
    if (d >= 2) {
        double b = atan2(dx, dy) * 180.0 / M_PI;
        if (b < 0) {
            b += 360;
        }
        cur.hasBearing = true;
        cur.bearingDeg = b;
    }
}
// The car's wheel speed on the fixes (wheel_speed.hpp), as BMW's CarPlay gives it to the iPhone with its position:
// the last value the car gave, however old, as CARPLAY keeps it (CarVehicle forgets it once the controller reader's
// connection goes). It is the speed sent, and at 0 the position is held where the car stopped (the last valid fix: its
// position and altitude) with speed 0 and no heading, so that a receiver drifting at a standstill (#265) no longer
// moves the car on the phone, until the car sends another speed: a car that sends it only when it changes keeps its
// 0 for the whole stop. An invalid or missing speed changes nothing: the fix goes as the receiver gives it, as before.
// A fix the receiver does not give is not made up either. One per feed, on the main loop.
class StandstillHold {
public:
    StandstillHold() : held_(false), latitudeE6_(0), longitudeE6_(0), hasAltitude_(false), altitudeM_(0) {}
    bool holding() const { return held_; }  // the car stands still and its position is held
    aa::CarLocation apply(const aa::CarLocation& fix, const WheelSpeed& wheel) {
        if (!wheel.valid()) {
            held_ = false;
            return fix;
        }
        if (wheel.raw != 0) {
            held_ = false;
            if (!fix.valid) {
                return fix;
            }
            aa::CarLocation moving = fix;
            const double speed = wheel.mps();
            moving.hasSpeed = gpsSpeedSendable(speed);  // a faster one is left out, never clamped
            moving.speedMps = moving.hasSpeed ? speed : 0;
            moving.hasBearing = moving.hasBearing && moving.hasSpeed;
            return moving;
        }
        if (!fix.valid) {
            return fix;  // nothing to send now; where the car stopped is kept for the next fix
        }
        if (!held_) {
            held_ = true;
            latitudeE6_ = fix.latitudeE6;
            longitudeE6_ = fix.longitudeE6;
            hasAltitude_ = fix.hasAltitude;
            altitudeM_ = fix.altitudeM;
        }
        aa::CarLocation stopped = fix;  // its time, accuracy and date: each new fix still goes, at its pace
        stopped.latitudeE6 = latitudeE6_;
        stopped.longitudeE6 = longitudeE6_;
        stopped.hasAltitude = hasAltitude_;
        stopped.altitudeM = altitudeM_;
        stopped.hasSpeed = true;
        stopped.speedMps = 0;
        stopped.hasBearing = false;
        return stopped;
    }

private:
    bool held_;
    int32_t latitudeE6_, longitudeE6_;
    bool hasAltitude_;
    double altitudeM_;
};
class CarGpsReader {
    std::vector<uint8_t> previous_;
    std::vector<uint8_t> bufA_, bufB_;
    aa::CarLocation latest_;
    uint64_t lastPoll_;
    size_t layout_;
    bool usingSomeip_;

public:
    CarGpsReader() : lastPoll_(0), layout_(0), usingSomeip_(false) {}
    const char* layoutName() const {
        return usingSomeip_ ? "someip" : layout_ == 0x4258 ? "internal" : layout_ == 0x6048 ? "external" : "unknown";
    }
    aa::CarLocation poll(uint64_t now) {
        if (phoneGpsChosen()) {
            previous_.clear();
            latest_ = aa::CarLocation();
            someipGps().stop();
            usingSomeip_ = false;
            return latest_;
        }
        // Drain even while shared memory is preferred, so a later fallback cannot consume a stale backlog.
        const bool telematics = telematicsGpsChosen();
        if (!telematics) {
            someipGps().stop();
        }
        const aa::CarLocation network = telematics ? someipGps().poll(now) : aa::CarLocation();
        if (!lastPoll_ || now - lastPoll_ >= 100) {  // the main loop's pace: a 1 Hz fix is seen within ~100 ms
            lastPoll_ = now;
            int fd = open(carGpsSource(), O_RDONLY | O_NONBLOCK | O_CLOEXEC);
            struct stat s;
            bool ok = fd >= 0 && fstat(fd, &s) == 0 && S_ISREG(s.st_mode) && gpsLayout(static_cast<size_t>(s.st_size));
            if (ok) {
                const size_t sz = static_cast<size_t>(s.st_size);
                bufA_.resize(sz);
                bufB_.resize(sz);
                ok = preadFull(fd, &bufA_[0], sz) && preadFull(fd, &bufB_[0], sz);
            }
            if (fd >= 0) {
                close(fd);
            }
            if (ok) {
                const std::vector<uint8_t> ra = gpsRecord(&bufA_[0], bufA_.size()),
                                           rb = gpsRecord(&bufB_[0], bufB_.size());
                // Consistent double read; no fresh timestamp for cached data or the first observation.
                if (gpsU32(&bufA_[0]) == gpsU32(&bufB_[0]) && ra == rb && !rb.empty()) {
                    if (layout_ == bufB_.size() && !previous_.empty() && rb != previous_) {
                        const aa::CarLocation before = latest_;
                        latest_ = decodeGpsRecord(rb, now);
                        if (latest_.valid) {
                            gpsDerive(before, latest_);
                            // Estimate, not a measurement: the receiver gives no metres, and CarPlay sends none.
                            latest_.hasAccuracy = true;
                            latest_.accuracyM = 10;
                            const time_t t = time(nullptr);
                            latest_.utcSeconds = t > 1600000000 ? static_cast<uint64_t>(t) : 0;
                        }
                    }
                    if (layout_ != bufB_.size()) {
                        latest_ = aa::CarLocation();
                    }
                    previous_ = rb;
                    layout_ = bufB_.size();
                }
            } else {
                previous_.clear();
                latest_ = aa::CarLocation();
                layout_ = 0;
            }
        }
        aa::CarLocation p = latest_;
        if (!p.fresh(now)) {
            p = network;
            usingSomeip_ = p.valid;
        } else {
            usingSomeip_ = false;
        }
        return p;
    }
};
// The car's fix for the phone, one call per main-loop turn, with the car's wheel speed (StandstillHold): a log line
// when the fix comes or goes, and every 30 s while it is valid; once per stop, when the position is still held on a 0
// the car has not renewed for kWheelSpeedSilentMs (kSilentLines at most); with the logs kept, a line when the wheel
// speed starts or stops counting, and when the car stops or moves on (200 at most).
class CarGpsFeed {
public:
    static const unsigned kSilentLines = 20;
    CarGpsFeed()
        : valid_(false),
          lastLogMs_(0),
          keepLogs_(false),
          wheel_(kNoWheel),
          wheelLines_(0),
          silentNoted_(false),
          silentLines_(0) {}
    void keepLogs(bool on) { keepLogs_ = on; }
    // Once, at start: whether a passive GNSS source is available, and whether the car has BMW's factory navigation
    // (codedNavigationVariant).
    void logSource(int navigationVariant) const {
        ELOG("GPS", "car GNSS source (shared memory or passive SOME/IP): %s, read only; %s",
             carGpsPresent() ? "present" : "missing or turned off", navigationText(navigationVariant).c_str());
    }
    // The car stood still at the last next(), its position held: the compass keeps its heading (core/car_heading.hpp).
    bool holding() const { return hold_.holding(); }
    aa::CarLocation next(CarGpsReader& reader, const WheelSpeed& wheel = WheelSpeed()) {
        const uint32_t now = monoMs();
        const aa::CarLocation gps = hold_.apply(reader.poll(aa::locationClockMs()), wheel);
        if (gps.valid != valid_) {
            ELOG("GPS", "BMW fix %s", gps.valid ? "valid and fresh" : "unavailable or stale");
            valid_ = gps.valid;
        }
        noteWheel(wheel, now);
        if (gps.valid && (!lastLogMs_ || now - lastLogMs_ >= 30000)) {
            lastLogMs_ = now;
            ELOG("GPS", "layout %s: speed sent %.1f m/s (x3.6 = %.0f km/h), heading %.0f, altitude %.0f m (%s)",
                 reader.layoutName(), gps.hasSpeed ? gps.speedMps : -1.0, gps.hasSpeed ? gps.speedMps * 3.6 : -1.0,
                 gps.hasBearing ? gps.bearingDeg : -1.0, gps.hasAltitude ? gps.altitudeM : -1.0,
                 !gps.hasSpeed           ? "no speed"
                 : hold_.holding()       ? "the car stands still: position held"
                 : wheel_ == kWheelMoves ? "the car's wheel speed"
                                         : "the receiver's speed");
        }
        return gps;
    }

private:
    enum WheelState { kNoWheel, kWheelMoves, kWheelStill };
    void noteWheel(const WheelSpeed& wheel, uint32_t now) {
        const WheelState state = !wheel.valid() ? kNoWheel : wheel.raw ? kWheelMoves : kWheelStill;
        if (state != wheel_) {
            wheel_ = state;
            silentNoted_ = false;  // a new stop says it again
            if (keepLogs_ && ++wheelLines_ <= 200) {
                if (state == kWheelStill) {
                    ELOG("GPS", "wheel speed 0: the position is held while the car stands still");
                } else if (state == kWheelMoves) {
                    ELOG("GPS", "wheel speed %.1f km/h: sent with the receiver's position", wheel.kmh());
                } else {
                    ELOG("GPS",
                         "no wheel speed (none came, 0xffff, or the controller reader's connection is gone): the "
                         "receiver's speed, as without it");
                }
            }
        }
        // A car that sends its speed only when it changes: the 0 kept, as CARPLAY keeps it (wheel_speed.hpp).
        if (state == kWheelStill && hold_.holding() && !silentNoted_ && wheel.ageMs(now) >= kWheelSpeedSilentMs) {
            silentNoted_ = true;
            if (silentLines_ < kSilentLines) {
                ++silentLines_;
                ELOG("GPS",
                     "wheel speed 0 not renewed for %u ms: the position stays held until the car sends another "
                     "speed, its last value kept as CarPlay keeps it",
                     kWheelSpeedSilentMs);
            }
        }
    }
    bool valid_;
    uint32_t lastLogMs_;
    bool keepLogs_;
    StandstillHold hold_;
    WheelState wheel_;
    unsigned wheelLines_;
    bool silentNoted_;      // this stop's line was written
    unsigned silentLines_;  // those lines so far
};
}  // namespace evo

#endif  // ENTRY_AAD_PLATFORM_EVO_GPS_HPP
