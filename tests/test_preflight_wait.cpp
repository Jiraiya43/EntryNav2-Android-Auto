// Copyright (c) 2026 Jiraiya43
// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The supervisor's wait between two start checks, and when it looks at the hotspot (platform/preflight_wait.hpp), on
// a clock the test moves.
#include <stdio.h>

#include "preflight_wait.hpp"

static int failures = 0;
#define CHECK(cond)                                                         \
    do {                                                                    \
        if (!(cond)) {                                                      \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            ++failures;                                                     \
        }                                                                   \
    } while (0)

namespace {
// The car as the wait sees it: a clock that only sleeps and looks move, a stop and a hotspot that come at a time.
struct Car {
    uint32_t now, start;
    uint32_t stopAt, upAt;  // 0: never
    uint32_t lookMs;        // what a look at the hotspot takes
    unsigned looks, sleeps;

    explicit Car(uint32_t at) : now(at), start(at), stopAt(0), upAt(0), lookMs(0), looks(0), sleeps(0) {}
    uint32_t waited() const { return now - start; }
    evo::PreflightWaitEnd wait(bool look) {
        Car* const c = this;
        return evo::preflightWait(
            look, [c]() { return c->now; },
            [c](uint32_t ms) {
                c->now += ms;
                ++c->sleeps;
            },
            [c]() { return c->stopAt && c->now - c->start >= c->stopAt; },
            [c]() {
                ++c->looks;
                c->now += c->lookMs;
                return c->upAt && c->now - c->start >= c->upAt;
            });
    }
};

void waits(uint32_t at) {
    {  // Nothing to look at: the whole 5 s, as before, without a look.
        Car c(at);
        CHECK(c.wait(false) == evo::kWaitOver);
        CHECK(c.waited() == evo::kPreflightWaitMs && c.sleeps == 10 && c.looks == 0);
    }
    {  // The hotspot up 1.2 s later: seen at the third slice, 3.5 s sooner than the whole wait.
        Car c(at);
        c.upAt = 1200;
        CHECK(c.wait(true) == evo::kWaitReady);
        CHECK(c.waited() == 1500 && c.looks == 3);
    }
    {  // Already up at the first look.
        Car c(at);
        c.upAt = 1;
        CHECK(c.wait(true) == evo::kWaitReady);
        CHECK(c.waited() == evo::kPreflightSliceMs && c.looks == 1);
    }
    {  // Never up: the whole wait, looked at after each slice.
        Car c(at);
        CHECK(c.wait(true) == evo::kWaitOver);
        CHECK(c.waited() == evo::kPreflightWaitMs && c.looks == 10);
    }
    {  // Looks that take 2 s each (hostapd_cli's limit): the wait is still 5 s on the clock, not ten slices of 2.5 s.
        Car c(at);
        c.lookMs = 2000;
        CHECK(c.wait(true) == evo::kWaitOver);
        CHECK(c.waited() == evo::kPreflightWaitMs && c.looks == 2 && c.sleeps == 2);
    }
    {  // A stop asked before the wait, and during it: no look after it, the hotspot up or not.
        Car c(at);
        c.stopAt = 1;
        c.start = at - 1;
        CHECK(c.wait(true) == evo::kWaitStopped);
        CHECK(c.sleeps == 0 && c.looks == 0);
        Car d(at);
        d.stopAt = 900;
        d.upAt = 900;
        CHECK(d.wait(true) == evo::kWaitStopped);
        CHECK(d.waited() == 1000 && d.looks == 1);
    }
}

void watch() {
    {  // Never asked: nothing to look for.
        evo::HotspotWatch w;
        CHECK(!w.worthLooking(0) && !w.worthLooking(50000));
    }
    {  // Asked at 21 s of uptime, as on the car: looked at for 20 s, then no more.
        evo::HotspotWatch w;
        w.asked(21000);
        CHECK(w.worthLooking(21000) && w.worthLooking(25000) && w.worthLooking(40999));
        CHECK(!w.worthLooking(41000) && !w.worthLooking(140000));
        w.asked(81000);  // the second request, a minute later
        CHECK(w.worthLooking(90000) && !w.worthLooking(101000));
    }
    {  // The clock wraps.
        evo::HotspotWatch w;
        w.asked(0xFFFFF000u);
        CHECK(w.worthLooking(0x00001000u));
        CHECK(!w.worthLooking(0xFFFFF000u + evo::HotspotWatch::kLookMs));
    }
}
}  // namespace

int main() {
    waits(1000);
    waits(0xFFFFF800u);  // across the 32-bit wrap of the millisecond clock
    watch();
    if (failures) {
        fprintf(stderr, "%d failure(s)\n", failures);
        return 1;
    }
    puts("PASS preflight wait: 5 s on the clock, ended by a stop or by the hotspot once wland was asked, clock wrap");
    return 0;
}
