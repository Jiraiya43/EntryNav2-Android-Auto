// Copyright (c) 2026 Jiraiya43
// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Tests platform/kombi_most.cpp and kombi_most_layout.cpp: the F-series cluster's guidance fields over MOST, with a
// fake vmostd connection, and the fields deduced from another client's calls (which in a car never reach the service).
#include <fcntl.h>
#include <unistd.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

#include "idrive_language.hpp"
#include "kombi_display.hpp"
#include "kombi_most.hpp"
#include "kombi_most_fake.hpp"
#include "kombi_test_util.hpp"

namespace {

using namespace evo;
using namespace evo::kombi;
using kombitest::answer;
using kombitest::Bytes;
using kombitest::Car;
using kombitest::FakePort;
using kombitest::Later;
using kombitest::Message;
using kombitest::run;
using kombitest::sizeAnswerOf;
using kombitest::Step;

// Twice the signed area: positive for the winding the stock arrows use (clockwise on the screen).
long winding(const std::vector<HudPoint>& p) {
    long area = 0;
    for (size_t k = 0; k < p.size(); ++k) {
        area +=
            static_cast<long>(p[k].x) * p[(k + 1) % p.size()].y - static_cast<long>(p[(k + 1) % p.size()].x) * p[k].y;
    }
    return area;
}

void extent(const std::vector<HudPoint>& p, int& minX, int& maxX, int& minY, int& maxY) {
    minX = minY = 1 << 20;
    maxX = maxY = -1;
    for (size_t k = 0; k < p.size(); ++k) {
        minX = p[k].x < minX ? p[k].x : minX;
        maxX = p[k].x > maxX ? p[k].x : maxX;
        minY = p[k].y < minY ? p[k].y : minY;
        maxY = p[k].y > maxY ? p[k].y : maxY;
    }
}

Maneuver maneuverOf(int type, const std::string& road, int64_t metres, const std::string& text, int unit) {
    const NavInbox in = kombitest::inbox(kombitest::state(Step(type, road)), kombitest::position(metres, text, unit));
    Maneuver m;
    CHECK(in.nextManeuver(m));
    return m;
}

// ---- the protocol's pieces ----

void registryAndSizes() {
    const uint8_t reg[] = {0x01, 0x00, 0x02, 0x00, 0x01, 0x01, 0x82, 0x00, 0x01, 0x01, 0x52, 0x00, 0xFF};
    uint16_t a = 0;
    CHECK(registryAddress(reg, sizeof(reg), 0x82, 0x00, &a) && a == 0x0101);
    CHECK(registryAddress(reg, sizeof(reg), 0x02, 0x00, &a) && a == 0x0100);
    CHECK(!registryAddress(reg, sizeof(reg), 0x82, 0x02, &a));
    CHECK(!registryAddress(reg, 3, 0x02, 0x00, &a));  // no whole record

    const uint8_t size[] = {0x00, 0x05, 0x01, 0x00, 0xB0, 0x00, 0x7E};
    uint16_t field = 0;
    FieldSize s;
    CHECK(fieldSize(size, sizeof(size), &field, &s) && field == 5 && s.w == 176 && s.h == 126);
    CHECK(!fieldSize(size, 5, &field, &s));

    FieldSize sizes[kHudFields] = {{396, 68}, {272, 33}, {80, 28}, {44, 28}, {176, 126}, {176, 126}};
    std::string why;
    CHECK(layoutFits(sizes, &why));
    sizes[5].w = 0;
    sizes[4].w = 0;
    CHECK(!layoutFits(sizes, &why) && why.find("never set up") != std::string::npos);
    sizes[4].w = 176;
    sizes[5].w = 150;
    CHECK(!layoutFits(sizes, &why) && why.find("differ") != std::string::npos);
}

void calls() {
    const HudCall show = hudShow(1, true);
    CHECK(show.fkt == 0x204 && show.data == Bytes({0x00, 0x01, 0x01}));
    CHECK(hudSwap(6, 5).data == Bytes({0x00, 0x06, 0x00, 0x05}) && hudSwap(6, 5).fkt == 0x20E);
    CHECK(hudEmpty(5).fkt == 0x220 && hudEmpty(5).data == Bytes({0x00, 0x05}));
    CHECK(hudSize(3).fkt == 0xC04 && hudSize(3).data == Bytes({0x00, 0x03, 0x01}));
    CHECK(hudSize(3, true).fkt == 0xC04 && hudSize(3, true).data == Bytes({0x00, 0x03}));
    // UTF-16BE after the field and a zero byte, then a zero character.
    CHECK(hudText(2, "Rue A").data ==
          Bytes({0x00, 0x02, 0x00, 0x00, 'R', 0x00, 'u', 0x00, 'e', 0x00, ' ', 0x00, 'A', 0x00, 0x00}));
    CHECK(hudText(2, "\xC3\xA9\xE2\x82\xAC").data == Bytes({0x00, 0x02, 0x00, 0x00, 0xE9, 0x20, 0xAC, 0x00, 0x00}));
    CHECK(hudText(2, "\xF0\x9F\x9A\x97").data == Bytes({0x00, 0x02, 0x00, 0x00, '?', 0x00, 0x00}));  // past U+FFFF
    CHECK(hudText(2, "a\xFF").data == Bytes({0x00, 0x02, 0x00, 0x00, 'a', 0x00, '?', 0x00, 0x00}));
    CHECK(hudText(4, "").data == Bytes({0x00, 0x04, 0x00, 0x00, 0x00}));
}

void pictures() {
    const int directions[] = {kStraightOn,
                              kHalfLeft,
                              kHalfRight,
                              kTightLeft,
                              kTightRight,
                              kLeft,
                              kRight,
                              kUTurnLeft,
                              kUTurnRight,
                              kDestination,
                              kRoundaboutClockwise,
                              kRoundaboutCounterClockwise,
                              kHighwayInLeft,
                              kHighwayOutRight,
                              kLaneChangeLeft,
                              kForkRight};
    const FieldSize fields[] = {{176, 126}, {120, 90}};
    for (size_t f = 0; f < sizeof(fields) / sizeof(fields[0]); ++f) {
        const uint16_t w = fields[f].w, h = fields[f].h;
        for (size_t i = 0; i < sizeof(directions) / sizeof(directions[0]); ++i) {
            const std::vector<HudShape> shapes = hudPicture(directions[i], w, h);
            CHECK(!shapes.empty() && shapes.size() <= 16);
            for (size_t s = 0; s < shapes.size(); ++s) {
                CHECK(convex(shapes[s].points));  // as the stock arrows: convex pieces only
                CHECK(winding(shapes[s].points) > 0);
                CHECK(shapes[s].points.size() >= 3 && shapes[s].points.size() <= 8);
                for (size_t k = 0; k < shapes[s].points.size(); ++k) {
                    const HudPoint& p = shapes[s].points[k];
                    // Inside the field and clear of the shade on its right.
                    CHECK(p.x >= w * 0.24 - 1 && p.x <= w * 0.92 + 1 && p.y >= 0 && p.y < h);
                }
            }
        }
    }
    CHECK(hudPicture(0, 176, 126).empty() && hudPicture(11, 176, 126).empty());
    // Left is the mirror of right about the middle of the clear part.
    const std::vector<HudShape> right = hudPicture(kRight, 176, 126), left = hudPicture(kLeft, 176, 126);
    CHECK(right.size() == left.size());
    const double middle = (176 * 0.24 + 176 * 0.92) / 2;
    for (size_t s = 0; s < right.size(); ++s) {
        int r0, r1, ry0, ry1, l0, l1, ly0, ly1;
        extent(right[s].points, r0, r1, ry0, ry1);
        extent(left[s].points, l0, l1, ly0, ly1);
        CHECK(r0 + l1 >= 2 * middle - 2 && r0 + l1 <= 2 * middle + 2 && r1 + l0 >= 2 * middle - 2 &&
              r1 + l0 <= 2 * middle + 2 && ry0 == ly0 && ry1 == ly1);
    }
    // The roundabout, all white (an F20's cluster hardly shows the palette's grey). Its exit where the phone says it
    // is: the arrow's point there, the ring thick up to it and a line after it.
    const std::vector<HudShape> ring = hudPicture(kRoundaboutCounterClockwise, 176, 126);
    const double line = winding(hudPicture(kRoundaboutCounterClockwise, 176, 126, 180)[7].points);
    for (int at = 45; at <= 360; at += 45) {
        for (int mirrored = 0; mirrored < 2; ++mirrored) {
            const std::vector<HudShape> shapes =
                hudPicture(mirrored ? kRoundaboutClockwise : kRoundaboutCounterClockwise, 176, 126, at);
            int driven = 0, x0 = 999, x1 = -1, y0 = 999, y1 = -1;
            for (size_t s = 0; s < shapes.size(); ++s) {
                CHECK(convex(shapes[s].points) && winding(shapes[s].points) > 0 && shapes[s].points.size() <= 8);
                for (size_t k = 0; k < shapes[s].points.size(); ++k) {
                    const HudPoint& p = shapes[s].points[k];
                    CHECK(p.x >= 176 * 0.24 - 1 && p.x <= 176 * 0.92 + 1 && p.y >= 0 && p.y < 126);
                }
                CHECK(shapes[s].colour == kHudWhite);
            }
            CHECK(shapes.size() == 10);
            for (int s = 0; s < 8; ++s) {  // the ring's pieces, from the entry
                const double size = winding(shapes[s].points);
                driven += size > 1.7 * line;
                CHECK((s < at / 45) == (size > 1.7 * line));
            }
            CHECK(driven == at / 45);
            extent(shapes.back().points, x0, x1, y0, y1);  // the way out
            const int side = mirrored ? -1 : 1;            // driven the other way round, seen in a mirror
            const double across = side * ((x0 + x1) / 2.0 - middle);
            CHECK(at < 180 ? across > 15 : at > 180 ? across < -8 : (across > -2 && across < 2));
            CHECK(at == 180 ? y0 < 12 : at == 360 ? y1 > 105 : true);
        }
    }
    // On the ring, its exit not known: an arrow off it on the outer side, and no way in below.
    for (int mirrored = 0; mirrored < 2; ++mirrored) {
        for (size_t f = 0; f < sizeof(fields) / sizeof(fields[0]); ++f) {
            const uint16_t w = fields[f].w, h = fields[f].h;
            const std::vector<HudShape> leaving =
                hudPicture(mirrored ? kRoundaboutClockwise : kRoundaboutCounterClockwise, w, h, kLeaveRing);
            const double centre = (w * 0.24 + w * 0.92) / 2;
            int lowest = 0;
            CHECK(leaving.size() == 10);
            for (size_t s = 0; s < leaving.size(); ++s) {
                CHECK(convex(leaving[s].points) && winding(leaving[s].points) > 0);
                int x0, x1, y0, y1;
                extent(leaving[s].points, x0, x1, y0, y1);
                CHECK(x0 >= w * 0.24 - 1 && x1 <= w * 0.92 + 1 && y0 >= 0 && y1 < h);
                lowest = std::max(lowest, y1);
                if (s + 1 == leaving.size()) {  // the head
                    CHECK(mirrored ? x1 < centre : x0 > centre);
                }
            }
            CHECK(lowest < h * 0.8);
        }
    }
    // The phone doesn't say where it is on the way in: the way round only (three arrows round the ring), no arrow out.
    CHECK(ring.size() == 10 && hudPicture(kRoundaboutClockwise, 176, 126).size() == 10);
    for (size_t s = 0; s + 1 < ring.size(); ++s) {
        int x0, x1, y0, y1;
        extent(ring[s].points, x0, x1, y0, y1);
        CHECK(x0 > middle - 34 && x1 < middle + 34 && y0 > 24);
    }
    std::vector<HudPoint> concave;
    const HudPoint pts[] = {{0, 0}, {10, 0}, {5, 2}, {10, 10}, {0, 10}};
    concave.assign(pts, pts + 5);
    CHECK(!convex(concave));

    HudCalls out;
    pictureCalls(ring, 5, out);
    CHECK(out[0] == hudEmpty(5) && out[1].fkt == 0x219 && out[1].data == Bytes({0x00, 0x05, 0x00}));
    CHECK(out[2].fkt == 0x21B && out[2].data == Bytes({0x00, 0x05, kHudWhite}));
    CHECK(out[3].fkt == 0x21D && out[3].data[2] == 0 && out[3].data[3] == 0 && out[3].data[4] == 3);
    CHECK(out[3].data[5] == ring[0].points.size() && out[3].data.size() == 6 + 4 * ring[0].points.size());
    size_t colours = 0, polygons = 0;
    for (size_t i = 0; i < out.size(); ++i) {
        colours += out[i].fkt == 0x21B;
        polygons += out[i].fkt == 0x21D;
    }
    CHECK(colours == 1 && polygons == ring.size());
    CHECK(out.back().data[2] == 0 && out.back().data[3] == ring.size() - 1);  // indices follow the shapes
}

void views() {
    const HudLayout l;
    const FieldSize picture = {176, 126};
    HudView v;
    v.direction = kRight;
    v.distance = "300";
    v.unit = "m";
    v.street = "Rue A";
    uint16_t visible = l.pictureB;
    HudCalls out;
    viewCalls(v, nullptr, l, picture, visible, out);
    // Picture into the hidden buffer A, swap, empty B, the text fields shown and filled, then the frame.
    CHECK(visible == l.pictureA && out[0] == hudEmpty(l.pictureA));
    size_t i = 0;
    while (out[i].fkt != 0x20E) {
        CHECK(out[i].data[0] == 0 && out[i].data[1] == l.pictureA);
        ++i;
    }
    CHECK(out[i] == hudSwap(l.pictureB, l.pictureA) && out[i + 1] == hudEmpty(l.pictureB));
    CHECK(out[i + 2] == hudShow(l.street, true) && out[i + 3] == hudShow(l.distance, true) &&
          out[i + 4] == hudShow(l.unit, true));
    CHECK(out[i + 5] == hudText(l.street, "Rue A") && out[i + 6] == hudText(l.distance, "300") &&
          out[i + 7] == hudText(l.unit, "m") && out[i + 8] == hudShow(l.frame, true) && out.size() == i + 9);

    // Same maneuver, nearer: the distance only.
    HudView nearer = v;
    nearer.distance = "250";
    out.clear();
    viewCalls(nearer, &v, l, picture, visible, out);
    CHECK(out.size() == 1 && out[0] == hudText(l.distance, "250") && visible == l.pictureA);
    // Next maneuver: into B this time, the street and the distance.
    HudView next = nearer;
    next.direction = kLeft;
    next.street = "Rue B";
    out.clear();
    viewCalls(next, &nearer, l, picture, visible, out);
    CHECK(visible == l.pictureB && out[0] == hudEmpty(l.pictureB));
    bool swapped = false;
    for (size_t k = 0; k < out.size(); ++k) {
        swapped |= out[k] == hudSwap(l.pictureA, l.pictureB);
    }
    CHECK(swapped && out.back() == hudText(l.street, "Rue B"));
    // Two roundabouts in a row with other exits: the picture is drawn again, and only then.
    HudView ring = next, ringNext;
    ring.direction = kRoundaboutCounterClockwise;
    ring.exitDegrees = 90;
    ringNext = ring;
    CHECK(ringNext == ring);
    ringNext.exitDegrees = 270;
    CHECK(ringNext != ring);
    HudCalls wanted;
    pictureCalls(hudPicture(kRoundaboutCounterClockwise, picture.w, picture.h, 270), l.pictureA, wanted);
    out.clear();
    viewCalls(ringNext, &ring, l, picture, visible, out);
    CHECK(visible == l.pictureA && out.size() == wanted.size() + 2 &&
          std::equal(wanted.begin(), wanted.end(), out.begin()));

    out.clear();
    clearCalls(l, out);
    CHECK(out.size() == 6 && out[0] == hudShow(l.frame, false) && out[1] == hudEmpty(l.pictureA) &&
          out[2] == hudEmpty(l.pictureB) && out[3] == hudText(l.street, "") && out[5] == hudText(l.unit, ""));
}

// ---- what is shown ----

void presenter() {
    GuideSettings s;  // approach 1 mi, hysteresis 1.15, grace 8 s, first distance 3 s, distance every 0.5 s
    HudPresenter p(s);
    HudView v;
    const Maneuver far = maneuverOf(8, "Rue A", 3000, "3.0", kUnitKilometresTenths);
    CHECK(!p.step(&far, 0, v));  // beyond the approach
    const Maneuver near = maneuverOf(8, "Rue A", 800, "800", kUnitMetres);
    CHECK(p.step(&near, 1, v) && v.direction == kRight && v.distance == "800" && v.unit == "m" && v.street == "Rue A");
    // Hysteresis: the same turn stays up to 1.15 mi, then goes.
    const Maneuver back = maneuverOf(8, "Rue A", 1750, "1.8", kUnitKilometresTenths);
    CHECK(p.step(&back, 2, v) && v.distance == "1.8" && v.unit == "km");
    const Maneuver gone = maneuverOf(8, "Rue A", 1900, "1.9", kUnitKilometresTenths);
    CHECK(!p.step(&gone, 3, v));
    // The distance changes at most every 0.5 s on the same maneuver.
    CHECK(p.step(&near, 10, v) && v.distance == "800");
    const Maneuver closer = maneuverOf(8, "Rue A", 700, "700", kUnitMetres);
    CHECK(p.step(&closer, 10.2, v) && v.distance == "800");
    CHECK(p.step(&closer, 10.6, v) && v.distance == "700");
    // Guidance gone: the view stays 8 s.
    CHECK(p.step(nullptr, 11, v) && v.distance == "700");
    CHECK(p.step(nullptr, 18.9, v));
    CHECK(!p.step(nullptr, 19.1, v));
    // A first maneuver without a distance waits 3 s, then shows "-".
    p.reset();
    Maneuver none = near;
    none.distanceText.clear();
    none.hasMetres = false;
    CHECK(!p.step(&none, 30, v) && !p.step(&none, 32.9, v));
    CHECK(p.step(&none, 33.1, v) && v.distance == "-" && v.unit.empty());
    // A bare "0" before a maneuver's distance is not shown for 3 s: nothing yet, or what shows stays (#431, #474).
    p.reset();
    Maneuver zero = near;
    zero.distanceText = "0";
    zero.hasMetres = false;
    CHECK(!p.step(&zero, 34, v) && !p.step(&far, 35, v) && !p.step(&zero, 36, v));
    CHECK(p.step(&near, 37, v) && v.distance == "800");
    zero.road = "Rue B";
    CHECK(p.step(&zero, 37.5, v) && v.street == "Rue A" && v.distance == "800");
    CHECK(p.step(&zero, 40.4, v) && v.street == "Rue A");
    CHECK(p.step(&zero, 40.6, v) && v.street == "Rue B" && v.distance == "0");
    // Near the turn, a 0 is one.
    const Maneuver close = maneuverOf(8, "Rue B", 20, "20", kUnitMetres);
    CHECK(p.step(&close, 41.2, v) && p.step(&zero, 42, v) && v.distance == "0");
    // Miles stay miles; a roundabout's exit goes before the street.
    p.reset();
    const Maneuver miles = maneuverOf(34, "Main St", 700, "0.4", kUnitMilesTenths);
    Maneuver exitTwo = miles;
    exitTwo.cue = "Take the 2nd exit";
    CHECK(p.step(&exitTwo, 40, v) && v.unit == "mi" && v.distance == "0.4" && v.street == "Exit 2 - Main St" &&
          v.direction == kRoundaboutCounterClockwise && v.exitDegrees == 0);
    // Where that exit is, once the phone gives its angle.
    Maneuver onTheLeft = exitTwo;
    onTheLeft.hasExitAngle = true;
    onTheLeft.exitAngle = 268;
    CHECK(p.step(&onTheLeft, 40.5, v) && v.exitDegrees == 270 && v.street == "Exit 2 - Main St");
    // On the ring the phone only says to leave it: the exit stays where it was on the way in (#508).
    Maneuver leave = maneuverOf(46, "Side St", 70, "70", kUnitMetres);
    CHECK(p.step(&leave, 40.6, v) && v.exitDegrees == 270 && v.direction == kRoundaboutCounterClockwise);
    CHECK(p.step(&leave, 45, v) && v.exitDegrees == 270);
    // Not for another road's exit, nor after a new route, nor the other way round, nor with nothing said on the way in:
    // off the ring then, wherever that is.
    Maneuver other = leave;
    other.road = "Back St";
    CHECK(p.step(&other, 46, v) && v.exitDegrees == kLeaveRing);
    CHECK(p.step(&leave, 47, v) && v.exitDegrees == kLeaveRing);
    CHECK(p.step(&onTheLeft, 48, v) && p.step(nullptr, 49, v) && v.exitDegrees == 270);
    CHECK(p.step(&leave, 50, v) && v.exitDegrees == kLeaveRing);
    Maneuver clockwise = leave;
    clockwise.type = 44;
    CHECK(p.step(&onTheLeft, 51, v) && p.step(&clockwise, 52, v) && v.exitDegrees == kLeaveRing &&
          v.direction == kRoundaboutClockwise);
    CHECK(p.step(&exitTwo, 53, v) && v.exitDegrees == 0 && p.step(&leave, 54, v) && v.exitDegrees == kLeaveRing);
    CHECK(p.step(&onTheLeft, 55, v) && p.step(&close, 56, v) && v.exitDegrees == 0 && p.step(&leave, 57, v) &&
          v.exitDegrees == kLeaveRing);
    // Kept although the way in was still too far to show, forgotten at the session's end.
    Maneuver farRing = onTheLeft;
    farRing.metres = 5000;
    farRing.distanceText = "3.1";
    CHECK(!p.step(&farRing, 58, v) && p.step(&leave, 59, v) && v.exitDegrees == 270);
    CHECK(p.step(&onTheLeft, 60, v));
    p.reset();
    CHECK(p.step(&leave, 61, v) && v.exitDegrees == kLeaveRing);
    p.reset();
    // In iDrive's language once the iDrive app told it (English before), changed at the next step while it shows.
    setIdriveLanguage(aa::kLanguagePolish);
    CHECK(p.step(&exitTwo, 41, v) && v.street == "Zjazd 2 - Main St" && v.distance == "0.4");
    setIdriveLanguage(aa::kLanguagePortuguese);
    CHECK(p.step(&exitTwo, 41.1, v) && v.street == exitLabel(2, aa::kLanguagePortuguese) + " - Main St");
    setIdriveLanguage(aa::kLanguageUnknown);
    // A long street is cut to 30 characters.
    p.reset();
    const Maneuver longName = maneuverOf(7, std::string(40, 'x'), 300, "300", kUnitMetres);
    CHECK(p.step(&longName, 50, v) && v.street.size() == 30);
}

void neighbours() {
    const std::string table =
        "IP address       HW type     Flags       HW address            Mask     Device\n"
        "160.48.199.96    0x1         0x2         02:00:00:00:00:96     *        eth0\n"
        "160.48.199.97    0x1         0x0         00:00:00:00:00:00     *        eth0\n"
        "172.16.222.50    0x1         0x2         aa:bb:cc:dd:ee:ff     *        wlan0\n";
    CHECK(arpHasNeighbour(table, "160.48.199.96"));
    CHECK(!arpHasNeighbour(table, "160.48.199.97"));  // incomplete
    CHECK(!arpHasNeighbour(table, "160.48.199.9"));
    CHECK(!arpHasNeighbour(table.substr(0, table.find('\n') + 1), "160.48.199.96"));
}

// ---- the calls, with a fake connection ----

size_t countFkt(const FakePort& port, uint16_t fkt, size_t from = 0) {
    size_t n = 0;
    for (size_t i = from; i < port.sent.size(); ++i) {
        n += port.sent[i].out.fblock == kHudFblock && port.sent[i].out.fkt == fkt;
    }
    return n;
}

// The same call, parameters included.
size_t countCall(const FakePort& port, const HudCall& call, size_t from = 0) {
    size_t n = 0;
    for (size_t i = from; i < port.sent.size(); ++i) {
        n += port.sent[i].out.fkt == call.fkt && port.sent[i].data == call.data ? 1 : 0;
    }
    return n;
}

struct Place {
    char dir[64];
    std::string marker, off, create, layout, navigation;
    Place() {
        snprintf(dir, sizeof(dir), "/tmp/kombi-most-XXXXXX");
        CHECK(mkdtemp(dir));
        marker = std::string(dir) + "/kombi-most.shown";
        off = std::string(dir) + "/kombi-off";
        create = std::string(dir) + "/kombi-most-create";  // none: the menu's box unticked, as by default
        layout = std::string(dir) + "/kombi-most-layout";
        navigation = std::string(dir) + "/navigation";  // none: the coding not known, as before
    }
    ~Place() {
        unlink(marker.c_str());
        unlink(off.c_str());
        unlink(create.c_str());
        unlink(layout.c_str());
        unlink((layout + ".new").c_str());
        unlink(navigation.c_str());
        unlink((std::string(dir) + "/log").c_str());
        rmdir(dir);
    }
    MostHudConfig config(double ethernetFirstS = 0) const {
        MostHudConfig c;
        c.markerFile = marker;
        c.offFile = off;
        c.createFile = create;
        c.layoutFile = layout;
        c.navigationFile = navigation;
        c.clusterAddress = "160.48.199.96";  // never a neighbour of the PC
        c.ethernetFirstS = ethernetFirstS;
        c.trial = false;
        c.guide.graceS = 0;
        c.guide.firstDistanceS = 0;
        c.guide.distanceEveryS = 0;
        return c;
    }
    bool marked() const { return access(marker.c_str(), F_OK) == 0; }
    void touch(const std::string& path) const {
        FILE* f = fopen(path.c_str(), "w");
        CHECK(f);
        fclose(f);
    }
    void write(const std::string& path, const char* text) const {
        FILE* f = fopen(path.c_str(), "w");
        CHECK(f && fputs(text, f) >= 0);
        fclose(f);
    }
};

// The navigation messages of one moment, as the session hands them over.
void tell(MostHud& hud, int type, const std::string& road, int64_t metres, const char* text, int unit) {
    const Bytes status = kombitest::status(1), state = kombitest::state(Step(type, road)),
                position = kombitest::position(metres, text, unit);
    MostHud::onNavStatus(kNavStatus, &status[0], status.size(), &hud);
    MostHud::onNavStatus(kNavState, &state[0], state.size(), &hud);
    MostHud::onNavStatus(kNavPosition, &position[0], position.size(), &hud);
}

void guidanceOff(MostHud& hud) {
    const Bytes status = kombitest::status(2);
    MostHud::onNavStatus(kNavStatus, &status[0], status.size(), &hud);
}

void drawsAndClears() {
    Place place;
    MostHud hud(place.config());
    FakePort port;
    Car car;
    uint32_t now = 1000;
    run(hud, port, car, now, 600);
    CHECK(port.sent.empty() && port.shadows.empty());  // nothing on the bus before a maneuver
    tell(hud, 8, "Rue A", 300, "300", kUnitMetres);
    run(hud, port, car, now, 2000);
    CHECK(hud.phase() == MostHud::kReady && hud.showing() && place.marked());
    // The registry request, then six sizes, then the frame; every call to the cluster's address, StartResultAck.
    CHECK(port.sent[0].out.addr == kRegistryAddress && port.sent[0].out.fkt == kRegistryFkt &&
          port.sent[0].out.op == kMostOpGet);
    CHECK(countFkt(port, kHudSize) == 6 && countFkt(port, kHudSwap) == 1 && countFkt(port, kHudText) == 3);
    for (size_t i = 1; i < port.sent.size(); ++i) {
        CHECK(port.sent[i].out.addr == 0x0101 && port.sent[i].out.op == kMostOpStartResultAck &&
              port.sent[i].out.fblock == kHudFblock && port.sent[i].out.inst == 0);
    }
    CHECK(port.shadows.size() == 3);
    for (size_t i = 2; i < port.sent.size(); ++i) {
        CHECK(port.at[i] - port.at[i - 1] >= 20);  // 20 ms apart at least
    }
    // Nearer: one text.
    size_t before = port.sent.size();
    tell(hud, 8, "Rue A", 250, "250", kUnitMetres);
    run(hud, port, car, now, 500);
    CHECK(port.sent.size() == before + 1 && port.sent.back().data == hudText(3, "250").data);
    // Guidance ends: cleared, marker gone.
    guidanceOff(hud);
    run(hud, port, car, now, 600);
    CHECK(!hud.showing() && !place.marked() && countFkt(port, kHudShow, before) == 1);
    // The menu's setting: off clears, nothing more is drawn.
    tell(hud, 8, "Rue A", 250, "250", kUnitMetres);
    run(hud, port, car, now, 600);
    CHECK(hud.showing());
    place.touch(place.off);
    run(hud, port, car, now, 1500);
    CHECK(!hud.showing() && !place.marked());
    unlink(place.off.c_str());
    run(hud, port, car, now, 1500);
    CHECK(hud.showing());
    // A session that ends clears too.
    hud.onSessionEnded();
    run(hud, port, car, now, 600);
    CHECK(!hud.showing());
    // Stopping the service with nothing up sends nothing.
    before = port.sent.size();
    hud.finish(port);
    CHECK(port.sent.size() == before && port.shadows.size() == 6);
}

void pacing() {
    {
        Place place;
        MostHud hud(place.config());
        FakePort port;
        Car car;
        car.silent = true;  // the registry never answers: asked again 30 s later, three times, then given up
        uint32_t now = 0;
        tell(hud, 8, "Rue A", 300, "300", kUnitMetres);
        run(hud, port, car, now, 6000);
        CHECK(hud.phase() == MostHud::kIdle && port.sent.size() == 1 && hud.dueInMs(now) == 100);
        run(hud, port, car, now, 70000);
        CHECK(hud.phase() == MostHud::kAbsent && port.sent.size() == 3);
    }
    {
        Place place;
        MostHud hud(place.config());
        FakePort port;
        Car car;
        car.hudSilent = true;  // the cluster never answers: the reads judged after 10 s, asked three times 30 s apart
        uint32_t now = 0;
        tell(hud, 8, "Rue A", 300, "300", kUnitMetres);
        run(hud, port, car, now, 5000);
        CHECK(hud.phase() == MostHud::kSizes && port.sent.size() == 1 + 6 && port.at[2] - port.at[1] >= 20);
        run(hud, port, car, now, 80000);
        CHECK(hud.phase() == MostHud::kSizes && port.sent.size() == 1 + 18);
        run(hud, port, car, now, 15000);
        CHECK(hud.phase() == MostHud::kAbsent && port.sent.size() == 1 + 18);
    }
    {
        Place place;
        MostHud hud(place.config(5.0));  // the Ethernet KOMBI's chance first
        FakePort port;
        Car car;
        uint32_t now = 0;
        tell(hud, 8, "Rue A", 300, "300", kUnitMetres);
        run(hud, port, car, now, 4800);
        CHECK(port.sent.empty());
        run(hud, port, car, now, 2000);
        CHECK(hud.showing());
    }
}

void notAllowedOrBmw() {
    Place place;
    FakePort port;
    Car car;
    uint32_t now = 0;
    {
        MostHud hud(place.config());
        hud.setEthernetSeen();  // a G-series KOMBI took an arrow
        tell(hud, 8, "Rue A", 300, "300", kUnitMetres);
        run(hud, port, car, now, 1000);
        CHECK(port.sent.empty() && port.shadows.empty());
    }
    {
        MostHud hud(place.config());
        hud.setBmwGuiding(true);  // the BMW navigation guides
        tell(hud, 8, "Rue A", 300, "300", kUnitMetres);
        run(hud, port, car, now, 1000);
        place.touch(place.off);  // and the arrows off
        hud.setBmwGuiding(false);
        run(hud, port, car, now, 1500);
        CHECK(port.sent.empty() && port.shadows.empty());
        unlink(place.off.c_str());
    }
    {
        Car g;
        g.hud = false;  // a car without the MOST cluster
        MostHud hud(place.config());
        tell(hud, 8, "Rue A", 300, "300", kUnitMetres);
        run(hud, port, g, now, 1000);
        CHECK(hud.phase() == MostHud::kAbsent && port.sent.size() == 1 && countFkt(port, kHudSize) == 0);
        CHECK(port.shadows.size() == 6 && !(port.shadows[3] & 0x10000) && !(port.shadows[4] & 0x10000) &&
              !(port.shadows[5] & 0x10000));  // the copies dropped again
    }
    {
        Car blank;
        blank.pictureW = 0;  // fields never set up: nothing drawn
        port.sent.clear();
        MostHud hud(place.config());
        tell(hud, 8, "Rue A", 300, "300", kUnitMetres);
        run(hud, port, blank, now, 2000);
        CHECK(hud.phase() == MostHud::kSizes && countFkt(port, kHudSize) == 6);  // asked again later
        run(hud, port, blank, now, 70000);
        CHECK(hud.phase() == MostHud::kAbsent && countFkt(port, kHudSize) == 18 && countFkt(port, kHudPolygon) == 0);
    }
}

// Right after an iDrive restart the cluster answers the size reads late: they are taken, and the picture goes up.
void coldCluster() {
    {
        Place place;
        MostHud hud(place.config());
        FakePort port;
        Car car;
        car.sizeDelayMs = 1800;
        uint32_t now = 0;
        tell(hud, 8, "Rue A", 300, "300", kUnitMetres);
        run(hud, port, car, now, 6000);
        CHECK(hud.phase() == MostHud::kReady && hud.showing() && countFkt(port, kHudSize) == 6);
    }
    {
        Place place;
        MostHud hud(place.config());
        FakePort port;
        Car car;
        car.hudSilent = true;  // nothing the first time, then the cluster wakes up: the missing sizes asked again
        uint32_t now = 0;
        tell(hud, 8, "Rue A", 300, "300", kUnitMetres);
        run(hud, port, car, now, 5000);
        CHECK(hud.phase() == MostHud::kSizes && !hud.showing());
        car.hudSilent = false;
        run(hud, port, car, now, 40000);
        CHECK(hud.phase() == MostHud::kReady && hud.showing() && countFkt(port, kHudSize) == 12);
    }
}

// For minutes after a cold iDrive start the cluster answers every call seconds late (1.1 to 7.5 s on an F30): the arrow
// still goes up, eight calls waiting at most, nothing stops, and a copy of a call still waiting is not another client.
void lateAnswers() {
    Place place;
    MostHud hud(place.config());
    FakePort port;
    Car car;
    car.sizeDelayMs = 5300;
    car.answerDelayMs = 5300;
    uint32_t now = 0;
    tell(hud, 8, "Rue A", 300, "300", kUnitMetres);
    run(hud, port, car, now, 3000);
    CHECK(hud.phase() == MostHud::kSizes && !hud.showing());
    run(hud, port, car, now, 30000);
    CHECK(hud.phase() == MostHud::kReady && hud.showing() && place.marked());
    CHECK(countFkt(port, kHudSize) == 6 && countFkt(port, kHudSwap) == 1 && countFkt(port, kHudText) == 3);
    const size_t first = 1 + 6;  // the first drawing call
    CHECK(port.sent.size() > first + 8 && port.at[first + 8] - port.at[first] >= 5300);
    // A new distance; the cluster's copy of that call comes while it waits, well after it was sent.
    tell(hud, 8, "Rue A", 250, "250", kUnitMetres);
    size_t before = port.sent.size();
    run(hud, port, car, now, 3500);
    CHECK(port.sent.size() == before + 1);
    const Message waiting = port.sent.back();
    hud.onMessage(answer(kHudFblock, waiting.out.fkt, kMostOpStartResultAck, waiting.data, 0x0100));
    tell(hud, 8, "Rue A", 200, "200", kUnitMetres);
    before = port.sent.size();
    run(hud, port, car, now, 8000);
    CHECK(port.sent.size() == before + 1 && port.sent.back().data == hudText(3, "200").data && hud.showing());
}

// Sizes answered, drawing calls never: eight go out, and only after 10 s without an answer does the drawing stop.
void silentDrawing() {
    Place place;
    MostHud hud(place.config());
    FakePort port;
    Car car;
    car.drawSilent = true;
    uint32_t now = 0;
    tell(hud, 8, "Rue A", 300, "300", kUnitMetres);
    run(hud, port, car, now, 5000);
    CHECK(hud.phase() == MostHud::kReady && port.sent.size() == 1 + 6 + 8);
    run(hud, port, car, now, 7000);
    CHECK(hud.phase() == MostHud::kStopped && !hud.showing() && place.marked() && port.sent.size() == 1 + 6 + 8);
}

// The iDrive setting moves the guidance to the head-up display: the cluster says so, the picture sizes are read again
// and the arrow is drawn anew inside the HUD's smaller picture. The same place again, or the navigation's answer on the
// same function, changes nothing.
void headUpDisplay() {
    Place place;
    MostHud hud(place.config());
    FakePort port;
    Car car;
    uint32_t now = 0;
    tell(hud, 8, "Rue A", 300, "300", kUnitMetres);
    run(hud, port, car, now, 2000);
    CHECK(hud.showing() && countFkt(port, kHudSize) == 6);
    car.pictureW = 126;
    car.pictureH = 77;
    const Bytes hudPlace({0x02});
    hud.onMessage(answer(kGuidanceFblock, kGuidanceMovedFkt, 0x0, hudPlace, 0x0101));
    size_t before = port.sent.size();
    run(hud, port, car, now, 1000);
    CHECK(countFkt(port, kHudSize, before) == 2 && countFkt(port, kHudSwap, before) == 1);
    CHECK(countFkt(port, kHudText, before) == 0);  // the texts stay
    for (size_t i = before; i < port.sent.size(); ++i) {
        const Bytes& d = port.sent[i].data;
        if (port.sent[i].out.fkt != kHudPolygon) {
            continue;
        }
        for (size_t k = 6; k + 3 < d.size(); k += 4) {
            CHECK(((d[k] << 8) | d[k + 1]) < 126 && ((d[k + 2] << 8) | d[k + 3]) < 77);
        }
    }
    before = port.sent.size();
    hud.onMessage(answer(kGuidanceFblock, kGuidanceMovedFkt, 0x0, hudPlace, 0x0101));       // the same place again
    hud.onMessage(answer(kGuidanceFblock, kGuidanceMovedFkt, 0xC, Bytes({0x01}), 0x0100));  // the navigation
    run(hud, port, car, now, 1000);
    CHECK(port.sent.size() == before);
    // Back to the cluster.
    car.pictureW = 176;
    car.pictureH = 126;
    hud.onMessage(answer(kGuidanceFblock, kGuidanceMovedFkt, 0x0, Bytes({0x01}), 0x0101));
    run(hud, port, car, now, 1000);
    CHECK(countFkt(port, kHudSize, before) == 2 && countFkt(port, kHudSwap, before) == 1 && hud.showing());
}

void refusedThenNextSession() {
    Place place;
    MostHud hud(place.config());
    FakePort port;
    Car car;
    car.refuseFkt = kHudSwap;
    uint32_t now = 0;
    tell(hud, 8, "Rue A", 300, "300", kUnitMetres);
    run(hud, port, car, now, 2000);
    CHECK(hud.phase() == MostHud::kStopped && !hud.showing() && place.marked());
    CHECK(countFkt(port, kHudText) == 0);  // nothing after the refused call
    const size_t before = port.sent.size();
    run(hud, port, car, now, 1000);
    CHECK(port.sent.size() == before);
    // Next session: the possibly half-drawn picture is cleared first, then drawn again.
    car.refuseFkt = 0;
    hud.onSessionEnded();
    tell(hud, 8, "Rue A", 300, "300", kUnitMetres);
    run(hud, port, car, now, 2000);
    CHECK(hud.phase() == MostHud::kReady && hud.showing() && countFkt(port, kHudShow, before) >= 2);
    CHECK(port.sent[before].data == hudShow(1, false).data);
}

void otherClientAndEchoes() {
    Place place;
    MostHud hud(place.config());
    FakePort port;
    Car car;
    uint32_t now = 0;
    tell(hud, 8, "Rue A", 300, "300", kUnitMetres);
    run(hud, port, car, now, 2000);
    CHECK(hud.showing());
    // Copies of our own calls on the shadow are not another client.
    const Message last = port.sent.back();
    hud.onMessage(answer(kHudFblock, last.out.fkt, kMostOpStartResultAck, last.data, 0x0100));
    tell(hud, 8, "Rue A", 250, "250", kUnitMetres);
    size_t before = port.sent.size();
    run(hud, port, car, now, 500);
    CHECK(port.sent.size() == before + 1);
    // The BMW navigation draws: the picture is left to it, uncleared, the marker removed.
    const Bytes polygon({0x00, 0x05, 0x00, 0x00, 0x03});
    hud.onMessage(answer(kHudFblock, kHudPolygon, kMostOpStartResultAck, polygon, 0x0100));
    tell(hud, 8, "Rue A", 200, "200", kUnitMetres);
    before = port.sent.size();
    run(hud, port, car, now, 1000);
    CHECK(port.sent.size() == before && !hud.showing() && !place.marked());
    // Thirty seconds later it may draw again.
    run(hud, port, car, now, 30000);
    CHECK(hud.showing());
}

void staleMarker() {
    Place place;
    place.touch(place.marker);
    MostHud hud(place.config());
    FakePort port;
    Car car;
    uint32_t now = 0;
    run(hud, port, car, now, 2000);  // no guidance, but a picture left by a killed run
    CHECK(hud.phase() == MostHud::kReady && !place.marked() && countFkt(port, kHudShow) == 1);
    CHECK(port.sent.back().data == hudText(4, "").data);
}

void finishClears() {
    {  // Cluster acknowledges every clear call during finish(): marker is removed.
        Place place;
        MostHud hud(place.config());
        FakePort port;
        Car car;
        uint32_t now = 0;
        tell(hud, 8, "Rue A", 300, "300", kUnitMetres);
        run(hud, port, car, now, 2000);
        CHECK(hud.showing() && place.marked());
        const size_t before = port.sent.size();
        port.ackSent = before;
        port.ackTarget = &hud;
        hud.finish(port);
        CHECK(port.sent.size() == before + 6 && port.sent[before].data == hudShow(1, false).data && !place.marked());
    }
    {  // Cluster silent during finish(): the clears went out without a refusal, the marker goes, and the stop does
       // not wait for answers a cold cluster gives seconds late.
        Place place;
        MostHud hud(place.config());
        FakePort port;
        Car car;
        uint32_t now = 0;
        tell(hud, 8, "Rue A", 300, "300", kUnitMetres);
        run(hud, port, car, now, 2000);
        CHECK(hud.showing() && place.marked());
        const size_t before = port.sent.size();
        hud.finish(port);
        CHECK(port.sent.size() == before + 6 && !place.marked());
    }
}

void stoppedBeforeSizesAndHighClock() {
    {  // Stopped while still reading sizes: next session re-reads sizes instead of jumping to kReady unverified.
        Place place;
        MostHud hud(place.config());
        FakePort port;
        Car car;
        uint32_t now = 0;
        tell(hud, 8, "Rue A", 300, "300", kUnitMetres);
        run(hud, port, car, now, 30);  // registry answered, kSizes entered
        port.refuseSends = true;       // vmostd refuses the 5 size reads -> kStopped with layout unverified
        run(hud, port, car, now, 1000);
        CHECK(hud.phase() == MostHud::kStopped && !hud.showing());
        port.refuseSends = false;
        hud.onSessionEnded();
        tell(hud, 8, "Rue A", 300, "300", kUnitMetres);
        const size_t before = port.sent.size();
        run(hud, port, car, now, 2000);
        CHECK(hud.phase() == MostHud::kReady && hud.showing() && countFkt(port, kHudSize, before) == 6);
    }
    {  // Uptime past 2^31 ms (24.85 days): no sentinel-0 freeze on lookup, send pacing, or foreign timeout.
        Place place;
        MostHud hud(place.config());
        FakePort port;
        Car car;
        uint32_t now = 0x80001000U;
        tell(hud, 8, "Rue A", 300, "300", kUnitMetres);
        run(hud, port, car, now, 2000);
        CHECK(hud.phase() == MostHud::kReady && hud.showing() && place.marked());
    }
}

void refusedSends() {
    Place place;
    MostHud hud(place.config());
    FakePort port;
    Car car;
    uint32_t now = 0;
    tell(hud, 8, "Rue A", 300, "300", kUnitMetres);
    run(hud, port, car, now, 300);  // registry, sizes, part of the frame
    CHECK(hud.phase() == MostHud::kReady && countFkt(port, kHudPolygon) > 0);
    port.refuseSends = true;  // vmostd refuses everything from here: five refusals, then stop
    run(hud, port, car, now, 2000);
    CHECK(hud.phase() == MostHud::kStopped && !hud.showing() && place.marked());
}

// ---- the fields deduced from another client's calls, handed over by the test ----

Bytes textCall(uint16_t field, const std::string& utf8) {
    return hudText(field, utf8).data;
}

void textKinds() {
    CHECK(textKind(&textCall(3, "300")[0], textCall(3, "300").size()) == kTextDistance);
    const char* const distances[] = {"1.2", "0,4", "1/4", "300 m", "12km", " 80 "};
    for (size_t i = 0; i < sizeof(distances) / sizeof(distances[0]); ++i) {
        const Bytes t = textCall(3, distances[i]);
        CHECK(textKind(&t[0], t.size()) == kTextDistance);
    }
    const char* const units[] = {"m", "km", "KM", "ft", "mi", "yd", "yds", "mi."};
    for (size_t i = 0; i < sizeof(units) / sizeof(units[0]); ++i) {
        const Bytes t = textCall(4, units[i]);
        CHECK(textKind(&t[0], t.size()) == kTextUnit);
    }
    // Streets, in any script; a number inside a name is still a street.
    const char* const streets[] = {"Rue A",
                                   "Main Street",
                                   "3rd Avenue",
                                   "A7",
                                   "Exit 2 - Main St",
                                   "m Street",
                                   "\xEC\x9D\x80\xEA\xB5\xAC\xEB\xB9\x84\xEB\xA1\x9C",
                                   "Stra\xC3\x9F"
                                   "e"};
    for (size_t i = 0; i < sizeof(streets) / sizeof(streets[0]); ++i) {
        const Bytes t = textCall(2, streets[i]);
        CHECK(textKind(&t[0], t.size()) == kTextStreet);
    }
    const char* const others[] = {"-", "12:30", "--:--"};
    for (size_t i = 0; i < sizeof(others) / sizeof(others[0]); ++i) {
        const Bytes t = textCall(2, others[i]);
        CHECK(textKind(&t[0], t.size()) == kTextOther);
    }
    const Bytes empty = textCall(2, ""), blank = textCall(2, "   ");
    CHECK(textKind(&empty[0], empty.size()) == kTextEmpty && textKind(&blank[0], blank.size()) == kTextEmpty);
    // One byte per character when the format byte is not 0 (ISO-8859-15, UTF-8).
    const Bytes narrow({0x00, 0x03, 0x01, '3', '0', '0', 0x00});
    CHECK(textKind(&narrow[0], narrow.size()) == kTextDistance);
    CHECK(textKind(nullptr, 0) == kTextEmpty && textKind(&narrow[0], 2) == kTextEmpty);
}

// A copy of the BMW navigation's call on the fields, as the shadow brings it.
void navCall(MostHud& hud, const HudCall& call) {
    hud.onMessage(answer(kHudFblock, call.fkt, kMostOpStartResultAck, call.data, 0x0100));
}

void navCall(HudObserver& o, const HudCall& call, uint32_t now) {
    o.onCall(call.fkt, &call.data[0], call.data.size(), now);
}

// The fields a BMW navigation guides with, and whether the copies carry the cluster's answers to its size reads.
struct NavFields {
    uint16_t frame, street, distance, unit, a, b;
    FieldSize size;
    bool answers;
};

const char* const kNavStreets[] = {"Teheran-ro", "\xEC\x9D\x80\xEA\xB5\xAC\xEB\xB9\x84\xEB\xA1\x9C", "Main Street"};

// A BMW route of three maneuvers, as the copies show it, between ticks: size reads, the frame, each picture drawn in
// the hidden buffer and swapped, the street, the distance coming down, the unit; at the end everything hidden and
// emptied.
void bmwRoute(MostHud& hud, FakePort& port, Car& car, uint32_t& now, const NavFields& f) {
    navCall(hud, hudSize(f.a));
    navCall(hud, hudSize(f.b));
    if (f.answers) {
        hud.onMessage(answer(kHudFblock, kHudSize, kMostOpResultAck, sizeAnswerOf(f.a, f.size.w, f.size.h)));
        hud.onMessage(answer(kHudFblock, kHudSize, kMostOpResultAck, sizeAnswerOf(f.b, f.size.w, f.size.h)));
    }
    navCall(hud, hudShow(f.frame, true));
    const char* const distances[] = {"800", "500", "300", "100"};
    uint16_t visible = f.b;
    for (int k = 0; k < 3; ++k) {
        const uint16_t hidden = visible == f.a ? f.b : f.a;
        HudCalls picture;
        pictureCalls(hudPicture(k == 1 ? kLeft : kRight, f.size.w ? f.size.w : 120, f.size.h ? f.size.h : 90), hidden,
                     picture);
        for (size_t i = 0; i < picture.size(); ++i) {
            navCall(hud, picture[i]);
        }
        navCall(hud, hudSwap(visible, hidden));
        visible = hidden;
        navCall(hud, hudText(f.street, kNavStreets[k]));
        navCall(hud, hudText(f.unit, k == 2 ? "km" : "m"));
        for (size_t d = 0; d < 4; ++d) {
            navCall(hud, hudText(f.distance, k == 2 ? "1.2" : distances[d]));
            run(hud, port, car, now, 2000);
        }
    }
    navCall(hud, hudShow(f.frame, false));
    navCall(hud, hudEmpty(f.a));
    navCall(hud, hudEmpty(f.b));
    navCall(hud, hudText(f.street, ""));
    navCall(hud, hudText(f.distance, ""));
    navCall(hud, hudText(f.unit, ""));
}

const NavFields kF15 = {0x01, 0x0C, 0x10, 0x0D, 0x04, 0x05, {120, 90}, true};

// The service's log (stdout) caught in a file while a test runs.
class Capture {
public:
    explicit Capture(const std::string& path) : path_(path) {
        fflush(stdout);
        saved_ = dup(1);
        const int fd = open(path.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
        CHECK(saved_ >= 0 && fd >= 0 && dup2(fd, 1) == 1);
        close(fd);
    }
    std::string stop() {
        fflush(stdout);
        dup2(saved_, 1);
        close(saved_);
        std::string text;
        FILE* f = fopen(path_.c_str(), "r");
        CHECK(f);
        char buf[4096];
        size_t n;
        while ((n = fread(buf, 1, sizeof(buf), f)) > 0) {
            text.append(buf, n);
        }
        fclose(f);
        fputs(text.c_str(), stdout);  // still in the test's output
        return text;
    }

private:
    std::string path_;
    int saved_;
};

// The log line holding `what`, from its module tag on (the uptime before it is any number).
std::string lineWith(const std::string& text, const std::string& what) {
    const size_t at = text.find(what);
    CHECK(at != std::string::npos);
    const size_t start = text.rfind("[KombiMost]", at), end = text.find('\n', at);
    CHECK(start != std::string::npos);
    return text.substr(start, end == std::string::npos ? std::string::npos : end - start);
}

size_t occurrences(const std::string& text, const std::string& what) {
    size_t n = 0;
    for (size_t at = text.find(what); at != std::string::npos; at = text.find(what, at + 1)) {
        ++n;
    }
    return n;
}

bool shadowOn(const FakePort& port, uint8_t fblock) {
    int last = -1;
    for (size_t i = 0; i < port.shadows.size(); ++i) {
        if (((port.shadows[i] >> 8) & 0xFF) == fblock) {
            last = port.shadows[i];
        }
    }
    return last >= 0 && (last & 0x10000);
}

// Every call to the cluster from `from` on names one of these fields, and polygons only go to the pictures.
void onlyFields(const FakePort& port, size_t from, const NavFields& f) {
    const uint16_t allowed[] = {f.frame, f.street, f.distance, f.unit, f.a, f.b};
    for (size_t i = from; i < port.sent.size(); ++i) {
        const Message& m = port.sent[i];
        CHECK(m.out.fblock == kHudFblock && m.data.size() >= 2);
        const uint16_t field = static_cast<uint16_t>((m.data[0] << 8) | m.data[1]);
        bool ok = false;
        for (size_t k = 0; k < 6; ++k) {
            ok = ok || field == allowed[k];
        }
        CHECK(ok);
        CHECK(m.out.fkt != kHudPolygon || field == f.a || field == f.b);
    }
}

// The texts written on the fields from `from` on: the frame goes up before them.
void framedTexts(const FakePort& port, size_t from, const NavFields& f, const char* street, const char* distance,
                 const char* unit) {
    size_t frameAt = port.sent.size(), firstText = port.sent.size();
    bool streetSeen = false, distanceSeen = false, unitSeen = false;
    for (size_t i = from; i < port.sent.size(); ++i) {
        const Message& m = port.sent[i];
        if (m.out.fkt == kHudShow && m.data == hudShow(f.frame, true).data && frameAt == port.sent.size()) {
            frameAt = i;
        }
        if (m.out.fkt == kHudText && firstText == port.sent.size()) {
            firstText = i;
        }
        streetSeen = streetSeen || m.data == hudText(f.street, street).data;
        distanceSeen = distanceSeen || m.data == hudText(f.distance, distance).data;
        unitSeen = unitSeen || m.data == hudText(f.unit, unit).data;
    }
    CHECK(frameAt < firstText && firstText < port.sent.size() && streetSeen && distanceSeen && unitSeen);
}

// The fields of a BMW route, deduced without vmostd: pictures, texts by their kind, frame, size.
void observerDeduces() {
    HudObserver o;
    LearnedLayout l;
    std::string why;
    CHECK(!o.open() && !o.deduce(l, why) && why.find("no pictures") != std::string::npos);
    uint32_t now = 1000;
    navCall(o, hudShow(0x01, true), now);
    navCall(o, hudShow(0x16, false), now);  // a field only hidden is no frame
    HudCalls pic;
    pictureCalls(hudPicture(kRight, 120, 90), 0x04, pic);
    for (size_t i = 0; i < pic.size(); ++i) {
        navCall(o, pic[i], now);
    }
    navCall(o, hudSwap(0x05, 0x04), now);
    // A second pair swapped and drawn on less: an overlay, not the pictures.
    navCall(o, hudSwap(0x08, 0x07), now);
    navCall(o, pic[3], now);  // one polygon on 0x04 again, none on 0x07/0x08
    navCall(o, hudText(0x0C, "Teheran-ro"), now);
    navCall(o, hudText(0x0C, "101"), now);  // a road number alone: the field stays a street by most of its texts
    navCall(o, hudText(0x0C, "Main Street"), now);
    navCall(o, hudText(0x10, "300"), now);
    navCall(o, hudText(0x10, "250"), now);
    navCall(o, hudText(0x0D, "m"), now);
    navCall(o, hudText(0x11, "12:30"), now);  // a clock: no role
    CHECK(o.open() && o.calls() > 10);
    CHECK(o.deduce(l, why));
    CHECK(l.layout.frame == 0x01 && l.layout.street == 0x0C && l.layout.distance == 0x10 && l.layout.unit == 0x0D);
    CHECK(l.layout.pictureB == 0x04 && l.layout.pictureA == 0x05);  // 0x04 was left visible
    CHECK(l.picture.w == 0 && l.picture.h == 0);                    // no size seen: not guessed from the polygons
    o.onSize(0x04, FieldSize{120, 90});
    CHECK(o.deduce(l, why) && l.picture.w == 120 && l.picture.h == 90);
    o.onSize(0x05, FieldSize{100, 90});
    CHECK(!o.deduce(l, why) && why.find("differ") != std::string::npos);
    o.onSize(0x05, FieldSize{120, 90});
    CHECK(o.deduce(l, why));
    // Its description: handles, counts and kinds; never a text, never a coordinate.
    const std::string d = o.describe();
    CHECK(d.find("0x0c") != std::string::npos && d.find("(street)") != std::string::npos &&
          d.find("0x04 swapped 1 polygons") != std::string::npos && d.find("120x90") != std::string::npos);
    CHECK(d.find("Teheran") == std::string::npos && d.find("300") == std::string::npos);
    // Too small for an arrow.
    o.onSize(0x04, FieldSize{60, 40});
    o.onSize(0x05, FieldSize{60, 40});
    CHECK(!o.deduce(l, why) && why.find("too small") != std::string::npos);
    // Without a swap: the two fields drawn on most.
    HudObserver n;
    for (size_t i = 0; i < pic.size(); ++i) {
        navCall(n, pic[i], now);
    }
    CHECK(!n.deduce(l, why));  // one field drawn on: no pair
    HudCalls other;
    pictureCalls(hudPicture(kLeft, 120, 90), 0x09, other);
    for (size_t i = 0; i < other.size(); ++i) {
        navCall(n, other[i], now);
    }
    CHECK(n.deduce(l, why) && l.layout.pictureA == 0x04 && l.layout.pictureB == 0x09 && !l.layout.frame &&
          !l.layout.street);
    // A newer layout with the same pictures keeps what it did not see; other pictures replace everything.
    KeptLayout kept;
    kept.hasLayout = true;
    kept.learned.layout.frame = 0x01;
    kept.learned.layout.street = 0x0C;
    kept.learned.layout.distance = 0x10;
    kept.learned.layout.unit = 0x0D;
    kept.learned.layout.pictureA = 0x05;
    kept.learned.layout.pictureB = 0x04;
    kept.learned.picture = FieldSize{120, 90};
    LearnedLayout fresh;
    fresh.layout.frame = 0x01;
    fresh.layout.street = 0x0C;
    fresh.layout.distance = 0x10;
    fresh.layout.unit = 0;
    fresh.layout.pictureA = 0x04;
    fresh.layout.pictureB = 0x05;
    const LearnedLayout merged = mergeLearned(kept, fresh);
    CHECK(merged.layout.unit == 0x0D && merged.layout.pictureB == 0x05 && merged.picture.w == 120);
    fresh.layout.pictureA = 0x07;
    fresh.layout.pictureB = 0x08;
    CHECK(mergeLearned(kept, fresh) == fresh);
    // The 6WA's own fields, partly seen, are the 6WA.
    HudLayout sixWa, seen;
    seen.unit = 0;
    seen.pictureA = 6;
    seen.pictureB = 5;
    CHECK(within(seen, sixWa));
    seen.street = 0x0C;
    CHECK(!within(seen, sixWa));
}

void keptFile() {
    Place place;
    KeptLayout k;
    k.cluster = 0x0101;
    k.hasLayout = true;
    k.learned.layout.frame = 0x01;
    k.learned.layout.street = 0x0C;
    k.learned.layout.distance = 0x10;
    k.learned.layout.unit = 0;  // not seen: no line
    k.learned.layout.pictureA = 0x05;
    k.learned.layout.pictureB = 0x04;
    k.learned.picture = FieldSize{120, 90};
    const std::string text = keptLayoutText(k);
    CHECK(text.find("cluster=0x0101\n") != std::string::npos && text.find("unit=") == std::string::npos &&
          text.find("pictures=0x05,0x04\n") != std::string::npos && text.find("picture=120x90\n") != std::string::npos);
    KeptLayout back;
    CHECK(parseKeptLayout(text, back) && back.cluster == 0x0101 && back.hasLayout && back.learned == k.learned);
    // Written atomically (no temporary left), read back.
    CHECK(readKeptLayout(place.layout, back) == kKeptNone);
    CHECK(writeKeptLayout(place.layout, k));
    CHECK(access((place.layout + ".new").c_str(), F_OK) != 0);
    KeptLayout read;
    CHECK(readKeptLayout(place.layout, read) == kKeptRead && read.learned == k.learned && read.cluster == 0x0101);
    // The cluster alone; Windows line ends.
    CHECK(parseKeptLayout("cluster=0x0101\r\n", back) && back.cluster == 0x0101 && !back.hasLayout && !back.hasCreated);
    // Created handles kept alongside cluster/layout.
    k.hasCreated = true;
    for (int i = 0; i < 6; ++i) {
        k.created[i] = static_cast<uint16_t>(i + 1);
    }
    const std::string withCreated = keptLayoutText(k);
    CHECK(withCreated.find("created=0x01,0x02,0x03,0x04,0x05,0x06\n") != std::string::npos);
    CHECK(parseKeptLayout(withCreated, back) && back.hasCreated &&
          memcmp(back.created, k.created, sizeof(k.created)) == 0);
    // Anything that does not read as one is refused whole.
    const char* const bad[] = {"",
                               "# nothing\n",
                               "garbage\n",
                               "cluster=0x0101\nframe=0x01\n",                   // fields without pictures
                               "pictures=0x04,0x04\n",                           // one picture twice
                               "pictures=0x04,0x05\nstreet=0x04\n",              // a handle in two roles
                               "pictures=0x04,0x0\n",                            // cut short
                               "pictures=0x04\n",                                // one picture
                               "pictures=0x04,0x05\npicture=0x5\n",              // a size without its width
                               "pictures=0x04,0x05\npicture=5000x90\n",          // a size too large
                               "pictures=0x04,0x05\nframe=0x00\n",               // handle 0
                               "pictures=0x04,0x05\nframe=1\n",                  // not hex
                               "cluster=0xffff\n",                               // not an address
                               "cluster=0x0101\ncluster=0x0102\n",               // twice
                               "cluster=0x0101\nhud=0x02\n",                     // unknown
                               "pictures=0x04,0x05\nstreet=0x0c0c0\n",           // too long
                               "created=0x01,0x02,0x03,0x04,0x05\n",             // five handles
                               "created=0x01,0x02,0x03,0x04,0x05,0x05\n",        // duplicate handle
                               "created=0x00,0x02,0x03,0x04,0x05,0x06\n",        // handle 0
                               "created=0x01,0x02,0x03,0x04,0x05,0x06,0x07\n"};  // seven handles
    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); ++i) {
        CHECK(!parseKeptLayout(bad[i], back));
    }
    FILE* f = fopen(place.layout.c_str(), "w");
    CHECK(f);
    fputs("cluster=0x0101\n", f);
    for (int i = 0; i < 400; ++i) {
        fputs("# a long comment line, far more than the file ever holds\n", f);
    }
    fclose(f);
    CHECK(readKeptLayout(place.layout, back) == kKeptBad);
    // A damaged file is ignored: the 6WA's six fields are read as before, and the file is written anew.
    f = fopen(place.layout.c_str(), "w");
    CHECK(f);
    fputs("pictures=0x04,0x", f);
    fclose(f);
    MostHud hud(place.config());
    FakePort port;
    Car car;
    uint32_t now = 0;
    tell(hud, 8, "Rue A", 300, "300", kUnitMetres);
    run(hud, port, car, now, 2000);
    CHECK(hud.showing() && countFkt(port, kHudSize) == 6 && hud.fields().pictureA == 5);
    CHECK(readKeptLayout(place.layout, back) == kKeptRead && back.cluster == 0x0101 && !back.hasLayout);
}

// #88: no handle answers a size read. Should another client's calls reach the service (in a car the BMW navigation's
// never do, #316, #370: the test hands them over itself), the fields they use (an F15's, as another project saw them)
// are kept with the size the cluster gave, Android Auto then draws on those, and a next run starts with them.
void learnsFromBmwNavigation() {
    Place place;
    FakePort port;
    Car car = Car::f15();
    uint32_t now = 0;
    {
        MostHud hud(place.config());
        Capture log(std::string(place.dir) + "/log");
        tell(hud, 8, "Rue A", 300, "300", kUnitMetres);
        run(hud, port, car, now, 100000);
        // The 6WA's six fields: no answer, three times; the copies dropped.
        CHECK(hud.phase() == MostHud::kAbsent && countFkt(port, kHudSize) == 18 && countFkt(port, kHudPolygon) == 0);
        CHECK(!shadowOn(port, kHudFblock));
        const size_t before = port.sent.size();
        bmwRoute(hud, port, car, now, kF15);
        CHECK(port.sent.size() == before);  // nothing sent while the navigation guides
        run(hud, port, car, now, 31000);
        // The calls over: their layout is kept, and tried at once, with the copies taken again.
        KeptLayout kept;
        CHECK(readKeptLayout(place.layout, kept) == kKeptRead && kept.cluster == 0x0101 && kept.hasLayout);
        const HudLayout& l = kept.learned.layout;
        CHECK(l.frame == 0x01 && l.street == 0x0C && l.distance == 0x10 && l.unit == 0x0D && l.pictureA == 0x05 &&
              l.pictureB == 0x04 && kept.learned.picture.w == 120 && kept.learned.picture.h == 90);
        tell(hud, 8, "Rue A", 300, "300", kUnitMetres);
        run(hud, port, car, now, 15000);
        CHECK(hud.phase() == MostHud::kReady && hud.showing() && place.marked());
        CHECK(countFkt(port, kHudSize, before) == 2 && countFkt(port, kHudPolygon, before) > 0);
        onlyFields(port, before, kF15);
        framedTexts(port, before, kF15, "Rue A", "300", "m");
        // Drawn in the hidden buffer (the navigation left 0x04 visible), inside the size it was given.
        for (size_t i = before; i < port.sent.size(); ++i) {
            const Bytes& d = port.sent[i].data;
            if (port.sent[i].out.fkt == kHudPolygon) {
                CHECK(d[1] == 0x05);
                for (size_t k = 6; k + 3 < d.size(); k += 4) {
                    CHECK(((d[k] << 8) | d[k + 1]) < 120 && ((d[k + 2] << 8) | d[k + 3]) < 90);
                }
            }
        }
        CHECK(countFkt(port, kHudSwap, before) == 1);
        const size_t drawn = port.sent.size();
        port.ackSent = drawn;
        port.ackTarget = &hud;  // the cluster confirms the clearing: the marker goes
        hud.finish(port);
        // Cleared on these fields too: the texts emptied before the frame goes down.
        onlyFields(port, drawn, kF15);
        CHECK(port.sent.back().data == hudShow(0x01, false).data && !place.marked());
        const std::string text = log.stop();
        // One summary of the route: handles, kinds and the size; no street, no distance, anywhere in the log.
        CHECK(occurrences(text, "the BMW navigation on the cluster, ") == 1);
        const std::string summary = lineWith(text, "the BMW navigation on the cluster, ");
        CHECK(summary.find("0x0c texts 4 (street)") != std::string::npos &&
              summary.find("0x10 texts 13 (distance)") != std::string::npos &&
              summary.find("0x0d texts 4 (unit)") != std::string::npos &&
              summary.find("0x04 swapped 3 polygons") != std::string::npos &&
              summary.find("120x90") != std::string::npos && summary.find("(kept)") != std::string::npos);
        for (size_t s = 0; s < sizeof(kNavStreets) / sizeof(kNavStreets[0]); ++s) {
            CHECK(text.find(kNavStreets[s]) == std::string::npos);
        }
        CHECK(summary.find("800") == std::string::npos && summary.find("1.2") == std::string::npos);
    }
    {
        // The next run: no copies before Android Auto guides; then only the kept pictures' sizes read.
        MostHud hud(place.config());
        FakePort next;
        run(hud, next, car, now, 600);
        CHECK(next.sent.empty() && next.shadows.empty());
        tell(hud, 8, "Rue B", 200, "200", kUnitMetres);
        run(hud, next, car, now, 15000);
        CHECK(hud.phase() == MostHud::kReady && hud.showing());
        CHECK(countFkt(next, kHudSize) == 2 && next.sent[1].data == hudSize(0x05).data);
        onlyFields(next, 1, kF15);
        framedTexts(next, 1, kF15, "Rue B", "200", "m");
    }
}

// Another client's calls without the cluster's answers: the kept pictures' sizes are read when Android Auto guides.
// Without any size at all nothing is drawn, the log says so, and the copies are dropped.
void learnedWithoutTheirSizes() {
    NavFields f = kF15;
    f.answers = false;
    {
        // Pictures on 0x07/0x08, which answer our size reads.
        NavFields other = f;
        other.a = 0x07;
        other.b = 0x08;
        other.size = FieldSize{150, 100};
        Place place;
        FakePort port;
        Car car = Car::f15();
        car.listed.push_back(std::make_pair(other.a, other.size));
        car.listed.push_back(std::make_pair(other.b, other.size));
        MostHud hud(place.config());
        uint32_t now = 0;
        tell(hud, 8, "Rue A", 300, "300", kUnitMetres);
        run(hud, port, car, now, 100000);
        CHECK(hud.phase() == MostHud::kAbsent);
        const size_t before = port.sent.size();
        bmwRoute(hud, port, car, now, other);
        run(hud, port, car, now, 31000);
        KeptLayout kept;
        CHECK(readKeptLayout(place.layout, kept) == kKeptRead && kept.hasLayout && kept.learned.picture.w == 0 &&
              kept.learned.layout.pictureB == 0x07);
        tell(hud, 8, "Rue A", 300, "300", kUnitMetres);
        run(hud, port, car, now, 3000);
        CHECK(hud.phase() == MostHud::kReady && hud.showing() && countFkt(port, kHudSize, before) == 2);
        onlyFields(port, before, other);
        for (size_t i = before; i < port.sent.size(); ++i) {
            const Bytes& d = port.sent[i].data;
            for (size_t k = 6; port.sent[i].out.fkt == kHudPolygon && k + 3 < d.size(); k += 4) {
                CHECK(((d[k] << 8) | d[k + 1]) < 150 && ((d[k + 2] << 8) | d[k + 3]) < 100);
            }
        }
    }
    {
        Place place;
        FakePort port;
        Car car = Car::f15();
        car.refuseSizes = true;  // and every size read refused
        MostHud hud(place.config());
        Capture log(std::string(place.dir) + "/log");
        uint32_t now = 0;
        tell(hud, 8, "Rue A", 300, "300", kUnitMetres);
        run(hud, port, car, now, 100000);
        CHECK(hud.phase() == MostHud::kAbsent);
        bmwRoute(hud, port, car, now, f);
        run(hud, port, car, now, 31000);
        tell(hud, 8, "Rue A", 300, "300", kUnitMetres);
        run(hud, port, car, now, 15000);
        // The kept pictures read, refused: nothing drawn, and the copies dropped.
        CHECK(hud.phase() == MostHud::kAbsent && !hud.showing() && countFkt(port, kHudSize) == 20);
        CHECK(countFkt(port, kHudPolygon) == 0 && countFkt(port, kHudText) == 0 && !shadowOn(port, kHudFblock));
        const std::string text = log.stop();
        // The refusals said once, with their first bytes; the counts in the judgement.
        CHECK(occurrences(text, "a size read refused: function 0xc04, operation 0xf, from 0x0101, 3 bytes: 00 01 01") ==
              1);
        CHECK(text.find("(0 of 6 read, 0 late, 6 refused)") != std::string::npos);
        CHECK(text.find("no picture size") != std::string::npos && text.find("size not seen") != std::string::npos);
    }
}

// A 6WA car that saw the BMW navigation on its own six fields draws exactly as before on the next run.
void sixWaStaysSixWa() {
    Place place, fresh;
    uint32_t now = 0;
    {
        MostHud hud(place.config());
        FakePort port;
        Car car;
        tell(hud, 8, "Rue A", 300, "300", kUnitMetres);
        run(hud, port, car, now, 7000);  // past the time a copy of one of our calls is still ours
        CHECK(hud.showing());
        NavFields sixWa = {1, 2, 3, 4, 5, 6, {176, 126}, true};
        const size_t before = port.sent.size();
        bmwRoute(hud, port, car, now, sixWa);
        CHECK(port.sent.size() == before && !hud.showing());  // left to it, uncleared
        run(hud, port, car, now, 31000);
        KeptLayout kept;
        CHECK(readKeptLayout(place.layout, kept) == kKeptRead && kept.hasLayout && kept.learned.layout.frame == 1 &&
              kept.learned.layout.street == 2 && kept.learned.layout.distance == 3 && kept.learned.layout.unit == 4);
        port.ackSent = port.sent.size();
        port.ackTarget = &hud;  // the cluster confirms the clearing: no marker left for the next run
        hud.finish(port);
        CHECK(!place.marked());
    }
    // The next run, against a car that never kept anything: the same calls, one for one.
    FakePort a, b;
    Car car;
    uint32_t t = now;
    MostHud learned(place.config()), plain(fresh.config());
    tell(learned, 8, "Rue A", 300, "300", kUnitMetres);
    tell(plain, 8, "Rue A", 300, "300", kUnitMetres);
    run(learned, a, car, now, 2000);
    run(plain, b, car, t, 2000);
    CHECK(learned.showing() && plain.showing() && a.sent.size() == b.sent.size());
    for (size_t i = 0; i < a.sent.size(); ++i) {
        CHECK(a.sent[i].out.fkt == b.sent[i].out.fkt && a.sent[i].data == b.sent[i].data);
    }
}

// A cluster that never gives the six sizes (#316, #370): the reads go out three times; then the log says plainly that
// no picture goes to the cluster and why, never that a BMW route would teach the fields, the copies are dropped,
// nothing more is sent that run, and the next run takes no copy before Android Auto guides. On a car whose coding has
// no BMW navigation the line says so too, and names the menu's box; with the navigation coded, or the coding not
// known, it does not. With the box ticked, a car without the navigation tries to create the fields instead (here the
// cluster offers nothing, so it fails); the box changes nothing on a car with the navigation.
void unusableFields() {
    struct Case {
        const char* coding;  // null: no file
        bool refuses;        // the MINI F56's ErrorAck 0x41 rather than the F20's silence
        bool withoutNavigation;
        bool box;  // the menu's box (kombi-most-create) ticked
    };
    const Case cases[] = {
        {"0\n", false, true, true},  {"0\n", true, true, true},      {"0\n", false, true, false},
        {"0\n", true, true, false},  {"4\n", false, false, false},   {"4\n", false, false, true},
        {"x\n", true, false, false}, {nullptr, false, false, false},
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        const Case& c = cases[i];
        Place place;
        if (c.coding) {
            place.write(place.navigation, c.coding);
        }
        if (c.box) {
            place.touch(place.create);
        }
        const bool creating = c.withoutNavigation && c.box;
        uint32_t now = 0;
        {
            MostHud hud(place.config());
            FakePort port;
            Car car = c.refuses ? Car::f15() : Car();
            car.refuseSizes = c.refuses;  // no field listed: every read refused
            car.hudSilent = !c.refuses;
            car.offer = false;  // without the navigation, creating the fields is tried: the cluster offers nothing
            Capture log(std::string(place.dir) + "/log");
            tell(hud, 8, "Rue A", 300, "300", kUnitMetres);
            run(hud, port, car, now, 120000);
            const size_t expectedSent = creating ? (2 + 6) : (1 + 18);
            const size_t expectedSizes = creating ? 6u : 18u;
            CHECK(hud.phase() == MostHud::kAbsent && port.sent.size() == expectedSent &&
                  countFkt(port, kHudSize) == expectedSizes);
            // Without the navigation: 52/00 registered (our copy of it dropped) and given back 10 s later.
            CHECK(port.fblocks.size() == (creating ? 2u : 0u));
            CHECK(port.shadows.size() == 6 && !shadowOn(port, kHudFblock) && !shadowOn(port, kGuidanceFblock) &&
                  !shadowOn(port, kRegistryFblock));
            tell(hud, 8, "Rue A", 250, "250", kUnitMetres);
            run(hud, port, car, now, 60000);
            CHECK(port.sent.size() == expectedSent && port.shadows.size() == 6);  // nothing more this run
            const std::string text = log.stop();
            if (creating) {
                CHECK(text.find("no Android Auto picture on the cluster (the cluster did not offer its guidance "
                                "display (0xCFF); coding variant 0)") != std::string::npos);
                CHECK(text.find(c.refuses ? "(0 of 6 read, 0 late, 6 refused)" : "(0 of 6 read, 0 late, 0 refused)") !=
                      std::string::npos);
            } else {
                const std::string why = c.refuses ? "(the cluster refused the size reads, 3 tries)"
                                                  : "(the cluster did not answer the size reads, 3 tries)";
                CHECK(occurrences(text, why) == 1);
                const std::string line = lineWith(text, why + ": no Android Auto picture on the cluster");
                if (c.withoutNavigation) {
                    CHECK(line.find("; this car has no BMW navigation (coding variant 0), and without it the cluster "
                                    "offers no guidance fields (the menu's box Arrows without navigation creates "
                                    "them, experimental)") != std::string::npos);
                } else {
                    CHECK(line.find("no Android Auto picture on the cluster this run") != std::string::npos &&
                          line.find("navigation") == std::string::npos);
                }
                CHECK(text.find(c.refuses ? "(0 of 6 read, 0 late, 18 refused)" : "(0 of 6 read, 0 late, 0 refused)") !=
                      std::string::npos);
            }
            CHECK(text.find("teaches") == std::string::npos && text.find("listened to") == std::string::npos);
            KeptLayout kept;
            CHECK(readKeptLayout(place.layout, kept) == kKeptRead && kept.cluster == 0x0101 && !kept.hasLayout &&
                  !kept.hasCreated);
        }
        {
            // The next run: the cluster's address is in the file, yet no copy is taken before Android Auto guides.
            MostHud hud(place.config());
            FakePort port;
            Car car;
            run(hud, port, car, now, 600);
            CHECK(port.sent.empty() && port.shadows.empty());
        }
    }
}

size_t inPackets(const FakePort& port) {
    size_t n = 0;
    for (size_t i = 0; i < port.sent.size(); ++i) {
        n += port.sent[i].out.channel == kMostPacketChannel ? 1 : 0;
        CHECK(port.sent[i].out.channel == 0 || port.sent[i].out.channel == kMostPacketChannel);
    }
    return n;
}

// A MINI's cluster (#431, #316): the six reads refused with 0x41 as single messages go out again at once through the
// packetizer, then every call does, each flushed, the clearing at the stop included; with its 120x72 picture.
void packetsAfterRefusal() {
    Place place;
    place.write(place.navigation, "1\n");
    MostHud hud(place.config());
    FakePort port;
    port.flushable = true;
    Car car;
    car.packetsOnly = true;
    car.pictureW = 120;
    car.pictureH = 72;
    uint32_t now = 0;
    Capture log(std::string(place.dir) + "/log");
    tell(hud, 8, "Rue A", 300, "300", kUnitMetres);
    run(hud, port, car, now, 2000);
    CHECK(hud.phase() == MostHud::kReady && hud.showing() && place.marked());
    CHECK(countFkt(port, kHudSize) == 12 && port.sent[1].out.channel == 0 && port.sent[6].out.channel == 0 &&
          port.sent[7].out.channel == kMostPacketChannel);
    CHECK(countFkt(port, kHudPolygon) > 0 && inPackets(port) == port.sent.size() - 7);
    CHECK(port.flushes.size() == inPackets(port));
    // The next session, then the stop: still in packets.
    const size_t before = port.sent.size();
    hud.onSessionEnded();
    tell(hud, 6, "Rue B", 200, "200", kUnitMetres);
    run(hud, port, car, now, 2000);
    port.ackTarget = &hud;
    port.ackSent = port.sent.size();
    hud.finish(port);
    CHECK(port.sent.size() > before + 6 && inPackets(port) == port.sent.size() - 7 &&
          port.flushes.size() == inPackets(port) && !place.marked());
    const std::string text = log.stop();
    CHECK(occurrences(text, "asked again now, sent as the BMW navigation sends its calls (packets)") == 1);
    CHECK(text.find("pictures 120x72 and 120x72 (6 of 6 read, 0 late, 0 refused)") != std::string::npos);
}

// Asked in packets only when that can help: not where one read was refused otherwise or answered, not without the
// BMW navigation (nobody opened the packet connection), nor without the library's flush. Refused there too: three
// tries, each as single calls then in packets, then nothing more this run, and the log says so.
void packetsOnlyWhereTheyMayHelp() {
    struct Case {
        const char* coding;
        bool flushable;
        uint8_t error;     // of the refused reads
        bool oneAnswers;   // the street's size is given
        size_t inPackets;  // reads sent so
        const char* why;
    };
    const Case cases[] = {
        {"0\n", true, 0x41, false, 0, "(the cluster refused the size reads, 3 tries)"},
        {"1\n", false, 0x41, false, 0, "(the cluster refused the size reads, 3 tries)"},
        {"1\n", true, 0x42, false, 0, "(the cluster refused the size reads, 3 tries)"},
        {"1\n", true, 0x05, false, 0, "(the cluster refused the size reads, asked with the handle alone, 3 tries)"},
        // One size given: the five others refused as single calls in the second and third tries, asked in packets then.
        {"1\n", true, 0x41, true, 10, "(a size was not given, asked in packets, 3 tries)"},
        {"1\n", true, 0x41, false, 18, "(the cluster refused the size reads, asked in packets, 3 tries)"},
        {nullptr, true, 0x41, false, 18, "(the cluster refused the size reads, asked in packets, 3 tries)"},
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        const Case& c = cases[i];
        Place place;
        if (c.coding) {
            place.write(place.navigation, c.coding);
        }
        MostHud hud(place.config());
        FakePort port;
        port.flushable = c.flushable;
        Car car = Car::f15();
        car.refuseSizes = true;
        car.refusal = c.error;
        if (c.oneAnswers) {
            car.listed.push_back(std::make_pair(static_cast<uint16_t>(2), FieldSize{272, 33}));
        }
        uint32_t now = 0;
        Capture log(std::string(place.dir) + "/log");
        tell(hud, 8, "Rue A", 300, "300", kUnitMetres);
        run(hud, port, car, now, 150000);
        CHECK(hud.phase() == MostHud::kAbsent && inPackets(port) == c.inPackets && port.flushes.size() == c.inPackets);
        CHECK(occurrences(log.stop(), c.why) == 1);
    }
    {  // Refused with 0x41 for a while only, and deaf to packets: drawn on at the next try, in single calls as before.
        Place place;
        MostHud hud(place.config());
        FakePort port;
        port.flushable = true;
        Car car = Car::f15();
        car.refuseSizes = true;
        car.refusal = 0x41;
        uint32_t now = 0;
        tell(hud, 8, "Rue A", 300, "300", kUnitMetres);
        run(hud, port, car, now, 1000);
        CHECK(countFkt(port, kHudSize) == 12 && inPackets(port) == 6 && hud.phase() == MostHud::kSizes);
        car = Car();
        car.sizeDelayMs = 500;  // the first try's refusals don't count in the second one
        run(hud, port, car, now, 45000);
        CHECK(hud.phase() == MostHud::kReady && hud.showing() && inPackets(port) == 6 && port.flushes.size() == 6);
    }
    // While the BMW navigation guides, nothing goes out: neither the second asking nor a flush of its own calls.
    Place place;
    MostHud hud(place.config());
    FakePort port;
    port.flushable = true;
    Car car;
    car.packetsOnly = true;
    uint32_t now = 0;
    tell(hud, 8, "Rue A", 300, "300", kUnitMetres);
    car.hudSilent = true;  // the refusals come once it started guiding
    run(hud, port, car, now, 1000);
    hud.setBmwGuiding(true);
    run(hud, port, car, now, 1000);
    car.hudSilent = false;
    for (uint8_t field = 1; field <= 6; ++field) {
        const Bytes refusal({0x00, field, 0x41});
        hud.onMessage(answer(kHudFblock, kHudSize, kMostOpErrorAck, refusal));
    }
    run(hud, port, car, now, 60000);
    CHECK(port.sent.size() == 7 && port.flushes.size() == 0);
    hud.setBmwGuiding(false);
    run(hud, port, car, now, 2000);
    CHECK(hud.phase() == MostHud::kReady && hud.showing());
}

// The size reads sent from `from` on, all of them `bytes` long.
size_t sizeReads(const FakePort& port, size_t bytes, size_t from = 0) {
    size_t n = 0;
    for (size_t i = from; i < port.sent.size(); ++i) {
        n += port.sent[i].out.fblock == kHudFblock && port.sent[i].out.fkt == kHudSize &&
                     port.sent[i].data.size() == bytes
                 ? 1
                 : 0;
    }
    return n;
}

// The pictures sent take the BMW navigation's form throughout: colours as StartAck, every polygon's index 0; or none
// does: StartResultAck, and the polygons numbered.
bool navigationPictures(const FakePort& port, bool expected) {
    size_t colours = 0, numbered = 0, polygons = 0;
    for (size_t i = 0; i < port.sent.size(); ++i) {
        const Message& m = port.sent[i];
        if (m.out.fblock != kHudFblock) {
            continue;
        }
        if (m.out.fkt == kHudColour) {
            ++colours;
            if (m.out.op != (expected ? kMostOpStartAck : kMostOpStartResultAck)) {
                return false;
            }
        } else if (m.out.op != kMostOpStartResultAck) {
            return false;
        } else if (m.out.fkt == kHudPolygon) {
            ++polygons;
            numbered += m.data[2] || m.data[3] ? 1 : 0;
        }
    }
    return colours > 0 && polygons > 1 && (numbered == 0) == expected;
}

// An F34's cluster (#79): the six reads refused for their length go out again at once with the handle alone, then every
// call takes the BMW navigation's form, its colours waited for by nobody.
void sizesWithTheHandleAlone() {
    {
        Place place;
        place.write(place.navigation, "1\n");
        MostHud hud(place.config());
        FakePort port;
        port.flushable = true;
        Car car;
        car.strict = true;
        uint32_t now = 0;
        Capture log(std::string(place.dir) + "/log");
        tell(hud, 8, "Rue A", 300, "300", kUnitMetres);
        run(hud, port, car, now, 2000);
        CHECK(hud.phase() == MostHud::kReady && hud.showing() && place.marked());
        CHECK(sizeReads(port, 3) == 6 && sizeReads(port, 2) == 6 && port.flushes.empty() &&
              navigationPictures(port, true));
        CHECK(countFkt(port, kHudPolygon) > 0);
        // The guidance moves to the head-up display: read again the same way.
        const size_t before = port.sent.size();
        car.pictureW = 126;
        car.pictureH = 77;
        hud.onMessage(answer(kGuidanceFblock, kGuidanceMovedFkt, kMostOpStatus, Bytes({0x01, 0x00, 0x02})));
        run(hud, port, car, now, 2000);
        CHECK(sizeReads(port, 3, before) == 0 && sizeReads(port, 2, before) == 2 && hud.showing());
        const std::string text = log.stop();
        CHECK(occurrences(text,
                          "refused the size reads for their length (error 0x05): asked again now with the "
                          "field's handle alone") == 1);
        CHECK(occurrences(text, "(6 of 6 read, 0 late, 0 refused)") == 1);
        CHECK(text.find("picture field now 126x77") != std::string::npos);
        CHECK(text.find("no call refused (176x126)") != std::string::npos);
        CHECK(text.find("an answer to no call of ours") == std::string::npos);
    }
    {  // A colour refused there: seen as any other refusal, and nothing more is drawn this session.
        Place place;
        MostHud hud(place.config());
        FakePort port;
        Car car;
        car.strict = true;
        uint32_t now = 0;
        tell(hud, 8, "Rue A", 300, "300", kUnitMetres);
        run(hud, port, car, now, 2000);
        CHECK(hud.phase() == MostHud::kReady);
        Capture log(std::string(place.dir) + "/log");
        hud.onMessage(answer(kHudFblock, kHudColour, kMostOpError, Bytes({0x04, 0x08})));
        run(hud, port, car, now, 500);
        CHECK(hud.phase() == MostHud::kStopped);
        CHECK(occurrences(log.stop(), "the cluster refused function 0x21b (operation 0x9, error 04 08)") == 1);
    }
    {  // The same error long after our last colour is another client's.
        Place place;
        MostHud hud(place.config());
        FakePort port;
        Car car;
        car.strict = true;
        uint32_t now = 0;
        tell(hud, 8, "Rue A", 300, "300", kUnitMetres);
        run(hud, port, car, now, 15000);
        CHECK(hud.phase() == MostHud::kReady);
        Capture log(std::string(place.dir) + "/log");
        hud.onMessage(answer(kHudFblock, kHudColour, kMostOpError, Bytes({0x04, 0x08})));
        run(hud, port, car, now, 500);
        CHECK(hud.phase() == MostHud::kReady && hud.showing());
        CHECK(occurrences(log.stop(), "an answer to no call of ours: function 0x21b") == 1);
    }
    {  // Refused there with 0x41: in packets, still with the handle alone.
        Place place;
        place.write(place.navigation, "1\n");
        MostHud hud(place.config());
        FakePort port;
        port.flushable = true;
        Car car;
        car.strict = true;
        car.packetsOnly = true;
        uint32_t now = 0;
        tell(hud, 8, "Rue A", 300, "300", kUnitMetres);
        run(hud, port, car, now, 2000);
        CHECK(hud.phase() == MostHud::kReady && hud.showing());
        CHECK(sizeReads(port, 3) == 6 && sizeReads(port, 2) == 12 && inPackets(port) == port.sent.size() - 13);
        CHECK(navigationPictures(port, true));
    }
    {  // A cluster that takes the 6WA's read: neither changes.
        Place place;
        MostHud hud(place.config());
        FakePort port;
        Car car;
        uint32_t now = 0;
        tell(hud, 8, "Rue A", 300, "300", kUnitMetres);
        run(hud, port, car, now, 2000);
        CHECK(hud.showing() && sizeReads(port, 3) == 6 && sizeReads(port, 2) == 0 && navigationPictures(port, false));
    }
    {  // Refused both ways: three tries, the 3-byte read in the first one only.
        Place place;
        MostHud hud(place.config());
        FakePort port;
        Car car = Car::f15();
        car.refuseSizes = true;
        car.refusal = 0x05;
        uint32_t now = 0;
        Capture log(std::string(place.dir) + "/log");
        tell(hud, 8, "Rue A", 300, "300", kUnitMetres);
        run(hud, port, car, now, 150000);
        CHECK(hud.phase() == MostHud::kAbsent && sizeReads(port, 3) == 6 && sizeReads(port, 2) == 18);
        // What each form got is logged once.
        CHECK(occurrences(log.stop(), "a size read refused: function 0xc04") == 2);
    }
    {  // One size given and five refused so: the five asked again, then the same way.
        Place place;
        MostHud hud(place.config());
        FakePort port;
        Car car = Car::f15();
        car.refuseSizes = true;
        car.refusal = 0x05;
        car.listed.push_back(std::make_pair(static_cast<uint16_t>(2), FieldSize{272, 33}));
        uint32_t now = 0;
        tell(hud, 8, "Rue A", 300, "300", kUnitMetres);
        run(hud, port, car, now, 1000);
        CHECK(sizeReads(port, 3) == 6 && sizeReads(port, 2) == 0 && hud.phase() == MostHud::kSizes);
        run(hud, port, car, now, 45000);
        CHECK(sizeReads(port, 3) == 11 && sizeReads(port, 2) == 5);
    }
    {  // Half of them refused so at each try: two tries don't make a whole one.
        Place place;
        MostHud hud(place.config());
        FakePort port;
        Car car;
        car.hudSilent = true;
        uint32_t now = 0;
        tell(hud, 8, "Rue A", 300, "300", kUnitMetres);
        for (size_t tries = 1; tries <= 2; ++tries) {
            run(hud, port, car, now, tries == 1 ? 1000 : 41000);
            CHECK(sizeReads(port, 3) == 6 * tries);
            for (int refused = 0; refused < 3; ++refused) {
                hud.onMessage(answer(kHudFblock, kHudSize, kMostOpErrorAck, Bytes({0x05})));
            }
            run(hud, port, car, now, 500);
            CHECK(sizeReads(port, 2) == 0);
        }
    }
    {  // Without the BMW navigation, the box ticked: the fields created answer the same read.
        Place place;
        place.write(place.navigation, "0\n");
        place.write(place.create, "");
        MostHud hud(place.config());
        FakePort port;
        port.flushable = true;
        Car car = Car::withoutNavigation();
        car.strict = true;
        uint32_t now = 0;
        tell(hud, 8, "Rue A", 300, "300", kUnitMetres);
        run(hud, port, car, now, 40000);
        CHECK(hud.phase() == MostHud::kReady && hud.showing());
        CHECK(sizeReads(port, 3) == 6 && sizeReads(port, 2) == 12 && navigationPictures(port, true));
    }
}

// What the cluster was told about the guidance (52/00 0x276), in order: "1", "0"...
std::string told(const FakePort& port, size_t from = 0) {
    std::string out;
    for (size_t i = from; i < port.sent.size(); ++i) {
        const Message& m = port.sent[i];
        if (m.out.fblock == kGuidanceFblock) {
            CHECK(m.out.addr == 0x0101 && m.out.inst == kGuidanceInstance && m.out.fkt == kGuidanceActiveFkt &&
                  m.out.op == kMostOpStatus && m.out.channel == 0 && m.data.size() == 1);
            out += static_cast<char>('0' + m.data[0]);
        }
    }
    return out;
}

// The same, in the BMW navigation's other form (test builds: CD/01, function 0x210).
std::string infoTold(const FakePort& port) {
    std::string out;
    for (size_t i = 0; i < port.sent.size(); ++i) {
        const Message& m = port.sent[i];
        if (m.out.fblock == 0xCD) {
            CHECK(m.out.addr == 0x0101 && m.out.inst == 0x01 && m.out.fkt == 0x210 && m.out.op == kMostOpStatus &&
                  m.out.channel == 0 && m.data.size() == 1);
            out += static_cast<char>('0' + m.data[0]);
        }
    }
    return out;
}

// When the last of them went out.
uint32_t lastToldAt(const FakePort& port) {
    uint32_t at = 0;
    for (size_t i = 0; i < port.sent.size(); ++i) {
        at = port.sent[i].out.fblock == kGuidanceFblock ? port.at[i] : at;
    }
    return at;
}

// When the first call of this function after `from` went out; 0: none did.
uint32_t firstAt(const FakePort& port, uint16_t fkt, size_t from) {
    for (size_t i = from; i < port.sent.size(); ++i) {
        if (port.sent[i].out.fblock == kHudFblock && port.sent[i].out.fkt == fkt) {
            return port.at[i];
        }
    }
    return 0;
}

// That F34's next log (#79): the reads with the handle alone taken without a word. Asked in packets then; if they are
// answered so, everything goes that way, and nobody is told anything.
void silentUntilPackets() {
    Place place;
    place.write(place.navigation, "1\n");
    MostHud hud(place.config());
    FakePort port;
    port.flushable = true;
    Car car;
    car.strict = true;
    car.muteSingles = true;
    uint32_t now = 0;
    Capture log(std::string(place.dir) + "/log");
    tell(hud, 8, "Rue A", 300, "300", kUnitMetres);
    run(hud, port, car, now, 9000);
    CHECK(sizeReads(port, 3) == 6 && sizeReads(port, 2) == 6 && inPackets(port) == 0);
    run(hud, port, car, now, 5000);
    CHECK(hud.phase() == MostHud::kReady && hud.showing() && place.marked());
    CHECK(sizeReads(port, 3) == 6 && sizeReads(port, 2) == 12 && inPackets(port) == port.sent.size() - 13 &&
          port.flushes.size() == inPackets(port));
    CHECK(navigationPictures(port, true) && told(port).empty());
    port.ackTarget = &hud;
    port.ackSent = port.sent.size();
    hud.finish(port);
    CHECK(told(port).empty() && !place.marked());
    const std::string text = log.stop();
    CHECK(occurrences(text, "the cluster took the size reads without a word: asked again now, sent as the BMW") == 1);
    CHECK(text.find("a guidance") == std::string::npos);
}

// Silent in packets too: told that a guidance is on, its fields answer 2 s later. Told so again before each picture,
// and that it is over once the picture is gone; nothing while the BMW navigation guides.
void silentUntilTold() {
    for (int flushable = 0; flushable < 2; ++flushable) {
        Place place;
        place.write(place.navigation, "1\n");
        MostHud hud(place.config());
        FakePort port;
        port.flushable = flushable != 0;
        Car car = Car::f34();
        uint32_t now = 0;
        Capture log(std::string(place.dir) + "/log");
        tell(hud, 8, "Rue A", 300, "300", kUnitMetres);
        const uint32_t silent = flushable ? 20000 : 10000;
        run(hud, port, car, now, silent);
        CHECK(told(port).empty() && hud.phase() == MostHud::kSizes);
        const size_t asked = port.sent.size();
        CHECK(inPackets(port) == (flushable ? 6 : 0));
        run(hud, port, car, now, 4000);
        CHECK(told(port) == "1" && hud.phase() == MostHud::kReady && hud.showing());
        // Read 2 s after the announcement, as single calls, and drawn at once.
        const uint32_t readAt = firstAt(port, kHudSize, asked);
        CHECK(readAt - lastToldAt(port) >= 2000 && readAt - lastToldAt(port) < 2300);
        CHECK(firstAt(port, kHudSwap, asked) - readAt < 1500 && navigationPictures(port, true));
        CHECK(inPackets(port) == (flushable ? 6 : 0));
        // The guidance ends: the picture cleared first, then the cluster told.
        size_t before = port.sent.size();
        guidanceOff(hud);
        run(hud, port, car, now, 3000);
        CHECK(!hud.showing() && !place.marked() && told(port, before) == "0" && countFkt(port, kHudShow, before) == 1 &&
              port.sent.back().out.fblock == kGuidanceFblock);
        // The next maneuver: told first, drawn 2 s later, no size read again.
        before = port.sent.size();
        tell(hud, 6, "Rue B", 200, "200", kUnitMetres);
        run(hud, port, car, now, 5000);
        CHECK(hud.showing() && told(port, before) == "1" && countFkt(port, kHudSize, before) == 0 &&
              port.sent[before].out.fblock == kGuidanceFblock);
        CHECK(port.at[before + 1] - port.at[before] >= 2000 && port.at[before + 1] - port.at[before] < 2300);
        // The BMW navigation starts: it has the cluster's ear, nothing is said, not even at the stop.
        before = port.sent.size();
        hud.setBmwGuiding(true);
        guidanceOff(hud);
        run(hud, port, car, now, 5000);
        CHECK(port.sent.size() == before);
        // It ends, and Android Auto guides again: told again.
        hud.setBmwGuiding(false);
        tell(hud, 8, "Rue C", 250, "250", kUnitMetres);
        run(hud, port, car, now, 5000);
        CHECK(hud.showing() && told(port, before) == "1");
        // The service stops: cleared, then told.
        before = port.sent.size();
        port.ackTarget = &hud;
        port.ackSent = port.sent.size();
        hud.finish(port);
        CHECK(told(port, before) == "0" && port.sent.back().out.fblock == kGuidanceFblock && !place.marked());
        const std::string text = log.stop();
        CHECK(occurrences(text, "asked again once the cluster is told that a guidance is on") == 1);
        CHECK(text.find(flushable ? "no size in packets either" : "no size given") != std::string::npos);
        CHECK(occurrences(text, "the cluster told that a guidance is") == 4);  // no more of these lines after that
        CHECK(text.find("the cluster refused") == text.find("the cluster refused the size reads for their length"));
    }
    // The BMW navigation guides when the service stops: nothing said.
    Place place;
    MostHud hud(place.config());
    FakePort port;
    Car car = Car::f34();
    uint32_t now = 0;
    tell(hud, 8, "Rue A", 300, "300", kUnitMetres);
    run(hud, port, car, now, 15000);
    CHECK(hud.showing() && told(port) == "1");
    hud.setBmwGuiding(true);
    hud.finish(port);
    CHECK(told(port) == "1");
}

// Told and still silent: asked again every 30 s, the announcement repeated each time, twenty tries in all; between two
// maneuvers it is over, and nothing is read.
void silentWhateverIsSaid() {
    Place place;
    place.write(place.navigation, "1\n");
    MostHud hud(place.config());
    FakePort port;
    port.flushable = true;
    Car car = Car::f34();
    car.wakeMs = 10000000;
    uint32_t now = 0;
    Capture log(std::string(place.dir) + "/log");
    tell(hud, 8, "Rue A", 300, "300", kUnitMetres);
    run(hud, port, car, now, 45000);
    CHECK(told(port) == "11" && sizeReads(port, 2) == 24 && inPackets(port) == 12);
    tell(hud, 8, "Rue A", 300, "300", kUnitMetres);  // the phone repeats its messages: gone quiet, it guides no more
    run(hud, port, car, now, 40000);
    CHECK(told(port) == "11" && sizeReads(port, 2) == 36 && inPackets(port) == 18);
    guidanceOff(hud);  // while the second try's answers are waited for
    size_t before = port.sent.size();
    run(hud, port, car, now, 60000);
    CHECK(told(port, before) == "0" && port.sent.size() == before + 1);
    // Twenty tries of 50 s, two made.
    before = port.sent.size();
    for (int i = 0; i < 1000; ++i) {
        tell(hud, 8, "Rue A", 300, "300", kUnitMetres);
        run(hud, port, car, now, 1000);
    }
    CHECK(hud.phase() == MostHud::kAbsent && told(port, before) == std::string(18, '1') + "0");
    CHECK(sizeReads(port, 2, before) == 18 * 12 && countFkt(port, kHudPolygon) == 0 && !place.marked());
    const std::string text = log.stop();
    CHECK(occurrences(text,
                      "(the cluster did not answer the size reads, asked with the handle alone, asked in "
                      "packets, told of a guidance, 20 tries)") == 1);
    CHECK(occurrences(text, "the cluster told that a guidance is") == 4);
    before = port.sent.size();
    run(hud, port, car, now, 60000);
    hud.finish(port);
    CHECK(port.sent.size() == before);
}

// Only a cluster silent to the BMW navigation's own reads is told anything: not one of a car without that navigation,
// nor one that refuses them, or never got them.
void toldOnlyWhereItMayHelp() {
    struct Case {
        const char* coding;
        bool strict, refuse, silent;
        const char* expected;
    };
    const Case cases[] = {
        {"0\n", true, false, true, ""},  {"1\n", true, true, false, ""},  {"1\n", false, false, true, ""},
        {"1\n", true, false, false, ""}, {"1\n", true, false, true, "1"}, {nullptr, true, false, true, "1"},
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        const Case& c = cases[i];
        Place place;
        if (c.coding) {
            place.write(place.navigation, c.coding);
        }
        MostHud hud(place.config());
        FakePort port;
        Car car = c.refuse ? Car::f15() : Car();
        car.strict = c.strict;
        car.asleep = c.silent;
        car.refuseSizes = c.refuse;
        car.refusal = 0x06;
        uint32_t now = 0;
        tell(hud, 8, "Rue A", 300, "300", kUnitMetres);
        run(hud, port, car, now, 15000);
        CHECK(told(port) == c.expected);
    }
    {  // Silent to single calls, refusing those in packets: told all the same.
        Place place;
        MostHud hud(place.config());
        FakePort port;
        port.flushable = true;
        Car car = Car::f15();
        car.strict = true;
        car.muteSingles = true;
        car.refuseSizes = true;
        car.refusal = 0x06;
        uint32_t now = 0;
        tell(hud, 8, "Rue A", 300, "300", kUnitMetres);
        run(hud, port, car, now, 25000);
        CHECK(told(port) == "1" && inPackets(port) == 6 && sizeReads(port, 2) == 18);
    }
    {  // One size given, five without a word: neither packets nor the announcement.
        Place place;
        MostHud hud(place.config());
        FakePort port;
        port.flushable = true;
        Car car = Car::f15();
        car.strict = true;
        car.listed.push_back(std::make_pair(static_cast<uint16_t>(2), FieldSize{272, 33}));
        uint32_t now = 0;
        tell(hud, 8, "Rue A", 300, "300", kUnitMetres);
        run(hud, port, car, now, 25000);
        CHECK(told(port).empty() && inPackets(port) == 0 && sizeReads(port, 2) == 6);
    }
}

// A call refused on such a cluster, in its first picture or later: whether one is up isn't known, and the guidance is
// over for it. The next session has it cleared, the cluster told of a guidance for that time only.
void toldWhileClearing() {
    for (int shown = 0; shown < 2; ++shown) {
        Place place;
        MostHud hud(place.config());
        FakePort port;
        Car car = Car::f34();
        car.refuseFkt = shown ? 0 : kHudSwap;
        uint32_t now = 0;
        tell(hud, 8, "Rue A", 300, "300", kUnitMetres);
        run(hud, port, car, now, 15000);
        if (shown) {
            CHECK(hud.showing() && told(port) == "1");
            hud.onMessage(answer(kHudFblock, kHudColour, kMostOpError, Bytes({0x04, 0x08})));
            run(hud, port, car, now, 1000);
        }
        CHECK(hud.phase() == MostHud::kStopped && hud.showing() == (shown != 0) && told(port) == "10");
        car.refuseFkt = 0;
        guidanceOff(hud);
        const size_t before = port.sent.size();
        hud.onSessionEnded();
        run(hud, port, car, now, 5000);
        CHECK(told(port, before) == "10" && port.sent[before].out.fblock == kGuidanceFblock &&
              countCall(port, hudShow(1, false), before) == 1 && !place.marked());
        CHECK(port.at[before + 1] - port.at[before] >= 2000);
    }
}

// Test builds: a cluster silent though told is asked what it answers at all, once then, and once under a BMW route;
// nothing but reads. Without the setting, nothing of it.
void probesWhatStaysSilent() {
    for (int trial = 0; trial < 2; ++trial) {
        Place place;
        place.write(place.navigation, "1\n");
        MostHudConfig config = place.config();
        config.trial = trial != 0;
        MostHud hud(config);
        FakePort port;
        port.flushable = true;
        Car car = Car::f34();
        car.wakeMs = 10000000;
        car.infoInRegistry = true;
        uint32_t now = 0;
        Capture log(std::string(place.dir) + "/log");
        tell(hud, 8, "Rue A", 300, "300", kUnitMetres);
        run(hud, port, car, now, 41000);
        CHECK(infoTold(port).empty());
        run(hud, port, car, now, 2000);  // the first try ends at 42 s: told again, in both forms
        CHECK(told(port) == "11" && infoTold(port) == (trial ? "1" : ""));
        size_t before = port.sent.size();
        run(hud, port, car, now, 1000);
        if (!trial) {
            CHECK(port.sent.size() == before && countFkt(port, 0x000) == 0);
        } else {
            CHECK(countFkt(port, 0x000) == 1 && sizeReads(port, 2) == 24);
        }
        hud.onMessage(answer(kHudFblock, 0x000, kMostOpStatus, Bytes({0x00, 0x0c, 0x04})));
        run(hud, port, car, now, 14000);
        CHECK(sizeReads(port, 2) == (trial ? 24u + 64 : 24u) && inPackets(port) == (trial ? 12u + 32 : 12u) &&
              port.flushes.size() == inPackets(port));
        // A BMW route: its fields are on the cluster.
        before = port.sent.size();
        hud.setBmwGuiding(true);
        car = Car::f15();
        car.strict = true;
        car.refuseSizes = true;
        car.refusal = 0x06;
        car.refuseFkt = 0xFFF;
        car.listed.push_back(std::make_pair(static_cast<uint16_t>(1), FieldSize{258, 60}));
        car.listed.push_back(std::make_pair(static_cast<uint16_t>(0x16), FieldSize{20, 90}));
        run(hud, port, car, now, 7000);
        CHECK(port.sent.size() == before);
        run(hud, port, car, now, 60000);
        CHECK(port.sent.size() == before + (trial ? 65 : 0) && told(port, before).empty() &&
              countFkt(port, kHudSwap) == 0);
        const std::string text = log.stop();
        CHECK(occurrences(text, "trial, ") == (trial ? 6 : 0));
        CHECK(occurrences(text, "trial: guidance on said as NavigationInfo too (cd/01, function 0x210)") ==
              (trial ? 1 : 0));
        if (trial) {
            CHECK(occurrences(text,
                              "trial, told of a guidance: the functions of the cluster's HUD_Terminal: 3 "
                              "byte(s): 000c04") == 1);
            CHECK(occurrences(text,
                              "trial, told of a guidance: sizes of the handles 1 to 32 asked as single calls: 0 "
                              "given, none refused") == 1);
            CHECK(occurrences(text, "asked in packets: 0 given, none refused") == 1);
            CHECK(occurrences(text,
                              "trial, the BMW navigation guiding: the functions of the cluster's HUD_Terminal: 0 "
                              "byte(s): no answer") == 1);
            CHECK(occurrences(text,
                              "asked as single calls: 2 given (1: 258x60, 22: 20x90), 30 refused (the last with "
                              "error 06)") == 1);
            CHECK(occurrences(text,
                              "asked in packets: 2 given (1: 258x60, 22: 20x90), 30 refused (the last with "
                              "error 06)") == 1);
        }
        // The route over: the fields the cluster has now are asked for as before, the refusals above not counted.
        hud.setBmwGuiding(false);
        car = Car::f34();
        tell(hud, 8, "Rue A", 300, "300", kUnitMetres);
        run(hud, port, car, now, 5000);
        CHECK(hud.phase() == MostHud::kReady && hud.showing());
        guidanceOff(hud);
        run(hud, port, car, now, 3000);
        CHECK(!hud.showing() && told(port) == "1110" && infoTold(port) == (trial ? "110" : ""));
    }
}

// vmostd refuses five calls while the sizes of such a cluster are asked: the next session tells it before it asks.
void toldAgainAfterAStop() {
    Place place;
    MostHud hud(place.config());
    FakePort port;
    Car car = Car::f34();
    car.wakeMs = 10000000;
    uint32_t now = 0;
    tell(hud, 8, "Rue A", 300, "300", kUnitMetres);
    run(hud, port, car, now, 25000);
    CHECK(told(port) == "11" && hud.phase() == MostHud::kSizes);
    port.refuseSends = true;
    run(hud, port, car, now, 40000);
    CHECK(hud.phase() == MostHud::kStopped);
    port.refuseSends = false;
    car.wakeMs = 500;
    const size_t before = port.sent.size();
    hud.onSessionEnded();
    tell(hud, 8, "Rue A", 300, "300", kUnitMetres);
    run(hud, port, car, now, 5000);
    CHECK(told(port, before) == "1" && port.sent[before].out.fblock == kGuidanceFblock && hud.showing());
    CHECK(port.at[before + 1] - port.at[before] >= 2000);
}

// An F45's log (#79): as the car went to night mode, two answers to calls that weren't ours, the street given another
// text and the frame hidden. The arrows drawn after that stayed inside the hidden frame.
void hide(MostHud& hud, uint8_t field = 0x01) {
    hud.onMessage(answer(kHudFblock, kHudText, kMostOpResultAck, Bytes({0x00, 0x02})));
    hud.onMessage(answer(kHudFblock, kHudShow, kMostOpResultAck, Bytes({0x00, field, 0x00})));
}

// Everything again since `from`: the picture, the three texts, and the frame and the texts shown.
bool drawnAgain(const FakePort& port, size_t from) {
    return countFkt(port, kHudSwap, from) == 1 && countFkt(port, kHudText, from) == 3 &&
           countFkt(port, kHudShow, from) == 4 && port.sent.back().data == hudShow(1, true).data;
}

void hiddenByTheNavigation() {
    {
        Place place;
        MostHud hud(place.config());
        FakePort port;
        Car car;
        uint32_t now = 0;
        tell(hud, 8, "Rue A", 300, "300", kUnitMetres);
        run(hud, port, car, now, 2000);
        CHECK(hud.showing());
        Capture log(std::string(place.dir) + "/log");
        size_t before = port.sent.size();
        hide(hud);
        tell(hud, 8, "Rue A", 250, "250", kUnitMetres);
        run(hud, port, car, now, 950);
        CHECK(port.sent.size() == before);  // the navigation may not be done
        run(hud, port, car, now, 1000);
        CHECK(hud.showing() && place.marked() && drawnAgain(port, before));
        CHECK(countCall(port, hudText(3, "250"), before) == 1);
        // Once: then only what changes is sent.
        before = port.sent.size();
        run(hud, port, car, now, 5000);
        CHECK(port.sent.size() == before);
        tell(hud, 8, "Rue A", 200, "200", kUnitMetres);
        run(hud, port, car, now, 500);
        CHECK(port.sent.size() == before + 1);
        // A text's field hidden counts too; its last call is what the second runs from.
        before = port.sent.size();
        hide(hud, 0x02);
        run(hud, port, car, now, 600);
        hide(hud, 0x04);
        run(hud, port, car, now, 900);
        CHECK(port.sent.size() == before);
        run(hud, port, car, now, 1000);
        CHECK(drawnAgain(port, before));
        const std::string text = log.stop();
        CHECK(occurrences(text,
                          "another program hid the guidance: function 0x204, operation 0xd, from 0x0101, 3 bytes: "
                          "00 01 00") == 1);
        CHECK(occurrences(text, "drawn again: another program had hidden it") == 2);
    }
    {  // Nothing left to show when it is hidden: cleared as usual, not drawn.
        Place place;
        MostHud hud(place.config());
        FakePort port;
        Car car;
        uint32_t now = 0;
        tell(hud, 8, "Rue A", 300, "300", kUnitMetres);
        run(hud, port, car, now, 2000);
        const size_t before = port.sent.size();
        hide(hud);
        guidanceOff(hud);
        run(hud, port, car, now, 3000);
        CHECK(!hud.showing() && !place.marked() && countFkt(port, kHudSwap, before) == 0);
        // The next maneuver is drawn at once: the hiding was before it.
        tell(hud, 8, "Rue B", 300, "300", kUnitMetres);
        run(hud, port, car, now, 900);
        CHECK(hud.showing());
    }
    {  // The BMW navigation guides: the fields are left to it.
        Place place;
        MostHud hud(place.config());
        FakePort port;
        Car car;
        uint32_t now = 0;
        tell(hud, 8, "Rue A", 300, "300", kUnitMetres);
        run(hud, port, car, now, 2000);
        hide(hud);
        hud.setBmwGuiding(true);
        const size_t before = port.sent.size();
        run(hud, port, car, now, 5000);
        CHECK(port.sent.size() == before && !hud.showing());
    }
    {  // Another field than ours, or one shown: nothing to do.
        Place place;
        MostHud hud(place.config());
        FakePort port;
        Car car;
        uint32_t now = 0;
        tell(hud, 8, "Rue A", 300, "300", kUnitMetres);
        run(hud, port, car, now, 2000);
        const size_t before = port.sent.size();
        hide(hud, 0x0b);
        hud.onMessage(answer(kHudFblock, kHudShow, kMostOpResultAck, Bytes({0x00, 0x01, 0x01})));
        hud.onMessage(answer(kHudFblock, kHudShow, kMostOpResultAck, Bytes({0x00, 0x01})));
        run(hud, port, car, now, 5000);
        CHECK(port.sent.size() == before && hud.showing());
    }
    {  // Our own calls' answers, which repeat them: cleared and drawn without a second drawing.
        Place place;
        MostHud hud(place.config());
        FakePort port;
        Car car;
        car.answerDelayMs = 200;
        uint32_t now = 0;
        tell(hud, 8, "Rue A", 300, "300", kUnitMetres);
        run(hud, port, car, now, 5000);
        CHECK(hud.showing());
        guidanceOff(hud);
        run(hud, port, car, now, 100);  // the frame's hiding sent, its answer still to come
        tell(hud, 8, "Rue B", 300, "300", kUnitMetres);
        run(hud, port, car, now, 5000);
        CHECK(hud.showing() && countFkt(port, kHudSwap) == 2);
        const size_t before = port.sent.size();
        run(hud, port, car, now, 5000);
        CHECK(port.sent.size() == before);
    }
    {  // The answer to our own hiding, after it was given up on: ours still.
        Place place;
        MostHud hud(place.config());
        FakePort port;
        Car car;
        uint32_t now = 0;
        tell(hud, 8, "Rue A", 300, "300", kUnitMetres);
        run(hud, port, car, now, 2000);
        const size_t shown = port.sent.size();
        car.drawSilent = true;
        guidanceOff(hud);
        while (!countCall(port, hudShow(1, false), shown)) {
            run(hud, port, car, now, 5);
        }
        car.drawSilent = false;
        run(hud, port, car, now, 12000);
        tell(hud, 8, "Rue B", 300, "300", kUnitMetres);
        run(hud, port, car, now, 2000);
        CHECK(hud.showing());
        const size_t before = port.sent.size();
        hud.onMessage(answer(kHudFblock, kHudShow, kMostOpResultAck, Bytes({0x00, 0x01, 0x00})));
        run(hud, port, car, now, 5000);
        CHECK(port.sent.size() == before);
    }
    {  // Hidden while the first picture is being drawn: drawn again all the same.
        Place place;
        MostHud hud(place.config());
        FakePort port;
        Car car;
        uint32_t now = 0;
        tell(hud, 8, "Rue A", 300, "300", kUnitMetres);
        while (!countFkt(port, kHudSwap)) {
            run(hud, port, car, now, 5);
        }
        CHECK(!hud.showing());
        hide(hud);
        run(hud, port, car, now, 3000);
        CHECK(hud.showing() && countFkt(port, kHudSwap) == 2 && port.sent.back().data == hudShow(1, true).data);
    }
    {  // A program that hides it again at once each time: twice as long between two drawings, 30 s at most.
        Place place;
        MostHud hud(place.config());
        FakePort port;
        Car car;
        uint32_t now = 0;
        tell(hud, 8, "Rue A", 300, "300", kUnitMetres);
        run(hud, port, car, now, 2000);
        std::vector<uint32_t> waits;
        for (int k = 0; k < 8; ++k) {
            const size_t before = port.sent.size();
            const uint32_t from = now;
            hide(hud);
            while (port.sent.size() == before && now - from < 60000) {
                run(hud, port, car, now, 5);
            }
            waits.push_back((now - from + 100) / 1000);
            run(hud, port, car, now, 1500);
            CHECK(hud.showing() && drawnAgain(port, before));
        }
        const uint32_t expected[] = {1, 2, 4, 8, 16, 30, 30, 30};
        CHECK(waits == std::vector<uint32_t>(expected, expected + 8));
        // Left alone for a while, then hidden: a second again.
        run(hud, port, car, now, 6000);
        const size_t before = port.sent.size();
        hide(hud);
        run(hud, port, car, now, 2000);
        CHECK(drawnAgain(port, before));
    }
}

}  // namespace

size_t countSent(const FakePort& port, uint8_t fblock, uint16_t fkt, size_t from = 0) {
    size_t n = 0;
    for (size_t i = from; i < port.sent.size(); ++i) {
        n += port.sent[i].out.fblock == fblock && port.sent[i].out.fkt == fkt ? 1 : 0;
    }
    return n;
}

// ---- creating the fields on a car without the BMW navigation (#370) ----

size_t firstSent(const FakePort& port, uint8_t fblock, uint16_t fkt, size_t from = 0) {
    for (size_t i = from; i < port.sent.size(); ++i) {
        if (port.sent[i].out.fblock == fblock && port.sent[i].out.fkt == fkt) {
            return i;
        }
    }
    return port.sent.size();
}

size_t lastSent(const FakePort& port, uint8_t fblock, uint16_t fkt) {
    size_t last = port.sent.size();
    for (size_t i = 0; i < port.sent.size(); ++i) {
        if (port.sent[i].out.fblock == fblock && port.sent[i].out.fkt == fkt) {
            last = i;
        }
    }
    return last;
}

// The offers taken: Result [00] back to the cluster's 52/00.
size_t offersTaken(const FakePort& port) {
    size_t taken = 0;
    for (size_t i = 0; i < port.sent.size(); ++i) {
        const Message& m = port.sent[i];
        if (m.out.fblock == kGuidanceFblock && m.out.fkt == kGuidanceMovedFkt) {
            CHECK(m.out.op == kMostOpStatus && m.data == Bytes({0x00}) && m.out.addr == 0x0101 && m.out.inst == 0);
            ++taken;
        }
    }
    return taken;
}

void runUntil(MostHud& hud, FakePort& port, Car& car, uint32_t& now, MostHud::Phase phase, uint32_t most) {
    for (uint32_t end = now + most; hud.phase() != phase && now < end;) {
        run(hud, port, car, now, 5);
    }
    CHECK(hud.phase() == phase);
}

// A car coded without the BMW navigation (variant 0), its registry without a 52/00, the 6WA's sizes unanswered.
struct NoNavigation {
    Place place;
    FakePort port;
    Car car;
    uint32_t now;
    // The menu's box ticked: the fields may be created (its absence is checked in createsOnlyWithTheBox()).
    NoNavigation() : car(Car::withoutNavigation()), now(1000) {
        place.write(place.navigation, "0\n");
        place.touch(place.create);
    }
};

// The whole creation, as on the F20 (#370), drawn on, then undone when the service stops.
void createsAndDraws() {
    NoNavigation c;
    Capture log(std::string(c.place.dir) + "/log");
    MostHud hud(c.place.config());
    tell(hud, 8, "Rue A", 300, "300", kUnitMetres);
    run(hud, c.port, c.car, c.now, 9000);
    CHECK(hud.phase() == MostHud::kSizes && c.port.fblocks.empty());  // the 6WA's own sizes first
    run(hud, c.port, c.car, c.now, 6000);
    CHECK(hud.phase() == MostHud::kReady && hud.showing());
    // 52/00 registered and kept while the fields are used (the cluster shows nothing on them without it); the offer
    // taken once.
    CHECK(c.port.fblocks.size() == 1 && c.port.fblocks[0] == (0x10000 | 0x5200));
    CHECK(offersTaken(c.port) == 1);
    // The packet connection opened to the head unit's F1/05, the copies of F1/06 and F1/00 taken.
    CHECK(countSent(c.port, 0xF1, 0x000) == 1 && countSent(c.port, 0xF1, 0x001) == 0);
    const Message& open = c.port.sent[firstSent(c.port, 0xF1, 0x000)];
    CHECK(open.out.addr == 0x0100 && open.out.inst == 0x05 && open.out.channel == 0 &&
          open.data == Bytes({0x01, 0x01, 0x82, 0x00, 0x03, 0x00, 0x00}));
    CHECK(shadowOn(c.port, 0xF1) && !shadowOn(c.port, kGuidanceFblock));  // no copy of our own 52/00
    // Six objects, on channel 2, flushed as one: no flush between the first and the last, one right after.
    const size_t first = firstSent(c.port, kHudFblock, 0x200), last = lastSent(c.port, kHudFblock, 0x200);
    CHECK(countSent(c.port, kHudFblock, 0x200) == 6 && last - first == 5);
    bool flushedAfter = false;
    for (size_t k = 0; k < c.port.flushedAt.size(); ++k) {
        CHECK(!(c.port.flushedAt[k] > first && c.port.flushedAt[k] <= last));
        flushedAfter = flushedAfter || c.port.flushedAt[k] == last + 1;
    }
    CHECK(flushedAfter);
    const Bytes topFrame({0x01, 0x00, 0x08, 0x00, 0x00, 0x00, 'T', 0x00, 'o', 0x00, 'p', 0x00,
                          'F',  0x00, 'r',  0x00, 'a',  0x00, 'm', 0x00, 'e', 0x00, 0x00});
    CHECK(c.port.sent[first].data == topFrame);
    // Then the five added to frame 1 with their contexts, and everything drawn through the packetizer.
    static const uint8_t contexts[] = {3, 5, 2, 4, 4};
    size_t adds = 0;
    for (size_t i = first; i < c.port.sent.size(); ++i) {
        const Message& m = c.port.sent[i];
        if (m.out.fblock == kHudFblock) {
            CHECK(m.out.channel == 2 && m.out.op == kMostOpStartResultAck);
        }
        if (m.out.fblock == kHudFblock && m.out.fkt == 0x22B) {
            CHECK(adds < 5 &&
                  m.data == Bytes({0x00, 0x01, 0x00, static_cast<uint8_t>(adds + 2), 0x14, 0x00, contexts[adds]}));
            ++adds;
        }
    }
    CHECK(adds == 5 && countFkt(c.port, kHudSize) == 12 && countFkt(c.port, kHudSwap) == 1);
    for (size_t i = 0; i < c.port.flushes.size(); ++i) {
        CHECK(c.port.flushes[i].first == 0x0101 && c.port.flushes[i].second == 0x8200);
    }
    // Stopping: cleared, the six released, the connection closed, the copies dropped, 52/00 given back.
    hud.finish(c.port);
    CHECK(countSent(c.port, kHudFblock, 0x203) == 6 && countSent(c.port, 0xF1, 0x001) == 1);
    CHECK(firstSent(c.port, 0xF1, 0x001) > lastSent(c.port, kHudFblock, 0x203));
    CHECK(c.port.fblocks.size() == 2 && !shadowOn(c.port, 0xF1) && !shadowOn(c.port, kGuidanceFblock) &&
          !shadowOn(c.port, kHudFblock) && !c.place.marked());
    const std::string text = log.stop();
    CHECK(occurrences(text, "guidance fields created on the cluster") == 1);
    CHECK(occurrences(text, "removed: the service stops; 6 object(s) released") == 1);
}

// Nothing created: the navigation coded, the coding not known, or a 52/00 of the car's own in the registry.
void createsOnlyWithoutNavigation() {
    for (int k = 0; k < 3; ++k) {
        NoNavigation c;
        if (k == 0) {
            c.place.write(c.place.navigation, "4\n");
        } else if (k == 1) {
            unlink(c.place.navigation.c_str());
        } else {
            c.car.guidanceInRegistry = true;
        }
        MostHud hud(c.place.config());
        tell(hud, 8, "Rue A", 300, "300", kUnitMetres);
        run(hud, c.port, c.car, c.now, 40000);
        CHECK(c.port.fblocks.empty() && countSent(c.port, kHudFblock, 0x200) == 0 && c.port.flushes.empty());
    }
}

// A creation that fails at each step: undone, moved to kAbsent with createUndone_, next session tries again.
void createFailures() {
    {
        // 52/00 refused: nothing more, copies dropped (kAbsent).
        NoNavigation c;
        c.port.refuseFblock = true;
        Capture log(std::string(c.place.dir) + "/log");
        MostHud hud(c.place.config());
        tell(hud, 8, "Rue A", 300, "300", kUnitMetres);
        run(hud, c.port, c.car, c.now, 12000);
        CHECK(hud.phase() == MostHud::kAbsent && c.port.fblocks.size() == 1 && !shadowOn(c.port, kGuidanceFblock));
        CHECK(countSent(c.port, kHudFblock, 0x200) == 0 && countSent(c.port, 0xF1, 0x000) == 0);
        CHECK(log.stop().find("not created: FBlock 52/00 refused (-1); 0 object(s) released") != std::string::npos);
    }
    {
        // An offer from another unit is not the cluster's: not taken, nothing created.
        NoNavigation c;
        c.car.offerFrom = 0x0140;
        MostHud hud(c.place.config());
        tell(hud, 8, "Rue A", 300, "300", kUnitMetres);
        run(hud, c.port, c.car, c.now, 25000);
        CHECK(offersTaken(c.port) == 0 && countSent(c.port, kHudFblock, 0x200) == 0);
        CHECK(hud.phase() == MostHud::kAbsent && c.port.fblocks.size() == 2 && c.port.fblocks[1] == 0x5200);
    }
    {
        // No offer: 52/00 given back after 10 s; not tried again this session, tried again in the next one.
        NoNavigation c;
        c.car.offer = false;
        MostHud hud(c.place.config());
        tell(hud, 8, "Rue A", 300, "300", kUnitMetres);
        run(hud, c.port, c.car, c.now, 25000);
        CHECK(hud.phase() == MostHud::kAbsent && c.port.fblocks.size() == 2 && !shadowOn(c.port, kGuidanceFblock));
        CHECK(countSent(c.port, kHudFblock, 0x200) == 0);
        hud.onSessionEnded();
        c.car.offer = true;
        tell(hud, 8, "Rue A", 300, "300", kUnitMetres);
        run(hud, c.port, c.car, c.now, 20000);
        CHECK(hud.phase() == MostHud::kReady && hud.showing() && c.port.fblocks.size() == 3);
        hud.finish(c.port);
    }
    {
        // Distance refused: the five others released, once their answers are in, the connection closed after them.
        // Moves to kAbsent (no channel-0 fallback), and the next session creates again.
        NoNavigation c;
        c.car.refuseCreate = 0x0103;
        Capture log(std::string(c.place.dir) + "/log");
        MostHud hud(c.place.config());
        tell(hud, 8, "Rue A", 300, "300", kUnitMetres);
        run(hud, c.port, c.car, c.now, 15000);
        CHECK(countSent(c.port, kHudFblock, 0x203) == 5 && countSent(c.port, 0xF1, 0x001) == 1);
        CHECK(firstSent(c.port, 0xF1, 0x001) > lastSent(c.port, kHudFblock, 0x203));
        CHECK(hud.phase() == MostHud::kAbsent && c.port.fblocks.size() == 2 && !shadowOn(c.port, 0xF1));
        CHECK(countSent(c.port, kHudFblock, 0x22B) == 0);
        CHECK(log.stop().find("not created: the cluster refused to create Distance; 5 object(s) released") !=
              std::string::npos);
        const size_t before = c.port.sent.size();
        run(hud, c.port, c.car, c.now, 40000);
        CHECK(c.port.sent.size() == before);  // stays in kAbsent until the next session
        c.car.refuseCreate = 0;
        hud.onSessionEnded();
        tell(hud, 8, "Rue A", 300, "300", kUnitMetres);
        run(hud, c.port, c.car, c.now, 20000);
        CHECK(hud.phase() == MostHud::kReady && hud.showing());
        hud.finish(c.port);
    }
    {
        // Late answers: Distance refused at once, the others 3 s late; they are waited for and released.
        NoNavigation c;
        c.car.refuseCreate = 0x0103;
        c.car.createDelayMs = 3000;
        MostHud hud(c.place.config());
        tell(hud, 8, "Rue A", 300, "300", kUnitMetres);
        run(hud, c.port, c.car, c.now, 13000);
        CHECK(countSent(c.port, kHudFblock, 0x200) == 6 && countSent(c.port, kHudFblock, 0x203) == 0 &&
              countSent(c.port, 0xF1, 0x001) == 0);
        run(hud, c.port, c.car, c.now, 4000);
        CHECK(countSent(c.port, kHudFblock, 0x203) == 5 && countSent(c.port, 0xF1, 0x001) == 1);
    }
    {
        // No answer to the creation: given up on after 12 s, nothing to release.
        NoNavigation c;
        c.car.createSilent = true;
        MostHud hud(c.place.config());
        tell(hud, 8, "Rue A", 300, "300", kUnitMetres);
        run(hud, c.port, c.car, c.now, 20000);
        CHECK(hud.phase() == MostHud::kCreate);
        run(hud, c.port, c.car, c.now, 6000);
        CHECK(hud.phase() == MostHud::kAbsent && countSent(c.port, kHudFblock, 0x203) == 0 &&
              countSent(c.port, 0xF1, 0x001) == 1 && c.port.fblocks.size() == 2);
    }
    {
        // A refused FrameAddItem: undone, the six released.
        NoNavigation c;
        c.car.refuseAdd = true;
        MostHud hud(c.place.config());
        tell(hud, 8, "Rue A", 300, "300", kUnitMetres);
        run(hud, c.port, c.car, c.now, 15000);
        CHECK(hud.phase() == MostHud::kAbsent && countSent(c.port, kHudFblock, 0x203) == 6 &&
              countSent(c.port, 0xF1, 0x001) == 1 && c.port.fblocks.size() == 2);
    }
    {
        // Created, but their pictures answer a size too small: undone at once, moved to kAbsent.
        NoNavigation c;
        c.car.pictureW = 20;
        MostHud hud(c.place.config());
        tell(hud, 8, "Rue A", 300, "300", kUnitMetres);
        run(hud, c.port, c.car, c.now, 15000);
        CHECK(hud.phase() == MostHud::kAbsent && !hud.showing());
        CHECK(countSent(c.port, kHudFblock, 0x203) == 6 && countSent(c.port, 0xF1, 0x001) == 1 &&
              !shadowOn(c.port, 0xF1) && c.port.fblocks.size() == 2 && countSent(c.port, kHudFblock, 0x200) == 6);
    }
}

// A layout kept in the file does not block the creation: tried first, then the 6WA's, then the creation.
void createsAfterKeptLayout() {
    NoNavigation c;
    KeptLayout kept;
    kept.cluster = 0x0101;
    kept.hasLayout = true;
    kept.learned.layout.frame = 0x10;
    kept.learned.layout.street = 0x11;
    kept.learned.layout.distance = 0x12;
    kept.learned.layout.unit = 0x13;
    kept.learned.layout.pictureA = 0x14;
    kept.learned.layout.pictureB = 0x15;
    CHECK(writeKeptLayout(c.place.layout, kept));
    MostHud hud(c.place.config());
    tell(hud, 8, "Rue A", 300, "300", kUnitMetres);
    run(hud, c.port, c.car, c.now, 30000);
    CHECK(hud.phase() == MostHud::kReady && hud.showing() && countSent(c.port, kHudFblock, 0x200) == 6);
    hud.finish(c.port);
}

// The service stops while the creation's answers are still to come: they are waited for, and all six released.
void stopsWhileCreating() {
    NoNavigation c;
    c.car.createDelayMs = 5000;
    MostHud hud(c.place.config());
    tell(hud, 8, "Rue A", 300, "300", kUnitMetres);
    runUntil(hud, c.port, c.car, c.now, MostHud::kCreate, 15000);
    while (countSent(c.port, kHudFblock, 0x200) < 6) {
        run(hud, c.port, c.car, c.now, 5);
    }
    CHECK(c.car.later.size() == 6);
    const std::vector<Later> answers = c.car.later;
    c.port.onPump = [&hud, &answers](int) {
        for (size_t i = 0; i < answers.size(); ++i) {
            hud.onMessage(answer(kHudFblock, answers[i].fkt, kMostOpResultAck, answers[i].data));
        }
    };
    hud.finish(c.port);
    CHECK(countSent(c.port, kHudFblock, 0x203) == 6 && countSent(c.port, 0xF1, 0x001) == 1);
    CHECK(c.port.fblocks.size() == 2 && c.port.fblocks[1] == 0x5200 && !shadowOn(c.port, 0xF1) &&
          !shadowOn(c.port, kGuidanceFblock));
}

// kombi-off turns the created fields off too: released, nothing more this run.
void createdFieldsTurnedOff() {
    NoNavigation c;
    MostHud hud(c.place.config());
    tell(hud, 8, "Rue A", 300, "300", kUnitMetres);
    run(hud, c.port, c.car, c.now, 15000);
    CHECK(hud.phase() == MostHud::kReady && hud.showing());
    c.place.touch(c.place.off);
    run(hud, c.port, c.car, c.now, 3000);
    CHECK(hud.phase() == MostHud::kAbsent && !hud.showing() && countSent(c.port, kHudFblock, 0x203) == 6 &&
          countSent(c.port, 0xF1, 0x001) == 1 && !shadowOn(c.port, 0xF1) && !shadowOn(c.port, kGuidanceFblock));
    const size_t before = c.port.sent.size();
    run(hud, c.port, c.car, c.now, 40000);
    CHECK(c.port.sent.size() == before);
    hud.finish(c.port);
    CHECK(c.port.sent.size() == before && c.port.fblocks.size() == 2);
}

// The menu's box (kombi-most-create) unticked, as by default: on a car without navigation nothing is registered,
// created or taken again, and the cluster is left as main left it; unticked while the fields are drawn on, they go as
// with kombi-off.
void createsOnlyWithTheBox() {
    {
        NoNavigation c;
        unlink(c.place.create.c_str());
        Capture log(std::string(c.place.dir) + "/log");
        MostHud hud(c.place.config());
        tell(hud, 8, "Rue A", 300, "300", kUnitMetres);
        run(hud, c.port, c.car, c.now, 120000);
        CHECK(c.port.fblocks.empty() && countSent(c.port, kHudFblock, 0x200) == 0 && c.port.flushes.empty() &&
              countSent(c.port, 0xF1, 0x000) == 0);
        CHECK(hud.phase() == MostHud::kAbsent);
        hud.finish(c.port);
        CHECK(log.stop().find("(the menu's box Arrows without navigation creates them, experimental)") !=
              std::string::npos);
    }
    {
        // Fields kept from a run with the box ticked: with the box unticked, nothing but the six size reads goes to
        // them (no 52/00: the cluster would show nothing), for the whole run, a killed service's marker included.
        NoNavigation c;
        c.car.keepObjects = true;
        {
            MostHud first(c.place.config());
            tell(first, 8, "Rue A", 300, "300", kUnitMetres);
            run(first, c.port, c.car, c.now, 15000);
            CHECK(first.phase() == MostHud::kReady && countSent(c.port, kHudFblock, 0x200) == 6);
            first.finish(c.port);
        }
        unlink(c.place.create.c_str());
        c.place.touch(c.place.marker);
        FakePort next;
        c.car.fblocksSeen = 0;
        Capture log(std::string(c.place.dir) + "/log");
        MostHud hud(c.place.config());
        tell(hud, 8, "Rue A", 300, "300", kUnitMetres);
        run(hud, next, c.car, c.now, 15000);
        CHECK(hud.phase() == MostHud::kAbsent && !hud.showing() && !c.place.marked());
        tell(hud, 8, "Rue B", 200, "200", kUnitMetres);
        run(hud, next, c.car, c.now, 60000);
        CHECK(countFkt(next, kHudSize) == 6 && next.sent.size() == 7 && next.fblocks.empty() && next.flushes.empty());
        CHECK(!shadowOn(next, kHudFblock) && !shadowOn(next, kGuidanceFblock));
        hud.finish(next);
        CHECK(next.sent.size() == 7);
        CHECK(occurrences(log.stop(), "the menu's box unticked: nothing sent to them") == 1);
    }
    {
        // The box unticked, but a navigation of the car's own in the registry: its fields drawn on as before.
        NoNavigation c;
        unlink(c.place.create.c_str());
        c.car.objects = true;
        c.car.guidanceInRegistry = true;
        MostHud hud(c.place.config());
        tell(hud, 8, "Rue A", 300, "300", kUnitMetres);
        run(hud, c.port, c.car, c.now, 6000);
        CHECK(hud.phase() == MostHud::kReady && hud.showing() && c.port.fblocks.empty());
        hud.finish(c.port);
    }
    {
        // Unticked while the created fields are drawn on: released, the connection closed, 52/00 given back.
        NoNavigation c;
        Capture log(std::string(c.place.dir) + "/log");
        MostHud hud(c.place.config());
        tell(hud, 8, "Rue A", 300, "300", kUnitMetres);
        run(hud, c.port, c.car, c.now, 15000);
        CHECK(hud.phase() == MostHud::kReady && hud.showing());
        unlink(c.place.create.c_str());
        run(hud, c.port, c.car, c.now, 3000);
        CHECK(hud.phase() == MostHud::kAbsent && !hud.showing() && countSent(c.port, kHudFblock, 0x203) == 6 &&
              countSent(c.port, 0xF1, 0x001) == 1 && !shadowOn(c.port, 0xF1) && !shadowOn(c.port, kGuidanceFblock));
        hud.finish(c.port);
        CHECK(c.port.fblocks.size() == 2);
        CHECK(log.stop().find("guidance fields on the cluster removed: the menu's box was unticked") !=
              std::string::npos);
    }
}

// Fields an earlier run created and left on the cluster (the F20 takes 0x203 yet keeps them): matching handles are
// kept in kombi-most-layout, so 52/00 is registered for them and nothing is created; they are released at the stop.
void adoptsLeftFields() {
    NoNavigation c;
    c.car.keepObjects = true;
    {
        MostHud first(c.place.config());
        tell(first, 8, "Rue A", 300, "300", kUnitMetres);
        run(first, c.port, c.car, c.now, 15000);
        CHECK(first.phase() == MostHud::kReady && first.showing() && countSent(c.port, kHudFblock, 0x200) == 6);
        first.finish(c.port);
    }
    KeptLayout kept;
    CHECK(readKeptLayout(c.place.layout, kept) == kKeptRead && kept.hasCreated && kept.created[0] == 1 &&
          kept.created[5] == 6);
    FakePort next;
    c.car.fblocksSeen = 0;
    Capture log(std::string(c.place.dir) + "/log");
    MostHud hud(c.place.config());
    tell(hud, 8, "Rue A", 300, "300", kUnitMetres);
    run(hud, next, c.car, c.now, 6000);
    CHECK(hud.phase() == MostHud::kReady && hud.showing());
    CHECK(next.fblocks.size() == 1 && next.fblocks[0] == (0x10000 | 0x5200) && offersTaken(next) == 1);
    CHECK(countSent(next, kHudFblock, 0x200) == 0 && countSent(next, kHudFblock, 0x22B) == 0);
    CHECK(countSent(next, 0xF1, 0x000) == 1 && shadowOn(next, 0xF1) && !shadowOn(next, kGuidanceFblock));
    hud.finish(next);
    CHECK(countSent(next, kHudFblock, 0x203) == 6 && countSent(next, 0xF1, 0x001) == 1);
    CHECK(next.fblocks.size() == 2 && next.fblocks[1] == 0x5200 && !shadowOn(next, 0xF1));
    const std::string text = log.stop();
    CHECK(occurrences(text, "guidance fields left on the cluster by an earlier run") == 1);
    CHECK(occurrences(text, "removed: the service stops; 6 object(s) released (") == 1);
}

// S1: without matching kept created handles in kombi-most-layout, answering 6WA fields keep the old channel-0 path.
void noAdoptionWithoutMatchingKeptIds() {
    for (int k = 0; k < 2; ++k) {
        NoNavigation c;
        c.car.objects = true;
        if (k == 1) {
            KeptLayout kept;
            kept.cluster = 0x0101;
            kept.hasCreated = true;
            for (int i = 0; i < 6; ++i) {
                kept.created[i] = static_cast<uint16_t>(0x10 + i);
            }
            CHECK(writeKeptLayout(c.place.layout, kept));
        }
        MostHud hud(c.place.config());
        tell(hud, 8, "Rue A", 300, "300", kUnitMetres);
        run(hud, c.port, c.car, c.now, 6000);
        CHECK(hud.phase() == MostHud::kReady && hud.showing());
        CHECK(c.port.fblocks.empty() && countSent(c.port, 0xF1, 0x000) == 0 &&
              countSent(c.port, kHudFblock, 0x200) == 0);
        for (size_t i = 0; i < c.port.sent.size(); ++i) {
            CHECK(c.port.sent[i].out.channel == 0);
        }
        hud.finish(c.port);
        CHECK(countSent(c.port, kHudFblock, 0x203) == 0 && c.port.fblocks.empty());
    }
}

// S1: re-reading the registry right before registering 52/00 aborts creation and adoption if a 0x52 appeared.
void registryRereadAbortsBefore52() {
    // Creation: 0x52 appears after the initial lookup -> 52/00 never registered, nothing created.
    {
        NoNavigation c;
        MostHud hud(c.place.config());
        tell(hud, 8, "Rue A", 300, "300", kUnitMetres);
        run(hud, c.port, c.car, c.now, 5000);  // lookup done, in kSizes waiting for the 10 s size window
        CHECK(hud.phase() == MostHud::kSizes);
        c.car.guidanceInRegistry = true;
        run(hud, c.port, c.car, c.now, 20000);
        CHECK(c.port.fblocks.empty() && countSent(c.port, kHudFblock, 0x200) == 0);
        CHECK(countSent(c.port, kRegistryFblock, kRegistryFkt) >= 2);
        run(hud, c.port, c.car, c.now, 100000);
        CHECK(hud.phase() == MostHud::kAbsent && c.port.fblocks.empty());
    }
    // Adoption: matching kept IDs + answering fields, but 0x52 appears before registering 52/00 -> old 6WA path.
    {
        NoNavigation c;
        c.car.objects = true;
        KeptLayout kept;
        kept.cluster = 0x0101;
        kept.hasCreated = true;
        for (int i = 0; i < 6; ++i) {
            kept.created[i] = static_cast<uint16_t>(i + 1);
        }
        CHECK(writeKeptLayout(c.place.layout, kept));
        MostHud hud(c.place.config());
        tell(hud, 8, "Rue A", 300, "300", kUnitMetres);
        runUntil(hud, c.port, c.car, c.now, MostHud::kCreate, 1000);
        c.car.guidanceInRegistry = true;
        run(hud, c.port, c.car, c.now, 2000);
        CHECK(hud.phase() == MostHud::kReady && hud.showing());
        CHECK(c.port.fblocks.empty() && countSent(c.port, 0xF1, 0x000) == 0);
        for (size_t i = 0; i < c.port.sent.size(); ++i) {
            CHECK(c.port.sent[i].out.channel == 0);
        }
        hud.finish(c.port);
        CHECK(countSent(c.port, kHudFblock, 0x203) == 0 && c.port.fblocks.empty());
    }
}

// S2: a leftover marker without guidance never creates or adopts (52/00 stays unregistered); actual guidance later
// still creates or adopts properly.
void staleMarkerDoesNotCreateOrAdopt() {
    for (int k = 0; k < 2; ++k) {
        NoNavigation c;
        c.place.touch(c.place.marker);
        if (k == 1) {
            c.car.objects = true;
            c.car.keepObjects = true;
            KeptLayout kept;
            kept.cluster = 0x0101;
            kept.hasCreated = true;
            for (int i = 0; i < 6; ++i) {
                kept.created[i] = static_cast<uint16_t>(i + 1);
            }
            CHECK(writeKeptLayout(c.place.layout, kept));
        }
        MostHud hud(c.place.config());
        run(hud, c.port, c.car, c.now, 60000);
        CHECK(hud.phase() == MostHud::kIdle && !c.place.marked());
        CHECK(c.port.fblocks.empty() && countSent(c.port, kHudFblock, 0x200) == 0);
        // Once Android Auto actually guides, it creates (k == 0) or adopts (k == 1) with 52/00.
        tell(hud, 8, "Rue A", 300, "300", kUnitMetres);
        run(hud, c.port, c.car, c.now, 15000);
        CHECK(hud.phase() == MostHud::kReady && hud.showing() && c.port.fblocks.size() == 1 &&
              c.port.fblocks[0] == (0x10000 | 0x5200));
        CHECK(countSent(c.port, kHudFblock, 0x200) == (k == 0 ? 6u : 0u));
        hud.finish(c.port);
    }
}

// S3: on a cluster that keeps objects across 0x203, a failed creation or adoption goes to kAbsent with createUndone_
// (never drawing on channel 0 without 52/00), and the next session looks again and succeeds.
void failedCreateOrAdoptOnKeptObjects() {
    // Refused 0x22B after 0x200 succeeded on a keepObjects cluster.
    {
        NoNavigation c;
        c.car.keepObjects = true;
        c.car.refuseAdd = true;
        MostHud hud(c.place.config());
        tell(hud, 8, "Rue A", 300, "300", kUnitMetres);
        run(hud, c.port, c.car, c.now, 60000);
        CHECK(hud.phase() == MostHud::kAbsent && !hud.showing() && countFkt(c.port, kHudPolygon) == 0);
        CHECK(c.port.fblocks.size() == 2 && c.port.fblocks[1] == 0x5200);
        c.car.refuseAdd = false;
        hud.onSessionEnded();
        tell(hud, 8, "Rue A", 300, "300", kUnitMetres);
        run(hud, c.port, c.car, c.now, 20000);
        // 0x22B failed so created= was not persisted; keepObjects kept them, so the next session uses channel 0.
        CHECK(hud.phase() == MostHud::kReady && hud.showing() && c.port.fblocks.size() == 2);
        hud.finish(c.port);
    }
    // First 0xCFF offer 11 s late -> times out after 10 s, moves to kAbsent, next session succeeds.
    {
        NoNavigation c;
        c.car.keepObjects = true;
        c.car.offerDelayMs = 11000;
        MostHud hud(c.place.config());
        tell(hud, 8, "Rue A", 300, "300", kUnitMetres);
        run(hud, c.port, c.car, c.now, 60000);
        CHECK(hud.phase() == MostHud::kAbsent && !hud.showing() && countFkt(c.port, kHudPolygon) == 0);
        CHECK(c.port.fblocks.size() == 2 && c.port.fblocks[1] == 0x5200);
        c.car.offerDelayMs = 0;
        hud.onSessionEnded();
        tell(hud, 8, "Rue A", 300, "300", kUnitMetres);
        run(hud, c.port, c.car, c.now, 20000);
        CHECK(hud.phase() == MostHud::kReady && hud.showing() && c.port.fblocks.size() == 3);
        hud.finish(c.port);
    }
    // Failed adoption (no 0xCFF offer) -> moves to kAbsent (never channel 0 kReady), next session adopts.
    {
        NoNavigation c;
        c.car.objects = true;
        c.car.keepObjects = true;
        c.car.offer = false;
        KeptLayout kept;
        kept.cluster = 0x0101;
        kept.hasCreated = true;
        for (int i = 0; i < 6; ++i) {
            kept.created[i] = static_cast<uint16_t>(i + 1);
        }
        CHECK(writeKeptLayout(c.place.layout, kept));
        MostHud hud(c.place.config());
        tell(hud, 8, "Rue A", 300, "300", kUnitMetres);
        run(hud, c.port, c.car, c.now, 60000);
        CHECK(hud.phase() == MostHud::kAbsent && !hud.showing() && countFkt(c.port, kHudPolygon) == 0);
        CHECK(c.port.fblocks.size() == 2 && c.port.fblocks[1] == 0x5200);
        c.car.offer = true;
        hud.onSessionEnded();
        tell(hud, 8, "Rue A", 300, "300", kUnitMetres);
        run(hud, c.port, c.car, c.now, 10000);
        CHECK(hud.phase() == MostHud::kReady && hud.showing() && c.port.fblocks.size() == 3);
        CHECK(countSent(c.port, kHudFblock, 0x200) == 0);
        hud.finish(c.port);
    }
}

// N6: on created/adopted fields (52/00 registered), a new 0xCFF still triggers onGuidanceMoved() to remeasure and
// redraw at the new picture size, while answering Result [00].
void createdFieldsHandleGuidanceMoved() {
    NoNavigation c;
    MostHud hud(c.place.config());
    tell(hud, 8, "Rue A", 300, "300", kUnitMetres);
    run(hud, c.port, c.car, c.now, 15000);
    CHECK(hud.phase() == MostHud::kReady && hud.showing() && offersTaken(c.port) == 1);
    c.car.pictureW = 126;
    c.car.pictureH = 77;
    const size_t before = c.port.sent.size();
    const Bytes hudPlace({0x02});
    hud.onMessage(answer(kGuidanceFblock, kGuidanceMovedFkt, 0x2, hudPlace, 0x0101));
    run(hud, c.port, c.car, c.now, 1000);
    CHECK(offersTaken(c.port) == 2);
    CHECK(countFkt(c.port, kHudSize, before) == 2 && countFkt(c.port, kHudSwap, before) == 1);
    for (size_t i = before; i < c.port.sent.size(); ++i) {
        const Bytes& d = c.port.sent[i].data;
        if (c.port.sent[i].out.fkt != kHudPolygon) {
            continue;
        }
        for (size_t k = 6; k + 3 < d.size(); k += 4) {
            CHECK(((d[k] << 8) | d[k + 1]) < 126 && ((d[k + 2] << 8) | d[k + 3]) < 77);
        }
    }
    // Repeating the same place answers Result [00] without re-reading sizes.
    const size_t after = c.port.sent.size();
    hud.onMessage(answer(kGuidanceFblock, kGuidanceMovedFkt, 0x2, hudPlace, 0x0101));
    run(hud, c.port, c.car, c.now, 500);
    CHECK(offersTaken(c.port) == 3 && countFkt(c.port, kHudSize, after) == 0);
    hud.finish(c.port);
}

// 52/00 is given back after a 45 s grace period when the Android Auto session ends (picture cleared first, fields
// released, connection closed), and the next session re-adopts the kept handles from kombi-most-layout with lookup
// lines capped. A new guiding session within 45 s keeps 52/00 with zero release/adopt traffic. Also from kStopped.
void sessionEndGivesGuidanceBackAndReadopts() {
    NoNavigation c;
    c.car.keepObjects = true;
    Capture log(std::string(c.place.dir) + "/log");
    MostHud hud(c.place.config());
    tell(hud, 8, "Rue A", 300, "300", kUnitMetres);
    run(hud, c.port, c.car, c.now, 15000);
    CHECK(hud.phase() == MostHud::kReady && hud.showing() && c.port.fblocks.size() == 1);
    // Reconnect within the 45 s grace period (10 s): 52/00 stays up, no release or re-adoption.
    hud.onSessionEnded();
    run(hud, c.port, c.car, c.now, 10000);
    CHECK(hud.phase() == MostHud::kReady && !hud.showing() && c.port.fblocks.size() == 1);
    CHECK(countSent(c.port, kHudFblock, 0x203) == 0 && countSent(c.port, 0xF1, 0x001) == 0);
    tell(hud, 8, "Rue A2", 250, "250", kUnitMetres);
    run(hud, c.port, c.car, c.now, 2000);
    CHECK(hud.phase() == MostHud::kReady && hud.showing() && c.port.fblocks.size() == 1);
    // Session ends and stays down past the 45 s grace period: fields released, connection closed, 52/00 given back.
    hud.onSessionEnded();
    run(hud, c.port, c.car, c.now, 45000 + 3000);
    CHECK(hud.phase() == MostHud::kIdle && !hud.showing() && !c.place.marked());
    CHECK(c.port.fblocks.size() == 2 && c.port.fblocks[1] == 0x5200);
    CHECK(countSent(c.port, kHudFblock, 0x203) == 6 && countSent(c.port, 0xF1, 0x001) == 1);
    CHECK(!shadowOn(c.port, 0xF1) && !shadowOn(c.port, kHudFblock) && !shadowOn(c.port, kRegistryFblock));
    // Next session: re-adopts with 52/00 without creating new objects, and lookup lines stay capped to 1 session.
    const size_t before = c.port.sent.size();
    tell(hud, 8, "Rue B", 250, "250", kUnitMetres);
    run(hud, c.port, c.car, c.now, 6000);
    CHECK(hud.phase() == MostHud::kReady && hud.showing());
    CHECK(c.port.fblocks.size() == 3 && c.port.fblocks[2] == (0x10000 | 0x5200));
    CHECK(countSent(c.port, kHudFblock, 0x200, before) == 0 && countSent(c.port, kHudFblock, 0x22B, before) == 0);
    // Cluster goes silent (kStopped): ending the session still gives 52/00 back after 45 s, and the next session
    // re-adopts.
    c.car.drawSilent = true;
    tell(hud, 2, "Rue C", 400, "400", kUnitMetres);
    run(hud, c.port, c.car, c.now, 15000);
    CHECK(hud.phase() == MostHud::kStopped && c.port.fblocks.size() == 3);
    c.car.drawSilent = false;
    hud.onSessionEnded();
    run(hud, c.port, c.car, c.now, 45000 + 2000);
    CHECK(hud.phase() == MostHud::kIdle && c.port.fblocks.size() == 4 && c.port.fblocks[3] == 0x5200);
    tell(hud, 8, "Rue D", 200, "200", kUnitMetres);
    run(hud, c.port, c.car, c.now, 6000);
    CHECK(hud.phase() == MostHud::kReady && hud.showing() && c.port.fblocks.size() == 5);
    hud.finish(c.port);
    const std::string text = log.stop();
    CHECK(occurrences(text, "looking for the cluster's guidance fields") == 1);
    CHECK(occurrences(text, "guidance fields ready:") == 1);
}

// B1: on a car without navigation, if the next turn moves past 1 mile before checkSizes() runs, the service waits in
// kIdle without counting a try toward kAbsent, and creates once a turn comes within a mile (even after > 3 rounds).
void waitsInIdleWhenTurnIsOverOneMile() {
    NoNavigation c;
    MostHud hud(c.place.config());
    for (int round = 0; round < 4; ++round) {
        tell(hud, 8, "Rue A", 300, "300", kUnitMetres);
        runUntil(hud, c.port, c.car, c.now, MostHud::kSizes, 3000);
        // Next turn is 50 km away (> 1 mile): presenter clears has_ before checkSizes() runs at 10 s.
        tell(hud, 8, "Motorway", 50000, "50", kUnitKilometres);
        run(hud, c.port, c.car, c.now, 12000);
        CHECK(hud.phase() == MostHud::kIdle && countSent(c.port, kHudFblock, 0x200) == 0);
    }
    // Now a turn comes within a mile: creates and draws normally.
    tell(hud, 8, "Exit", 400, "400", kUnitMetres);
    run(hud, c.port, c.car, c.now, 15000);
    CHECK(hud.phase() == MostHud::kReady && hud.showing() && countSent(c.port, kHudFblock, 0x200) == 6);
    hud.finish(c.port);
}

// C1: on a car without navigation and without 0x52, if fields answer without a matching created= in kombi-most-layout,
// log a distinct line once per run instead of "guidance fields ready".
void unrecognizedFieldsLogDistinctLine() {
    NoNavigation c;
    c.car.fieldsMissing = false;
    Capture log(std::string(c.place.dir) + "/log");
    MostHud hud(c.place.config());
    tell(hud, 8, "Rue A", 300, "300", kUnitMetres);
    run(hud, c.port, c.car, c.now, 15000);
    CHECK(hud.phase() == MostHud::kReady && hud.showing() && c.port.fblocks.empty());
    hud.finish(c.port);
    const std::string text = log.stop();
    CHECK(occurrences(text, "without matching created= handles in kombi-most-layout") == 1);
    CHECK(text.find("guidance fields ready:") == std::string::npos);
}

// C3: 0xCFF offers with display byte >= 4 are answered [01] without advancing create() or triggering onGuidanceMoved,
// and distinct 0xCFF offers while 52/00 is ours are logged.
void cffDisplayFourOrMoreRefused() {
    NoNavigation c;
    c.car.offer = false;
    Capture log(std::string(c.place.dir) + "/log");
    MostHud hud(c.place.config());
    tell(hud, 8, "Rue A", 300, "300", kUnitMetres);
    runUntil(hud, c.port, c.car, c.now, MostHud::kCreate, 15000);
    // Wait until 52/00 is registered (step 2).
    for (int i = 0; i < 40 && c.port.fblocks.empty(); ++i) {
        run(hud, c.port, c.car, c.now, 100);
    }
    CHECK(c.port.fblocks.size() == 1);
    // The display selection is the offer's last byte (the F20's offer: 01 00 a0 00 e2 02). At 0x04 -> answered [01],
    // does not advance to packet connection or create objects, though its first byte is 01.
    hud.onMessage(answer(kGuidanceFblock, kGuidanceMovedFkt, 0x2, Bytes({0x01, 0x00, 0xa0, 0x00, 0xe2, 0x04}), 0x0101));
    run(hud, c.port, c.car, c.now, 1000);
    CHECK(countSent(c.port, kHudFblock, 0x200) == 0 && countSent(c.port, 0xF1, 0x000) == 0);
    bool saw01 = false;
    for (size_t i = 0; i < c.port.sent.size(); ++i) {
        if (c.port.sent[i].out.fblock == kGuidanceFblock && c.port.sent[i].out.fkt == kGuidanceMovedFkt &&
            c.port.sent[i].data == Bytes({0x01})) {
            saw01 = true;
        }
    }
    CHECK(saw01);
    // The F20's real offer, display selection 0x02 -> answered [00], proceeds to create and draw.
    hud.onMessage(answer(kGuidanceFblock, kGuidanceMovedFkt, 0x2, Bytes({0x01, 0x00, 0xa0, 0x00, 0xe2, 0x02}), 0x0101));
    run(hud, c.port, c.car, c.now, 5000);
    CHECK(hud.phase() == MostHud::kReady && hud.showing());
    // Later offer with display selection 0x05 while kReady -> answered [01], does not re-read sizes.
    const size_t before = c.port.sent.size();
    hud.onMessage(answer(kGuidanceFblock, kGuidanceMovedFkt, 0x2, Bytes({0x01, 0x00, 0xa0, 0x00, 0xe2, 0x05}), 0x0101));
    run(hud, c.port, c.car, c.now, 500);
    size_t n00 = 0, n01 = 0;
    for (size_t i = 0; i < c.port.sent.size(); ++i) {
        const Message& m = c.port.sent[i];
        if (m.out.fblock == kGuidanceFblock && m.out.fkt == kGuidanceMovedFkt) {
            CHECK(m.out.op == kMostOpStatus && m.out.addr == 0x0101 && m.out.inst == 0);
            if (m.data == Bytes({0x00})) {
                ++n00;
            } else if (m.data == Bytes({0x01})) {
                ++n01;
            }
        }
    }
    CHECK(n00 == 1 && n01 == 2 && countFkt(c.port, kHudSize, before) == 0);
    // An offer of another length: its layout is not known, so it is accepted, whatever its first byte.
    const size_t later = c.port.sent.size();
    hud.onMessage(answer(kGuidanceFblock, kGuidanceMovedFkt, 0x2, Bytes({0x04, 0x01}), 0x0101));
    run(hud, c.port, c.car, c.now, 500);
    bool short00 = false;
    for (size_t i = later; i < c.port.sent.size(); ++i) {
        const Message& m = c.port.sent[i];
        short00 =
            short00 || (m.out.fblock == kGuidanceFblock && m.out.fkt == kGuidanceMovedFkt && m.data == Bytes({0x00}));
    }
    CHECK(short00);
    hud.finish(c.port);
    const std::string text = log.stop();
    CHECK(text.find("0xCFF offer while 52/00 is ours: 6 bytes: 01 00 a0 00 e2 04 (refused [01])") != std::string::npos);
    CHECK(text.find("0xCFF offer while 52/00 is ours: 6 bytes: 01 00 a0 00 e2 02 (accepted [00])") !=
          std::string::npos);
    CHECK(text.find("0xCFF offer while 52/00 is ours: 2 bytes: 04 01 (accepted [00])") != std::string::npos);
}

// Nit: pre-52/00 registry read retries once on timeout; 0x22B refusal does not persist created= in kombi-most-layout.
void pre52RegistryRetryAndAddRefusalNoCreatedFile() {
    {
        NoNavigation c;
        MostHud hud(c.place.config());
        tell(hud, 8, "Rue A", 300, "300", kUnitMetres);
        runUntil(hud, c.port, c.car, c.now, MostHud::kCreate, 15000);
        // Drop the first pre-52/00 registry request, then answer the retry.
        c.car.silent = true;
        run(hud, c.port, c.car, c.now, 1400);
        c.car.silent = false;  // retry succeeds
        run(hud, c.port, c.car, c.now, 6000);
        CHECK(hud.phase() == MostHud::kReady && hud.showing());
        hud.finish(c.port);
    }
    {
        NoNavigation c;
        c.car.refuseAdd = true;
        MostHud hud(c.place.config());
        tell(hud, 8, "Rue A", 300, "300", kUnitMetres);
        run(hud, c.port, c.car, c.now, 15000);
        CHECK(hud.phase() == MostHud::kAbsent);
        KeptLayout kept;
        CHECK(readKeptLayout(c.place.layout, kept) == kKeptRead && !kept.hasCreated);
        hud.finish(c.port);
    }
}

// The stop never waits long for a silent cluster: 52/00 given back before anything is waited for, the creation
// answers waited for 2 s at most (the supervisor kills the service 10 s after SIGTERM).
void stopsQuicklyOnSilentCluster() {
    NoNavigation c;
    c.car.createSilent = true;
    MostHud hud(c.place.config());
    tell(hud, 8, "Rue A", 300, "300", kUnitMetres);
    runUntil(hud, c.port, c.car, c.now, MostHud::kCreate, 15000);
    while (countSent(c.port, kHudFblock, 0x200) < 6) {
        run(hud, c.port, c.car, c.now, 5);
    }
    int pumped = 0;
    size_t fblocksAtFirstPump = 0;
    c.port.onPump = [&pumped, &fblocksAtFirstPump, &c](int ms) {
        if (pumped == 0) {
            fblocksAtFirstPump = c.port.fblocks.size();
        }
        pumped += ms;
    };
    hud.finish(c.port);
    CHECK(fblocksAtFirstPump == 2 && c.port.fblocks[1] == 0x5200);
    CHECK(pumped <= 2000 + 300 + 200 && pumped >= 2000);
    CHECK(countSent(c.port, 0xF1, 0x001) == 1 && !shadowOn(c.port, 0xF1) && !shadowOn(c.port, kGuidanceFblock));
}

// A call refused on fields we created (the cluster restarted, say): undone, and the next session creates them again.
void createdFieldsLost() {
    NoNavigation c;
    Capture log(std::string(c.place.dir) + "/log");
    MostHud hud(c.place.config());
    tell(hud, 8, "Rue A", 300, "300", kUnitMetres);
    run(hud, c.port, c.car, c.now, 15000);
    CHECK(hud.phase() == MostHud::kReady && hud.showing() && countSent(c.port, kHudFblock, 0x200) == 6);
    c.car.refuseFkt = kHudSwap;
    tell(hud, 2, "Rue B", 900, "900", kUnitMetres);
    run(hud, c.port, c.car, c.now, 10000);
    CHECK(hud.phase() == MostHud::kAbsent && countSent(c.port, kHudFblock, 0x203) == 6);
    CHECK(c.port.fblocks.size() == 2 && !shadowOn(c.port, 0xF1));
    c.car.refuseFkt = 0;
    hud.onSessionEnded();
    tell(hud, 8, "Rue A", 300, "300", kUnitMetres);
    run(hud, c.port, c.car, c.now, 20000);
    CHECK(hud.phase() == MostHud::kReady && hud.showing() && countSent(c.port, kHudFblock, 0x200) == 12);
    hud.finish(c.port);
    const std::string text = log.stop();
    CHECK(occurrences(text, "removed: the cluster refused a call") == 1);
}

// kombi-off while a picture is being drawn: nothing counts as shown afterwards.
void turnedOffWhileDrawing() {
    NoNavigation c;
    c.car.answerDelayMs = 2000;
    MostHud hud(c.place.config());
    tell(hud, 8, "Rue A", 300, "300", kUnitMetres);
    run(hud, c.port, c.car, c.now, 14000);
    c.place.touch(c.place.off);
    run(hud, c.port, c.car, c.now, 6000);
    CHECK(hud.phase() == MostHud::kAbsent && !hud.showing());
    hud.finish(c.port);
}

void createsFields() {
    createsAndDraws();
    adoptsLeftFields();
    noAdoptionWithoutMatchingKeptIds();
    registryRereadAbortsBefore52();
    staleMarkerDoesNotCreateOrAdopt();
    failedCreateOrAdoptOnKeptObjects();
    createdFieldsHandleGuidanceMoved();
    sessionEndGivesGuidanceBackAndReadopts();
    waitsInIdleWhenTurnIsOverOneMile();
    unrecognizedFieldsLogDistinctLine();
    cffDisplayFourOrMoreRefused();
    pre52RegistryRetryAndAddRefusalNoCreatedFile();
    stopsQuicklyOnSilentCluster();
    createdFieldsLost();
    turnedOffWhileDrawing();
    createsOnlyWithoutNavigation();
    createFailures();
    createsAfterKeptLayout();
    stopsWhileCreating();
    createdFieldsTurnedOff();
    createsOnlyWithTheBox();
}

int main() {
    registryAndSizes();
    calls();
    pictures();
    views();
    presenter();
    neighbours();
    drawsAndClears();
    pacing();
    notAllowedOrBmw();
    coldCluster();
    lateAnswers();
    silentDrawing();
    headUpDisplay();
    refusedThenNextSession();
    otherClientAndEchoes();
    staleMarker();
    finishClears();
    stoppedBeforeSizesAndHighClock();
    refusedSends();
    textKinds();
    observerDeduces();
    keptFile();
    learnsFromBmwNavigation();
    learnedWithoutTheirSizes();
    sixWaStaysSixWa();
    unusableFields();
    createsFields();
    packetsAfterRefusal();
    packetsOnlyWhereTheyMayHelp();
    sizesWithTheHandleAlone();
    silentUntilPackets();
    silentUntilTold();
    silentWhateverIsSaid();
    toldOnlyWhereItMayHelp();
    toldWhileClearing();
    toldAgainAfterAStop();
    probesWhatStaysSilent();
    hiddenByTheNavigation();
    printf(
        "PASS kombi most: registry, sizes, calls, pictures, a roundabout's exit where it is, views, presenter, "
        "neighbours, drawing and clearing, "
        "pacing, Ethernet and BMW navigation first, cold cluster, late answers, silent cluster, head-up display, "
        "refusals, other client, stale marker, exit, text kinds, fields deduced, kept file, fields deduced from "
        "another client, kept without their sizes, 6WA unchanged, unusable fields with and without BMW navigation, "
        "fields created without BMW navigation, undone on failure or stop; packets after a refusal as a single "
        "message, and only then; the BMW navigation's own calls after a refusal for their length; a silent cluster "
        "asked "
        "in packets, then told that a guidance is on; a picture another program hides drawn again\n");
    return 0;
}
