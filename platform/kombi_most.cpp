// Copyright (c) 2026 Jiraiya43
// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The F-series cluster's guidance fields over MOST (see kombi_most.hpp).
#include "kombi_most.hpp"

#include <fcntl.h>
#include <unistd.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "evo_log.hpp"
#include "kombi_display.hpp"
#include "kombi_most_probe.hpp"
#include "nav_coding.hpp"
#include "service_contract.hpp"

namespace evo {
namespace kombi {

namespace {

const char* const kTag = "KombiMost";
const uint32_t kGapMs = 20;  // between two calls, at least
// A cold cluster answers every call 1.1 to 7.5 s late, for minutes after an iDrive start.
const uint32_t kAnswerMs = 10000;    // a call without an answer this long counts as missed
const uint32_t kSlowMs = 1500;       // an answer later than this is slow (logged)
const uint32_t kGivenUpMs = 30000;   // an answer to a call given up on is still recognised this long after the call
const size_t kWaitingMax = 8;        // calls waiting for their answers at once: one at a time takes minutes per arrow
const unsigned kSlowLogged = 3;      // slow or late answers logged (all are counted)
const uint32_t kRegistryMs = 1500;   // the registry's answer
const uint32_t kRetryMs = 30000;     // a registry or sizes that did not answer are asked again this much later
const uint32_t kSizeWaitMs = 10000;  // the size reads' answers, late ones included
const int kSizeTries = 3;            // size reads without usable answers before giving up for this run
const uint32_t kToldMs = 2000;       // a cluster told of a guidance: its fields read or drawn on this long after
const int kToldTries = 20;           // and that many tries: a later route may be the one that brings its fields
const unsigned kTellingsLogged = 4, kTrialTellingsLogged = 80;
const uint32_t kProbeBmwMs = 8000;
// The BMW navigation's other word for a guidance: FBlock NavigationInfo, function StatusGuidance, the same byte (read
// in the head unit's software; whether the cluster listens to it isn't known).
const uint8_t kInfoFblock = 0xCD;
const uint16_t kInfoGuidanceFkt = 0x210;
const uint8_t kUnavailable = 0x41;  // the MINI clusters' error for a call sent as a single message
const uint8_t kWrongLength = 0x05;  // the error for a call with a byte too many
const uint16_t kHudPacket = 0x300;  // HUD_Terminal's TerminalInterface: a packet of calls
const unsigned kRemeasuresLogged = 20;
const uint32_t kForeignMs = 30000;  // another client drew on the fields: they are left to it this long
const uint32_t kHiddenMs = 1000;    // another client hid the picture: drawn again this long after its last call
const uint32_t kInsistsMs = 5000;   // hidden again this soon after that: twice as long, up to kForeignMs
const uint32_t kEchoMs = 3000;      // our call's copy: while it waits, and this long after it went out or was answered
const int kMissedLimit = 5;         // calls in a row without an answer: the cluster is not there
const int kLookupTries = 3;         // registry requests without an answer before giving up for this run
const size_t kRecentCalls = 32;     // our calls kept to recognise their copies
const size_t kStreetChars = 30;     // the 6WA street field is 272 px wide
const size_t kDistanceChars = 4;    // and the distance field 80 px
const unsigned kManeuversLogged = 100;
// Another client's calls that reach the service: a stretch ends after this long without one (a navigation's distance
// changes every few seconds), and the layout they show is kept every minute of a long stretch already, the car may be
// switched off before it ends.
const uint32_t kStretchQuietMs = 30000;
const uint32_t kStretchCheckMs = 60000;
const unsigned kSummariesLogged = 8;  // stretch summaries per run, besides those that changed the kept layout
const size_t kMeasuredMax = 32;       // fields whose size is kept
const size_t kOddLogged = 32;         // kinds of unattached answers logged
const size_t kOddBytes = 8;           // their first bytes
const double kMetresPerMile = 1609.344;
const double kPi = 3.14159265358979323846;

void put16(std::vector<uint8_t>& out, uint16_t v) {
    out.push_back(static_cast<uint8_t>(v >> 8));
    out.push_back(static_cast<uint8_t>(v & 0xFF));
}

// Creating the fields (create()): as the BMW navigation does, read in the head unit's software by the maintainer
// and tried on an F20 with the 6WA cluster and no navigation (#370).
const uint16_t kHudCreate = 0x200, kHudRelease = 0x203, kHudFrameAdd = 0x22B;
const uint8_t kFrameAddKind = 0x14;
const uint32_t kMostOpStartResult = 0x2;
const uint16_t kCreateHandles[6] = {0x0100, 0x0102, 0x0103, 0x0104, 0x0105, 0x0106};
const uint8_t kCreateTypes[6] = {8, 1, 1, 1, 4, 4};      // frame, text, text, text, image, image
const uint16_t kCreateContexts[6] = {0, 3, 5, 2, 4, 4};  // FrameAddItem's last parameter
const char* const kCreateNames[6] = {"TopFrame", "ComingStreet", "Distance", "Unit", "1.GuidingIcon", "2.GuidingIcon"};
const uint8_t kPacketFblock = 0xF1, kPacketInstance = 0x05;
const uint16_t kHeadUnitAddress = 0x0100;
// The cluster's offer may come seconds late after a cold iDrive start; the answers too (1.1 to 7.5 s).
const uint32_t kCreateCffMs = 10000, kCreateOpenMs = 800, kCreateAnswerMs = 12000;
const uint32_t kReleaseMs = 300, kCloseMs = 200;  // the undo's steps: releases answered, then the connection closed
// At the service's stop, creation answers still to come are waited for this long at most: the stop of Android Auto
// waits on it (main.cpp), and the supervisor kills the service 10 s after SIGTERM (aa_supervisor.cpp).
const uint32_t kStopAnswerMs = 2000;
// After creation or adoption, 52/00 stays registered while the fields are used (given back when the Android Auto
// session ends, on kombi-off, on failure, or at stop): given back right after creation, the F20 kept the fields
// but showed nothing on them (#381).
const unsigned kCreatesLogged = 8;              // creation and undo lines per run
const unsigned kFailuresLogged = 3;             // calls vmostd did not take, flushes refused
const unsigned kCffLogged = 16;                 // distinct 0xCFF offers logged while 52/00 is ours
const uint32_t kSessionReleaseGraceMs = 45000;  // wait before releasing 52/00 on session end (reconnects)

// The cluster's 0xCFF offer: a byte, two 16-bit values, then the display selection (the F20's: 01 00 a0 00 e2 02). The
// navigation's cluster adapter answers [01] when that last value is 4 or more (RIC2Most, read in the head unit's
// software). An offer of another length is accepted: its layout is not known.
const size_t kCffOfferBytes = 6;
bool offerAccepted(const uint8_t* data, size_t len) {
    return len != kCffOfferBytes || data[kCffOfferBytes - 1] < 4;
}
bool offerAccepted(const std::vector<uint8_t>& offer) {
    return offer.size() != kCffOfferBytes || offer[kCffOfferBytes - 1] < 4;
}

bool hasGuidanceFblock(const std::vector<uint8_t>& registry) {
    for (size_t i = 0; i + 4 <= registry.size(); i += 4) {
        if (registry[i + 2] == kGuidanceFblock) {
            return true;
        }
    }
    return false;
}

uint16_t get16(const uint8_t* p) {
    return static_cast<uint16_t>((p[0] << 8) | p[1]);
}

HudCall fieldCall(uint16_t fkt, uint16_t field) {
    HudCall c;
    c.fkt = fkt;
    put16(c.data, field);
    return c;
}

HudCall fieldByteCall(uint16_t fkt, uint16_t field, uint8_t value) {
    HudCall c = fieldCall(fkt, field);
    c.data.push_back(value);
    return c;
}

bool drawingFunction(uint16_t fkt) {
    return (fkt >= 0x200 && fkt <= 0x22B) || (fkt >= 0xC03 && fkt <= 0xC09);
}

// ---- the picture, drawn in a 100 x 100 square (y down), right-hand versions; a left one is its mirror ----

struct P {
    double x, y;
};
using Poly = std::vector<P>;

const double kStroke = 8;     // half the width of an arrow's shaft
const double kHeadHalf = 21;  // half the base of its head

// A shaft from a to b: a rectangle.
Poly shaft(P a, P b, double half = kStroke) {
    const double dx = b.x - a.x, dy = b.y - a.y, len = std::sqrt(dx * dx + dy * dy);
    const double nx = -dy / len * half, ny = dx / len * half;
    Poly p;
    p.push_back(P{a.x + nx, a.y + ny});
    p.push_back(P{b.x + nx, b.y + ny});
    p.push_back(P{b.x - nx, b.y - ny});
    p.push_back(P{a.x - nx, a.y - ny});
    return p;
}

// Rounds the corner where two shafts meet.
Poly joint(P c, double radius = kStroke) {
    Poly p;
    for (int i = 0; i < 8; ++i) {
        const double a = (22.5 + 45.0 * i) * kPi / 180.0;
        p.push_back(P{c.x + radius * std::cos(a), c.y + radius * std::sin(a)});
    }
    return p;
}

// An arrow head: its base centred on base, its point at tip.
Poly head(P base, P tip, double half = kHeadHalf) {
    const double dx = tip.x - base.x, dy = tip.y - base.y, len = std::sqrt(dx * dx + dy * dy);
    const double nx = -dy / len * half, ny = dx / len * half;
    Poly p;
    p.push_back(tip);
    p.push_back(P{base.x - nx, base.y - ny});
    p.push_back(P{base.x + nx, base.y + ny});
    return p;
}

// A piece of the roundabout's ring, between two angles (degrees).
Poly ringPiece(P c, double inner, double outer, double from, double to) {
    const double a = from * kPi / 180.0, b = to * kPi / 180.0;
    Poly p;
    p.push_back(P{c.x + outer * std::cos(a), c.y + outer * std::sin(a)});
    p.push_back(P{c.x + outer * std::cos(b), c.y + outer * std::sin(b)});
    p.push_back(P{c.x + inner * std::cos(b), c.y + inner * std::sin(b)});
    p.push_back(P{c.x + inner * std::cos(a), c.y + inner * std::sin(a)});
    return p;
}

struct Piece {
    uint8_t colour;
    Poly poly;
};
using Glyph = std::vector<Piece>;

void add(Glyph& g, const Poly& p, uint8_t colour = kHudWhite) {
    g.push_back(Piece{colour, p});
}

Glyph straight() {
    Glyph g;
    add(g, shaft(P{50, 94}, P{50, 38}));
    add(g, head(P{50, 38}, P{50, 6}));
    return g;
}

Glyph turn() {  // 90 degrees to the right
    Glyph g;
    add(g, shaft(P{34, 94}, P{34, 50}));
    add(g, joint(P{34, 50}));
    add(g, shaft(P{34, 50}, P{64, 50}));
    add(g, head(P{64, 50}, P{94, 50}));
    return g;
}

Glyph halfTurn() {  // 45 degrees to the right: keep, fork, ramps, lane change
    Glyph g;
    add(g, shaft(P{38, 94}, P{38, 60}));
    add(g, joint(P{38, 60}));
    add(g, shaft(P{38, 60}, P{60, 38}));
    add(g, head(P{60, 38}, P{82, 16}));
    return g;
}

Glyph tightTurn() {  // 135 degrees to the right
    Glyph g;
    add(g, shaft(P{32, 94}, P{32, 30}));
    add(g, joint(P{32, 30}));
    add(g, shaft(P{32, 30}, P{56, 54}));
    add(g, head(P{56, 54}, P{78, 76}));
    return g;
}

Glyph uTurn() {  // up on the left, back down on the right
    Glyph g;
    add(g, shaft(P{32, 94}, P{32, 34}));
    add(g, joint(P{32, 34}));
    add(g, shaft(P{32, 34}, P{66, 34}));
    add(g, joint(P{66, 34}));
    add(g, shaft(P{66, 34}, P{66, 56}));
    add(g, head(P{66, 56}, P{66, 86}, 19));
    return g;
}

Glyph destination() {  // a map pin
    Glyph g;
    add(g, joint(P{50, 34}, 24));
    Poly tail;
    tail.push_back(P{31, 46});
    tail.push_back(P{69, 46});
    tail.push_back(P{50, 92});
    add(g, tail);
    add(g, joint(P{50, 34}, 9), 0);  // black: the pin's hole
    return g;
}

// The point at a radius from the centre, degrees of travel after the entry, which is below: 90 is on the right.
P onRing(P centre, double radius, double travelled) {
    const double a = (90.0 - travelled) * kPi / 180.0;
    return P{centre.x + radius * std::cos(a), centre.y + radius * std::sin(a)};
}

// The ring in eight pieces, those driven after the entry thick, the rest of it a line.
void ring(Glyph& g, P centre, int driven) {
    for (int i = 0; i < 8; ++i) {
        const bool thick = i < driven;
        add(g, ringPiece(centre, thick ? 14 : 16.5, thick ? 23 : 20.5, 45.0 - 45.0 * i, 90.0 - 45.0 * i));
    }
}

// A roundabout driven anticlockwise, entered from below. With its exit's place: the way to it thick on the ring, then
// an arrow out. Without: three arrows round it, as on the road sign, and no exit.
Glyph roundabout(int exitDegrees) {
    Glyph g;
    if (exitDegrees == kLeaveRing) {  // on it already: no way in, the exit on the right
        const P centre = {34, 50};
        ring(g, centre, 2);
        add(g, shaft(P{55, 50}, P{68, 50}));
        add(g, head(P{68, 50}, P{96, 50}));
        return g;
    }
    const P centre = {50, 46};
    const int pieces = exitDegrees / 45;  // of the ring's eight, driven
    if (pieces) {
        ring(g, centre, pieces);
    } else {
        for (int i = 0; i < 3; ++i) {
            const double at = 10.0 + 120.0 * i;  // degrees after the entry
            add(g, ringPiece(centre, 16, 22, 90.0 - at - 28, 90.0 - at));
            add(g, ringPiece(centre, 16, 22, 90.0 - at - 56, 90.0 - at - 28));
            add(g, head(onRing(centre, 19, at + 54), onRing(centre, 20, at + 100), 10));
        }
    }
    const bool back = pieces == 8;  // out where it came in: the two side by side
    add(g, shaft(P{back ? 61.0 : 50.0, 94}, P{back ? 61.0 : 50.0, 66}, 7));
    if (back) {
        add(g, head(P{37, 64}, P{37, 90}, 15));
    } else if (pieces) {
        add(g, head(onRing(centre, 21, exitDegrees), onRing(centre, 43, exitDegrees), 17));
    }
    return g;
}

// The glyph for a direction and whether it is mirrored.
bool glyphFor(int direction, int exitDegrees, Glyph& g, bool& left) {
    left = false;
    switch (direction) {
        case kStraightOn:
            g = straight();
            return true;
        case kHalfLeft:
        case kHighwayInLeft:
        case kHighwayOutLeft:
        case kLaneChangeLeft:
        case kForkLeft:
            left = true;
            g = halfTurn();
            return true;
        case kHalfRight:
        case kHighwayInRight:
        case kHighwayOutRight:
        case kLaneChangeRight:
        case kForkRight:
            g = halfTurn();
            return true;
        case kTightLeft:
            left = true;
            g = tightTurn();
            return true;
        case kTightRight:
            g = tightTurn();
            return true;
        case kLeft:
            left = true;
            g = turn();
            return true;
        case kRight:
            g = turn();
            return true;
        case kUTurnLeft:
            left = true;
            g = uTurn();
            return true;
        case kUTurnRight:
            g = uTurn();
            return true;
        case kDestination:
            g = destination();
            return true;
        case kRoundaboutClockwise:
            left = true;
            g = roundabout(exitDegrees);
            return true;
        case kRoundaboutCounterClockwise:
            g = roundabout(exitDegrees);
            return true;
        default:
            return false;
    }
}

double clampTo(double v, double hi) {
    return v < 0 ? 0 : v > hi ? hi : v;
}

}  // namespace

// The navigation variant the iDrive app wrote (nav_coding.hpp); -1 without the file or with another line in it.
int codedNavigationVariant(const std::string& path) {
    FILE* f = fopen(path.c_str(), "re");
    if (!f) {
        return -1;
    }
    char line[8] = {0};
    int variant = -1;
    if (!fgets(line, sizeof(line), f) || !aa::parseNavigationVariant(line, variant)) {
        variant = -1;
    }
    fclose(f);
    return variant;
}

bool layoutFits(const FieldSize sizes[kHudFields], std::string* why) {
    const FieldSize &frame = sizes[0], &street = sizes[1], &distance = sizes[2], &unit = sizes[3];
    const FieldSize &a = sizes[4], &b = sizes[5];
    const char* problem = nullptr;
    if (a.w == 0 || a.h == 0 || frame.w == 0 || frame.h == 0) {
        problem = "a field is 0x0: they were never set up (the BMW navigation does it)";
    } else if (a.w != b.w || a.h != b.h) {
        problem = "the two picture buffers differ";
    } else if (a.w < kMinPictureW || a.h < kMinPictureH || a.w > 32767 || a.h > 32767) {
        problem = "picture size unusable for an arrow";
    } else if (street.w < 60 || street.h < 12 || distance.w < 24 || distance.h < 12 || unit.w < 12 || unit.h < 12) {
        problem = "a text field too small";
    }
    if (problem && why) {
        *why = problem;
    }
    return !problem;
}

bool registryAddress(const uint8_t* data, size_t len, uint8_t fblock, uint8_t inst, uint16_t* address) {
    for (size_t i = 0; data && i + 4 <= len; i += 4) {
        if (data[i + 2] == fblock && data[i + 3] == inst) {
            *address = get16(data + i);
            return true;
        }
    }
    return false;
}

bool fieldSize(const uint8_t* data, size_t len, uint16_t* field, FieldSize* size) {
    if (!data || len < 6) {
        return false;
    }
    *field = get16(data);
    size->w = get16(data + len - 4);
    size->h = get16(data + len - 2);
    return true;
}

HudCall hudShow(uint16_t field, bool on) {
    return fieldByteCall(kHudShow, field, on ? 1 : 0);
}

HudCall hudSwap(uint16_t hide, uint16_t show) {
    HudCall c = fieldCall(kHudSwap, hide);
    put16(c.data, show);
    return c;
}

HudCall hudText(uint16_t field, const std::string& utf8) {
    HudCall c = fieldByteCall(kHudText, field, 0);
    for (size_t i = 0; i < utf8.size();) {
        const uint8_t b = static_cast<uint8_t>(utf8[i]);
        uint32_t cp = '?';
        size_t n = 1;
        if (b < 0x80) {
            cp = b;
        } else if ((b & 0xE0) == 0xC0) {
            n = 2;
        } else if ((b & 0xF0) == 0xE0) {
            n = 3;
        } else if ((b & 0xF8) == 0xF0) {
            n = 4;
        }
        if (n > 1) {
            bool ok = i + n <= utf8.size();
            uint32_t v = b & (0x7F >> n);
            for (size_t k = 1; ok && k < n; ++k) {
                const uint8_t t = static_cast<uint8_t>(utf8[i + k]);
                ok = (t & 0xC0) == 0x80;
                v = (v << 6) | (t & 0x3F);
            }
            cp = ok && v >= 0x80 && v <= 0xFFFF && (v < 0xD800 || v > 0xDFFF) ? v : '?';
            if (!ok) {
                n = 1;
            }
        }
        put16(c.data, static_cast<uint16_t>(cp));
        i += n;
    }
    put16(c.data, 0);
    return c;
}

HudCall hudEmpty(uint16_t field) {
    return fieldCall(kHudEmpty, field);
}

HudCall hudSize(uint16_t field, bool handleAlone) {
    return handleAlone ? fieldCall(kHudSize, field) : fieldByteCall(kHudSize, field, 1);
}

std::vector<HudShape> hudPicture(int direction, uint16_t w, uint16_t h, int exitDegrees) {
    std::vector<HudShape> shapes;
    Glyph g;
    bool left;
    if (!glyphFor(direction, exitDegrees, g, left) || w < 2 || h < 2) {
        return shapes;
    }
    // The part of the field left clear of the shade on the right, as seen on the 6WA (176 x 126: x 42-162, y 6-124).
    const double x0 = w * 0.24, x1 = w * 0.92, y0 = h * 0.05, y1 = h * 0.98;
    const double side = std::min(x1 - x0, y1 - y0);
    const double ox = x0 + (x1 - x0 - side) / 2, oy = y0 + (y1 - y0 - side) / 2;
    for (size_t i = 0; i < g.size(); ++i) {
        HudShape s;
        s.colour = g[i].colour;
        for (size_t k = 0; k < g[i].poly.size(); ++k) {
            const double x = left ? 100.0 - g[i].poly[k].x : g[i].poly[k].x;
            const double y = g[i].poly[k].y;
            HudPoint p;
            p.x = static_cast<int16_t>(std::lround(clampTo(ox + x * side / 100.0, w - 1)));
            p.y = static_cast<int16_t>(std::lround(clampTo(oy + y * side / 100.0, h - 1)));
            s.points.push_back(p);
        }
        // One winding for every polygon, clockwise on the screen, as the stock arrows are listed (a mirror reverses).
        long area = 0;
        for (size_t k = 0; k < s.points.size(); ++k) {
            const HudPoint &a = s.points[k], &b = s.points[(k + 1) % s.points.size()];
            area += static_cast<long>(a.x) * b.y - static_cast<long>(b.x) * a.y;
        }
        if (area < 0) {
            std::reverse(s.points.begin(), s.points.end());
        }
        shapes.push_back(s);
    }
    return shapes;
}

bool convex(const std::vector<HudPoint>& points) {
    const size_t n = points.size();
    if (n < 3) {
        return false;
    }
    int sign = 0;
    for (size_t i = 0; i < n; ++i) {
        const HudPoint &a = points[i], &b = points[(i + 1) % n], &c = points[(i + 2) % n];
        const long cross = static_cast<long>(b.x - a.x) * (c.y - b.y) - static_cast<long>(b.y - a.y) * (c.x - b.x);
        const int s = cross > 0 ? 1 : cross < 0 ? -1 : 0;
        if (s && sign && s != sign) {
            return false;
        }
        sign = s ? s : sign;
    }
    return sign != 0;
}

void pictureCalls(const std::vector<HudShape>& shapes, uint16_t buffer, HudCalls& out) {
    out.push_back(hudEmpty(buffer));
    out.push_back(fieldByteCall(kHudLine, buffer, 0));
    int colour = -1;
    for (size_t i = 0; i < shapes.size(); ++i) {
        if (shapes[i].colour != colour) {
            colour = shapes[i].colour;
            out.push_back(fieldByteCall(kHudColour, buffer, shapes[i].colour));
        }
        HudCall c = fieldCall(kHudPolygon, buffer);
        put16(c.data, static_cast<uint16_t>(i));
        c.data.push_back(3);  // filled
        c.data.push_back(static_cast<uint8_t>(shapes[i].points.size()));
        for (size_t k = 0; k < shapes[i].points.size(); ++k) {
            put16(c.data, static_cast<uint16_t>(shapes[i].points[k].x));
            put16(c.data, static_cast<uint16_t>(shapes[i].points[k].y));
        }
        out.push_back(c);
    }
}

void viewCalls(const HudView& view, const HudView* shown, const HudLayout& layout, FieldSize picture, uint16_t& visible,
               HudCalls& out) {
    if (!shown || !shown->samePicture(view)) {
        const uint16_t hidden = visible == layout.pictureA ? layout.pictureB : layout.pictureA;
        pictureCalls(hudPicture(view.direction, picture.w, picture.h, view.exitDegrees), hidden, out);
        out.push_back(hudSwap(visible, hidden));
        out.push_back(hudEmpty(visible));
        visible = hidden;
    }
    const uint16_t texts[] = {layout.street, layout.distance, layout.unit};
    const std::string* values[] = {&view.street, &view.distance, &view.unit};
    const std::string* before[] = {shown ? &shown->street : nullptr, shown ? &shown->distance : nullptr,
                                   shown ? &shown->unit : nullptr};
    if (!shown && layout.frame && layout.frameFirst) {
        out.push_back(hudShow(layout.frame, true));
    }
    for (int i = 0; i < 3 && !shown; ++i) {
        if (texts[i]) {
            out.push_back(hudShow(texts[i], true));
        }
    }
    for (int i = 0; i < 3; ++i) {
        if (texts[i] && (!shown || *before[i] != *values[i])) {
            out.push_back(hudText(texts[i], *values[i]));
        }
    }
    if (!shown && layout.frame && !layout.frameFirst) {
        out.push_back(hudShow(layout.frame, true));
    }
}

void clearCalls(const HudLayout& layout, HudCalls& out) {
    if (layout.frame && !layout.frameFirst) {
        out.push_back(hudShow(layout.frame, false));
    }
    out.push_back(hudEmpty(layout.pictureA));
    out.push_back(hudEmpty(layout.pictureB));
    const uint16_t texts[] = {layout.street, layout.distance, layout.unit};
    for (int i = 0; i < 3; ++i) {
        if (texts[i]) {
            out.push_back(hudText(texts[i], ""));
        }
    }
    if (layout.frame && layout.frameFirst) {
        out.push_back(hudShow(layout.frame, false));
    }
}

// ---- what to show ----

HudPresenter::HudPresenter(const GuideSettings& settings)
    : settings_(settings),
      showing_(false),
      ringExit_(0),
      ringDirection_(0),
      onRing_(false),
      gapOn_(false),
      noDistanceOn_(false),
      gapAt_(0),
      noDistanceAt_(0),
      distanceAt_(0) {}

void HudPresenter::hide() {
    zero_.forget();
    showing_ = false;
    gapOn_ = false;
    noDistanceOn_ = false;
}

void HudPresenter::reset() {
    hide();
    ringExit_ = 0;
}

// Where the roundabout's exit is: what the phone says, else, on the step that leaves the ring, what it said on the way
// in. That step for another road is another exit.
int HudPresenter::exitPlace(const Maneuver& m) {
    const int said = roundaboutExitDegrees(m), direction = clusterDirection(m.type);
    if (said || !leavesRoundabout(m.type)) {
        ringExit_ = said;
        ringDirection_ = direction;
        onRing_ = false;
        return said;
    }
    if (!ringExit_ || ringDirection_ != direction || (onRing_ && ringRoad_ != m.road)) {
        ringExit_ = 0;
        return kLeaveRing;
    }
    onRing_ = true;
    ringRoad_ = m.road;
    return ringExit_;
}

bool HudPresenter::step(const Maneuver* next, double now, HudView& view) {
    if (!next) {
        ringExit_ = 0;  // a new route may leave the ring elsewhere
        if (!showing_) {
            return false;
        }
        if (!gapOn_) {
            gapOn_ = true;
            gapAt_ = now;
        }
        if (now - gapAt_ >= settings_.graceS) {
            reset();
            return false;
        }
        view = view_;
        return true;
    }
    gapOn_ = false;
    Maneuver m = *next;
    const int exitDegrees = exitPlace(m);
    if (zero_.holds(m, now, settings_.firstDistanceS)) {
        view = view_;
        return showing_;  // what shows stays
    }
    double metres;
    if (settings_.approachMiles > 0 && metresToManeuver(m, metres)) {
        const bool same = showing_ && m.sameTurn(turn_);
        if (metres > settings_.approachMiles * kMetresPerMile * (same ? settings_.hysteresis : 1.0)) {
            hide();
            return false;
        }
    }
    const bool sameTurn = showing_ && m.sameTurn(turn_);
    if (m.distanceText.empty() && sameTurn && !turn_.distanceText.empty()) {
        m.distanceText = turn_.distanceText;  // keep the last distance
        m.distanceUnit = turn_.distanceUnit;
        m.hasMetres = turn_.hasMetres;
        m.metres = turn_.metres;
    }
    HudView v;
    v.direction = clusterDirection(m.type);
    v.exitDegrees = exitDegrees;
    if (m.distanceText.empty()) {
        if (!noDistanceOn_) {
            noDistanceOn_ = true;
            noDistanceAt_ = now;
        }
        if (!showing_ && now - noDistanceAt_ < settings_.firstDistanceS) {
            return false;
        }
        v.distance = "-";
    } else {
        noDistanceOn_ = false;
        std::string text;
        int unit = m.distanceUnit;
        if (clusterUnit(m.distanceUnit) == kNoClusterUnit && m.hasMetres) {
            metric(static_cast<double>(m.metres), text, unit);  // a unit the phone did not give: metric
            m.distanceText = text;
            m.distanceUnit = unit;
        }
        shortDistance(m, kDistanceChars, text, unit);
        v.distance = text;
        if (text != "-" && clusterUnit(unit) != kNoClusterUnit) {
            v.unit = clusterUnitName(clusterUnit(unit));
        }
    }
    const int exit = roundaboutExit(m);
    v.street = m.road;
    if (exit > 0) {  // in iDrive's language of this moment: a change rewrites the street field at the next step
        const std::string label = exitLabel(exit, idriveLanguage());
        v.street = m.road.empty() ? label : label + " - " + m.road;
    }
    v.street = utf8Prefix(v.street, kStreetChars);
    // The distance changes at most every distanceEveryS on the same maneuver.
    if (showing_ && v.samePicture(view_) && v.street == view_.street && v.distance != view_.distance &&
        now - distanceAt_ < settings_.distanceEveryS) {
        v.distance = view_.distance;
        v.unit = view_.unit;
    }
    if (!showing_ || v.distance != view_.distance) {
        distanceAt_ = now;
    }
    view_ = v;
    turn_ = m;
    showing_ = true;
    view = v;
    return true;
}

// ---- the Ethernet KOMBI's neighbour entry ----

bool arpHasNeighbour(const std::string& table, const std::string& ip) {
    size_t pos = table.find('\n');  // past the header line
    while (pos != std::string::npos && pos + 1 < table.size()) {
        const size_t end = table.find('\n', pos + 1);
        const std::string line = table.substr(pos + 1, end == std::string::npos ? std::string::npos : end - pos - 1);
        pos = end;
        char addr[64], type[16], flags[16], mac[32];
        if (sscanf(line.c_str(), "%63s %15s %15s %31s", addr, type, flags, mac) != 4 || ip != addr) {
            continue;
        }
        const unsigned long f = strtoul(flags, nullptr, 16);
        if ((f & 0x2) && strcmp(mac, "00:00:00:00:00:00") != 0) {
            return true;
        }
    }
    return false;
}

bool ethernetNeighbour(const std::string& ip) {
    FILE* f = fopen("/proc/net/arp", "r");
    if (!f) {
        return false;
    }
    std::string table;
    char buf[1024];
    size_t n;
    while ((n = fread(buf, 1, sizeof(buf), f)) > 0 && table.size() < 65536) {
        table.append(buf, n);
    }
    fclose(f);
    return arpHasNeighbour(table, ip);
}

// ---- the calls, on the controller reader's thread ----

MostHudConfig::MostHudConfig()
    : markerFile(evo::contract::kKombiMostShown),
      offFile(evo::contract::kKombiOff),
      createFile(evo::contract::kKombiMostCreate),
      layoutFile(evo::contract::kKombiMostLayout),
      clusterAddress("160.48.199.96"),
      navigationFile(evo::contract::kNavigationFile),
      ethernetFirstS(5.0),
      trial(true) {}

MostHud::MostHud(const MostHudConfig& config)
    : config_(config),
      messages_(0),
      generation_(0),
      bmw_(false),
      ethernet_(false),
      fieldsReady_(false),
      clock_(0),
      started_(false),
      navigationVariant_(-1),
      startedAt_(0),
      inputsAt_(0),
      settingAt_(0),
      arpAt_(0),
      messageAt_(0),
      wantSince_(0),
      seenMessages_(0),
      seenGeneration_(0),
      inboxRevision_(0),
      guiding_(false),
      settingOn_(false),
      arpSeen_(false),
      ethernetLogged_(false),
      allowed_(false),
      bmwNow_(false),
      has_(false),
      wantOn_(false),
      createOn_(false),
      presenter_(config.guide),
      phase_(kIdle),
      layoutVerified_(false),
      shadowed_(false),
      address_(0xFFFF),
      lookupTries_(0),
      lookupAt_(0),
      retryAt_(0),
      retryArmed_(false),
      registryIn_(false),
      trial_(kTry6wa),
      layout_(config.layout),
      sizesWaiting_(false),
      sizesAskedAt_(0),
      sizeTries_(0),
      sizeRefusals_(0),
      sizesAsked_(0),
      sizesUnavailable_(0),
      sizesTooLong_(0),
      navigationCalls_(false),
      canFlush_(false),
      packets_(false),
      hushed_(false),
      tells_(false),
      told_(false),
      retell_(false),
      toldAt_(0),
      tellings_(0),
      probe_(new ClusterProbe),
      probedTold_(false),
      probedBmw_(false),
      infoTold_(false),
      bmwSince_(0),
      learnedReady_(false),
      learnedTried_(false),
      sixWaFailed_(false),
      stretchChecks_(0),
      summaries_(0),
      remeasureDue_(false),
      remeasuring_(false),
      haveMovedTo_(false),
      remeasureAt_(0),
      remeasures_(0),
      lateSizes_(0),
      batch_(kNoBatch),
      batchFailed_(false),
      serial_(0),
      refused_(false),
      refusals_(0),
      slowAnswers_(0),
      lateAnswers_(0),
      lastSendAt_(0),
      sentOnce_(false),
      colourAt_(0),
      missed_(0),
      foreignUntil_(0),
      foreignActive_(false),
      foreignLogged_(false),
      shown_(false),
      unsure_(false),
      marked_(false),
      staleMarker_(false),
      firstAcked_(false),
      hiddenAt_(0),
      hiddenWaitMs_(kHiddenMs),
      restoredAt_(0),
      visible_(config.layout.pictureB),  // the stock navigation leaves the second buffer visible
      drawn_(0),
      registryGuidance_(false),
      guidanceCopy_(false),
      createStep_(0),
      createRegistryTries_(0),
      createAt_(0),
      createSentAt_(0),
      sessionEndedAt_(0),
      createTried_(false),
      createUndone_(false),
      sessionReleasePending_(false),
      sessionEnding_(false),
      registered_(false),
      packetCopies_(false),
      packetOpen_(false),
      cffPending_(false),
      cffAnswered_(false),
      haveCffLogged_(false),
      fieldsCreated_(false),
      unrecognizedFieldsLogged_(false),
      firstLookupDone_(false),
      tearing_(false),
      tearStep_(0),
      tearAt_(0),
      released_(0),
      releasesOk_(0),
      releasesRefused_(0),
      adopting_(false),
      retryAfterUndo_(false),
      createSent_(false),
      addsSent_(false),
      channel_(0),
      createdLayout_(config.layout),
      createsLogged_(0),
      sendFailures_(0),
      flushFailures_(0),
      cffLogged_(0) {
    memset(createdId_, 0, sizeof(createdId_));
    memset(createdState_, 0, sizeof(createdState_));
    memset(addState_, 0, sizeof(addState_));
    pthread_mutex_init(&mu_, nullptr);
    memset(&keptPicture_, 0, sizeof(keptPicture_));
    memset(&drawnPicture_, 0, sizeof(drawnPicture_));
    memset(&pendingPicture_, 0, sizeof(pendingPicture_));
    staleMarker_ = access(config_.markerFile.c_str(), F_OK) == 0;
    marked_ = staleMarker_;
}

MostHud::~MostHud() {
    pthread_mutex_destroy(&mu_);
}

void MostHud::onNavStatus(uint16_t id, const uint8_t* body, size_t size, void* hud) {
    MostHud* h = static_cast<MostHud*>(hud);
    if (!h) {
        return;
    }
    pthread_mutex_lock(&h->mu_);
    if (h->inbox_.keep(id, body ? body : reinterpret_cast<const uint8_t*>(""), body ? size : 0)) {
        ++h->messages_;
    }
    pthread_mutex_unlock(&h->mu_);
}

void MostHud::onSessionEnded() {
    pthread_mutex_lock(&mu_);
    inbox_.clear();
    ++generation_;
    pthread_mutex_unlock(&mu_);
}

// The setting, the Ethernet KOMBI, the BMW navigation and the phone's next maneuver, every 250 ms.
void MostHud::readInputs(uint32_t now) {
    if (started_ && now - inputsAt_ < 250) {
        return;
    }
    inputsAt_ = now;
    if (!started_) {
        started_ = true;
        startedAt_ = now;
        settingAt_ = now - 1000;
        arpAt_ = now - 10000;
        messageAt_ = now;
        navigationVariant_ = codedNavigationVariant(config_.navigationFile);
        loadKept();
    }
    // The messages are copied and read again only when one came in, not on every look.
    pthread_mutex_lock(&mu_);
    const bool newMessages = inbox_.revision() != inboxRevision_;
    NavInbox inbox;
    if (newMessages) {
        inbox = inbox_;
        inboxRevision_ = inbox_.revision();
    }
    const unsigned messages = messages_, generation = generation_;
    pthread_mutex_unlock(&mu_);
    if (newMessages) {
        guiding_ = inbox.guiding() && inbox.nextManeuver(next_);
    }
    if (generation != seenGeneration_) {
        seenGeneration_ = generation;
        presenter_.reset();
        createTried_ = false;        // a creation that failed is tried again once per session
        retryAfterUndo_ = tearing_;  // a session that starts during an undo tries once it is over
        if (!tearing_ && (fieldsCreated_ || phase_ == kCreate || registered_ || packetOpen_ || packetCopies_)) {
            sessionReleasePending_ = true;
            sessionEndedAt_ = now;
        } else if (phase_ == kAbsent && createUndone_ && address_ != 0xFFFF && !tearing_) {
            createUndone_ = false;
            lookupTries_ = 0;
            retryArmed_ = false;
            sixWaFailed_ = false;
            phase_ = kIdle;  // looked up again once Android Auto guides
        } else if (phase_ == kStopped) {
            missed_ = 0;
            // The last session's calls no longer count against this one.
            givenUp_.insert(givenUp_.end(), waiting_.begin(), waiting_.end());
            waiting_.clear();
            if (layoutVerified_) {
                phase_ = kReady;
                ELOG(kTag, "new Android Auto session: the cluster may be drawn on again");
            } else {
                phase_ = kSizes;
                sizeTries_ = 0;
                packets_ = false;
                retryArmed_ = false;
                sizesWaiting_ = false;
                if (!tells_) {  // otherwise checkSizes() asks, once the cluster was told of the guidance
                    askSizes(false);
                }
                ELOG(kTag, "new Android Auto session: reading the cluster's fields' sizes again");
            }
        }
    }
    if (guiding_ && sessionReleasePending_) {
        sessionReleasePending_ = false;
        if (phase_ == kStopped) {
            missed_ = 0;
            givenUp_.insert(givenUp_.end(), waiting_.begin(), waiting_.end());
            waiting_.clear();
            if (layoutVerified_) {
                phase_ = kReady;
            }
        }
    }
    if (messages != seenMessages_) {
        seenMessages_ = messages;
        messageAt_ = now;
    }
    if (now - settingAt_ >= 1000) {
        settingAt_ = now;
        settingOn_ = access(config_.offFile.c_str(), F_OK) != 0;
        createOn_ = access(config_.createFile.c_str(), F_OK) == 0;
    }
    const bool ethernet = ethernet_;
    if (ethernet && !ethernetLogged_) {
        ethernetLogged_ = true;
        ELOG(kTag, "the Ethernet KOMBI took an arrow: the MOST cluster is left alone");
    }
    if (!ethernet && now - arpAt_ >= 10000) {
        arpAt_ = now;
        const bool seen = ethernetNeighbour(config_.clusterAddress);
        if (seen != arpSeen_) {
            ELOG(kTag, "KOMBI %s %s the neighbour table: the MOST cluster is %s", config_.clusterAddress.c_str(),
                 seen ? "in" : "no longer in", seen ? "left alone" : "allowed again");
        }
        arpSeen_ = seen;
    }
    allowed_ = settingOn_ && !ethernet && !arpSeen_;
    bmwNow_ = bmw_;
    const Maneuver* shown = nullptr;
    if (guiding_ && now - messageAt_ <= config_.guide.staleS * 1000) {
        shown = &next_;
    }
    if (allowed_ && !bmwNow_) {
        has_ = presenter_.step(shown, now / 1000.0, view_);
    } else {
        presenter_.reset();
        has_ = false;
    }
    // The MOST registry only after the guidance wanted a picture for a while: the Ethernet KOMBI's chance first.
    const bool wanting = (has_ || staleMarker_) && allowed_ && !bmwNow_;
    if (wanting && !wantOn_) {
        wantSince_ = now;
    }
    wantOn_ = wanting;
}

bool MostHud::wants(const VmostMsgView& m) const {
    return m.fblock == kHudFblock || (m.fblock == kRegistryFblock && m.fkt == kRegistryFkt) ||
           (m.fblock == kGuidanceFblock && m.fkt == kGuidanceMovedFkt);
}

namespace {

bool sameCall(const HudCall& c, const VmostMsgView& m) {
    return c.fkt == m.fkt && c.data.size() == m.len && (m.len == 0 || memcmp(c.data.data(), m.data, m.len) == 0);
}

}  // namespace

bool MostHud::ours(const VmostMsgView& m, uint32_t now) const {
    for (size_t i = 0; i < waiting_.size(); ++i) {
        if (sameCall(waiting_[i].call, m)) {
            return true;
        }
    }
    for (size_t i = 0; i < recent_.size(); ++i) {
        const Sent& s = recent_[i];
        if (sameCall(s.call, m) && (now - s.at <= kEchoMs || (s.answered && now - s.answeredAt <= kEchoMs))) {
            return true;
        }
    }
    return false;
}

// The oldest call of the answer's function, of its field when the answer starts with one of theirs.
bool MostHud::takeAnswer(std::deque<Waiting>& list, const VmostMsgView& m, Waiting& out) {
    size_t pick = list.size();
    for (size_t i = 0; i < list.size(); ++i) {
        const HudCall& c = list[i].call;
        if (c.fkt != m.fkt) {
            continue;
        }
        if (m.len >= 2 && c.data.size() >= 2 && memcmp(c.data.data(), m.data, 2) == 0) {
            pick = i;
            break;
        }
        if (pick == list.size()) {
            pick = i;
        }
    }
    if (pick == list.size()) {
        return false;
    }
    out = list[pick];
    list.erase(list.begin() + static_cast<long>(pick));
    return true;
}

// An answer that belongs to none of our calls, once per function and operation: its first bytes, a text's never.
void MostHud::oddAnswer(const VmostMsgView& m, const char* what) {
    const uint32_t kind = (static_cast<uint32_t>(m.fkt) << 8) | (m.op & 0xFF);
    if (std::find(oddLogged_.begin(), oddLogged_.end(), kind) != oddLogged_.end() || oddLogged_.size() >= kOddLogged) {
        return;
    }
    oddLogged_.push_back(kind);
    const size_t shown = std::min<size_t>(m.data ? m.len : 0, m.fkt == kHudText ? 2 : kOddBytes);
    char bytes[3 * kOddBytes + 1] = "";
    for (size_t i = 0; i < shown; ++i) {
        snprintf(bytes + 3 * i, 4, " %02x", m.data[i]);
    }
    ELOG(kTag, "%s: function 0x%03x, operation 0x%x, from 0x%04x, %u bytes%s%s%s (once per function and operation)",
         what, m.fkt, m.op, m.addr, m.len, shown ? ":" : "", bytes,
         m.fkt == kHudText && m.len > shown ? " (its text not logged)"
         : m.len > shown                    ? " ..."
                                            : "");
}

// The cluster hid the frame or a text we show, and no call of ours about that field waits for its answer: another
// client's, in a car the BMW navigation. The answer repeats the call's parameters: the field, 0.
bool MostHud::hidesOurs(const VmostMsgView& m) const {
    if (m.fkt != kHudShow || m.op != kMostOpResultAck || m.len < 3 || m.data[2] != 0) {
        return false;
    }
    const uint16_t field = get16(m.data);
    if (!field ||
        (field != layout_.frame && field != layout_.street && field != layout_.distance && field != layout_.unit)) {
        return false;
    }
    const std::deque<Waiting>* const lists[] = {&waiting_, &givenUp_};
    for (int k = 0; k < 2; ++k) {
        for (size_t i = 0; i < lists[k]->size(); ++i) {
            const HudCall& c = (*lists[k])[i].call;
            if (c.fkt == kHudShow && c.data.size() >= 2 && get16(c.data.data()) == field) {
                return false;
            }
        }
    }
    return true;
}

// An answer to one of our drawing calls, waiting or given up on; any other (another client's, an unexpected one) is
// only logged, unless it hid the picture.
void MostHud::onAnswer(const VmostMsgView& m, uint32_t now) {
    Waiting w;
    bool late = false;
    const bool error = m.op == kMostOpErrorAck || m.op == kMostOpError;
    if (error && navigationCalls_ && m.fkt == kHudColour && colourAt_ && now - colourAt_ < kAnswerMs) {
        onRefused(m);  // ours, though nothing waits for it
        return;
    }
    if (hidesOurs(m)) {
        if (!hiddenAt_) {
            const bool insists = restoredAt_ && now - restoredAt_ < kInsistsMs;
            hiddenWaitMs_ = insists ? std::min(2 * hiddenWaitMs_, kForeignMs) : kHiddenMs;
        }
        hiddenAt_ = now ? now : 1;
        oddAnswer(m, "another program hid the guidance");
        return;
    }
    if (!takeAnswer(waiting_, m, w)) {
        if (!takeAnswer(givenUp_, m, w)) {
            oddAnswer(m, "an answer to no call of ours");
            return;
        }
        late = true;
    }
    for (size_t i = 0; i < recent_.size(); ++i) {
        if (recent_[i].serial == w.serial) {
            recent_[i].answered = true;
            recent_[i].answeredAt = now;
        }
    }
    const unsigned after = static_cast<unsigned>(now - w.at);
    if (late) {
        if (++lateAnswers_ <= kSlowLogged) {
            ELOG(kTag, "the cluster answered function 0x%03x after %u ms, once given up on (%u such answers)", m.fkt,
                 after, lateAnswers_);
        }
    } else if (after > kSlowMs && ++slowAnswers_ <= kSlowLogged) {
        ELOG(kTag,
             "the cluster answered function 0x%03x after %u ms: slow, as a cold cluster is for minutes after an "
             "iDrive start (%u slow answers)",
             m.fkt, after, slowAnswers_);
    }
    if (error) {
        onRefused(m);
    } else {
        missed_ = 0;  // it is there
    }
}

void MostHud::onRefused(const VmostMsgView& m) {
    refused_ = true;
    ++refusals_;
    ELOG(kTag, "the cluster refused function 0x%03x (operation 0x%x, error %02x %02x)", m.fkt, m.op,
         m.len > 0 ? m.data[0] : 0, m.len > 1 ? m.data[1] : 0);
}

// Waiting calls without an answer for 10 s are missed; the answers still to come are recognised for a while.
void MostHud::expire(uint32_t now) {
    while (!waiting_.empty() && now - waiting_.front().at >= kAnswerMs) {
        const Waiting w = waiting_.front();
        waiting_.pop_front();
        givenUp_.push_back(w);
        if (++missed_ == 1) {
            ELOG(kTag, "no answer to function 0x%03x within %u s", w.call.fkt, kAnswerMs / 1000);
        }
    }
    while (!givenUp_.empty() && (now - givenUp_.front().at >= kGivenUpMs || givenUp_.size() > kRecentCalls)) {
        givenUp_.pop_front();
    }
}

void MostHud::onMessage(const VmostMsgView& m) {
    const uint32_t now = clock_;
    if (m.fblock == kRegistryFblock) {
        if ((phase_ == kLookup || phase_ == kCreate) && m.fkt == kRegistryFkt && m.op == kMostOpStatus) {
            registry_.assign(m.data, m.data + m.len);
            registryIn_ = true;
        }
        return;
    }
    if (m.fblock == kGuidanceFblock) {
        // The offer to our 52/00: from the cluster's own address and instance only, answered on the next tick.
        if (registered_ && m.fkt == kGuidanceMovedFkt && m.op == kMostOpStartResult && m.addr == address_ &&
            m.inst == kGuidanceInstance) {
            cffData_.assign(m.data, m.data + m.len);
            cffPending_ = true;
            if (offerAccepted(m.data, m.len)) {
                onGuidanceMoved(m);
            }
            return;
        }
        if (phase_ != kCreate) {
            onGuidanceMoved(m);
        }
        return;
    }
    if (probe_->onMessage(m)) {
        return;
    }
    const bool answer = m.op == kMostOpResultAck || m.op == kMostOpErrorAck || m.op == kMostOpError;
    if (m.fkt == kHudCreate && answer && createSent_ && m.inst == kHudInstance) {
        // An object created (its sender handle, then the ID the cluster gave), or refused; late ones too: teardown()
        // releases whatever is created once it is not wanted.
        const uint16_t handle = m.len >= 2 ? get16(m.data) : 0;
        for (size_t i = 0; i < kHudFields; ++i) {
            if (handle != kCreateHandles[i] || createdState_[i] != kObjSent) {
                continue;
            }
            if (m.op == kMostOpResultAck && m.len >= 4) {
                createdId_[i] = get16(m.data + 2);
                createdState_[i] = kObjCreated;
            } else if (m.op != kMostOpResultAck) {
                createdState_[i] = kObjRefused;
            }
            break;
        }
        return;
    }
    if (m.fkt == kHudFrameAdd && answer && addsSent_ && m.inst == kHudInstance) {
        // An object added to the frame: the answer echoes [frame][child]...; a refusal, the oldest add still waiting.
        for (size_t i = 1; i < kHudFields; ++i) {
            if (addState_[i] != kObjSent) {
                continue;
            }
            if (m.op != kMostOpResultAck) {
                addState_[i] = kObjRefused;
                break;
            }
            if (m.len >= 4 && get16(m.data) == createdId_[0] && get16(m.data + 2) == createdId_[i]) {
                addState_[i] = kObjCreated;
                break;
            }
        }
        return;
    }
    if (m.fkt == kHudRelease && answer && (createSent_ || adopting_ || fieldsCreated_ || released_)) {
        ++(m.op == kMostOpResultAck ? releasesOk_ : releasesRefused_);  // counted in the undo's line, not waited for
        return;
    }
    if (m.inst != kHudInstance) {
        return;
    }
    if (m.fkt == kHudSize && (m.op == kMostOpResultAck || m.op == kMostOpStatus)) {
        // A size is taken whenever it comes, whoever asked: a cold cluster answers seconds late, and the BMW
        // navigation's sizes are the ones its fields have.
        uint16_t field;
        FieldSize size;
        if (fieldSize(m.data, m.len, &field, &size) && field >= 1) {
            observer_.onSize(field, size);
            Measured* s = measure(field);
            if (s) {
                s->size = size;
                s->in = true;
                s->ever = true;
                if (s->askedAt && now - s->askedAt > kSlowMs) {
                    ++lateSizes_;
                }
            }
        } else {
            oddAnswer(m, "a size answer too short to read");
        }
        return;
    }
    // A request: a copy of ours, or another client drawing. In a car the copies bring no other client's request: the
    // BMW navigation's go out as 0x300 batches, and copies only get reports (kombi_most.hpp).
    if (m.op <= 8) {
        if (ours(m, now)) {
            return;
        }
        observer_.onCall(m.fkt, m.data, m.len, now);
        if (drawingFunction(m.fkt)) {
            if (!foreignLogged_) {
                ELOG(kTag,
                     "another client draws on the cluster (address 0x%04x, function 0x%03x): Android Auto's picture "
                     "gives way",
                     m.addr, m.fkt);
                foreignLogged_ = true;
            }
            foreignUntil_ = now + kForeignMs;
            foreignActive_ = true;
        }
        return;
    }
    if (m.fkt == kHudSize && (m.op == kMostOpErrorAck || m.op == kMostOpError)) {
        // Size reads are not waited for: a refusal is counted for the judgement, and said once.
        ++sizeRefusals_;
        // The error comes after the field's handle, or alone when the cluster refused the call's length.
        const uint8_t error = m.len >= 3 ? m.data[2] : m.len == 1 ? m.data[0] : 0;
        sizesUnavailable_ += error == kUnavailable ? 1 : 0;
        sizesTooLong_ += error == kWrongLength ? 1 : 0;
        oddAnswer(m, "a size read refused");
        return;
    }
    if (m.op == kMostOpResultAck || m.op == kMostOpStatus || m.op == kMostOpErrorAck || m.op == kMostOpError) {
        onAnswer(m, now);
    } else {
        oddAnswer(m, "an answer of an unexpected kind");
    }
}

// After a call left unanswered, one at a time until an answer comes back.
size_t MostHud::room() const {
    const size_t most = missed_ > 0 ? 1 : kWaitingMax;
    return waiting_.size() < most ? most - waiting_.size() : 0;
}

int MostHud::dueInMs(uint32_t nowMs) const {
    if (refused_ || (batch_ != kNoBatch && queue_.empty() && waiting_.empty())) {
        return 0;
    }
    int32_t due = probe_->running() ? 50 : 100;
    if (!queue_.empty() && room() > 0) {
        due = sentOnce_ ? std::min(due, static_cast<int32_t>(lastSendAt_ + kGapMs - nowMs)) : 0;
    }
    if (!waiting_.empty()) {
        due = std::min(due, static_cast<int32_t>(waiting_.front().at + kAnswerMs - nowMs));
    }
    return due > 0 ? due : 0;
}

void MostHud::tick(uint32_t now, VmostPort& port) {
    clock_ = now;
    readInputs(now);
    expire(now);
    learn(now);
    if (tells_) {
        tellCluster(now, port);
    }
    if (config_.trial) {
        probeSilent(now, port);
    }
    if (cffPending_) {
        cffPending_ = false;
        if (registered_) {
            // Result [00] when accepted, [01] when the offer's display selection is 4 or more (as the navigation
            // answers).
            const bool accept = offerAccepted(cffData_);
            if ((!haveCffLogged_ || cffData_ != lastCffLogged_) && cffLogged_ < kCffLogged) {
                ++cffLogged_;
                lastCffLogged_ = cffData_;
                haveCffLogged_ = true;
                const size_t shown = std::min<size_t>(cffData_.size(), 16);
                char bytes[3 * 16 + 1] = "";
                for (size_t i = 0; i < shown; ++i) {
                    snprintf(bytes + 3 * i, 4, " %02x", cffData_[i]);
                }
                ELOG(kTag, "0xCFF offer while 52/00 is ours: %u bytes%s%s (%s)%s",
                     static_cast<unsigned>(cffData_.size()), shown ? ":" : "", bytes,
                     accept ? "accepted [00]" : "refused [01]",
                     cffLogged_ == kCffLogged ? "; not logged again this run" : "");
            }
            const std::vector<uint8_t> reply(1, accept ? 0x00 : 0x01);
            if (sendTo(port, address_, kGuidanceFblock, kGuidanceInstance, kGuidanceMovedFkt, kMostOpStatus, reply,
                       0) == 0 &&
                accept) {
                cffAnswered_ = true;
            }
        }
    }
    if ((!settingOn_ || !createOn_) && started_ && (fieldsCreated_ || phase_ == kCreate) && !tearing_) {
        // kombi-off turns everything off, and the menu's box unticked the creation: what was created goes, as it does
        // at the service's stop.
        sessionReleasePending_ = false;
        sessionEnding_ = false;
        queue_.clear();
        givenUp_.insert(givenUp_.end(), waiting_.begin(), waiting_.end());  // a batch under way ends here
        waiting_.clear();
        batch_ = kNoBatch;
        batchFailed_ = false;
        shown_ = false;
        unsure_ = false;
        layoutVerified_ = false;
        undoCreate(settingOn_ ? "removed: the menu's box was unticked" : "removed: the arrows were turned off");
        layout_ = config_.layout;
        phase_ = kAbsent;
    }
    if (sessionReleasePending_ && now - sessionEndedAt_ >= kSessionReleaseGraceMs) {
        sessionReleasePending_ = false;
        sessionEnding_ = true;
    }
    if (sessionEnding_) {
        if (tearing_ || (!fieldsCreated_ && phase_ != kCreate && !registered_ && !packetOpen_ && !packetCopies_)) {
            sessionEnding_ = false;
            retryAfterUndo_ = retryAfterUndo_ || (tearing_ && settingOn_);
        } else if (phase_ != kReady ||
                   (!shown_ && !unsure_ && queue_.empty() && waiting_.empty() && batch_ == kNoBatch)) {
            sessionEnding_ = false;
            queue_.clear();
            givenUp_.insert(givenUp_.end(), waiting_.begin(), waiting_.end());
            waiting_.clear();
            batch_ = kNoBatch;
            batchFailed_ = false;
            sizesWaiting_ = false;
            missed_ = 0;
            adopting_ = false;
            undoCreate("removed: the Android Auto session ended");
            layout_ = config_.layout;
            layoutVerified_ = false;
            retryAfterUndo_ = true;
            phase_ = kAbsent;
        }
    }
    if (tearing_) {
        teardown(now, port);
    }
    // Size reads are not waited for: a size is taken whenever it comes, and checkSizes() judges them.
    if (refused_) {
        refused_ = false;
        batchFailed_ = true;
        queue_.clear();
        unsure_ = true;  // part of a picture may be up, or not cleared
        stop("the cluster refused a call");
        if (fieldsCreated_ && !tearing_) {
            // The cluster may have lost the fields (a restart of its own): undone, looked up again next session.
            sessionReleasePending_ = false;
            undoCreate("removed: the cluster refused a call");
            layout_ = config_.layout;
            layoutVerified_ = false;
            phase_ = kAbsent;
        }
    } else if (missed_ >= kMissedLimit) {
        batchFailed_ = true;
        queue_.clear();
        stop("five calls in a row without an answer");
    }
    if (!queue_.empty()) {
        if (room() > 0 && (!sentOnce_ || static_cast<int32_t>(now - lastSendAt_) >= static_cast<int32_t>(kGapMs))) {
            sendNext(now, port);
        }
        return;
    }
    if (!waiting_.empty()) {
        return;  // the batch's last answers
    }
    if (batch_ != kNoBatch) {
        endBatch();
        if (phase_ == kAbsent) {
            unshadow(port);
        }
    }
    switch (phase_) {
        case kIdle:
            // No copies before Android Auto guides, even on a car whose cluster is known: the BMW navigation's calls
            // would not show on them (kombi_most.hpp).
            if (wantOn_ && now - wantSince_ >= static_cast<uint32_t>(config_.ethernetFirstS * 1000) &&
                (!retryArmed_ || static_cast<int32_t>(now - retryAt_) >= 0)) {
                retryArmed_ = false;
                startLookup(now, port);
            }
            break;
        case kLookup:
            if (registryIn_) {
                onRegistry(now);
                if (phase_ == kAbsent) {
                    unshadow(port);
                }
            } else if (now - lookupAt_ >= kRegistryMs) {
                if (++lookupTries_ >= kLookupTries) {
                    ELOG(kTag, "the MOST registry never answered: no Android Auto picture on the cluster this run");
                    phase_ = kAbsent;
                    unshadow(port);
                } else {
                    ELOG(kTag, "the MOST registry did not answer: asked again in %u s", kRetryMs / 1000);
                    phase_ = kIdle;
                    retryAt_ = now + kRetryMs;
                    retryArmed_ = true;
                }
            }
            break;
        case kCreate:
            create(now, port);
            if (phase_ == kAbsent) {
                unshadow(port);
            }
            break;
        case kSizes:
            checkSizes(now);
            if (phase_ == kAbsent || phase_ == kIdle) {
                unshadow(port);
            }
            break;
        case kReady:
            decide(now);
            break;
        case kAbsent:
            // A layout deduced since (learn()) from another client's calls that reached the service: tried once they
            // stopped, the copies taken again. Only after a HUD_Terminal was found this run.
            if (address_ != 0xFFFF && learnedReady_ && !learnedTried_ && !giveWay(now)) {
                shadowAll(port);
                tryLearned();
            }
            break;
        case kStopped:
            break;
    }
}

void MostHud::shadowAll(VmostPort& port) {
    if (shadowed_) {
        return;
    }
    const int a = port.shadow(kRegistryFblock, kRegistryInstance, true);
    const int b = port.shadow(kHudFblock, kHudInstance, true);
    int c = 0;
    if (!registered_ && !guidanceCopy_) {  // never a copy of our own 52/00
        c = port.shadow(kGuidanceFblock, kGuidanceInstance, true);
        guidanceCopy_ = true;
    }
    if (!firstLookupDone_) {
        ELOG(kTag,
             "copies of the MOST registry, the cluster's guidance fields (82/00) and the navigation (52/00): %s (%d), "
             "%s (%d), %s (%d)",
             a == 0 ? "OK" : "refused", a, b == 0 ? "OK" : "refused", b, c == 0 ? "OK" : "refused", c);
    }
    shadowed_ = true;
    canFlush_ = port.canFlush();
}

// A cluster that waits for the navigation's word (tells_): told that a guidance is on while its fields are read, drawn
// on or shown, and that it is over once the picture is gone. While the BMW navigation guides, its own word stands.
void MostHud::tellCluster(uint32_t now, VmostPort& port) {
    if (bmwNow_) {
        told_ = false;
        return;
    }
    const bool on = (phase_ == kSizes && has_) ||
                    (phase_ == kReady && (has_ || shown_ || unsure_ || staleMarker_ || batch_ != kNoBatch));
    if (on == told_ && !(on && retell_)) {
        return;
    }
    retell_ = false;
    toldAt_ = now;
    const int rc = tell(on, port);
    const unsigned logged = config_.trial ? kTrialTellingsLogged : kTellingsLogged;
    if (++tellings_ <= logged) {
        ELOG(kTag, "the cluster told that a guidance is %s (52/00, function 0x%03x: %d, %s)%s", on ? "on" : "over",
             kGuidanceActiveFkt, on ? 1 : 0, rc == 0 ? "sent" : "refused",
             tellings_ == logged ? "; not logged again this run" : "");
    }
}

// Test builds: what a cluster silent to our reads answers at all, once after it was told of a guidance in vain, once
// while the BMW navigation guides. Only while the drawing code itself asks nothing.
void MostHud::probeSilent(uint32_t now, VmostPort& port) {
    if (!bmwNow_) {
        bmwSince_ = 0;
    } else if (!bmwSince_) {
        bmwSince_ = now ? now : 1;
    }
    if (probe_->running()) {
        probe_->tick(now, address_, canFlush_, port);
        return;
    }
    if (!tells_ || phase_ != kSizes || sizesWaiting_ || batch_ != kNoBatch || !queue_.empty() || !waiting_.empty()) {
        return;
    }
    if (bmwNow_) {
        if (!probedBmw_ && now - bmwSince_ >= kProbeBmwMs) {
            probedBmw_ = true;
            probe_->start("the BMW navigation guiding", now);
        }
    } else if (told_ && sizeTries_ > 0 && !probedTold_) {
        probedTold_ = true;
        probe_->start("told of a guidance", now);
    }
}

int MostHud::tell(bool on, VmostPort& port) {
    told_ = on;
    if (config_.trial && (on ? sizeTries_ > 0 : infoTold_)) {
        // From the second try on, in its other form too, from the instance the registry gives.
        for (size_t i = 0; i + 4 <= registry_.size(); i += 4) {
            if (registry_[i + 2] != kInfoFblock) {
                continue;
            }
            if (on != infoTold_) {
                ELOG(kTag, "trial: guidance %s said as NavigationInfo too (%02x/%02x, function 0x%03x)",
                     on ? "on" : "over", kInfoFblock, registry_[i + 3], kInfoGuidanceFkt);
            }
            infoTold_ = on;
            sendTo(port, address_, kInfoFblock, registry_[i + 3], kInfoGuidanceFkt, kMostOpStatus,
                   std::vector<uint8_t>(1, on ? 1 : 0), 0);
            break;
        }
    }
    return sendTo(port, address_, kGuidanceFblock, kGuidanceInstance, kGuidanceActiveFkt, kMostOpStatus,
                  std::vector<uint8_t>(1, on ? 1 : 0), 0);
}

bool MostHud::toldLongEnough(uint32_t now) const {
    return !tells_ || (told_ && now - toldAt_ >= kToldMs);
}

// The BMW navigation guides, or another client drew on the fields within 30 s: nothing is sent to the cluster.
bool MostHud::giveWay(uint32_t now) const {
    return bmwNow_ || static_cast<int32_t>(foreignUntil_ - now) > 0;
}

// Not known (no file, an older iDrive app) counts as a car with the navigation: as before.
bool MostHud::withoutNavigation() const {
    return navigationVariant_ >= 0 && !aa::factoryNavigation(navigationVariant_);
}

void MostHud::startLookup(uint32_t now, VmostPort& port) {
    shadowAll(port);
    static const uint8_t none[4] = {0, 0, 0, 0};
    VmostMsgOut m;
    memset(&m, 0, sizeof(m));
    m.addr = kRegistryAddress;
    m.fblock = kRegistryFblock;
    m.inst = kRegistryInstance;
    m.fkt = kRegistryFkt;
    m.op = kMostOpGet;
    m.data = none;
    const int rc = port.send(m);
    if (!firstLookupDone_) {
        ELOG(kTag,
             "looking for the cluster's guidance fields (HUD_Terminal 82/00) in the MOST registry: request %s (%d)",
             rc == 0 ? "sent" : "refused", rc);
    }
    registryIn_ = false;
    registry_.clear();
    lookupAt_ = now;
    phase_ = kLookup;
}

void MostHud::onRegistry(uint32_t now) {
    const unsigned devices = static_cast<unsigned>(registry_.size() / 4);
    uint16_t address;
    if (!registryAddress(registry_.data(), registry_.size(), kHudFblock, kHudInstance, &address)) {
        ELOG(kTag, "MOST registry: %u entries, no HUD_Terminal (82/00): no MOST cluster to draw on", devices);
        phase_ = kAbsent;
        if (staleMarker_) {
            mark(false);
            staleMarker_ = false;
        }
        return;
    }
    address_ = address;
    registryGuidance_ = hasGuidanceFblock(registry_);
    uint16_t hud;
    const bool separateHud = registryAddress(registry_.data(), registry_.size(), kHudFblock, 0x02, &hud);
    if (!firstLookupDone_) {
        ELOG(kTag, "MOST registry: %u entries; HUD_Terminal 82/00 at 0x%04x%s: reading its fields' sizes", devices,
             address_, separateHud ? " (a separate head-up display 82/02 too, left alone)" : "");
    }
    if (kept_.cluster != address_) {
        kept_.cluster = address_;  // written as older versions did; nothing here acts on it any more
        keep();
    }
    (void)now;
    if (learnedReady_ && !learnedTried_) {
        tryLearned();
    } else {
        try6wa();
    }
}

// The 6WA's fields (those created here, once they are): all six sizes read.
void MostHud::try6wa() {
    to6wa();
    sizeTries_ = 0;
    sizeRefusals_ = 0;
    askSizes(false);
    phase_ = kSizes;
}

void MostHud::to6wa() {
    trial_ = kTry6wa;
    layout_ = fieldsCreated_ ? createdLayout_ : config_.layout;
    layoutVerified_ = false;  // another set of fields: not drawn on, nothing to clear
    const HudLayout& l = layout_;
    const uint16_t fields[kHudFields] = {l.frame, l.street, l.distance, l.unit, l.pictureA, l.pictureB};
    reads_.assign(fields, fields + kHudFields);
}

// The fields of the kept layout (kombi_most_layout.hpp): the pictures' sizes read, the texts written under the frame.
void MostHud::tryLearned() {
    learnedTried_ = true;
    trial_ = kTryLearned;
    layoutVerified_ = false;
    layout_ = kept_.learned.layout;
    layout_.frameFirst = true;
    keptPicture_ = kept_.learned.picture;
    reads_.clear();
    reads_.push_back(layout_.pictureA);
    reads_.push_back(layout_.pictureB);
    sizeTries_ = 0;
    sizeRefusals_ = 0;
    ELOG(kTag, "fields kept in %s (%s): reading the pictures' sizes", config_.layoutFile.c_str(),
         describeLayout(kept_.learned).c_str());
    askSizes(false);
    phase_ = kSizes;
}

MostHud::Measured* MostHud::measure(uint16_t field) {
    for (size_t i = 0; i < measured_.size(); ++i) {
        if (measured_[i].field == field) {
            return &measured_[i];
        }
    }
    if (measured_.size() >= kMeasuredMax) {
        return nullptr;
    }
    Measured m;
    memset(&m, 0, sizeof(m));
    m.field = field;
    measured_.push_back(m);
    return &measured_.back();
}

const MostHud::Measured* MostHud::measured(uint16_t field) const {
    for (size_t i = 0; i < measured_.size(); ++i) {
        if (measured_[i].field == field) {
            return &measured_[i];
        }
    }
    return nullptr;
}

// The first picture's size as the cluster last gave it; the kept one while it never did.
FieldSize MostHud::picture() const {
    const Measured* a = measured(layout_.pictureA);
    return a && a->ever ? a->size : keptPicture_;
}

// The size reads, of every field tried or of those not answered yet.
void MostHud::askSizes(bool missingOnly) {
    HudCalls calls;
    sizesUnavailable_ = 0;
    sizesTooLong_ = 0;
    for (size_t i = 0; i < reads_.size(); ++i) {
        Measured* s = measure(reads_[i]);
        if (s && (!missingOnly || !s->in)) {
            s->in = false;
            calls.push_back(hudSize(reads_[i], navigationCalls_));
        }
    }
    sizesAsked_ = static_cast<unsigned>(calls.size());
    sizesWaiting_ = false;
    queue(kSizesBatch, calls);
}

bool MostHud::sizesComplete() const {
    for (size_t i = 0; i < reads_.size(); ++i) {
        const Measured* s = measured(reads_[i]);
        if (!s || !s->in) {
            return false;
        }
    }
    return true;
}

bool MostHud::packetsWorthTrying() const {
    return canFlush_ && !packets_ && trial_ == kTry6wa && sizesAsked_ > 0 && sizesUnavailable_ >= sizesAsked_ &&
           !withoutNavigation();
}

bool MostHud::navigationCallsWorthTrying() const {
    return !navigationCalls_ && sizesAsked_ > 0 && sizesTooLong_ >= sizesAsked_;
}

// After the reads: every size in, or 10 s gone, judges them; a judged failure asks again 30 s later, unless the fields
// are left to the BMW navigation by then. All refused for their length, or with 0x41: judged and asked again at once,
// in that navigation's form, or through the packetizer. A layout deduced meanwhile (learn()) is tried instead of the
// 6WA's. On a cluster told of a guidance (tells_), only once it was.
void MostHud::checkSizes(uint32_t now) {
    if (batch_ == kSizesBatch) {
        return;  // still asking
    }
    if (sizesWaiting_ && (sizesComplete() || packetsWorthTrying() || navigationCallsWorthTrying() ||
                          now - sizesAskedAt_ >= kSizeWaitMs)) {
        sizesWaiting_ = false;
        onSizes(now);
    } else if (!sizesWaiting_ && (!retryArmed_ || static_cast<int32_t>(now - retryAt_) >= 0) && !giveWay(now) &&
               toldLongEnough(now)) {
        retryArmed_ = false;
        if (trial_ == kTry6wa && learnedReady_ && !learnedTried_) {
            tryLearned();
        } else {
            askSizes(!sizesComplete());  // unusable sizes: all again; missing ones: those only
        }
    }
}

void MostHud::onSizes(uint32_t now) {
    if (navigationCallsWorthTrying()) {
        ELOG(kTag,
             "the cluster refused the size reads for their length (error 0x%02x): asked again now with the field's "
             "handle alone, as the BMW navigation asks",
             kWrongLength);
        navigationCalls_ = true;
        sizeRefusals_ = 0;
        // What it answers to that read is worth its own line.
        oddLogged_.erase(
            std::remove_if(oddLogged_.begin(), oddLogged_.end(), [](uint32_t kind) { return kind >> 8 == kHudSize; }),
            oddLogged_.end());
        retryAt_ = now;
        retryArmed_ = true;
        return;
    }
    if (trial_ == kTryLearned) {
        onLearnedSizes();
        return;
    }
    FieldSize s[kHudFields];
    unsigned in = 0;
    for (size_t i = 0; i < kHudFields; ++i) {
        const Measured* m = i < reads_.size() ? measured(reads_[i]) : nullptr;
        s[i] = m ? m->size : FieldSize{0, 0};
        in += m && m->in ? 1 : 0;
    }
    if (!firstLookupDone_) {
        ELOG(kTag,
             "fields: frame %ux%u, street %ux%u, distance %ux%u, unit %ux%u, pictures %ux%u and %ux%u (%u of %u read, "
             "%u late, %u refused)",
             s[0].w, s[0].h, s[1].w, s[1].h, s[2].w, s[2].h, s[3].w, s[3].h, s[4].w, s[4].h, s[5].w, s[5].h, in,
             static_cast<unsigned>(kHudFields), lateSizes_, sizeRefusals_);
    }
    std::string why;
    if (!sizesComplete()) {
        why = in > 0          ? "a size was not given"
              : sizeRefusals_ ? "the cluster refused the size reads"
                              : "the cluster did not answer the size reads";
    } else if (!layoutFits(s, &why)) {
        why = why.empty() ? "unknown" : why;
    }
    if (why.empty() && mayAdopt()) {
        // Without the BMW navigation the cluster has no such fields: an earlier run created them and kept their IDs
        // in kombi-most-layout. They show only while 52/00 is registered; released when the session ends or at stop.
        startCreate(now, true);
        return;
    }
    if (why.empty() && adoptCandidate()) {
        // A stale marker alone triggered the lookup on fields we created (they show nothing without 52/00): do not
        // register 52/00 without guidance, and do not draw on channel 0. Wait in kIdle until Android Auto guides.
        staleMarker_ = false;
        wantOn_ = false;
        mark(false);
        lookupTries_ = 0;
        sizeTries_ = 0;
        phase_ = kIdle;
        return;
    }
    if (why.empty() && !createOn_ && withoutNavigation() && !registryGuidance_ && !fieldsCreated_) {
        // An earlier run created them with the box ticked, or another program did: the cluster shows nothing on them
        // while nobody holds 52/00 (#381). Ticking the box restarts Android Auto, so this holds for the whole run.
        ELOG(kTag,
             "guidance fields answered on a car without BMW navigation (coding variant %d), the menu's box unticked: "
             "nothing sent to them",
             navigationVariant_);
        staleMarker_ = false;
        mark(false);
        phase_ = kAbsent;
        return;
    }
    if (why.empty()) {
        if (withoutNavigation() && !registryGuidance_ && !fieldsCreated_) {
            if (!unrecognizedFieldsLogged_) {
                unrecognizedFieldsLogged_ = true;
                ELOG(kTag,
                     "guidance fields answered on a car without BMW navigation (coding variant %d) and without "
                     "matching created= handles in kombi-most-layout: using channel 0 without 52/00",
                     navigationVariant_);
            }
        } else if (!firstLookupDone_) {
            ELOG(kTag, "guidance fields ready: Android Auto's next maneuver goes to the cluster when the phone guides");
        }
        firstLookupDone_ = true;
        layoutVerified_ = true;
        fieldsReady_ = true;
        visible_ = layout_.pictureB;
        phase_ = kReady;
        return;
    }
    if (fieldsCreated_) {
        // The objects created here do not answer as the 6WA's: undone, and the next session looks again.
        undoCreate("removed, their sizes unusable: " + why);
        to6wa();
        phase_ = kAbsent;
        ELOG(kTag,
             "no Android Auto picture on the cluster (%s; coding variant %d): tried again at the next Android Auto "
             "session",
             why.c_str(), navigationVariant_);
        return;
    } else if (mayCreate()) {
        startCreate(now);
        return;
    }
    if (!has_ && withoutNavigation() && !registryGuidance_ && createOn_) {
        // No turn within a mile (or only a stale marker): wait in kIdle until Android Auto guides.
        if (staleMarker_) {
            staleMarker_ = false;
            mark(false);
        }
        wantOn_ = false;
        lookupTries_ = 0;
        sizeTries_ = 0;
        phase_ = kIdle;
        return;
    }
    if (packetsWorthTrying()) {
        ELOG(kTag,
             "these fields are not the ones drawn here yet (%s, error 0x%02x): asked again now, sent as the BMW "
             "navigation sends its calls (packets)",
             why.c_str(), kUnavailable);
        packets_ = true;
        sizeRefusals_ = 0;
        retryAt_ = now;
        retryArmed_ = true;
        return;
    }
    if (in == 0 && navigationCalls_ && !withoutNavigation()) {
        // An F34's cluster (#79): the reads in the BMW navigation's form taken without a word. In packets then, and
        // after the word that a guidance is on, which its navigation display may be waiting for.
        if (!packets_) {
            hushed_ = sizeRefusals_ == 0;
        }
        if (hushed_ && canFlush_ && !packets_) {
            ELOG(kTag,
                 "the cluster took the size reads without a word: asked again now, sent as the BMW navigation sends "
                 "its calls (packets)");
            packets_ = true;
            retryAt_ = now;
            retryArmed_ = true;
            return;
        }
        if (hushed_ && !tells_) {
            ELOG(kTag,
                 "no size %s: asked again once the cluster is told that a guidance is on, as the BMW navigation "
                 "tells it",
                 packets_ ? "in packets either" : "given");
            tells_ = true;
            packets_ = false;
            sizeRefusals_ = 0;
            retryAt_ = now;
            retryArmed_ = true;
            return;
        }
    }
    if (navigationCalls_) {
        why += ", asked with the handle alone";
    }
    if (packets_) {
        why += ", asked in packets";
        packets_ = false;  // the next try starts as single calls again
        sizeRefusals_ = 0;
    }
    if (tells_) {
        why += ", told of a guidance";
        retell_ = true;  // the BMW navigation may have said otherwise since
    }
    sizesFailed(now, why);
}

// The sizes judged unusable (or the creation failed): asked again 30 s later, three tries in all (more on a cluster
// told of a guidance), then the kept layout if there is one, or nothing this run.
void MostHud::sizesFailed(uint32_t now, const std::string& why) {
    if (++sizeTries_ < (tells_ ? kToldTries : kSizeTries)) {
        ELOG(kTag, "these fields are not the ones drawn here yet (%s): asked again in %u s", why.c_str(),
             kRetryMs / 1000);
        retryAt_ = now + kRetryMs;
        retryArmed_ = true;
        return;
    }
    sixWaFailed_ = true;
    if (learnedReady_ && !learnedTried_) {
        ELOG(kTag, "these fields are not the ones drawn here (%s, %d tries)", why.c_str(), sizeTries_);
        tryLearned();
        return;
    }
    phase_ = kAbsent;  // the copies are dropped (tick): nothing more to see on them this run
    if (withoutNavigation()) {
        ELOG(kTag,
             "these fields are not the ones drawn here (%s, %d tries): no Android Auto picture on the cluster; this "
             "car has no BMW navigation (coding variant %d), and without it the cluster offers no guidance fields%s",
             why.c_str(), sizeTries_, navigationVariant_,
             createOn_ ? "" : " (the menu's box Arrows without navigation creates them, experimental)");
        return;
    }
    ELOG(kTag,
         "these fields are not the ones drawn here (%s, %d tries): no Android Auto picture on the cluster this run",
         why.c_str(), sizeTries_);
}

// The kept layout's pictures: the size they answer, else the one kept with them. Never a guess.
void MostHud::onLearnedSizes() {
    const Measured *a = measured(layout_.pictureA), *b = measured(layout_.pictureB);
    const bool inA = a && a->in, inB = b && b->in;
    FieldSize size = {0, 0};
    const char* from = "";
    char why[128] = "";
    if (inA && inB && (a->size.w != b->size.w || a->size.h != b->size.h)) {
        snprintf(why, sizeof(why), "the two pictures answered %ux%u and %ux%u", a->size.w, a->size.h, b->size.w,
                 b->size.h);
    } else if (inA || inB) {
        size = inA ? a->size : b->size;
        from = "as answered";
    } else if (keptPicture_.w || keptPicture_.h) {
        size = keptPicture_;
        from = "the one kept with them";
    } else {
        snprintf(why, sizeof(why), "no picture size: none kept, and the cluster did not answer ours");
    }
    if (!why[0] && !pictureFits(size)) {
        snprintf(why, sizeof(why), "pictures %ux%u: too small for an arrow", size.w, size.h);
    }
    ELOG(kTag, "kept pictures 0x%02x and 0x%02x: %u of 2 size reads answered, %u refused; size %ux%u%s%s%s",
         layout_.pictureA, layout_.pictureB, static_cast<unsigned>((inA ? 1 : 0) + (inB ? 1 : 0)), sizeRefusals_,
         size.w, size.h, from[0] ? " (" : "", from, from[0] ? ")" : "");
    if (!why[0]) {
        keptPicture_ = size;
        visible_ = layout_.pictureB;
        layoutVerified_ = true;
        fieldsReady_ = true;
        phase_ = kReady;
        ELOG(kTag,
             "guidance fields ready, those kept in the file: Android Auto's next maneuver goes to the cluster when the "
             "phone guides");
        return;
    }
    if (!sixWaFailed_) {
        ELOG(kTag, "the fields kept in the file are not usable (%s): the 6WA's are tried", why);
        try6wa();
        return;
    }
    layout_ = config_.layout;
    if (mayCreate()) {
        ELOG(kTag, "the fields kept in the file are not usable (%s)", why);
        to6wa();
        startCreate(clock_);
        return;
    }
    ELOG(kTag, "the fields kept in the file are not usable (%s): no Android Auto picture on the cluster this run", why);
    phase_ = kAbsent;  // the copies are dropped (tick)
}

// The cluster says the guidance moved between itself and the HUD: both picture sizes are read again, once per new place
// it names (it may repeat the same one many times a second). Only its own message: the navigation answers on the same
// function.
void MostHud::onGuidanceMoved(const VmostMsgView& m) {
    if (m.fkt != kGuidanceMovedFkt || m.inst != kGuidanceInstance || m.addr != address_ || !layoutVerified_ ||
        (phase_ != kReady && phase_ != kStopped)) {
        return;
    }
    if (haveMovedTo_ && movedTo_.size() == m.len && (m.len == 0 || memcmp(movedTo_.data(), m.data, m.len) == 0)) {
        return;
    }
    movedTo_.assign(m.data, m.data + m.len);
    haveMovedTo_ = true;
    remeasureDue_ = true;
}

void MostHud::decide(uint32_t now) {
    const bool has = has_, allowed = allowed_, bmw = bmwNow_;
    const HudView& view = view_;
    if (foreignActive_ && static_cast<int32_t>(foreignUntil_ - now) <= 0) {
        foreignActive_ = false;
    }
    const bool foreign = foreignActive_;
    if (!foreign) {
        foreignLogged_ = false;
    }
    if (bmw || foreign) {
        if (shown_ || unsure_ || staleMarker_) {
            ELOG(kTag, "the BMW navigation uses the cluster: Android Auto's picture left to it, not cleared");
            shown_ = false;
            unsure_ = false;
            staleMarker_ = false;
            mark(false);
        }
        return;
    }
    if (!toldLongEnough(now)) {
        return;  // nothing to draw or clear, or its navigation display comes up first
    }
    HudCalls calls;
    const uint16_t a = layout_.pictureA, b = layout_.pictureB;
    if (remeasureDue_) {
        remeasureDue_ = false;
        if (++remeasures_ <= kRemeasuresLogged) {
            ELOG(kTag, "the guidance moved between the cluster and the head-up display: picture size read again");
        }
        Measured* sa = measure(a);
        if (sa) {
            sa->in = false;
        }
        Measured* sb = measure(b);
        if (sb) {
            sb->in = false;
        }
        remeasuring_ = true;
        remeasureAt_ = now;
        calls.push_back(hudSize(a, navigationCalls_));
        calls.push_back(hudSize(b, navigationCalls_));
        queue(kRemeasureBatch, calls);
        return;
    }
    if (remeasuring_) {
        // Drawn at the new size once both are in; at the old one if they never come.
        const Measured *ia = measured(a), *ib = measured(b);
        if (!(ia && ia->in && ib && ib->in) && now - remeasureAt_ < kSizeWaitMs) {
            return;
        }
        remeasuring_ = false;
    }
    if (unsure_ || staleMarker_) {
        ELOG(kTag, "clearing a picture possibly left on the cluster (%s)",
             staleMarker_ ? "by a previous run" : "a call was refused");
        clearCalls(layout_, calls);
        queue(kClearBatch, calls);
        return;
    }
    const FieldSize picture = this->picture();
    const bool fits = pictureFits(picture);
    if (!has || !allowed || !fits) {
        if (shown_) {
            ELOG(kTag, "picture cleared (%s)",
                 !allowed ? "arrows off, or an Ethernet KOMBI"
                 : !has   ? "no maneuver to show"
                          : "picture field too small for an arrow");
            clearCalls(layout_, calls);
            queue(kClearBatch, calls);
        }
        return;
    }
    const bool hidden = shown_ && hiddenAt_;
    if (hidden && now - hiddenAt_ < hiddenWaitMs_) {
        return;  // the other client may not be done
    }
    const bool resized = shown_ && (picture.w != drawnPicture_.w || picture.h != drawnPicture_.h);
    if (shown_ && !hidden && view == shownView_ && !resized) {
        return;
    }
    HudView shown = shownView_;
    if (resized) {
        ELOG(kTag, "picture field now %ux%u (was %ux%u): arrow drawn again", picture.w, picture.h, drawnPicture_.w,
             drawnPicture_.h);
        shown.direction = -1;  // a new picture, the texts as they are
    }
    uint16_t visible = visible_;
    viewCalls(view, shown_ && !hidden ? &shown : nullptr, layout_, picture, visible, calls);
    if (calls.empty()) {
        shownView_ = view;
        return;
    }
    if ((!shown_ || hidden || !view.samePicture(shownView_)) && drawn_ < kManeuversLogged) {
        char exitAt[24] = "";
        if (view.exitDegrees == kLeaveRing) {
            snprintf(exitAt, sizeof(exitAt), " (leave it)");
        } else if (view.exitDegrees) {
            snprintf(exitAt, sizeof(exitAt), " (exit at %d)", view.exitDegrees);
        }
        ELOG(kTag, "maneuver: direction %d%s, %s %s, street of %u byte(s)%s", view.direction, exitAt,
             view.distance.c_str(), view.unit.c_str(),
             static_cast<unsigned>(view.street.size()),  // no street name in the log
             hidden ? ", drawn again: another program had hidden it" : "");
    }
    if (hidden) {
        restoredAt_ = now ? now : 1;
    }
    hiddenAt_ = 0;
    mark(true);
    visible_ = visible;
    pending_ = view;
    pendingPicture_ = picture;
    queue(kDrawBatch, calls);
}

void MostHud::queue(Batch batch, const HudCalls& calls) {
    batch_ = batch;
    batchFailed_ = false;
    queue_.insert(queue_.end(), calls.begin(), calls.end());
}

bool MostHud::unanswered(const HudCall& call) const {
    return navigationCalls_ && call.fkt == kHudColour;
}

int MostHud::sendCall(const HudCall& call, VmostPort& port) {
    VmostMsgOut m;
    memset(&m, 0, sizeof(m));
    m.addr = address_;
    m.fblock = kHudFblock;
    m.inst = kHudInstance;
    m.fkt = call.fkt;
    m.op = unanswered(call) ? kMostOpStartAck : kMostOpStartResultAck;
    m.len = static_cast<uint16_t>(call.data.size());
    m.data = call.data.data();
    if (channel_ == kMostPacketChannel) {  // the fields created here, through the packet connection opened for them
        m.channel = channel_;
        const int rc = port.send(m);
        if (rc == 0) {
            // A call taken stays in the packetizer and goes out with the next flush when this one fails: waited for
            // all the same, so that its answer finds it.
            const int flushed = port.flush(address_, kHudFblock, kHudInstance, kHudPacket);
            if (flushed != 0) {
                sendFailed("a flush of the packetizer", flushed);
            }
        }
        return rc;
    }
    if (!packets_) {
        return port.send(m);
    }
    m.channel = kMostPacketChannel;
    const int rc = port.send(m);
    return rc != 0 ? rc : port.flush(address_, kHudFblock, kHudInstance, kHudPacket);
}

void MostHud::sendNext(uint32_t now, VmostPort& port) {
    HudCall call = queue_.front();
    queue_.pop_front();
    if (navigationCalls_ && call.fkt == kHudPolygon && call.data.size() >= 4) {
        call.data[2] = call.data[3] = 0;  // its index
    }
    const unsigned serial = ++serial_;
    recent_.push_back(Sent{call, now, serial, false, 0});
    while (recent_.size() > kRecentCalls) {
        recent_.pop_front();
    }
    lastSendAt_ = now;
    sentOnce_ = true;
    const int rc = sendCall(call, port);
    if (rc == 0) {
        if (call.fkt == kHudSize) {
            // Read, not waited for: its answer is taken whenever it comes.
            Measured* s = call.data.size() >= 2 ? measure(get16(call.data.data())) : nullptr;
            if (s) {
                s->askedAt = now ? now : 1;  // 0 is "never asked"
            }
        } else if (unanswered(call)) {
            colourAt_ = now ? now : 1;
        } else {
            waiting_.push_back(Waiting{call, now, serial});
        }
    } else {
        ELOG(kTag, "function 0x%03x not handed to vmostd (%d)", call.fkt, rc);
        if (++missed_ >= kMissedLimit) {
            batchFailed_ = true;
            queue_.clear();
            stop("vmostd refused five calls in a row");
        }
    }
}

void MostHud::endBatch() {
    const Batch batch = batch_;
    const bool failed = batchFailed_;
    batch_ = kNoBatch;
    batchFailed_ = false;
    switch (batch) {
        case kSizesBatch:
            sizesWaiting_ = true;  // checkSizes() takes it from here
            sizesAskedAt_ = clock_;
            break;
        case kRemeasureBatch:
            break;  // the answers come in whenever (onMessage)
        case kDrawBatch:
            if (failed) {
                unsure_ = true;
                break;
            }
            shown_ = true;
            shownView_ = pending_;
            drawnPicture_ = pendingPicture_;
            ++drawn_;
            if (!firstAcked_) {
                // Every call answered is all that is known: whether the picture shows is not.
                firstAcked_ = true;
                ELOG(kTag, "first picture sent to the cluster, no call refused (%ux%u)", drawnPicture_.w,
                     drawnPicture_.h);
            }
            break;
        case kClearBatch:
            if (!failed) {
                shown_ = false;
                unsure_ = false;
                staleMarker_ = false;
                mark(false);
            }
            break;
        case kNoBatch:
            break;
    }
}

void MostHud::stop(const char* why) {
    if (phase_ != kStopped && phase_ != kAbsent) {
        ELOG(kTag, "%s: no Android Auto picture on the cluster until the next Android Auto session", why);
        phase_ = kStopped;
    }
}

void MostHud::mark(bool up) {
    if (up == marked_) {
        return;
    }
    if (up) {
        const int fd = open(config_.markerFile.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_NOFOLLOW | O_CLOEXEC, 0644);
        if (fd >= 0) {
            close(fd);
        }
    } else {
        unlink(config_.markerFile.c_str());
    }
    marked_ = up;
}

void MostHud::unshadow(VmostPort& port) {
    if (guidanceCopy_) {
        port.shadow(kGuidanceFblock, kGuidanceInstance, false);
        guidanceCopy_ = false;
    }
    if (shadowed_) {
        port.shadow(kHudFblock, kHudInstance, false);
        port.shadow(kRegistryFblock, kRegistryInstance, false);
        shadowed_ = false;
    }
}

// ---- the kept file, and another client's calls (kombi_most_layout.hpp) ----

// A layout in the file (an older version may have written one) is still tried first; its cluster address is only kept.
void MostHud::loadKept() {
    KeptLayout kept;
    switch (readKeptLayout(config_.layoutFile, kept)) {
        case kKeptNone:
            return;
        case kKeptBad:
            ELOG(kTag, "%s does not read as the cluster's fields: ignored (written anew once the cluster is found)",
                 config_.layoutFile.c_str());
            return;
        case kKeptRead:
            break;
    }
    kept_ = kept;
    learnedReady_ = kept_.hasLayout && !within(kept_.learned.layout, config_.layout);
    if (kept_.hasLayout) {
        ELOG(kTag, "fields kept in %s by an earlier run (%s)%s", config_.layoutFile.c_str(),
             describeLayout(kept_.learned).c_str(), learnedReady_ ? "" : ": the 6WA's, drawn as such");
    }
}

void MostHud::keep() {
    if (!writeKeptLayout(config_.layoutFile, kept_)) {
        ELOG(kTag, "%s could not be written", config_.layoutFile.c_str());
    }
}

// A stretch of another client's calls that reached the service (in a car, none ever has: kombi_most.hpp): summed up
// once it ends (30 s without a call), or the service stops; the layout they show is kept as soon as it changes,
// checked every minute of a long stretch.
void MostHud::learn(uint32_t now, bool closing) {
    if (!observer_.open()) {
        return;
    }
    const bool ended = closing || now - observer_.lastAt() >= kStretchQuietMs;
    const bool due = now - observer_.firstAt() >= kStretchCheckMs * (stretchChecks_ + 1);
    if (!ended && !due) {
        return;
    }
    if (due) {
        ++stretchChecks_;
    }
    LearnedLayout fresh;
    std::string why;
    const bool usable = observer_.deduce(fresh, why);
    LearnedLayout merged = usable ? mergeLearned(kept_, fresh) : fresh;
    const bool changed = usable && (!kept_.hasLayout || kept_.learned != merged);
    if (changed) {
        kept_.hasLayout = true;
        kept_.learned = merged;
        if (address_ != 0xFFFF) {
            kept_.cluster = address_;
        }
        keep();
        const bool sixWa = within(merged.layout, config_.layout);
        learnedReady_ = !sixWa;
        learnedTried_ = false;
    }
    if (changed || (ended && summaries_ < kSummariesLogged)) {
        ++summaries_;
        std::string outcome;
        if (!usable) {
            outcome = "nothing learned: " + why;
        } else {
            outcome = "learned: " + describeLayout(merged);
            outcome += changed ? (within(merged.layout, config_.layout) ? " (the 6WA's; kept)" : " (kept)")
                               : " (already kept)";
            if (!merged.picture.w && !merged.picture.h) {
                outcome += "; size not seen: read when Android Auto guides";
            }
        }
        ELOG(kTag, "the BMW navigation on the cluster%s, %u calls in %u s: %s; %s", ended ? "" : " (still guiding)",
             observer_.calls(), static_cast<unsigned>((observer_.lastAt() - observer_.firstAt()) / 1000),
             observer_.describe().c_str(), outcome.c_str());
    }
    if (ended) {
        observer_.closeStretch();
        stretchChecks_ = 0;
    }
}

int MostHud::sendTo(VmostPort& port, uint16_t addr, uint8_t fblock, uint8_t inst, uint16_t fkt, uint32_t op,
                    const std::vector<uint8_t>& data, uint32_t channel) {
    VmostMsgOut m;
    memset(&m, 0, sizeof(m));
    m.addr = addr;
    m.fblock = fblock;
    m.inst = inst;
    m.fkt = fkt;
    m.op = op;
    m.len = static_cast<uint16_t>(data.size());
    m.data = data.empty() ? nullptr : data.data();
    m.channel = channel;
    const int rc = port.send(m);
    if (rc != 0) {
        sendFailed("a call", rc);
    }
    return rc;
}

// vmostd did not take a call, or the packetizer a flush: said a few times per run.
void MostHud::sendFailed(const char* what, int rc) {
    unsigned& n = strcmp(what, "a call") == 0 ? sendFailures_ : flushFailures_;
    if (++n <= kFailuresLogged) {
        ELOG(kTag, "%s not taken by vmostd (%d)%s", what, rc,
             n == kFailuresLogged ? "; not logged again this run" : "");
    }
}

// A car coded without the BMW navigation, no navigation of its own in the registry, the 6WA's fields not usable: the
// objects the navigation would create. Only when Android Auto guides, once per session, and never during an undo.
bool MostHud::mayCreate() const {
    return has_ && withoutNavigation() && !registryGuidance_ && address_ != 0xFFFF && !createTried_ &&
           !fieldsCreated_ && !tearing_ && !registered_ && settingOn_ && createOn_;
}

// The fields read fine on a car that cannot have them (mayCreate's conditions without has_), and their handles match
// the ones kept from a previous creation in kombi-most-layout.
bool MostHud::adoptCandidate() const {
    if (!withoutNavigation() || registryGuidance_ || address_ == 0xFFFF || createTried_ || fieldsCreated_ || tearing_ ||
        registered_ || !settingOn_ || !createOn_ || !kept_.hasCreated) {
        return false;
    }
    const uint16_t ids[kHudFields] = {layout_.frame, layout_.street,   layout_.distance,
                                      layout_.unit,  layout_.pictureA, layout_.pictureB};
    return memcmp(kept_.created, ids, sizeof(ids)) == 0;
}

bool MostHud::mayAdopt() const {
    return has_ && adoptCandidate();
}

void MostHud::startCreate(uint32_t now, bool adopt) {
    adopting_ = adopt;
    createTried_ = true;
    createStep_ = 0;
    createRegistryTries_ = 0;
    createAt_ = now;
    cffAnswered_ = false;
    cffPending_ = false;
    phase_ = kCreate;
}

//   0  the MOST registry read again right before registering 52/00
//   1  registry answer in: give up if any 0x52 is there; else register FBlock 52/00 (our copy of it dropped first)
//   2  the cluster offers its guidance display (0xCFF StartResult), answered in tick() with Result [00]
//   3  the packet connection to the cluster opened (F1/05, function 0x000, [cluster][82 00][03 00][00])
//   4  if adopting: the kept objects are taken as ours (nothing created, sizes read again);
//      else: the six objects created on channel 2, flushed as one 0x300: a frame, three texts, two pictures
//   5  all six in: the five added to the frame (0x22B)
//   6  all five added: 52/00 stays registered while used, handles kept in kombi-most-layout, sizes read (try6wa)
void MostHud::create(uint32_t now, VmostPort& port) {
    switch (createStep_) {
        case 0: {
            registryIn_ = false;
            registry_.clear();
            if (sendTo(port, kRegistryAddress, kRegistryFblock, kRegistryInstance, kRegistryFkt, kMostOpGet,
                       std::vector<uint8_t>(), 0) != 0) {
                failCreate(now, "the MOST registry could not be asked before 52/00");
                return;
            }
            createAt_ = now;
            createStep_ = 1;
            break;
        }
        case 1: {
            if (!registryIn_) {
                if (now - createAt_ >= kRegistryMs) {
                    if (++createRegistryTries_ < 2) {
                        createStep_ = 0;
                    } else {
                        failCreate(now, "the MOST registry did not answer before 52/00");
                    }
                }
                break;
            }
            if (hasGuidanceFblock(registry_)) {
                registryGuidance_ = true;
                if (adopting_) {
                    adopting_ = false;
                    ELOG(kTag,
                         "a navigation (0x52) is now in the MOST registry: using the cluster's fields without 52/00");
                    layoutVerified_ = true;
                    fieldsReady_ = true;
                    visible_ = layout_.pictureB;
                    phase_ = kReady;
                    return;
                }
                ELOG(kTag, "a navigation (0x52) is now in the MOST registry: 52/00 not registered");
                to6wa();
                phase_ = kSizes;
                sizesWaiting_ = false;
                sizesFailed(now, "a navigation (0x52) is in the MOST registry");
                return;
            }
            if (guidanceCopy_) {
                port.shadow(kGuidanceFblock, kGuidanceInstance, false);
                guidanceCopy_ = false;
            }
            const int rc = port.registerBlock(kGuidanceFblock, kGuidanceInstance, true);
            if (rc != 0) {
                char why[64];
                snprintf(why, sizeof(why), "FBlock 52/00 refused (%d)", rc);
                failCreate(now, why);
                return;
            }
            registered_ = true;
            createAt_ = now;
            createStep_ = 2;
            break;
        }
        case 2:
            if (cffAnswered_) {
                createStep_ = 3;
            } else if (now - createAt_ >= kCreateCffMs) {
                failCreate(now, "the cluster did not offer its guidance display (0xCFF)");
            }
            break;
        case 3: {
            port.shadow(kPacketFblock, 0x06, true);
            port.shadow(kPacketFblock, 0x00, true);
            packetCopies_ = true;
            std::vector<uint8_t> open;
            put16(open, address_);
            open.push_back(kHudFblock);
            open.push_back(kHudInstance);
            put16(open, 0x300);
            open.push_back(0x00);
            if (sendTo(port, kHeadUnitAddress, kPacketFblock, kPacketInstance, 0x000, kMostOpStatus, open, 0) != 0) {
                failCreate(now, "the packet connection could not be asked for");
                return;
            }
            packetOpen_ = true;
            createAt_ = now;
            createStep_ = 4;
            break;
        }
        case 4: {
            if (now - createAt_ < kCreateOpenMs) {
                break;
            }
            channel_ = kMostPacketChannel;
            if (adopting_) {
                const HudLayout& l = layout_;
                const uint16_t ids[kHudFields] = {l.frame, l.street, l.distance, l.unit, l.pictureA, l.pictureB};
                for (size_t i = 0; i < kHudFields; ++i) {
                    createdId_[i] = ids[i];
                    createdState_[i] = kObjCreated;  // released when the session ends or at stop, as ours
                }
                createdLayout_ = l;
                fieldsCreated_ = true;
                adopting_ = false;
                if (++createsLogged_ <= kCreatesLogged) {
                    ELOG(kTag,
                         "no BMW navigation (coding variant %d): guidance fields left on the cluster by an earlier "
                         "run, FBlock 52/00 registered so the cluster shows them",
                         navigationVariant_);
                }
                visible_ = createdLayout_.pictureB;
                try6wa();
                break;
            }
            createSent_ = true;
            int failed = 0;
            for (size_t i = 0; i < kHudFields; ++i) {
                std::vector<uint8_t> d;
                put16(d, kCreateHandles[i]);
                d.push_back(kCreateTypes[i]);
                d.push_back(0x00);
                d.push_back(0x00);  // the name: a MOST string, UTF-16BE, ending in a 16-bit zero
                for (const char* c = kCreateNames[i]; *c; ++c) {
                    put16(d, static_cast<uint8_t>(*c));
                }
                put16(d, 0);
                const int rc =
                    sendTo(port, address_, kHudFblock, kHudInstance, kHudCreate, kMostOpStartResultAck, d, channel_);
                createdState_[i] = rc == 0 ? kObjSent : kObjNone;
                failed += rc != 0 ? 1 : 0;
            }
            createSentAt_ = now;
            const int rc = port.flush(address_, kHudFblock, kHudInstance, kHudPacket);
            if (rc != 0 || failed) {
                if (rc != 0) {
                    sendFailed("a flush of the packetizer", rc);
                }
                failCreate(now, "the objects could not be sent");
                return;
            }
            createAt_ = now;
            createStep_ = 5;
            break;
        }
        case 5: {
            size_t in = 0;
            for (size_t i = 0; i < kHudFields; ++i) {
                if (createdState_[i] == kObjRefused) {
                    failCreate(now, std::string("the cluster refused to create ") + kCreateNames[i]);
                    return;
                }
                in += createdState_[i] == kObjCreated ? 1 : 0;
            }
            if (in < kHudFields) {
                if (now - createAt_ >= kCreateAnswerMs) {
                    failCreate(now, "the cluster did not answer every creation");
                }
                break;
            }
            addsSent_ = true;
            int failed = 0;
            for (size_t i = 1; i < kHudFields; ++i) {
                std::vector<uint8_t> d;
                put16(d, createdId_[0]);
                put16(d, createdId_[i]);
                d.push_back(kFrameAddKind);
                put16(d, kCreateContexts[i]);
                const int rc =
                    sendTo(port, address_, kHudFblock, kHudInstance, kHudFrameAdd, kMostOpStartResultAck, d, channel_);
                addState_[i] = rc == 0 ? kObjSent : kObjNone;
                failed += rc != 0 ? 1 : 0;
            }
            const int rc = port.flush(address_, kHudFblock, kHudInstance, kHudPacket);
            if (rc != 0 || failed) {
                if (rc != 0) {
                    sendFailed("a flush of the packetizer", rc);
                }
                failCreate(now, "the objects could not be added to the frame");
                return;
            }
            createAt_ = now;
            createStep_ = 6;
            break;
        }
        case 6: {
            size_t in = 0;
            for (size_t i = 1; i < kHudFields; ++i) {
                if (addState_[i] == kObjRefused) {
                    failCreate(now, std::string("the cluster refused to add ") + kCreateNames[i] + " to the frame");
                    return;
                }
                in += addState_[i] == kObjCreated ? 1 : 0;
            }
            if (in < kHudFields - 1) {
                if (now - createAt_ >= kCreateAnswerMs) {
                    failCreate(now, "the cluster did not answer every addition to the frame");
                }
                break;
            }
            createdLayout_ = config_.layout;
            createdLayout_.frame = createdId_[0];
            createdLayout_.street = createdId_[1];
            createdLayout_.distance = createdId_[2];
            createdLayout_.unit = createdId_[3];
            createdLayout_.pictureA = createdId_[4];
            createdLayout_.pictureB = createdId_[5];
            bool distinctIds = true;
            for (size_t i = 0; i < kHudFields; ++i) {
                if (createdId_[i] == 0) {
                    distinctIds = false;
                }
                for (size_t j = i + 1; j < kHudFields; ++j) {
                    if (createdId_[i] == createdId_[j]) {
                        distinctIds = false;
                    }
                }
            }
            if (distinctIds && (!kept_.hasCreated || memcmp(kept_.created, createdId_, sizeof(createdId_)) != 0)) {
                kept_.hasCreated = true;
                memcpy(kept_.created, createdId_, sizeof(createdId_));
                keep();
            }
            fieldsCreated_ = true;
            if (++createsLogged_ <= kCreatesLogged) {
                ELOG(kTag,
                     "no BMW navigation (coding variant %d): guidance fields created on the cluster as the navigation "
                     "does, frame %u, street %u, distance %u, unit %u, pictures %u and %u; FBlock 52/00 kept",
                     navigationVariant_, createdId_[0], createdId_[1], createdId_[2], createdId_[3], createdId_[4],
                     createdId_[5]);
            }
            visible_ = createdLayout_.pictureB;
            try6wa();
            break;
        }
    }
}

// A step failed: undone on the following ticks, moving to kAbsent with createUndone_ so the next session looks again.
void MostHud::failCreate(uint32_t now, const std::string& why) {
    (void)now;
    adopting_ = false;
    undoCreate("not created: " + why);
    to6wa();
    phase_ = kAbsent;
    ELOG(kTag,
         "no Android Auto picture on the cluster (%s; coding variant %d): tried again at the next Android Auto session",
         why.c_str(), navigationVariant_);
}

void MostHud::undoCreate(const std::string& why) {
    fieldsCreated_ = false;
    createUndone_ = true;
    if (!tearing_) {
        tearing_ = true;
        tearStep_ = 0;
        tearAt_ = clock_;
        tearWhy_ = why;
        released_ = 0;
        releasesOk_ = 0;
        releasesRefused_ = 0;
    }
}

bool MostHud::creationAnswersDue() const {
    for (size_t i = 0; i < kHudFields; ++i) {
        if (createdState_[i] == kObjSent) {
            return true;
        }
    }
    return false;
}

// The objects created, released through the packetizer.
void MostHud::releaseCreated(VmostPort& port) {
    bool any = false;
    for (size_t i = kHudFields; i-- > 0;) {
        if (createdState_[i] != kObjCreated) {
            continue;
        }
        std::vector<uint8_t> d;
        put16(d, createdId_[i]);
        sendTo(port, address_, kHudFblock, kHudInstance, kHudRelease, kMostOpStartResultAck, d, kMostPacketChannel);
        createdState_[i] = kObjNone;
        ++released_;
        any = true;
    }
    if (any) {
        const int rc = port.flush(address_, kHudFblock, kHudInstance, kHudPacket);
        if (rc != 0) {
            sendFailed("a flush of the packetizer", rc);
        }
    }
}

void MostHud::closePacket(VmostPort& port) {
    if (packetOpen_) {
        std::vector<uint8_t> close;
        put16(close, address_);
        close.push_back(kHudFblock);
        close.push_back(kHudInstance);
        put16(close, 0x300);
        close.push_back(0x00);
        sendTo(port, kHeadUnitAddress, kPacketFblock, kPacketInstance, 0x001, kMostOpStatus, close, 0);
        packetOpen_ = false;
    }
}

// 52/00 given back, and our copy of it taken again while the others are up (the cluster's 0xCFF, onGuidanceMoved).
void MostHud::giveGuidanceBack(VmostPort& port) {
    if (registered_) {
        const int rc = port.registerBlock(kGuidanceFblock, kGuidanceInstance, false);
        registered_ = false;
        if (rc != 0 && ++createsLogged_ <= kCreatesLogged) {
            ELOG(kTag, "FBlock 52/00 not given back: vmostd refused (%d)", rc);
        }
    }
    if (shadowed_ && !guidanceCopy_ && phase_ != kAbsent) {
        port.shadow(kGuidanceFblock, kGuidanceInstance, true);
        guidanceCopy_ = true;
    }
}

// The undo, one step per tick, never pumping on the reader's thread: the objects released as their creation answers
// come (late ones waited for), then the connection closed, then the copies dropped and 52/00 given back.
void MostHud::teardown(uint32_t now, VmostPort& port) {
    switch (tearStep_) {
        case 0:
            releaseCreated(port);
            if (creationAnswersDue() && now - createSentAt_ < kCreateAnswerMs) {
                return;
            }
            for (size_t i = 0; i < kHudFields; ++i) {
                createdState_[i] = kObjNone;  // never answered: nothing to release
                addState_[i] = kObjNone;
            }
            tearAt_ = now;
            tearStep_ = 1;
            return;
        case 1:
            if (now - tearAt_ < kReleaseMs) {
                return;
            }
            closePacket(port);
            tearAt_ = now;
            tearStep_ = 2;
            return;
        default:
            if (now - tearAt_ < kCloseMs) {
                return;
            }
            break;
    }
    if (packetCopies_) {
        port.shadow(kPacketFblock, 0x00, false);
        port.shadow(kPacketFblock, 0x06, false);
        packetCopies_ = false;
    }
    giveGuidanceBack(port);
    channel_ = 0;
    tearing_ = false;
    if (phase_ == kAbsent) {
        unshadow(port);
    }
    if (retryAfterUndo_ && phase_ == kAbsent && createUndone_ && settingOn_ && address_ != 0xFFFF && started_) {
        createUndone_ = false;
        lookupTries_ = 0;
        retryArmed_ = false;
        sixWaFailed_ = false;
        missed_ = 0;
        phase_ = kIdle;  // the session that started meanwhile
    }
    retryAfterUndo_ = false;
    if (!shown_ && !unsure_ && !staleMarker_) {
        mark(false);
    }
    if (++createsLogged_ <= kCreatesLogged) {
        ELOG(kTag, "guidance fields on the cluster %s; %u object(s) released (%u taken, %u refused so far), done",
             tearWhy_.c_str(), released_, releasesOk_, releasesRefused_);
    }
}

// The service stops: the same at once, the port pumped (only while closing), creation answers still to come waited for.
void MostHud::teardownNow(VmostPort& port) {
    sessionReleasePending_ = false;
    if (!tearing_) {
        undoCreate("removed: the service stops");
    }
    phase_ = kAbsent;        // the copies all dropped, no copy of 52/00 taken again
    giveGuidanceBack(port);  // first: it does not wait on the objects, and the stop may be cut short
    for (uint32_t waited = 0; creationAnswersDue() && waited < kStopAnswerMs; waited += 100) {
        port.pump(100);
    }
    releaseCreated(port);
    port.pump(static_cast<int>(kReleaseMs));
    closePacket(port);
    port.pump(static_cast<int>(kCloseMs));
    tearStep_ = 2;
    tearAt_ = clock_ - kCloseMs;
    teardown(clock_, port);
}

void MostHud::finish(VmostPort& port) {
    const bool bmw = bmw_;
    const bool mayBeUp = shown_ || unsure_ || batch_ == kDrawBatch;
    learn(clock_, true);
    queue_.clear();
    givenUp_.insert(givenUp_.end(), waiting_.begin(), waiting_.end());  // not waited for any more
    waiting_.clear();
    if (layoutVerified_ && (phase_ == kReady || phase_ == kStopped) && mayBeUp && !bmw) {
        HudCalls calls;
        clearCalls(layout_, calls);
        const unsigned refusalsBefore = refusals_;
        unsigned failed = 0;
        for (size_t i = 0; i < calls.size(); ++i) {
            const HudCall& call = calls[i];
            if (sendCall(call, port) != 0) {
                ++failed;
            } else {
                waiting_.push_back(Waiting{call, clock_, ++serial_});  // a refusal in the pause below is seen
            }
            port.pump(static_cast<int>(kGapMs));
        }
        // No longer wait for every answer: a cold cluster answers seconds late (#177), and the stop of Android Auto
        // waits on this thread. Sent without a refusal is cleared.
        waiting_.clear();
        const bool refusedOrFailed = failed > 0 || refusals_ != refusalsBefore;
        ELOG(kTag, "service stopping: picture cleared%s",
             refusedOrFailed ? " (not every call taken: the marker stays)" : "");
        if (!refusedOrFailed) {
            mark(false);
        }
    }
    if (told_ && !bmw) {
        tell(false, port);
    }
    told_ = false;
    if (registered_ || packetOpen_ || packetCopies_ || fieldsCreated_ || tearing_ || creationAnswersDue()) {
        teardownNow(port);
    }
    unshadow(port);
}

}  // namespace kombi
}  // namespace evo
