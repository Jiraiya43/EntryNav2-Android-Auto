// Copyright (c) 2026 Jiraiya43
// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Park assist beside Android Auto (platform/park_split.hpp): the park-split file, the modes, the lease, the reveal.
#include <stdio.h>
#include <stdlib.h>

#include "park_split.hpp"

#define CHECK(x)                                                 \
    do {                                                         \
        if (!(x)) {                                              \
            fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #x); \
            exit(1);                                             \
        }                                                        \
    } while (0)

int main() {
    uint32_t w = 0;
    // The file: "width=NNN", 160 to 400, comments and other lines ignored, the last valid line wins.
    CHECK(evo::parseParkSplit("width=240\n", w) && w == 240);
    CHECK(evo::parseParkSplit("# from the photo, 2026-12\nwidth=300 # right edge\r\nother=1\n", w) && w == 300);
    CHECK(evo::parseParkSplit("width=160\nwidth=400", w) && w == 400);
    w = 7;
    CHECK(!evo::parseParkSplit("", w) && !evo::parseParkSplit(nullptr, w) && w == 7);
    CHECK(!evo::parseParkSplit("width=159\nwidth=401\nwidth=0240\nwidth=24o\nwidth= 240\nWIDTH=240\nwidth=\n", w));
    CHECK(!evo::parseParkSplit("width=99999999999999999999\n", w) && w == 7);
    CHECK(evo::parseParkSplit("width=500\nwidth=200\n", w) && w == 200);  // an invalid line changes nothing

    evo::ParkSplit p;
    uint32_t now = 1000;
    CHECK(p.mode() == 0 && !p.parkAssist() && !p.wanted(now, 240, false));
    // Mode 1: iDrive's park view, no strip (as before the strip existed).
    CHECK(p.command(1, now) && p.parkAssist() && !p.wanted(now, 240, false));
    // Mode 2: the strip, with a width, out of reverse, while its lease is fresh.
    CHECK(p.command(2, now) && p.wanted(now, 240, false));
    CHECK(!p.wanted(now, 0, false) && !p.wanted(now, 240, true));
    CHECK(p.wanted(now + 3000, 240, false) && !p.wanted(now + 3001, 240, false));  // the lease
    CHECK(!p.command(2, now + 2900) && p.wanted(now + 5000, 240, false));          // renewed by the next poll
    CHECK(!p.wanted(now + 6000, 240, false));
    // Any other value counts as 1, never as a strip.
    CHECK(p.command(7, now) && p.mode() == 1 && !p.wanted(now, 240, false));
    CHECK(!p.command(-1, now) && p.mode() == 1);  // already 1: no change
    // A reveal: only while the strip shows, once, kept for the episode, forgotten when a new one starts.
    p.command(2, now);
    CHECK(!p.reveal(false) && p.wanted(now, 240, false));
    CHECK(p.reveal(true) && !p.reveal(true) && p.revealed() && !p.wanted(now, 240, false));
    CHECK(!p.command(2, now + 100) && !p.wanted(now + 100, 240, false));  // still the same episode
    CHECK(p.command(1, now));
    CHECK(!p.wanted(now, 240, false) && p.revealed());  // mode 1 within the episode keeps the reveal
    CHECK(p.command(0, now) && !p.parkAssist());
    CHECK(p.command(2, now + 10) && !p.revealed() && p.wanted(now + 10, 240, false));  // a new episode
    // In mode 1 an input reveals nothing (the strip is not shown).
    evo::ParkSplit q;
    q.command(1, now);
    CHECK(!q.reveal(true) && !q.revealed());
    // The clock wrapping during a lease.
    evo::ParkSplit r;
    r.command(2, 0xFFFFFF00u);
    CHECK(r.wanted(0x00000100u, 240, false) && !r.wanted(0x00000C00u, 240, false));
    puts("PASS park split: the park-split file, modes, lease, reveal for the episode");
    return 0;
}
