// Copyright (c) 2026 Jiraiya43
// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Synthetic SatellitePositioning packets: TCP boundaries, NMEA validity and measurement freshness.
#include <assert.h>
#include <stdio.h>

#include "car_heading.hpp"
#include "evo_gps.hpp"
#include "someip_gnss.hpp"

namespace {
std::string sentence(const std::string& body) {
    unsigned sum = 0;
    for (size_t i = 0; i < body.size(); ++i) {
        sum ^= static_cast<unsigned char>(body[i]);
    }
    char tail[8];
    snprintf(tail, sizeof(tail), "*%02X\r\n", sum);
    return "$" + body + tail;
}
std::string rmc(const char* time, const char* status = "A", const char* speed = "10", const char* course = "90",
                const char* date = "101226", const char* mode = "A") {
    return sentence(std::string("GNRMC,") + time + "," + status + ",0100.0000,N,00200.0000,E," + speed + "," + course +
                    "," + date + ",,," + mode);
}
std::string gga(const char* time, const char* quality = "1", const char* altitude = "12.5", const char* geoid = "0") {
    return sentence(std::string("GPGGA,") + time + ",0100.0000,N,00200.0000,E," + quality + ",08,1.0," + altitude +
                    ",M," + geoid + ",M,,");
}
void word(std::vector<uint8_t>& b, size_t offset, uint32_t value, unsigned width = 4) {
    for (unsigned i = 0; i < width; ++i) {
        b[offset + i] = static_cast<uint8_t>(value >> (8 * (width - i - 1)));
    }
}
std::vector<uint8_t> frame(const std::string& nmea) {
    std::vector<uint8_t> b(28 + nmea.size(), 0);
    word(b, 0, 0xb0038002);
    word(b, 4, static_cast<uint32_t>(b.size() - 8));
    b[12] = b[13] = 1;
    b[14] = 2;
    word(b, 16, 65535);
    word(b, 20, static_cast<uint32_t>(nmea.size() + 4));
    b[24] = 0xef;
    b[25] = 0xbb;
    b[26] = 0xbf;
    memcpy(&b[27], nmea.data(), nmea.size());
    return b;
}
std::vector<uint8_t> packet(const std::vector<uint8_t>& bytes, uint32_t sequence, unsigned port = 54000,
                            unsigned ipOptions = 0, unsigned tcpOptions = 0) {
    const unsigned ip = 20 + ipOptions, tcp = 20 + tcpOptions;
    std::vector<uint8_t> b(ip + tcp + bytes.size(), 0);
    b[0] = static_cast<uint8_t>(0x40 | (ip / 4));
    word(b, 2, static_cast<uint32_t>(b.size()), 2);
    b[9] = 6;
    b[12] = 192;
    b[15] = 1;
    b[16] = 192;
    b[19] = 2;
    word(b, ip, 30503, 2);
    word(b, ip + 2, port, 2);
    word(b, ip + 4, sequence);
    b[ip + 12] = static_cast<uint8_t>((tcp / 4) << 4);
    b[ip + 13] = 0x18;
    memcpy(&b[ip + tcp], bytes.data(), bytes.size());
    return b;
}
void send(aa::SatellitePositioning& decoder, const std::vector<uint8_t>& b, uint32_t& sequence, uint64_t now) {
    const std::vector<uint8_t> p = packet(b, sequence);
    decoder.packet(p.data(), p.size(), now);
    sequence += static_cast<uint32_t>(b.size());
}
void nmeaTests() {
    aa::NmeaLocation decoder;
    std::string text = gga("120000.00") + rmc("120000.00");
    decoder.bundle(reinterpret_cast<const uint8_t*>(text.data()), text.size(), 1000);
    assert(!decoder.latest(1000).valid);  // first observation is a cache, not evidence of advancing source time
    text = rmc("120001.00") + gga("120001.00");
    decoder.bundle(reinterpret_cast<const uint8_t*>(text.data()), text.size(), 2000);
    aa::CarLocation p = decoder.latest(2000);
    assert(p.valid && p.latitudeE6 == 1000000 && p.longitudeE6 == 2000000 && p.utcSeconds == 1796904001);
    assert(p.hasAltitude && p.altitudeM == 12.5 && p.hasSpeed && fabs(p.speedMps - 5.14444444444) < 1e-8);
    assert(p.hasBearing && p.bearingDeg == 90 && !p.hasAccuracy);
    decoder.bundle(reinterpret_cast<const uint8_t*>(text.data()), text.size(), 6000);
    assert(decoder.latest(6000).sampledMs == 2000 && !decoder.latest(7001).valid);
    text = rmc("120002", "V");
    decoder.bundle(reinterpret_cast<const uint8_t*>(text.data()), text.size(), 6100);
    assert(!decoder.latest(6100).valid);
    text = rmc("120003", "A", "0", "300");
    decoder.bundle(reinterpret_cast<const uint8_t*>(text.data()), text.size(), 6200);
    assert(decoder.latest(6200).valid && !decoder.latest(6200).hasBearing);
    text = rmc("120004") + gga("120004", "0");
    decoder.bundle(reinterpret_cast<const uint8_t*>(text.data()), text.size(), 6300);
    assert(!decoder.latest(6300).valid);
    text = rmc("120005", "A", "136.069", "360");
    decoder.bundle(reinterpret_cast<const uint8_t*>(text.data()), text.size(), 6400);
    assert(decoder.latest(6400).valid && !decoder.latest(6400).hasSpeed && !decoder.latest(6400).hasBearing);
    // Same epoch with no fix invalidates immediately, and cannot be revived by replaying the valid sentence.
    text = rmc("120005", "V");
    decoder.bundle(reinterpret_cast<const uint8_t*>(text.data()), text.size(), 6500);
    text = rmc("120005");
    decoder.bundle(reinterpret_cast<const uint8_t*>(text.data()), text.size(), 6600);
    assert(!decoder.latest(6600).valid);
    decoder.invalidate();
    text = rmc("120003");
    decoder.bundle(reinterpret_cast<const uint8_t*>(text.data()), text.size(), 6700);
    assert(!decoder.latest(6700).valid);
    text = rmc("120006", "A", "NaN", "inf");
    decoder.bundle(reinterpret_cast<const uint8_t*>(text.data()), text.size(), 6800);
    assert(decoder.latest(6800).valid && !decoder.latest(6800).hasSpeed);
    text = rmc("120007", "A", "10", "90", "101226", "N");
    decoder.bundle(reinterpret_cast<const uint8_t*>(text.data()), text.size(), 6900);
    assert(!decoder.latest(6900).valid);
    // A corrupted checksum cannot advance the measurement or refresh its local timestamp.
    text = rmc("120008");
    text[10] ^= 1;
    decoder.bundle(reinterpret_cast<const uint8_t*>(text.data()), text.size(), 7000);
    assert(!decoder.latest(7000).valid);
    uint64_t epoch;
    assert(!aa::nmeaEpoch("310226", 0, epoch) && !aa::nmeaEpoch("290223", 0, epoch));
    assert(aa::nmeaEpoch("290224", 0, epoch));
    uint32_t time;
    assert(!aa::nmeaTime("240000", time) && !aa::nmeaTime("120060", time) && !aa::nmeaTime("120000x", time));
    assert(aa::nmeaTime("000001.2", time) && time == 1200);
    int32_t coordinate;
    assert(aa::nmeaCoordinate("9000.0000", "S", true, coordinate) && coordinate == -90000000);
    assert(!aa::nmeaCoordinate("9000.0001", "N", true, coordinate));
    assert(!aa::nmeaCoordinate("0160.0000", "N", true, coordinate));
    assert(!aa::nmeaCoordinate("0100.0000", "E", true, coordinate));
    // UTC advances across midnight and a leap day; the local clock is independent.
    aa::NmeaLocation midnight;
    text = rmc("235959", "A", "0", "0", "280224");
    midnight.bundle(reinterpret_cast<const uint8_t*>(text.data()), text.size(), 1);
    text = rmc("000000", "A", "0", "0", "290224");
    midnight.bundle(reinterpret_cast<const uint8_t*>(text.data()), text.size(), 2);
    assert(midnight.latest(2).valid);
    aa::NmeaLocation heights;
    for (unsigned i = 0; i < 4; ++i) {
        const char* times[] = {"120000", "120001", "120002", "120003"};
        const char* geoids[] = {"0", "40.5", "-20.5", ""};
        text = gga(times[i], "1", "12.5", geoids[i]) + rmc(times[i]);
        heights.bundle(reinterpret_cast<const uint8_t*>(text.data()), text.size(), 1000 + i);
        if (i == 1) {
            assert(heights.latest(1001).hasAltitude && heights.latest(1001).altitudeM == 53);
        }
        if (i == 2) {
            assert(heights.latest(1002).hasAltitude && heights.latest(1002).altitudeM == -8);
        }
        if (i == 3) {
            assert(heights.latest(1003).valid && !heights.latest(1003).hasAltitude);
        }
    }
}
void dateRecovery() {
    aa::NmeaLocation decoder;
    const auto feed = [&](const std::string& text, uint64_t now) {
        decoder.bundle(reinterpret_cast<const uint8_t*>(text.data()), text.size(), now);
        return decoder.latest(now);
    };
    // A receiver without a fix may report a future date. It cannot set even the first baseline.
    assert(!feed(rmc("120000", "V", "0", "0", "101230"), 0).valid);
    assert(!feed(rmc("120000"), 1000).valid);
    assert(feed(rmc("120001"), 2000).valid);
    // A matching GGA with no fix must also clear the result without advancing the date.
    assert(!feed(gga("120002", "0") + rmc("120002", "A", "0", "0", "101230"), 3000).valid);
    assert(feed(rmc("120003"), 4000).valid);

    // Even a valid-looking future fix cannot block the corrected clock forever.
    const std::string future = rmc("120004", "A", "0", "0", "101230");
    assert(feed(future, 5000).valid);
    decoder.invalidate();
    assert(!feed(future, 15000).valid);
    assert(!feed(rmc("120005", "V", "0", "0", "101230"), 25000).valid);
    assert(!feed(rmc("120033"), 34999).valid);
    assert(!feed(rmc("120034"), 35000).valid);  // new baseline after 30 s
    assert(!feed(rmc("120034"), 35500).valid);
    const aa::CarLocation recovered = feed(rmc("120035"), 36000);
    assert(recovered.valid && recovered.utcSeconds == 1796904035);
}
void compassIntegration() {
    aa::NmeaLocation decoder;
    std::string text = rmc("120000");
    decoder.bundle(reinterpret_cast<const uint8_t*>(text.data()), text.size(), 1000);
    text = rmc("120001", "A", "10", "123.5");
    decoder.bundle(reinterpret_cast<const uint8_t*>(text.data()), text.size(), 2000);
    evo::StandstillHold stop;
    aa::HeadingHold heading;
    aa::CarReadings car;
    car.hasGear = true;
    car.gear = aa::kGearDrive;
    aa::CarLocation fix = stop.apply(decoder.latest(2000), evo::WheelSpeed(640, 2000));
    aa::CarReadings readings = heading.apply(fix, stop.holding(), car);
    assert(readings.hasHeading && readings.headingDeg == 123.5 && readings.headingFixMs == 2000);
    text = rmc("120002", "A", "0", "300");
    decoder.bundle(reinterpret_cast<const uint8_t*>(text.data()), text.size(), 3000);
    fix = stop.apply(decoder.latest(3000), evo::WheelSpeed(0, 3000));
    readings = heading.apply(fix, stop.holding(), car);
    assert(!fix.hasBearing && readings.hasHeading && readings.headingDeg == 123.5 && readings.headingFixMs == 3000);
    text = rmc("120003", "A", "10", "270");
    decoder.bundle(reinterpret_cast<const uint8_t*>(text.data()), text.size(), 4000);
    fix = stop.apply(decoder.latest(4000), evo::WheelSpeed(640, 4000));
    car.gear = aa::kGearReverse;
    readings = heading.apply(fix, stop.holding(), car);
    assert(!readings.hasHeading);
    car.gear = aa::kGearDrive;
    assert(heading.apply(fix, stop.holding(), car).hasHeading);
    assert(!heading.apply(aa::CarLocation(), false, car).hasHeading);
}
void tcpTests() {
    const std::vector<uint8_t> first = frame(rmc("120000")), second = frame(rmc("120001") + gga("120001"));
    // Every possible segmentation point, with sequence wrap, retransmission and overlap.
    for (size_t split = 1; split < second.size(); ++split) {
        aa::SatellitePositioning decoder;
        uint32_t sequence = 0xffffff80;
        send(decoder, first, sequence, 1000);
        std::vector<uint8_t> a(second.begin(), second.begin() + split), b(second.begin() + split - 1, second.end());
        const uint32_t start = sequence;
        send(decoder, a, sequence, 2000);
        std::vector<uint8_t> duplicate = packet(a, start);
        decoder.packet(duplicate.data(), duplicate.size(), 2100);
        const std::vector<uint8_t> overlap = packet(b, sequence - 1);
        decoder.packet(overlap.data(), overlap.size(), 2200);
        assert(decoder.latest(2200).valid && decoder.latest(2200).sampledMs == 2200);
        duplicate = packet(second, start);
        decoder.packet(duplicate.data(), duplicate.size(), 6000);
        assert(decoder.latest(6000).sampledMs == 2200 && !decoder.latest(7201).valid);
    }
    aa::SatellitePositioning decoder;
    uint32_t sequence = 100;
    send(decoder, first, sequence, 1000);
    // Coalescing and arbitrary capture start: resynchronize after unrelated bytes.
    std::vector<uint8_t> combined(37, 0x55);
    combined.insert(combined.end(), second.begin(), second.end());
    send(decoder, combined, sequence, 2000);
    assert(decoder.latest(2000).valid);
    decoder.invalidate();
    std::vector<uint8_t> p = packet(frame(rmc("120002")), 10, 54321, 4, 12);
    decoder.packet(p.data(), p.size(), 3000);
    assert(decoder.latest(3000).valid);  // changed ephemeral port and IP/TCP options
    decoder.invalidate();
    // A hole and late gap filling discard the partial frame; the next complete notification recovers.
    std::vector<uint8_t> third = frame(rmc("120003"));
    std::vector<uint8_t> part(third.begin(), third.begin() + 20);
    sequence = 500;
    send(decoder, part, sequence, 4000);
    part.assign(third.begin() + 25, third.end());
    sequence += 5;
    send(decoder, part, sequence, 4100);
    assert(!decoder.latest(4100).valid);
    part.assign(third.begin() + 20, third.begin() + 25);
    p = packet(part, 520);
    decoder.packet(p.data(), p.size(), 4200);
    send(decoder, frame(rmc("120004")), sequence, 4300);
    assert(decoder.latest(4300).valid);
    // Malformed lengths, fragments, wrong service/interface/type, missing BOM/NUL and truncation fail closed.
    for (unsigned error = 0; error < 12; ++error) {
        aa::SatellitePositioning bad;
        sequence = 100;
        send(bad, first, sequence, 1000);
        std::vector<uint8_t> broken = second;
        if (error == 0) {
            broken[0] ^= 1;
        }
        if (error == 1) {
            broken[13] = 2;
        }
        if (error == 2) {
            broken[14] = 0;
        }
        if (error == 3) {
            word(broken, 4, 0xffffffff);
        }
        if (error == 4) {
            word(broken, 20, 0xffffffff);
        }
        if (error == 5) {
            broken[24] = 0;
        }
        if (error == 6) {
            broken.back() = 1;
        }
        if (error == 7) {
            broken[30] = 0;
        }
        p = packet(broken, sequence);
        if (error == 8) {
            p[6] = 0x20;
        }
        if (error == 9) {
            p[9] = 17;
        }
        if (error == 10) {
            p[20] = 0;
        }
        if (error == 11) {
            p.resize(43);
        }
        bad.packet(p.data(), p.size(), 2000);
        assert(!bad.latest(2000).valid);
        bad.invalidate();
        sequence += static_cast<uint32_t>(broken.size());
        send(bad, frame(rmc("120002")), sequence, 3000);
        assert(bad.latest(3000).valid);
    }
    // All packet prefix lengths, including malformed IHL and data offsets, are safe to inspect.
    p = packet(second, 100);
    for (size_t length = 0; length < p.size(); ++length) {
        aa::SatellitePositioning truncated;
        truncated.packet(p.data(), length, 1);
        assert(!truncated.latest(1).valid);
    }
}
}  // namespace
int main(int argc, char** argv) {
    if (argc == 2 && strcmp(argv[1], "--wire") == 0) {
        aa::SatellitePositioning decoder;
        uint32_t sequence = 100;
        send(decoder, frame(rmc("120000")), sequence, 1000);
        send(decoder, frame(gga("120001") + rmc("120001")), sequence, 2000);
        aa::LocationFeed feed;
        feed.subscribe(1000);
        feed.latest = decoder.latest(2000);
        const std::vector<std::vector<uint8_t>> events = feed.take(2000);
        assert(events.size() == 1);
        for (size_t i = 0; i < events[0].size(); ++i) {
            printf("%02x", events[0][i]);
        }
        puts("");
        return 0;
    }
    nmeaTests();
    dateRecovery();
    compassIntegration();
    tcpTests();
    puts("PASS SOME/IP GPS: synthetic NMEA, UTC, validity, expiry, bounded TCP reassembly and malformed packets");
    return 0;
}
