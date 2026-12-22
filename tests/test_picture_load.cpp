// Copyright (c) 2026 Jiraiya43
// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The phone's picture weighed (platform/picture_load.hpp): a video or its own screens.
#include <stdio.h>

#include "picture_load.hpp"

namespace {

int g_failed = 0;

#define CHECK(x)                                                \
    do {                                                        \
        if (!(x)) {                                             \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); \
            ++g_failed;                                         \
        }                                                       \
    } while (0)

// The main loop's pace: a call every 100 ms, the picture at `perSecond` bytes a second, for `ms`.
struct Phone {
    evo::PictureLoad load;
    uint32_t now, total;
    unsigned changes;
    Phone() : now(5000), total(0xfffff000u), changes(0) { load.add(now, total); }  // the count wraps in the test
    void run(uint32_t ms, uint32_t perSecond) {
        for (uint32_t t = 0; t < ms; t += 100) {
            now += 100;
            total += perSecond / 10;
            changes += load.add(now, total) ? 1 : 0;
        }
    }
};

void checkMapAndVideo() {
    Phone p;
    p.run(60000, 30000);  // a map under music
    CHECK(!p.load.video() && p.changes == 0 && p.load.lastSecond() == 30000);
    p.run(2000, 400000);  // scrolled by hand for 2 s: not a video
    p.run(5000, 30000);
    CHECK(!p.load.video() && p.changes == 0);
    p.run(2900, 400000);  // a clip starts: not before 3 whole seconds of it
    CHECK(!p.load.video());
    p.run(1200, 400000);
    CHECK(p.load.video() && p.changes == 1 && p.load.lastSecond() == 400000);
    p.run(3000, 100000);  // a calmer scene, a second of buffering: still the video
    p.run(1000, 0);
    p.run(9000, 300000);
    CHECK(p.load.video() && p.changes == 1);
    p.run(9500, 20000);  // back to the phone's screens: after 10 whole seconds of them
    CHECK(p.load.video());
    p.run(1000, 20000);
    CHECK(!p.load.video() && p.changes == 2);
}

void checkEdges() {
    // A session's first 15 s never make a video, however heavy; the seconds right after them do.
    Phone open;
    open.run(14900, 500000);
    CHECK(!open.load.video() && open.changes == 0);
    open.run(200, 500000);
    CHECK(open.load.video());
    // Exactly at the two limits.
    Phone p;
    p.run(15000, 0);
    p.run(3100, evo::PictureLoad::kVideoBytes);
    CHECK(p.load.video());
    p.run(12000, evo::PictureLoad::kStillBytes);  // not under it: stays
    CHECK(p.load.video());
    p.run(10100, evo::PictureLoad::kStillBytes - 10);
    CHECK(!p.load.video());
    // A caller that stops for a while (the loop held by something): the seconds it skipped weigh nothing, and
    // what came meanwhile counts for one second only.
    Phone q;
    q.now += 7000;
    q.total += 7 * 400000;
    q.load.add(q.now, q.total);
    CHECK(!q.load.video());
    // A new session starts from its screens.
    Phone r;
    r.run(16000, 500000);
    CHECK(r.load.video());
    r.load.reset();
    CHECK(!r.load.video() && r.load.lastSecond() == 0);
    r.run(14000, 500000);
    CHECK(!r.load.video());
}

// The car stops or moves off (restart()): a map that weighed a video in drive is none at a standstill, however long;
// a clip at a red light is one after 3 whole seconds there, with no new wait for a session's first seconds; moving
// off ends it at once.
void checkStops() {
    Phone p;
    p.run(16000, 0);       // the session's first seconds are over
    p.run(30000, 400000);  // a map in drive weighs a video
    CHECK(p.load.video());
    p.load.restart(p.now);  // the car stops
    CHECK(!p.load.video());
    p.run(20000, 20000);  // the map stands still
    CHECK(!p.load.video());
    p.load.restart(p.now);  // moves off, then a red light where a clip plays
    p.run(5000, 400000);
    p.load.restart(p.now);
    p.run(2900, 400000);
    CHECK(!p.load.video());
    p.run(1200, 400000);
    CHECK(p.load.video());
    p.load.restart(p.now);  // the light turns green
    CHECK(!p.load.video());
    // What came in the second the car stopped is not counted for the stop.
    Phone q;
    q.run(16000, 0);
    q.run(2500, 400000);
    q.load.restart(q.now);
    q.run(2900, 400000);
    CHECK(!q.load.video());
    q.run(200, 400000);
    CHECK(q.load.video());
}

// The driver goes through lists at a standstill: heavy, but never a video; one that was called so ends at once.
void checkInput() {
    Phone p;
    p.run(16000, 0);
    for (int i = 0; i < 20; ++i) {
        p.load.input(p.now);
        p.run(1500, 400000);
        CHECK(!p.load.video());
    }
    p.run(3400, 400000);  // 4.9 s after the last input
    CHECK(!p.load.video());
    p.run(300, 400000);  // a clip picked, and left to play: a video after 2 + 3 s
    CHECK(p.load.video());
    p.load.input(p.now);
    CHECK(!p.load.video());
}

}  // namespace

int main() {
    checkMapAndVideo();
    checkEdges();
    checkStops();
    checkInput();
    if (g_failed) {
        printf("FAIL picture load: %d checks failed\n", g_failed);
        return 1;
    }
    puts(
        "PASS picture load: a map, a map scrolled by hand, a video after 3 s, its calm scenes, the phone's "
        "screens after 10 s, a session's first 15 s, the limits, a caller that stops, a new session, the car's stops "
        "and starts, the driver's inputs");
    return 0;
}
