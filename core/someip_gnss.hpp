// Copyright (c) 2026 Jiraiya43
// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Bounded, passive SatellitePositioning TCP/NMEA decoder; no sockets or BMW API calls.
#ifndef ENTRY_AAD_CORE_SOMEIP_GNSS_HPP
#define ENTRY_AAD_CORE_SOMEIP_GNSS_HPP

#include <math.h>
#include <stdint.h>
#include <string.h>

#include <string>
#include <vector>

#include "car_location.hpp"

namespace aa {
inline uint16_t gnssBe16(const uint8_t* p) {
    return static_cast<uint16_t>((p[0] << 8) | p[1]);
}
inline uint32_t gnssBe32(const uint8_t* p) {
    return (static_cast<uint32_t>(gnssBe16(p)) << 16) | gnssBe16(p + 2);
}

// NMEA numbers have decimal digits, an optional decimal point and (only when allowed) a minus sign.
inline bool nmeaNumber(const std::string& s, double& value, bool negative = false) {
    if (s.empty() || s.size() > 20) {
        return false;
    }
    size_t i = negative && s[0] == '-' ? 1 : 0;
    bool dot = false, digit = false;
    double divisor = 1;
    value = 0;
    for (; i < s.size(); ++i) {
        if (s[i] == '.' && !dot) {
            dot = true;
        } else if (s[i] >= '0' && s[i] <= '9') {
            digit = true;
            if (dot) {
                divisor *= 10;
                value += (s[i] - '0') / divisor;
            } else {
                value = value * 10 + s[i] - '0';
            }
        } else {
            return false;
        }
    }
    if (negative && s[0] == '-') {
        value = -value;
    }
    return digit && isfinite(value);
}
inline int nmeaHex(char c) {
    return c >= '0' && c <= '9' ? c - '0' : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
}
inline bool nmeaFields(const std::string& line, std::vector<std::string>& fields) {
    if (line.size() < 10 || line.size() > 160 || line[0] != '$' || line[line.size() - 3] != '*') {
        return false;
    }
    const size_t end = line.size() - 3;
    const int hi = nmeaHex(line[end + 1]), lo = nmeaHex(line[end + 2]);
    unsigned checksum = 0;
    for (size_t i = 1; i < end; ++i) {
        checksum ^= static_cast<unsigned char>(line[i]);
    }
    if (hi < 0 || lo < 0 || checksum != static_cast<unsigned>((hi << 4) | lo)) {
        return false;
    }
    fields.clear();
    size_t start = 1;
    for (size_t i = start; i <= end; ++i) {
        if (i == end || line[i] == ',') {
            fields.push_back(line.substr(start, i - start));
            start = i + 1;
        }
    }
    return fields[0].size() == 5 && fields[0][0] >= 'A' && fields[0][0] <= 'Z' && fields[0][1] >= 'A' &&
           fields[0][1] <= 'Z';
}
inline bool nmeaDigits(const std::string& s, size_t start, size_t count, unsigned& value) {
    if (start + count > s.size()) {
        return false;
    }
    value = 0;
    for (size_t i = start; i < start + count; ++i) {
        if (s[i] < '0' || s[i] > '9') {
            return false;
        }
        value = value * 10 + s[i] - '0';
    }
    return true;
}
inline bool nmeaTime(const std::string& s, uint32_t& milliseconds) {
    unsigned h, m, sec, fraction = 0;
    if (!nmeaDigits(s, 0, 2, h) || !nmeaDigits(s, 2, 2, m) || !nmeaDigits(s, 4, 2, sec) || h > 23 || m > 59 ||
        sec > 59 || (s.size() != 6 && (s.size() < 8 || s.size() > 16 || s[6] != '.'))) {
        return false;
    }
    for (size_t i = 7; i < s.size(); ++i) {
        if (s[i] < '0' || s[i] > '9') {
            return false;
        }
        if (i < 10) {
            fraction = fraction * 10 + s[i] - '0';
        }
    }
    if (s.size() == 8) {
        fraction *= 100;
    }
    if (s.size() == 9) {
        fraction *= 10;
    }
    milliseconds = ((h * 60 + m) * 60 + sec) * 1000 + fraction;
    return true;
}
inline bool nmeaLeap(unsigned y) {
    return y % 4 == 0 && (y % 100 != 0 || y % 400 == 0);
}
inline bool nmeaEpoch(const std::string& date, uint32_t time, uint64_t& epoch) {
    unsigned d, m, y;
    if (date.size() != 6 || !nmeaDigits(date, 0, 2, d) || !nmeaDigits(date, 2, 2, m) || !nmeaDigits(date, 4, 2, y) ||
        m < 1 || m > 12) {
        return false;
    }
    y += y >= 80 ? 1900 : 2000;
    const unsigned days[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    if (d < 1 || d > days[m - 1] + (m == 2 && nmeaLeap(y) ? 1u : 0u)) {
        return false;
    }
    uint64_t total = 0;
    for (unsigned year = 1970; year < y; ++year) {
        total += nmeaLeap(year) ? 366 : 365;
    }
    for (unsigned month = 1; month < m; ++month) {
        total += days[month - 1] + (month == 2 && nmeaLeap(y) ? 1u : 0u);
    }
    epoch = (total + d - 1) * 86400000 + time;
    return true;
}
inline bool nmeaCoordinate(const std::string& s, const std::string& hemisphere, bool latitude, int32_t& e6) {
    const size_t digits = latitude ? 2 : 3;
    unsigned degrees, wholeMinutes;
    double minutes;
    if (s.size() < digits + 2 || !nmeaDigits(s, 0, digits, degrees) || !nmeaDigits(s, digits, 2, wholeMinutes) ||
        (s.size() > digits + 2 && s[digits + 2] != '.') || !nmeaNumber(s.substr(digits), minutes) || minutes >= 60 ||
        degrees > (latitude ? 90u : 180u) || (degrees == (latitude ? 90u : 180u) && minutes != 0) ||
        hemisphere.size() != 1) {
        return false;
    }
    const char sign = hemisphere[0];
    if (latitude ? (sign != 'N' && sign != 'S') : (sign != 'E' && sign != 'W')) {
        return false;
    }
    double value = degrees + minutes / 60;
    if (sign == 'S' || sign == 'W') {
        value = -value;
    }
    e6 = static_cast<int32_t>(value * 1000000 + (value < 0 ? -0.5 : 0.5));
    return true;
}

class NmeaLocation {
    uint64_t highWater_;
    uint64_t lastAcceptedMs_;
    CarLocation latest_;
    std::vector<std::string> gga_;
    uint32_t ggaTime_;
    uint64_t ggaSeen_;

public:
    NmeaLocation() : highWater_(0), lastAcceptedMs_(0), ggaTime_(0), ggaSeen_(0) {}
    // Drop transport state without allowing an old source epoch to become a new measurement.
    void invalidate() {
        latest_ = CarLocation();
        gga_.clear();
    }
    CarLocation latest(uint64_t now) const {
        CarLocation result = latest_;
        if (!result.fresh(now)) {
            result.valid = false;
        }
        return result;
    }
    void bundle(const uint8_t* text, size_t length, uint64_t now) {
        if (length > 4095) {
            return;
        }
        std::vector<std::vector<std::string>> rmc;
        std::vector<std::string> fields;
        size_t start = 0;
        // Gather GGA before RMC even if the source orders the sentences differently.
        for (size_t i = 0; i < length; ++i) {
            if (text[i] != '\n') {
                continue;
            }
            size_t end = i;
            if (end > start && text[end - 1] == '\r') {
                --end;
            }
            if (end - start <= 160 &&
                nmeaFields(std::string(reinterpret_cast<const char*>(text + start), end - start), fields)) {
                if (fields[0].substr(2) == "GGA" && fields.size() >= 11 && nmeaTime(fields[1], ggaTime_)) {
                    gga_ = fields;
                    ggaSeen_ = now;
                } else if (fields[0].substr(2) == "RMC" && fields.size() >= 10) {
                    rmc.push_back(fields);
                }
            }
            start = i + 1;
        }
        for (size_t i = 0; i < rmc.size(); ++i) {
            accept(rmc[i], now);
        }
    }

private:
    void accept(const std::vector<std::string>& f, uint64_t now) {
        uint32_t time;
        uint64_t epoch;
        if (!nmeaTime(f[1], time) || !nmeaEpoch(f[9], time, epoch)) {
            return;
        }
        // The receiver may correct a future date once it has satellites. After 30 s without
        // progress, require two valid fixes with increasing UTC again, as at startup.
        if (now >= lastAcceptedMs_ && now - lastAcceptedMs_ >= 30000) {
            highWater_ = 0;
        }
        if (epoch < highWater_) {
            return;
        }
        CarLocation p;
        p.valid = f[2] == "A" &&
                  (f.size() <= 12 || f[12].empty() || f[12] == "A" || f[12] == "D" || f[12] == "P" || f[12] == "R" ||
                   f[12] == "F") &&
                  nmeaCoordinate(f[3], f[4], true, p.latitudeE6) && nmeaCoordinate(f[5], f[6], false, p.longitudeE6);
        // GGA is optional, but a contemporaneous contradiction must not become a valid fix.
        if (!gga_.empty() && time == ggaTime_ && now >= ggaSeen_ && now - ggaSeen_ <= 2000) {
            int32_t lat, lon;
            p.valid = p.valid && (gga_[6] == "1" || gga_[6] == "2" || gga_[6] == "4" || gga_[6] == "5") &&
                      nmeaCoordinate(gga_[2], gga_[3], true, lat) && nmeaCoordinate(gga_[4], gga_[5], false, lon) &&
                      fabs(static_cast<double>(lat) - p.latitudeE6) <= 3 &&
                      fabs(static_cast<double>(lon) - p.longitudeE6) <= 3;
            // Android altitude is above the WGS84 ellipsoid: GGA MSL height + signed geoid separation.
            // A missing separation is unknown, not zero.
            double geoid;
            p.hasAltitude = p.valid && gga_.size() >= 13 && gga_[10] == "M" && gga_[12] == "M" &&
                            nmeaNumber(gga_[9], p.altitudeM, true) && p.altitudeM >= -1000 && p.altitudeM <= 20000 &&
                            nmeaNumber(gga_[11], geoid, true) && fabs(geoid) <= 200;
            if (p.hasAltitude) {
                p.altitudeM += geoid;
            }
        }
        if (!p.valid) {
            latest_ = CarLocation();
            return;
        }
        if (epoch == highWater_) {
            return;
        }
        const bool warmed = highWater_ != 0;
        highWater_ = epoch;
        lastAcceptedMs_ = now;
        p.sampledMs = now;
        p.utcSeconds = epoch / 1000;
        double knots;
        p.hasSpeed = nmeaNumber(f[7], knots) && (p.speedMps = knots * (1852.0 / 3600)) < 69.9995;
        p.hasBearing = p.hasSpeed && p.speedMps >= 0.5 && nmeaNumber(f[8], p.bearingDeg) && p.bearingDeg < 360;
        p.valid = warmed;
        latest_ = p;
    }
};

// One observed incoming TCP connection; sequence gaps discard partial frames. Reordering can lose a fix, but
// cannot splice bytes from opposite sides of a hole. Subsequent complete notifications resynchronize the stream.
class SatellitePositioning {
    struct Flow {
        bool used;
        uint8_t key[12];  // source/destination IPv4 addresses and ports
        uint32_t next;
        uint64_t seen;
        std::vector<uint8_t> bytes;
        Flow() : used(false), next(0), seen(0) {}
    };
    Flow flows_[4];
    NmeaLocation nmea_;

    void frames(Flow& flow, uint64_t now) {
        std::vector<uint8_t>& b = flow.bytes;
        size_t start = 0;
        while (b.size() - start >= 16) {
            const uint8_t* p = &b[start];
            const uint32_t size = gnssBe32(p + 4);
            if (gnssBe16(p) != 0xb003 || gnssBe16(p + 2) != 0x8002 || size < 20 || size > 4115 || p[12] != 1 ||
                p[13] != 1 || p[14] != 2 || p[15] != 0) {
                ++start;
                continue;
            }
            const size_t total = size + 8;
            if (b.size() - start < total) {
                break;
            }
            const uint32_t length = gnssBe32(p + 20);
            // u32 unknown, u32 length, UTF-8 BOM, ASCII text, one NUL. The unknown word is not a timestamp.
            if (length >= 4 && length <= 4099 && length + 24 == total && p[24] == 0xef && p[25] == 0xbb &&
                p[26] == 0xbf && p[total - 1] == 0 && memchr(p + 27, 0, length - 4) == nullptr) {
                nmea_.bundle(p + 27, length - 4, now);
            }
            start += total;
        }
        b.erase(b.begin(), b.begin() + start);
    }

public:
    void invalidate() {
        for (unsigned i = 0; i < 4; ++i) {
            flows_[i] = Flow();
        }
        nmea_.invalidate();
    }
    CarLocation latest(uint64_t now) const { return nmea_.latest(now); }
    // Input starts at the IPv4 header (AF_PACKET SOCK_DGRAM). Port 30503 is the observed provider endpoint;
    // the HU's ephemeral destination port is deliberately not fixed.
    void packet(const uint8_t* p, size_t length, uint64_t now) {
        if (length < 40 || (p[0] >> 4) != 4 || p[9] != 6 || (gnssBe16(p + 6) & 0x3fff)) {
            return;
        }
        const size_t ip = (p[0] & 15) * 4;
        const size_t total = gnssBe16(p + 2);
        if (ip < 20 || total > length || total < ip + 20 || gnssBe16(p + ip) != 30503) {
            return;
        }
        const uint8_t* tcp = p + ip;
        const size_t header = (tcp[12] >> 4) * 4;
        if (header < 20 || total < ip + header) {
            return;
        }
        uint8_t key[12];
        memcpy(key, p + 12, 8);
        memcpy(key + 8, tcp, 4);
        Flow* flow = nullptr;
        Flow* oldest = &flows_[0];
        for (unsigned i = 0; i < 4; ++i) {
            if (flows_[i].used && memcmp(flows_[i].key, key, sizeof(key)) == 0) {
                flow = &flows_[i];
            }
            if (!flows_[i].used || flows_[i].seen < oldest->seen) {
                oldest = &flows_[i];
            }
        }
        if (tcp[13] & 4) {
            if (flow) {
                *flow = Flow();
            }
            return;
        }
        uint32_t sequence = gnssBe32(tcp + 4) + ((tcp[13] & 2) ? 1u : 0u);
        size_t count = total - ip - header;
        if (!count) {
            if (flow && (tcp[13] & 3)) {
                *flow = Flow();
            }
            return;
        }
        if (!flow) {
            flow = oldest;
            *flow = Flow();
            flow->used = true;
            memcpy(flow->key, key, sizeof(key));
            flow->next = sequence;
        }
        if (now < flow->seen || now - flow->seen > 5000 || (tcp[13] & 2)) {
            flow->bytes.clear();
            flow->next = sequence;
        }
        flow->seen = now;
        const uint32_t delta = sequence - flow->next;
        const uint8_t* data = tcp + header;
        if (delta && delta < 0x80000000u) {
            flow->bytes.clear();
            flow->next = sequence;
        } else if (delta) {
            const uint32_t overlap = flow->next - sequence;
            if (overlap >= count) {
                return;
            }
            data += overlap;
            count -= overlap;
        }
        flow->next += static_cast<uint32_t>(count);
        // Ethernet MTU normally bounds count to 1500; still bound memory for malformed/jumbo input.
        if (count > 8192 || flow->bytes.size() + count > 8192) {
            flow->bytes.clear();
            return;
        }
        flow->bytes.insert(flow->bytes.end(), data, data + count);
        frames(*flow, now);
        if (tcp[13] & 1) {
            *flow = Flow();
        }
    }
};
}  // namespace aa
#endif  // ENTRY_AAD_CORE_SOMEIP_GNSS_HPP
