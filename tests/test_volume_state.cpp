// Copyright (c) 2026 Jiraiya43
// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// What the volume pill shows: the knob's level on a change or after a key, another source's only as the call's volume
// during a call or as the volume of a voice the knob just changed, and mute, which the car's sound table puts right.
#include <stdio.h>
#include <stdlib.h>

#include "volume_state.hpp"

#define CHECK(x)                                                 \
    do {                                                         \
        if (!(x)) {                                              \
            fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #x); \
            exit(1);                                             \
        }                                                        \
    } while (0)

namespace {

evo::VolumeLevel level(unsigned value, unsigned min, unsigned max) {
    evo::VolumeLevel l = {value, min, max};
    return l;
}

bool shows(const evo::VolumeState::Shown& s, unsigned value, unsigned min, unsigned max) {
    return s.show && s.level.value == value && s.level.min == min && s.level.max == max;
}

void atClock(uint32_t t) {
    evo::VolumeState v;
    CHECK(!v.known() && !v.muted());
    // The MINI F57 at connection: another source's level, again and again, while the knob's volume is 3.
    for (int i = 0; i < 10; ++i) {
        CHECK(!v.level(level(25, 25, 100), t + 300 * i).show);
    }
    CHECK(!v.known());
    // The first level of the knob's volume, the car's answer at the start (#288): known, not shown; the same one again,
    // nothing having changed, does not show either.
    CHECK(!v.level(level(3, 0, 100), t + 4000).show && v.known());
    CHECK(!v.level(level(3, 0, 100), t + 4300).show);
    // A change shows.
    CHECK(shows(v.level(level(5, 0, 100), t + 5000), 5, 0, 100));
    // A volume key: the next level shows even unchanged (the knob at its end stop), not one past the window.
    v.volumeKey(t + 6000);
    CHECK(shows(v.level(level(5, 0, 100), t + 6100), 5, 0, 100));
    CHECK(!v.level(level(5, 0, 100), t + 6000 + evo::VolumeState::kKeyWindowMs + 1).show);
    // The audio knob: muted, the speaker crossed out at the minimum; the level kept for later.
    CHECK(shows(v.audioButton(t + 7000), 0, 0, 100) && v.muted());
    CHECK(shows(v.level(level(5, 0, 100), t + 7100), 0, 0, 100));  // within the button's window: still muted
    // Pressed again: the sound back, at its level.
    CHECK(shows(v.audioButton(t + 8000), 5, 0, 100) && !v.muted());
    // A volume step ends a mute, as iDrive does.
    v.audioButton(t + 9000);
    CHECK(v.muted());
    v.volumeKey(t + 9500);
    CHECK(!v.muted() && shows(v.level(level(6, 0, 100), t + 9600), 6, 0, 100));
    // The button before any level: muted, nothing to show yet.
    evo::VolumeState fresh;
    CHECK(!fresh.audioButton(t).show && fresh.muted());
    CHECK(shows(fresh.level(level(8, 0, 40), t + 100), 0, 0, 40));
    // A first level right after a key (a car that gave none at the start): the knob turned, it shows.
    evo::VolumeState turned;
    turned.volumeKey(t);
    CHECK(shows(turned.level(level(9, 0, 40), t + 20), 9, 0, 40) && turned.known());
}

// A call on the MINI F56 of #88 (service log): the knob's volume at 33, then the call's volume between 25 and 100.
void duringCall(uint32_t t) {
    evo::VolumeState v;
    CHECK(!v.level(level(33, 0, 100), t).show && v.known());
    // The call starts: its volume comes by itself and does not show; the knob and the wheel then move it.
    v.call(true);
    CHECK(!v.level(level(53, 25, 100), t + 250).show);
    v.volumeKey(t + 3500);
    CHECK(shows(v.level(level(55, 25, 100), t + 3500), 55, 25, 100));
    v.volumeKey(t + 3600);
    CHECK(shows(v.level(level(57, 25, 100), t + 3600), 57, 25, 100));
    // The same level again, no key: nothing; a change without a key shows.
    CHECK(!v.level(level(57, 25, 100), t + 3600 + evo::VolumeState::kKeyWindowMs + 1).show);
    CHECK(shows(v.level(level(53, 25, 100), t + 9000), 53, 25, 100));
    // The call ends: its last level, sent again, does not show; the knob's comes back as before.
    v.call(false);
    v.volumeKey(t + 10000);
    CHECK(!v.level(level(55, 25, 100), t + 10000).show);
    CHECK(shows(v.level(level(35, 0, 100), t + 10100), 35, 0, 100));
    // Next call: its first level, the same as the last one, still does not show by itself.
    v.call(true);
    CHECK(!v.level(level(55, 25, 100), t + 20000).show);
    v.volumeKey(t + 21000);
    CHECK(shows(v.level(level(57, 25, 100), t + 21000), 57, 25, 100));
}

// A voice over the music, at the times and levels of three cars' logs: the knob moves the voice's volume.
void duringVoice(uint32_t t) {
    {  // An F45 (#79): the guidance speaks, two steps, then the music's level again 0.29 s after the last one.
        evo::VolumeState v;
        v.level(level(40, 0, 100), t);
        CHECK(!v.level(level(66, 25, 100), t + 100).show);  // the voice's level, by itself
        v.volumeKey(t + 5000);
        CHECK(shows(v.level(level(70, 25, 100), t + 5001), 70, 25, 100));
        v.volumeKey(t + 5100);
        CHECK(shows(v.level(level(74, 25, 100), t + 5101), 74, 25, 100));
        v.volumeKey(t + 5400);
        CHECK(shows(v.level(level(44, 0, 100), t + 5690), 44, 0, 100));
    }
    {  // The reference G20, after a start: a first level of the second slot comes with the first step, then the
       // music's.
        evo::VolumeState v;
        v.level(level(1, 0, 100), t);
        v.volumeKey(t + 9000);
        CHECK(!v.level(level(48, 25, 100), t + 9000).show);
        CHECK(shows(v.level(level(4, 0, 100), t + 9043), 4, 0, 100));
        // Sent again after another step, unchanged: still not the knob's.
        v.volumeKey(t + 9200);
        CHECK(!v.level(level(48, 25, 100), t + 9200).show);
        // Changed, but long after the last step, or after a press of the knob: not the driver's doing.
        CHECK(!v.level(level(50, 25, 100), t + 9200 + evo::VolumeState::kKeyWindowMs + 1).show);
        v.audioButton(t + 20000);
        CHECK(!v.level(level(52, 25, 100), t + 20100).show);
    }
}

// The car's own mute, read in its sound table every 0.1 s (Android Auto's sound through the car).
struct Table {
    evo::VolumeState v;
    uint32_t now;
    bool on;
    unsigned corrections;
    evo::VolumeState::Shown last;
    Table(uint32_t t, bool muted) : now(t), on(muted), corrections(0), last() {
        CHECK(!v.level(level(40, 0, 100), now).show);
    }
    void run(uint32_t ms) {
        for (uint32_t end = now + ms; now != end; now += 100) {
            const evo::VolumeState::Shown s = v.carMute(on, now);
            if (s.show) {
                ++corrections;
                last = s;
            }
        }
    }
};

void carsMute(uint32_t t) {
    {  // Muted since the last drive (13 starts out of 31): the first press brings the sound back.
        Table c(t, true);
        c.run(300);
        CHECK(c.v.muted() && !c.corrections);
        CHECK(shows(c.v.audioButton(c.now), 40, 0, 100) && !c.v.muted());
        c.run(100);
        c.on = false;
        c.run(5000);
        CHECK(!c.v.muted() && !c.corrections);
    }
    {  // A press that mutes: the table follows up to half a second later, and is not believed before.
        Table c(t, false);
        c.run(3000);
        CHECK(shows(c.v.audioButton(c.now), 0, 0, 100));
        c.run(400);
        CHECK(c.v.muted());
        c.on = true;
        c.run(5000);
        CHECK(c.v.muted() && !c.corrections);
        // Two quick presses: the mute passes through the table, the speaker does not flicker.
        c.on = false;
        c.v.audioButton(c.now);
        c.run(5000);
        CHECK(!c.v.muted() && c.v.audioButton(c.now).show && c.v.muted());
        c.run(200);
        CHECK(shows(c.v.audioButton(c.now), 40, 0, 100));
        c.run(100);
        c.on = true;
        c.run(100);
        c.on = false;
        c.run(5000);
        CHECK(!c.v.muted() && !c.corrections);
    }
    {  // An F20 (#545): muted, the guidance's volume turned, the music still muted: the next press brings it back.
        Table c(t, false);
        c.v.level(level(46, 25, 100), c.now);
        c.v.audioButton(c.now);
        c.run(400);
        c.on = true;
        c.run(5000);
        c.v.volumeKey(c.now);
        CHECK(shows(c.v.level(level(44, 25, 100), c.now), 44, 25, 100));  // heard over the mute: not crossed out
        c.run(evo::VolumeState::kKeyWindowMs + 200);
        CHECK(c.v.muted() && !c.corrections);
        CHECK(shows(c.v.audioButton(c.now), 40, 0, 100));
    }
    {  // The same car: a step right after the press that muted, which the car did not take; pressed again within a
       // second, the speaker shows crossed out and is put right as soon as the mute leaves the table.
        Table c(t, false);
        c.v.audioButton(c.now);
        c.run(200);
        c.on = true;
        c.v.volumeKey(c.now);
        c.run(900);
        CHECK(shows(c.v.audioButton(c.now), 0, 0, 100));
        c.on = false;
        c.run(100);
        CHECK(c.corrections == 1 && shows(c.last, 40, 0, 100) && !c.v.muted());
        c.run(5000);
        CHECK(c.corrections == 1);
    }
    {  // No level known: nothing to show, the state right all the same.
        evo::VolumeState v;
        CHECK(!v.carMute(true, t).show && v.muted() && !v.audioButton(t + 100).show && !v.muted());
        CHECK(!v.audioButton(t + 200).show && v.muted() && !v.carMute(false, t + 300).show && !v.muted());
    }
}

}  // namespace

int main() {
    atClock(1000);
    atClock(0xFFFFF000u);  // across the 32-bit wrap of the millisecond clock
    atClock(0);            // a key at time 0 still counts
    duringCall(1000);
    duringCall(0xFFFFF000u);
    duringVoice(1000);
    duringVoice(0xFFFFF000u);
    carsMute(1000);
    carsMute(0xFFFFF000u);
    puts(
        "PASS volume state: another source's level ignored, the first one and repeats held back, keys, mute by the "
        "audio knob");
    puts("PASS volume state: during a call, the call's volume shows after a key or on a change (#88)");
    puts(
        "PASS volume state: the volume of a voice shows when the knob changes it (#79); the car's own mute, read in "
        "its table, puts the speaker right (#545)");
    return 0;
}
