// Copyright (c) 2026 Jiraiya43
// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Sensor filter on the real DHU template, as entry-aad registers it with the core.

// Linked with platform/evo_sdr_sensors.cpp: channel 9 is still dropped by the core, the sensor channel is
// reduced to NIGHT_MODE (10) + DRIVING_STATUS (13) (plus LOCATION with the car's GNSS ring), and every other channel
// stays byte-identical. Also checks the default car, and the side and fuel told to the phone.
#include <stdio.h>
#include <stdlib.h>

#include <map>
#include <vector>

#include "aa_input.hpp"
#include "aa_protocol.hpp"
#include "car_brand.hpp"
#include "car_series.hpp"
#include "carplay_coding.hpp"
#include "dhu_sdp.h"
#include "driver_side.hpp"
#include "evo_gps.hpp"
#include "evo_sdr_sensors.hpp"
#include "nav_coding.hpp"
#include "pb.hpp"
#include "sdr_builder.hpp"

#define CHECK(c)                                                 \
    do {                                                         \
        if (!(c)) {                                              \
            fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #c); \
            return 1;                                            \
        }                                                        \
    } while (0)

static bool varint(const std::vector<uint8_t>& b, size_t& i, uint64_t& v) {
    v = 0;
    for (int s = 0; i < b.size() && s < 64; s += 7) {
        uint8_t c = b[i++];
        v |= uint64_t(c & 0x7f) << s;
        if (!(c & 0x80)) {
            return true;
        }
    }
    return false;
}
struct F {
    int num, wt;
    uint64_t v;
    std::vector<uint8_t> body, raw;
};
static std::vector<F> fields(const std::vector<uint8_t>& b) {
    std::vector<F> out;
    size_t i = 0;
    while (i < b.size()) {
        size_t st = i;
        uint64_t k;
        if (!varint(b, i, k)) {
            break;
        }
        F f;
        f.num = int(k >> 3);
        f.wt = int(k & 7);
        f.v = 0;
        if (f.wt == 0) {
            varint(b, i, f.v);
        } else if (f.wt == 2) {
            uint64_t l;
            varint(b, i, l);
            f.body.assign(b.begin() + i, b.begin() + i + l);
            i += l;
        } else if (f.wt == 5) {
            i += 4;
        } else if (f.wt == 1) {
            i += 8;
        } else {
            break;
        }
        f.raw.assign(b.begin() + st, b.begin() + i);
        out.push_back(f);
    }
    return out;
}
// channel id -> raw bytes of its Service field; sensors of channel 1.
static std::map<uint64_t, std::vector<uint8_t>> channels(const std::vector<uint8_t>& sdr,
                                                         std::vector<uint64_t>& sensors) {
    std::map<uint64_t, std::vector<uint8_t>> m;
    sensors.clear();
    std::vector<F> top = fields(sdr);
    for (size_t i = 0; i < top.size(); ++i) {
        if (top[i].num != 1) {
            continue;
        }
        std::vector<F> svc = fields(top[i].body);
        uint64_t id = 999;
        for (size_t j = 0; j < svc.size(); ++j) {
            if (svc[j].num == 1 && svc[j].wt == 0) {
                id = svc[j].v;
            }
            if (svc[j].num == 2) {
                std::vector<F> ss = fields(svc[j].body);
                for (size_t k = 0; k < ss.size(); ++k) {
                    if (ss[k].num == 1) {
                        std::vector<F> s = fields(ss[k].body);
                        for (size_t q = 0; q < s.size(); ++q) {
                            if (s[q].num == 1) {
                                sensors.push_back(s[q].v);
                            }
                        }
                    }
                }
            }
        }
        m[id] = top[i].raw;
    }
    return m;
}

// The first field `num` of a message: its bytes, or its value.
static bool sub(const std::vector<uint8_t>& b, int num, std::vector<uint8_t>& out) {
    const std::vector<F> all = fields(b);
    for (size_t i = 0; i < all.size(); ++i) {
        if (all[i].num == num && all[i].wt == 2) {
            out = all[i].body;
            return true;
        }
    }
    return false;
}
// Every varint field `num` of a message, in order.
static std::vector<uint64_t> values(const std::vector<uint8_t>& b, int num) {
    std::vector<uint64_t> out;
    const std::vector<F> all = fields(b);
    for (size_t i = 0; i < all.size(); ++i) {
        if (all[i].num == num && all[i].wt == 0) {
            out.push_back(all[i].v);
        }
    }
    return out;
}
static uint64_t value(const std::vector<uint8_t>& b, int num) {
    const std::vector<F> all = fields(b);
    for (size_t i = 0; i < all.size(); ++i) {
        if (all[i].num == num && all[i].wt == 0) {
            return all[i].v;
        }
    }
    return ~0ull;
}
// The service of one channel in a description.
static bool service(const std::vector<uint8_t>& sdr, uint64_t channel, std::vector<uint8_t>& out) {
    const std::vector<F> top = fields(sdr);
    for (size_t i = 0; i < top.size(); ++i) {
        if (top[i].num == 1 && top[i].wt == 2 && value(top[i].body, 1) == channel) {
            out = top[i].body;
            return true;
        }
    }
    return false;
}
// What a description tells the phone about the picture: canvas number, the two margins, the two densities, the
// insets, the touchscreen's size.
struct Shown {
    uint64_t resolution, marginW, marginH, top, bottom, left, right, touchW, touchH, density, realDensity, pixelAspect;
};
static bool shown(const std::vector<uint8_t>& sdr, Shown& s) {
    std::vector<uint8_t> video, sink, config, ui, insets, input, source, touch;
    if (!service(sdr, 6, video) || !sub(video, 3, sink) || !sub(sink, 4, config) || !sub(config, 11, ui) ||
        !sub(ui, 1, insets) || !service(sdr, 7, input) || !sub(input, 4, source) || !sub(source, 2, touch)) {
        return false;
    }
    s.resolution = value(config, 1);
    s.marginW = value(config, 3);
    s.marginH = value(config, 4);
    s.density = value(config, 5);
    s.pixelAspect = value(config, 8);
    s.realDensity = value(config, 9);
    s.top = value(insets, 1);
    s.bottom = value(insets, 2);
    s.left = value(insets, 3);
    s.right = value(insets, 4);
    s.touchW = value(touch, 1);
    s.touchH = value(touch, 2);
    return true;
}

int main() {
    char gpsFile[96];
    snprintf(gpsFile, sizeof(gpsFile), "/tmp/entry-sdr-gps-test-%d", int(getpid()));
    evo::setCarGpsSourceForTest(gpsFile);
    unlink(gpsFile);
    std::vector<uint8_t> orig(kDhuSdpProtobuf, kDhuSdpProtobuf + kDhuSdpProtobufLen), sdr = orig;
    std::vector<uint64_t> s0, s1;
    std::map<uint64_t, std::vector<uint8_t>> c0 = channels(orig, s0);
    CHECK(s0.size() == 13 && c0.count(9) && c0.count(1));  // DHU: 13 sensor entries incl. LOCATION
    CHECK(aa::removeMediaChannel(sdr) == 1 && evo::trimDiscoverySensors(sdr) == 11);
    std::map<uint64_t, std::vector<uint8_t>> c1 = channels(sdr, s1);
    CHECK(!c1.count(9) && c1.size() == c0.size() - 1);
    CHECK(s1.size() == 2 && s1[0] == 10 && s1[1] == 13);  // NIGHT_MODE, DRIVING_STATUS only
    for (std::map<uint64_t, std::vector<uint8_t>>::iterator it = c1.begin(); it != c1.end(); ++it) {
        if (it->first != 1) {
            CHECK(it->second == c0[it->first]);  // other channels byte-identical
        }
    }
    CHECK(sdr.size() < orig.size());

    FILE* f = fopen(gpsFile, "wb");
    CHECK(f);
    CHECK(ftruncate(fileno(f), 0x4258) == 0);
    fclose(f);
    std::vector<uint8_t> withGps = orig;
    aa::removeMediaChannel(withGps);
    evo::trimDiscoverySensors(withGps);
    std::vector<uint64_t> carSensors;
    channels(withGps, carSensors);
    // With the ring, the compass goes with the position, the template's own entry kept: declared before any heading,
    // unavailable until the first one (core/car_heading.hpp).
    CHECK(carSensors == std::vector<uint64_t>({1, 2, 10, 13}));
    CHECK(evo::keptSensorTypes(true).size() == 4 && evo::keptSensorTypes(false).size() == 2);
    std::vector<uint8_t> withCompass = orig;
    aa::removeMediaChannel(withCompass);
    CHECK(evo::trimDiscoverySensors(withCompass, 1u << 2) == 9);  // a heading given: the same, 13 in the template
    channels(withCompass, carSensors);
    CHECK(carSensors == std::vector<uint64_t>({1, 2, 10, 13}));
    CHECK(evo::keptSensorTypes(true, 1u << 8) == std::vector<int>({1, 2, 8, 10, 13}));
    f = fopen(gpsFile, "wb");
    CHECK(f);
    fclose(f);  // unsupported layouts keep phone GPS
    CHECK(!evo::carGpsPresent());
    unlink(gpsFile);
    std::vector<uint8_t> junk(5, 0xff);  // unparsable input is left alone
    CHECK(evo::filterSdrSensors(junk, evo::keptSensorTypes(false)) == 0 && junk.size() == 5);
    // The car's own readings (core/car_sensors.hpp): declared only those it gave a value for, ENVIRONMENT (11) added
    // since the template lacks it, each in ascending order among the others; any other bit of the mask ignored.
    const uint32_t car = (1u << 5) | (1u << 6) | (1u << 7) | (1u << 8) | (1u << 11);
    CHECK(evo::keptSensorTypes(false, car) == std::vector<int>({5, 6, 7, 8, 10, 11, 13}));
    CHECK(evo::keptSensorTypes(true, car) == std::vector<int>({1, 2, 5, 6, 7, 8, 10, 11, 13}));
    CHECK(evo::keptSensorTypes(false, (1u << 1) | (1u << 2) | (1u << 10) | (1u << 13) | (1u << 31)) ==
          evo::keptSensorTypes(false));
    CHECK(evo::keptSensorTypes(false, 1u << 8) == std::vector<int>({8, 10, 13}));
    std::vector<uint8_t> allCar = orig;
    aa::removeMediaChannel(allCar);
    CHECK(evo::trimDiscoverySensors(allCar, car) == 7);  // LOCATION, COMPASS, SPEED and the 4 motion ones
    std::vector<uint64_t> declared;
    channels(allCar, declared);
    CHECK(declared == std::vector<uint64_t>({5, 6, 7, 8, 10, 11, 13}));
    std::vector<uint8_t> gearOnly = orig, outsideOnly = orig;
    CHECK(evo::trimDiscoverySensors(gearOnly, 1u << 8) == 10);
    channels(gearOnly, declared);
    CHECK(declared == std::vector<uint64_t>({8, 10, 13}));
    CHECK(evo::trimDiscoverySensors(outsideOnly, 1u << 11) == 11);
    channels(outsideOnly, declared);
    CHECK(declared == std::vector<uint64_t>({10, 11, 13}));
    // Nothing given by the car: the very description of before.
    std::vector<uint8_t> noCar = orig;
    aa::removeMediaChannel(noCar);
    evo::trimDiscoverySensors(noCar, 0);
    CHECK(noCar == sdr);
    // A heading given while the car's ring was there, which is gone since (the phone's GPS box ticked): no compass.
    std::vector<uint8_t> compassNoRing = orig;
    aa::removeMediaChannel(compassNoRing);
    evo::trimDiscoverySensors(compassNoRing, 1u << 2);
    CHECK(compassNoRing == sdr);
    // Adding: only what is missing, the rest of the sensor source kept as it was (its fuel types, its connector).
    std::vector<uint8_t> added = orig;
    CHECK(evo::addSdrSensors(added, std::vector<int>({11, 5})) == 1);
    channels(added, declared);
    CHECK(declared == std::vector<uint64_t>({1, 2, 3, 5, 6, 7, 8, 10, 11, 13, 19, 20, 21, 22}));
    std::vector<uint8_t> addedService, addedSource;
    CHECK(service(added, 1, addedService) && sub(addedService, 2, addedSource));
    CHECK(values(addedSource, 3) == std::vector<uint64_t>({1, 10}));
    CHECK(values(addedSource, 4) == std::vector<uint64_t>({8}) && value(addedSource, 2) == 256);
    std::vector<uint8_t> unchanged = orig;
    CHECK(evo::addSdrSensors(unchanged, std::vector<int>({5, 13})) == 0 && unchanged == orig);
    CHECK(evo::addSdrSensors(unchanged, std::vector<int>()) == 0 && unchanged == orig);
    CHECK(evo::addSdrSensors(junk, std::vector<int>({11})) == 0 && junk.size() == 5);
    std::vector<uint8_t> sourceless;
    aa::pb::appendString(sourceless, 2, "BMW");
    const std::vector<uint8_t> sourcelessBefore = sourceless;
    CHECK(evo::addSdrSensors(sourceless, std::vector<int>({11})) == 0 && sourceless == sourcelessBefore);
    // A sensor source whose inside is cut short: left as it was, nothing added.
    std::vector<uint8_t> cutSource, cutService, cut;
    cutSource.push_back(0x0a);  // a sensor announcing 5 bytes, one there
    cutSource.push_back(0x05);
    cutSource.push_back(0x08);
    aa::pb::appendUint(cutService, 1, 1);
    aa::pb::appendMessage(cutService, 2, cutSource);
    aa::pb::appendMessage(cut, 1, cutService);
    const std::vector<uint8_t> cutBefore = cut;
    CHECK(evo::addSdrSensors(cut, std::vector<int>({11})) == 0 && cut == cutBefore);
    // Through the core: the description built with the car's readings gets them from the trim; without, as before.
    std::vector<uint64_t> built;
    channels(aa::buildCarServiceDiscovery(kDhuSdpProtobuf, kDhuSdpProtobufLen, nullptr, aa::DisplayPlan(), nullptr,
                                          aa::DriverPosition::kLeft, nullptr, false, nullptr, car),
             built);
    CHECK(built == std::vector<uint64_t>({5, 6, 7, 8, 10, 11, 13}));
    channels(aa::buildCarServiceDiscovery(kDhuSdpProtobuf, kDhuSdpProtobufLen, nullptr), built);
    CHECK(built == std::vector<uint64_t>({10, 13}));
    // The default car: a left-hand drive petrol "iDrive" of 2019.
    aa::SdrIdentity none;
    CHECK(none.carModel == "iDrive" && none.carYear == "2019");
    CHECK(none.driverPosition == aa::DriverPosition::kLeft && none.fuel == aa::FuelType::kUnleaded);
    // What the phone is told: the template says left-hand drive (field 6 = 0), unleaded plus electric (fuel types 1
    // and 10) and a Tesla Supercharger connector (8). A car gets its own side and exactly one fuel, no connector.
    std::vector<uint8_t> sensorService, source;
    CHECK(value(orig, 6) == 0 && service(orig, 1, sensorService) && sub(sensorService, 2, source));
    CHECK(values(source, 3) == std::vector<uint64_t>({1, 10}) && values(source, 4) == std::vector<uint64_t>({8}));
    const std::vector<uint8_t> leftPetrol = aa::buildCarServiceDiscovery(kDhuSdpProtobuf, kDhuSdpProtobufLen, nullptr);
    CHECK(values(leftPetrol, 6) == std::vector<uint64_t>({0}));
    CHECK(service(leftPetrol, 1, sensorService) && sub(sensorService, 2, source));
    CHECK(values(source, 3) == std::vector<uint64_t>({1}) && values(source, 4).empty());
    CHECK(value(source, 2) == 256);  // the rest of the sensor source stays
    const aa::FuelType dieselCar = aa::FuelType::kDiesel;
    const std::vector<uint8_t> rightDiesel =
        aa::buildCarServiceDiscovery(kDhuSdpProtobuf, kDhuSdpProtobufLen, nullptr, aa::DisplayPlan(), nullptr,
                                     aa::DriverPosition::kRight, nullptr, false, &dieselCar);
    CHECK(values(rightDiesel, 6) == std::vector<uint64_t>({1}));
    CHECK(service(rightDiesel, 1, sensorService) && sub(sensorService, 2, source));
    CHECK(values(source, 3) == std::vector<uint64_t>({4}) && values(source, 4).empty());
    // Only the side's value and the fuel's value differ: same length, two bytes apart.
    CHECK(rightDiesel.size() == leftPetrol.size());
    size_t differing = 0;
    for (size_t i = 0; i < leftPetrol.size(); ++i) {
        differing += leftPetrol[i] != rightDiesel[i] ? 1 : 0;
    }
    CHECK(differing == 2);
    // The side coded in the car (driver_side.hpp): told to the phone.
    const std::vector<uint8_t> codedRight = aa::buildCarServiceDiscovery(
        kDhuSdpProtobuf, kDhuSdpProtobufLen, nullptr, aa::DisplayPlan(), nullptr, aa::DriverPosition::kRight);
    CHECK(values(codedRight, 6) == std::vector<uint64_t>({1}) && codedRight.size() == leftPetrol.size());
    bool right = false;
    // CarPlay's activation, as iDrive's two variants give it and as the file holds it.
    typedef aa::CarPlayActivation Activation;
    CHECK(aa::carPlayActivation(true, true) == Activation::kOn &&
          aa::carPlayActivation(true, false) == Activation::kOff);
    CHECK(aa::carPlayActivation(false, false) == Activation::kUnknown &&
          aa::carPlayActivation(false, true) == Activation::kUnknown);
    CHECK(aa::parseCarPlayActivation(aa::carPlayActivationName(Activation::kOn)) == Activation::kOn &&
          aa::parseCarPlayActivation("off\n") == Activation::kOff && !aa::carPlayActivationName(Activation::kUnknown));
    for (const char* bad : {"", "of", "offf", "ON", "on off", static_cast<const char*>(nullptr)}) {
        CHECK(aa::parseCarPlayActivation(bad) == Activation::kUnknown);
    }
    // Its source, never served by the service with CarPlay activated in a unit with Wi-Fi.
    CHECK(!aa::mayServeCarPlaySource(Activation::kOn, true, 4000000, 4000000));
    CHECK(aa::mayServeCarPlaySource(Activation::kOn, false, 1000, 60000) &&
          !aa::mayServeCarPlaySource(Activation::kUnknown, false, 1000, 59999));
    CHECK(aa::parseDriverSide("right\n", right) && right && !strcmp(aa::driverSideName(right), "right"));
    CHECK(aa::parseDriverSide("left", right) && !right && !strcmp(aa::driverSideName(right), "left"));
    CHECK(!aa::parseDriverSide("rights", right) && !aa::parseDriverSide("Right", right) &&
          !aa::parseDriverSide("", right) && !aa::parseDriverSide(nullptr, right) && !right);
    // A description without the field still gets the side; one without a sensor channel is left as it was.
    std::vector<uint8_t> bare;
    aa::pb::appendString(bare, 2, "BMW");
    aa::SdrIdentity rightHand;
    rightHand.driverPosition = aa::DriverPosition::kRight;
    const std::vector<uint8_t> sided = aa::buildServiceDiscovery(bare.data(), bare.size(), rightHand);
    CHECK(values(sided, 6) == std::vector<uint64_t>({1}));
    std::vector<uint8_t> noSensors = sided;
    CHECK(!aa::declareFuel(noSensors, aa::FuelType::kDiesel) && noSensors == sided);
    CHECK(aa::validCarModel("X3 M40i") && !aa::validCarModel("") && !aa::validCarModel(std::string(25, 'a')) &&
          !aa::validCarModel("a'b"));
    // The software version announced: the program's own when it gives one, "0.0.0" otherwise; nothing else moves.
    const std::vector<uint8_t> unversioned = aa::buildCarServiceDiscovery(kDhuSdpProtobuf, kDhuSdpProtobufLen, nullptr);
    const std::vector<uint8_t> versioned =
        aa::buildCarServiceDiscovery(kDhuSdpProtobuf, kDhuSdpProtobufLen, "12.34.56-rc.7");
    const std::string plain(unversioned.begin(), unversioned.end()), named(versioned.begin(), versioned.end());
    CHECK(plain.find("0.0.0") != std::string::npos && plain.find("12.34.56-rc.7") == std::string::npos);
    CHECK(named.find("12.34.56-rc.7") != std::string::npos && named.find("0.0.0") == std::string::npos);
    // Twice: at the top level and in the head unit info, 8 characters longer each time.
    CHECK(named.find("12.34.56-rc.7") != named.rfind("12.34.56-rc.7") && versioned.size() >= unversioned.size() + 16);
    // The picture asked of the phone follows the panel (core/display_plan.hpp).
    aa::DisplayPlan plan;
    CHECK(plan.reference() && plan.canvasWidth == 1280 && plan.canvasHeight == 720 && plan.resolution == 2);
    aa::DisplayPlan same;
    CHECK(aa::planDisplay(1280, 480, same) && same.reference() && same.canvasHeight == 720 && same.resolution == 2 &&
          same.bottomInset() == 240 && same.rightInset() == 0);
    aa::DisplayPlan small, exact, wide, widest, tall, full;
    CHECK(aa::planDisplay(800, 480, small) && small.resolution == 1 && small.canvasWidth == 800 &&
          small.bottomInset() == 0 && small.rightInset() == 0 && !small.reference());
    CHECK(aa::planDisplay(1280, 720, exact) && exact.resolution == 2 && exact.bottomInset() == 0);
    CHECK(aa::planDisplay(1440, 540, wide) && wide.resolution == 3 && wide.canvasWidth == 1920 &&
          wide.bottomInset() == 540 && wide.rightInset() == 480);
    CHECK(aa::planDisplay(1920, 720, widest) && widest.resolution == 3 && widest.canvasWidth == 1920 &&
          widest.bottomInset() == 360 && widest.rightInset() == 0 && !widest.scaled());
    CHECK(aa::planDisplay(800, 600, tall) && tall.resolution == 2 && tall.rightInset() == 480 &&
          tall.bottomInset() == 120);  // one pixel too tall for the small canvas
    CHECK(aa::planDisplay(1920, 1080, full) && full.resolution == 3 && full.bottomInset() == 0);
    // Sizes already run in a car pass the check without a warning; any other size gets one.
    CHECK(plan.triedInCar() && same.triedInCar() && small.triedInCar() && wide.triedInCar() && widest.triedInCar());
    CHECK(!exact.triedInCar() && !tall.triedInCar() && !full.triedInCar());
    aa::DisplayPlan refused;
    CHECK(!aa::planDisplay(1921, 720, refused) && !aa::planDisplay(1280, 1081, refused) &&
          !aa::planDisplay(0, 480, refused) && !aa::planDisplay(800, 0, refused) &&
          refused.reference());  // a refused panel leaves the plan as it was
    // The reference car: the very bytes sent before the panel was read, whether the plan is given or not.
    CHECK(aa::buildCarServiceDiscovery(kDhuSdpProtobuf, kDhuSdpProtobufLen, nullptr, same) == unversioned);
    // Wireless: the 1280x720 canvas at most; over the car's 2.4 GHz access point a phone asked for 1920x1080 closed
    // the session at the video setup (#180). A panel that canvas does not hold shows its top part stretched, both
    // axes equally; the phone is told what the reference car tells it.
    aa::DisplayPlan capped, capWidest, capSame, capSmall, capFull;
    CHECK(aa::planDisplay(1440, 540, capped, 2) && capped.resolution == 2 && capped.canvasWidth == 1280 &&
          capped.canvasHeight == 720 && capped.width == 1440 && capped.height == 540 && capped.shownWidth == 1280 &&
          capped.shownHeight == 480 && capped.bottomInset() == 240 && capped.rightInset() == 0 && capped.scaled() &&
          capped.phoneWidth() == 1280 && capped.phoneHeight() == 480);
    CHECK(capped.touchScale() > 0.888 && capped.touchScale() < 0.889);
    CHECK(aa::buildCarServiceDiscovery(kDhuSdpProtobuf, kDhuSdpProtobufLen, nullptr, capped) == unversioned);
    CHECK(aa::planDisplay(1920, 720, capWidest, 2) && capWidest.resolution == 2 && capWidest.shownWidth == 1280 &&
          capWidest.shownHeight == 480 && capWidest.bottomInset() == 240 && capWidest.rightInset() == 0 &&
          capWidest.scaled() && capWidest.triedInCar());
    CHECK(aa::planDisplay(1280, 480, capSame, 2) && capSame.reference() && !capSame.scaled() &&
          capSame.touchScale() == 1.0);
    CHECK(aa::planDisplay(800, 480, capSmall, 2) && capSmall.resolution == 1 && !capSmall.scaled());
    CHECK(aa::planDisplay(1920, 1080, capFull, 2) && capFull.resolution == 2 && capFull.shownWidth == 1280 &&
          capFull.shownHeight == 720 && capFull.bottomInset() == 0 && capFull.scaled());
    CHECK(!wide.scaled() && wide.shownWidth == 1440 && wide.shownHeight == 540);  // over USB: as before
    CHECK(!aa::planDisplay(1921, 720, refused, 2) && !aa::planDisplay(0, 480, refused, 2) && refused.reference());
    Shown s;
    CHECK(shown(unversioned, s) && s.resolution == 2 && s.marginW == 1280 && s.marginH == 480 && s.density == 140 &&
          s.top == 0 && s.bottom == 240 && s.left == 0 && s.right == 0 && s.touchW == 1280 && s.touchH == 720);
    // An 800x480 panel: the small canvas shown whole, no margin, no inset, a touchscreen of its size.
    CHECK(same.pixelAspectE4() == 10000 && small.pixelAspectE4() == 10875 && wide.pixelAspectE4() == 10000);
    const std::vector<uint8_t> forSmall =
        aa::buildCarServiceDiscovery(kDhuSdpProtobuf, kDhuSdpProtobufLen, nullptr, small);
    CHECK(shown(forSmall, s) && s.resolution == 1 && s.marginW == 0 && s.marginH == 0 && s.density == 140 &&
          s.realDensity == 140 && s.pixelAspect == 10875 && s.top == 0 && s.bottom == 0 && s.left == 0 &&
          s.right == 0 && s.touchW == 800 && s.touchH == 480);
    // The menu's "Larger text and icons" box (#434): both densities told to the phone at 160, nothing else changed.
    aa::DisplayPlan larger = small;
    larger.density = aa::DisplayPlan::kLargerDensity;
    const std::vector<uint8_t> forLarger =
        aa::buildCarServiceDiscovery(kDhuSdpProtobuf, kDhuSdpProtobufLen, nullptr, larger);
    CHECK(shown(forLarger, s) && s.density == 160 && s.realDensity == 160 && s.resolution == 1 && s.marginW == 0 &&
          s.marginH == 0 && s.bottom == 0 && s.touchW == 800 && s.touchH == 480);
    // A 1440x540 panel: the large canvas, its UI kept in the top-left 1440x540.
    const std::vector<uint8_t> forWide =
        aa::buildCarServiceDiscovery(kDhuSdpProtobuf, kDhuSdpProtobufLen, nullptr, wide);
    CHECK(shown(forWide, s) && s.resolution == 3 && s.marginW == 0 && s.marginH == 0 && s.bottom == 540 &&
          s.right == 480 && s.top == 0 && s.left == 0 && s.touchW == 1920 && s.touchH == 1080);
    // The brand file the iDrive app writes: "MINI" or "BMW", nothing else.
    aa::CarBrand brand = aa::CarBrand::kBmw;
    CHECK(aa::parseCarBrand("MINI\n", brand) && brand == aa::CarBrand::kMini && !strcmp(aa::brandName(brand), "MINI"));
    CHECK(aa::parseCarBrand("BMW", brand) && brand == aa::CarBrand::kBmw && !strcmp(aa::brandName(brand), "BMW"));
    CHECK(!aa::parseCarBrand("MINIS", brand) && !aa::parseCarBrand("mini", brand) && !aa::parseCarBrand("", brand) &&
          !aa::parseCarBrand(nullptr, brand) && brand == aa::CarBrand::kBmw);
    CHECK(aa::surroundSide(aa::CarBrand::kBmw, 1280) == 0 && aa::surroundSide(aa::CarBrand::kMini, 1280) == 40 &&
          aa::surroundSide(aa::CarBrand::kMini, 800) == 25);
    // A MINI: its round surround hides 40 columns on each side of the 1280x480 panel (25 of an 800x480 one). The
    // phone keeps its UI away from them; the canvas, the touchscreen and the bottom inset stay.
    aa::DisplayPlan mini = same, smallMini = small;
    mini.hiddenSide = aa::surroundSide(aa::CarBrand::kMini, mini.width);
    smallMini.hiddenSide = aa::surroundSide(aa::CarBrand::kMini, smallMini.width);
    const std::vector<uint8_t> forMini =
        aa::buildCarServiceDiscovery(kDhuSdpProtobuf, kDhuSdpProtobufLen, nullptr, mini, "MINI");
    CHECK(shown(forMini, s) && s.resolution == 2 && s.bottom == 240 && s.left == 40 && s.right == 40 &&
          s.touchW == 1280 && s.touchH == 720);
    CHECK(shown(aa::buildCarServiceDiscovery(kDhuSdpProtobuf, kDhuSdpProtobufLen, nullptr, smallMini), s) &&
          s.left == 25 && s.right == 25 && s.bottom == 0 && s.touchW == 800);
    // The phone's own display, in whose pixels touches are sent: the canvas less the margins.
    CHECK(same.phoneWidth() == 1280 && same.phoneHeight() == 480 && same.leftInset() == 0);
    CHECK(mini.phoneWidth() == 1200 && mini.phoneHeight() == 480 && mini.leftInset() == 40);
    CHECK(smallMini.phoneWidth() == 750 && smallMini.phoneHeight() == 480 && small.phoneWidth() == 800);
    CHECK(wide.phoneWidth() == 1440 && wide.phoneHeight() == 540);
    // The maker: "MINI" for the car and the head unit, at the top level and in the head unit info; "BMW" otherwise.
    const std::string miniText(forMini.begin(), forMini.end());
    CHECK(plain.find("MINI") == std::string::npos && miniText.find("BMW") == std::string::npos);
    size_t makes = 0;
    for (size_t at = miniText.find("MINI"); at != std::string::npos; at = miniText.find("MINI", at + 1)) {
        ++makes;
    }
    CHECK(makes == 4);  // car make and head unit make, twice each
    CHECK(aa::buildCarServiceDiscovery(kDhuSdpProtobuf, kDhuSdpProtobufLen, nullptr, same, "") == unversioned);
    // Nothing but the picture and the touchscreen differs: every other channel is the reference car's.
    std::vector<uint64_t> sensorsA, sensorsB;
    std::map<uint64_t, std::vector<uint8_t>> reference = channels(unversioned, sensorsA),
                                             other = channels(forSmall, sensorsB);
    CHECK(reference.size() == other.size() && sensorsA == sensorsB);
    for (std::map<uint64_t, std::vector<uint8_t>>::iterator it = reference.begin(); it != reference.end(); ++it) {
        CHECK(other.count(it->first) && (it->first == 6 || it->first == 7 || other[it->first] == it->second));
    }
    // The series coded in the car (car_series.hpp): the model told to the phone. The table: distinct ids and names,
    // every name valid in the series file and as a model.
    char series[6] = {0};
    for (size_t i = 0; i < aa::kSeriesVariantCount; ++i) {
        CHECK(aa::kSeriesVariants[i].id != aa::kVariantSeriesUnknown);
        CHECK(aa::parseCarSeries(aa::kSeriesVariants[i].series, series) &&
              !strcmp(series, aa::kSeriesVariants[i].series) && aa::validCarModel(series));
        for (size_t k = i + 1; k < aa::kSeriesVariantCount; ++k) {
            CHECK(aa::kSeriesVariants[i].id != aa::kSeriesVariants[k].id &&
                  strcmp(aa::kSeriesVariants[i].series, aa::kSeriesVariants[k].series) != 0);
        }
    }
    const char* g20 = nullptr;
    const char* f48 = nullptr;
    const char* f56 = nullptr;
    for (size_t i = 0; i < aa::kSeriesVariantCount; ++i) {
        g20 = aa::kSeriesVariants[i].id == 0xDC3 ? aa::kSeriesVariants[i].series : g20;
        f48 = aa::kSeriesVariants[i].id == 0x55A ? aa::kSeriesVariants[i].series : f48;
        f56 = aa::kSeriesVariants[i].id == 0x55E ? aa::kSeriesVariants[i].series : f56;
    }
    CHECK(aa::kSeriesVariantCount == 90 && g20 && !strcmp(g20, "G20") && f48 && !strcmp(f48, "F48") && f56 &&
          !strcmp(f56, "F56"));
    CHECK(aa::parseCarSeries("G20\n", series) && !strcmp(series, "G20") && aa::parseCarSeries("RR31\r\n", series));
    CHECK(!aa::parseCarSeries("g20", series) && !aa::parseCarSeries("G", series) &&
          !aa::parseCarSeries("G20 xDrive", series) && !aa::parseCarSeries("", series) &&
          !aa::parseCarSeries(nullptr, series) && !strcmp(series, "RR31"));
    const std::vector<uint8_t> codedG20 = aa::buildCarServiceDiscovery(kDhuSdpProtobuf, kDhuSdpProtobufLen, nullptr,
                                                                       same, nullptr, aa::DriverPosition::kLeft, "G20");
    const std::string g20Text(codedG20.begin(), codedG20.end());
    CHECK(g20Text.find("G20") != std::string::npos && g20Text.find("iDrive") == std::string::npos);
    const std::string unversionedText(unversioned.begin(), unversioned.end());
    size_t idrives = 0, g20s = 0;
    for (size_t at = unversionedText.find("iDrive"); at != std::string::npos;
         at = unversionedText.find("iDrive", at + 1)) {
        ++idrives;
    }
    for (size_t at = g20Text.find("G20"); at != std::string::npos; at = g20Text.find("G20", at + 1)) {
        ++g20s;
    }
    CHECK(idrives > 0 && g20s == idrives && codedG20.size() == unversioned.size() - 3 * idrives);
    CHECK(aa::buildCarServiceDiscovery(kDhuSdpProtobuf, kDhuSdpProtobufLen, nullptr, same, nullptr,
                                       aa::DriverPosition::kLeft, "G2;0") == unversioned);
    CHECK(aa::buildCarServiceDiscovery(kDhuSdpProtobuf, kDhuSdpProtobufLen, nullptr, same, nullptr,
                                       aa::DriverPosition::kLeft, nullptr) == unversioned);
    // Sound through Android Auto (the menu's box, once the car allows it): the media channel kept and the prompts left
    // as GUIDANCE, so that the phone sends both over the link; without it, channel 9 dropped and the prompts declared
    // as system sound (both over the car's Bluetooth), the very bytes of before.
    const std::vector<uint8_t> overAa = aa::buildCarServiceDiscovery(kDhuSdpProtobuf, kDhuSdpProtobufLen, nullptr, same,
                                                                     nullptr, aa::DriverPosition::kLeft, nullptr, true);
    std::vector<uint8_t> mediaService, guidanceService, sink;
    CHECK(service(overAa, 9, mediaService) && sub(mediaService, 3, sink) && value(sink, 2) == 3);
    CHECK(service(overAa, 8, guidanceService) && sub(guidanceService, 3, sink) && value(sink, 2) == 1);
    CHECK(!service(unversioned, 9, mediaService) && service(unversioned, 8, guidanceService) &&
          sub(guidanceService, 3, sink) && value(sink, 2) == 2);
    CHECK(aa::buildCarServiceDiscovery(kDhuSdpProtobuf, kDhuSdpProtobufLen, nullptr, same, nullptr,
                                       aa::DriverPosition::kLeft, nullptr, false) == unversioned);
    // The keys that play the music on after the switch from Bluetooth (AAK_MEDIA_PLAY, platform/music_resume.hpp) and
    // pause it while the car is muted (AAK_MEDIA_PAUSE, platform/mute_pause.hpp) are ones the template always declared:
    // nothing new told to the phone, with the box or without.
    for (int box = 0; box < 2; ++box) {
        std::vector<uint8_t> input, source, keys;
        CHECK(service(box ? overAa : unversioned, 7, input) && sub(input, 4, source) && sub(source, 1, keys));
        bool play = false, pause = false;
        for (size_t i = 0; i < keys.size();) {
            uint64_t key = 0;
            varint(keys, i, key);
            play = play || key == aa::AAK_MEDIA_PLAY;
            pause = pause || key == aa::AAK_MEDIA_PAUSE;
        }
        CHECK(play && aa::AAK_MEDIA_PLAY == 126);
        CHECK(pause && aa::AAK_MEDIA_PAUSE == 127);
    }
    // Its music is the template's own media service, byte for byte: one configuration, 48 kHz 16-bit stereo
    // (aa::kMediaRate). A phone offered 44.1 kHz first closed every session before setting its sound up. The prompts
    // keep the template's two, and every other channel is the one described without the box.
    std::vector<uint8_t> templateService, templateSink;
    CHECK(service(orig, 9, templateService) && sub(templateService, 3, templateSink));
    CHECK(service(overAa, 9, mediaService) && sub(mediaService, 3, sink));
    CHECK(mediaService == templateService);
    std::vector<std::vector<uint8_t>> offered;
    for (const F& f : fields(sink)) {
        if (f.num == 3 && f.wt == 2) {
            offered.push_back(f.raw);
        }
    }
    CHECK(offered.size() == 1 && value(fields(offered[0])[0].body, 1) == aa::kMediaRate && aa::kMediaRate == 48000 &&
          value(fields(offered[0])[0].body, 2) == 16 && value(fields(offered[0])[0].body, 3) == 2);
    CHECK(value(sink, 1) == 1 && value(sink, 2) == 3);
    std::vector<uint8_t> templateGuidance;
    CHECK(service(orig, 8, templateGuidance) && service(overAa, 8, guidanceService) &&
          guidanceService == templateGuidance);
    std::vector<uint64_t> withSensors, withoutSensors;
    std::map<uint64_t, std::vector<uint8_t>> with = channels(overAa, withSensors),
                                             without = channels(unversioned, withoutSensors);
    CHECK(with.size() == without.size() + 1 && withSensors == withoutSensors);
    for (std::map<uint64_t, std::vector<uint8_t>>::const_iterator it = without.begin(); it != without.end(); ++it) {
        CHECK(it->first == 8 || with[it->first] == it->second);
    }
    puts("PASS sound through Android Auto: channel 9 kept and the prompts as GUIDANCE only when the car takes them");
    puts("PASS sound through Android Auto: the music is the template's one 48 kHz configuration, byte for byte");
    // The fuel the car says it runs on (its engine type, platform/car_vehicle.hpp): told to the phone, one fuel and no
    // connector; not known, the very bytes of before.
    CHECK(static_cast<int>(aa::FuelType::kElectric) == 10);  // the template's FUEL_TYPE_ELECTRIC
    const aa::FuelType carDiesel = aa::FuelType::kDiesel, carElectric = aa::FuelType::kElectric;
    const std::vector<uint8_t> diesel =
        aa::buildCarServiceDiscovery(kDhuSdpProtobuf, kDhuSdpProtobufLen, nullptr, same, nullptr,
                                     aa::DriverPosition::kLeft, nullptr, false, &carDiesel);
    CHECK(service(diesel, 1, sensorService) && sub(sensorService, 2, source));
    CHECK(values(source, 3) == std::vector<uint64_t>({4}) && values(source, 4).empty());
    const std::vector<uint8_t> charged =
        aa::buildCarServiceDiscovery(kDhuSdpProtobuf, kDhuSdpProtobufLen, nullptr, same, nullptr,
                                     aa::DriverPosition::kLeft, nullptr, false, &carElectric);
    CHECK(service(charged, 1, sensorService) && sub(sensorService, 2, source));
    CHECK(values(source, 3) == std::vector<uint64_t>({10}) && values(source, 4).empty());
    CHECK(aa::buildCarServiceDiscovery(kDhuSdpProtobuf, kDhuSdpProtobufLen, nullptr, same, nullptr,
                                       aa::DriverPosition::kLeft, nullptr, false, nullptr) == unversioned);
    puts("PASS fuel: the car's engine type told to the phone, electric as 10");
    // This installation's vehicle id (platform/vehicle_id.hpp), in place of the shared one at the top level (field 5)
    // and in the head unit info (17, its field 4); nothing else moves. None given: the shared one, the bytes of before.
    const std::string sharedId = "3b9e7d52-1c4f-4a8e-b6d0-5f2a9c81e4b3";
    const std::string ownId = "00010203-0405-4607-8809-0a0b0c0d0e0f";
    const std::vector<uint8_t> ownBytes(ownId.begin(), ownId.end());
    const std::vector<uint8_t> owned =
        aa::buildCarServiceDiscovery(kDhuSdpProtobuf, kDhuSdpProtobufLen, nullptr, same, nullptr,
                                     aa::DriverPosition::kLeft, nullptr, false, nullptr, 0, ownId.c_str());
    std::vector<uint8_t> headUnit, told;
    CHECK(sub(owned, 5, told) && told == ownBytes);
    CHECK(sub(owned, 17, headUnit) && sub(headUnit, 4, told) && told == ownBytes);
    std::string ownedText(owned.begin(), owned.end());
    CHECK(ownedText.find(sharedId) == std::string::npos && plain.find(ownId) == std::string::npos);
    size_t swapped = 0;
    for (size_t at = ownedText.find(ownId); at != std::string::npos; at = ownedText.find(ownId, at + 1)) {
        ownedText.replace(at, ownId.size(), sharedId);
        ++swapped;
    }
    CHECK(swapped == 2 && ownedText == plain);
    CHECK(aa::buildCarServiceDiscovery(kDhuSdpProtobuf, kDhuSdpProtobufLen, nullptr, same, nullptr,
                                       aa::DriverPosition::kLeft, nullptr, false, nullptr, 0, nullptr) == unversioned);
    CHECK(aa::buildCarServiceDiscovery(kDhuSdpProtobuf, kDhuSdpProtobufLen, nullptr, same, nullptr,
                                       aa::DriverPosition::kLeft, nullptr, false, nullptr, 0, "") == unversioned);
    puts("PASS vehicle id: this installation's own, at the top level and for the head unit; the shared one without");
    // BMW's factory navigation as CarPlay reads the car's coding (nav_coding.hpp): "coding/NAVIGATION", byte 9's low
    // nibble; 1, 2, 4, 6, 7 and 9 are a car with it.
    uint8_t block[100];
    memset(block, 0xA5, sizeof(block));
    block[9] = 0x34;
    CHECK(aa::navigationVariant(block, 100) == 4 && aa::navigationVariant(block, 10) == 4);
    CHECK(aa::navigationVariant(block, 9) == -1 && aa::navigationVariant(block, -2) == -1 &&
          aa::navigationVariant(nullptr, 100) == -1);
    for (int variant = 0; variant <= 15; ++variant) {
        const bool coded = variant == 1 || variant == 2 || variant == 4 || variant == 6 || variant == 7 || variant == 9;
        CHECK(aa::factoryNavigation(variant) == coded);
    }
    CHECK(!aa::factoryNavigation(-1) && !aa::factoryNavigation(16) && !aa::factoryNavigation(33));
    int navigation = -1;
    CHECK(aa::parseNavigationVariant("4\n", navigation) && navigation == 4);
    CHECK(aa::parseNavigationVariant("15\r\n", navigation) && navigation == 15);
    CHECK(aa::parseNavigationVariant("0", navigation) && navigation == 0);
    CHECK(!aa::parseNavigationVariant("16", navigation) && !aa::parseNavigationVariant("04", navigation) &&
          !aa::parseNavigationVariant("", navigation) && !aa::parseNavigationVariant("a", navigation) &&
          !aa::parseNavigationVariant("4 ", navigation) && !aa::parseNavigationVariant("123", navigation) &&
          !aa::parseNavigationVariant("1a", navigation) && !aa::parseNavigationVariant(nullptr, navigation) &&
          navigation == 0);
    // The file the iDrive app writes, read back as the service and aa-supervisor --compat read it.
    char navFile[96];
    snprintf(navFile, sizeof(navFile), "/tmp/entry-sdr-navigation-%d", int(getpid()));
    evo::navigationFilePath() = navFile;
    unlink(navFile);
    CHECK(evo::codedNavigationVariant() == -1 && evo::navigationText(-1) == "factory navigation not read");
    f = fopen(navFile, "w");
    CHECK(f);
    fputs("0\n", f);
    fclose(f);
    CHECK(evo::codedNavigationVariant() == 0);
    CHECK(evo::navigationText(0) ==
          "no BMW factory navigation (coding variant 0): if the position drifts, tick Use the phone's GPS");
    f = fopen(navFile, "w");
    CHECK(f);
    fputs("4\n", f);
    fclose(f);
    CHECK(evo::codedNavigationVariant() == 4 && evo::navigationText(4) == "BMW factory navigation (coding variant 4)");
    f = fopen(navFile, "w");
    CHECK(f);
    fputs("x\n", f);
    fclose(f);
    CHECK(evo::codedNavigationVariant() == -1);
    unlink(navFile);
    puts("PASS navigation coding: CarPlay's variant byte and mask, the app's file read back");
    puts(
        "PASS capteurs AA : modele DHU reduit a NIGHT_MODE + DRIVING_STATUS (le telephone garde son GPS), canal 9 "
        "toujours retire par le coeur, autres canaux identiques, fichier voiture (modele, annee, cote, carburant), "
        "un seul carburant sans prise de recharge, version annoncee");
    return 0;
}
