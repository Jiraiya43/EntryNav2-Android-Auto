// Copyright (c) 2026 Jiraiya43
// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// platform/music_clock.hpp: the phone's music and picture on one clock. A simulated phone captures
// its sound in real time, stamps it on its own clock (as Android Auto phones do: when it reads it, so that messages
// read together carry one stamp) and the link delays it; each message must be heard a fixed time after it was
// captured, whatever the link and the stamps do, and a picture with the sound captured with it.
#include <stdio.h>
#include <stdlib.h>

#include <cmath>
#include <vector>

#include "../platform/music_clock.hpp"

static int failures = 0;
#define CHECK(cond)                                                         \
    do {                                                                    \
        if (!(cond)) {                                                      \
            ++failures;                                                     \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        }                                                                   \
    } while (0)

using evo::MusicClock;

namespace {

const unsigned kFrames = 2048, kRate = 48000;  // a music message: 42.67 ms
const int64_t kD = 42667;                      // about that, in us, for the times of the tests
const int64_t kPhone = 71854024975LL;          // the phone's clock less the car's, in us (a phone up for 20 h)
int64_t kL = MusicClock::kWifiLatencyUs;       // the base latency of the link tested: each in turn (main)

// When message i was captured, from t0: exactly, in whole us.
int64_t at(int64_t t0, int64_t i) {
    return t0 + i * kFrames * 1000000 / kRate;
}

uint32_t stampOf(int64_t phoneUs) {
    return static_cast<uint32_t>(phoneUs / 1000);
}

// A small pseudo-random sequence, the same at each run.
unsigned g_seed = 12345;
int64_t jitter(int64_t mostUs) {
    g_seed = g_seed * 1103515245u + 12345u;
    return static_cast<int64_t>((g_seed >> 8) % static_cast<unsigned>(mostUs + 1));
}

bool near(int64_t a, int64_t b, int64_t withinUs) {
    return a - b <= withinUs && b - a <= withinUs;
}

// The heard time less the capture time, for one message: what must not move.
int64_t lag(MusicClock& clock, int64_t captureUs, int64_t stampPhoneUs, int64_t arrivalUs, bool* placed = nullptr) {
    int64_t playAt = 0;
    const bool ok = clock.place(arrivalUs, stampOf(stampPhoneUs), kFrames, kRate, playAt);
    if (placed) {
        *placed = ok;
    }
    return ok ? playAt - captureUs : -1;
}

// A steady stream: stamps when captured, the link 30 to 60 ms. Each message heard the floor plus the latency after
// its capture: the least way seen so far (30 ms once seen), never more, and the same for all once it is seen.
void steady() {
    MusicClock clock(kL);
    int64_t least = 1000000000;
    for (int i = 0; i < 2000; ++i) {
        const int64_t capture = at(5000000, i), way = 30000 + jitter(30000);
        least = way < least ? way : least;
        CHECK(near(lag(clock, capture, capture + kPhone, capture + way), kL + least, 1500));  // stamps in ms
        CHECK(clock.tolerance() == MusicClock::kHardMs);
    }
    const evo::MusicClockStats s = clock.stats();
    CHECK(s.stamped && !s.unusable && s.nudges == 0 && s.jumps == 0 && s.starts == 0);
}

// Stamps read time, not capture time: the first three messages read together at the start carry one stamp, and later a
// stall of 300 ms on the phone's side sends seven read together. Every message is heard the same time after its
// capture: once the places run ahead of the stamps at the start, they move back with the floor (one nudge, nothing
// heard changes, nothing put right); the burst is placed one after the other, no nudge.
void readTogether() {
    MusicClock clock(kL);
    std::vector<int64_t> lags;
    const int64_t t0 = 3000000, way = 30000;
    for (int i = 0; i < 3; ++i) {
        lags.push_back(lag(clock, at(t0, i), at(t0, 2) + kPhone, at(t0, 2) + way));
    }
    int i = 3;
    for (; i < 400; ++i) {
        lags.push_back(lag(clock, at(t0, i), at(t0, i) + kPhone, at(t0, i) + way));
        CHECK(clock.tolerance() == MusicClock::kHardMs);
    }
    CHECK(clock.stats().nudges == 1);
    // The phone's reader held up 300 ms: seven messages, read and stamped together, sent together.
    const int64_t readAt = at(t0, i + 6);
    for (int k = 0; k < 7; ++k, ++i) {
        lags.push_back(lag(clock, at(t0, i), readAt + kPhone, readAt + way));
    }
    for (; i < 800; ++i) {
        lags.push_back(lag(clock, at(t0, i), at(t0, i) + kPhone, at(t0, i) + way));
    }
    // The first two are placed before the third tells how quick the way was: later, put right by the output (its
    // start silence a little shorter).
    for (size_t k = 2; k < lags.size(); ++k) {
        CHECK(near(lags[k], kL + way, 2500));
    }
    CHECK(lags[0] >= kL + way && lags[1] >= kL + way);
    CHECK(clock.stats().nudges == 1 && clock.stats().jumps == 0);
}

// A phone that reads its messages two at a time, stamping both when it reads the second, and whose sound runs 100 ppm
// slower than its clock: the places follow the stamps (nudged), never more than about kNudgeUs off.
void inPairs() {
    MusicClock clock(kL);
    const int64_t t0 = 1000000, way = 30000;
    for (int i = 0; i < 20000; ++i) {  // 14 min
        const int64_t capture = at(t0, i) + static_cast<int64_t>(at(0, i) * 1e-4);
        const int second = i | 1;  // stamped when the second of the pair was read
        const int64_t readAt = at(t0, second) + static_cast<int64_t>(at(0, second) * 1e-4);
        const int64_t l = lag(clock, capture, readAt + kPhone, readAt + way);
        CHECK(l >= kL + way - MusicClock::kNudgeUs - 2500 && l <= kL + way + kD + MusicClock::kNudgeUs + 2500);
    }
    CHECK(clock.stats().nudges >= 3 && clock.stats().jumps == 0);
}

// Sound the phone lost: 200 ms missing. The messages after it are placed right after the last one, 200 ms early,
// until the stamps have stayed 200 ms ahead for kNudgeMessages messages: then the places move, the next message is to
// be put right exactly (silence in the output), and every message is heard where it was captured. 700 ms missing (or
// a pause): at once.
void lost() {
    MusicClock clock(kL);
    const int64_t t0 = 2000000, way = 25000;
    int i = 0;
    for (; i < 300; ++i) {
        CHECK(near(lag(clock, at(t0, i), at(t0, i) + kPhone, at(t0, i) + way), kL + way, 1500));
    }
    const int64_t missing = 200000;
    for (unsigned k = 0; k < 40; ++k, ++i) {
        const int64_t capture = at(t0, i) + missing;
        const int64_t l = lag(clock, capture, capture + kPhone, capture + way);
        if (k < MusicClock::kNudgeMessages) {
            CHECK(near(l, kL + way - missing, 1500));  // early until the nudge
        } else {
            CHECK(near(l, kL + way, 1500));
        }
        // The message right after the nudge is put right exactly; the others with the usual tolerance.
        CHECK(clock.tolerance() == (k == MusicClock::kNudgeMessages ? 0 : MusicClock::kHardMs));
    }
    CHECK(clock.stats().nudges == 1 && clock.stats().jumps == 0);
    const int64_t pause = 700000;
    for (unsigned k = 0; k < 40; ++k, ++i) {
        const int64_t capture = at(t0, i) + missing + pause;
        CHECK(near(lag(clock, capture, capture + kPhone, capture + way), kL + way, 1500));
    }
    CHECK(clock.stats().nudges == 1 && clock.stats().jumps == 1);
    // A pause of 5 s and the phone's music started again (a new stream): at once, the floor kept.
    clock.newStream();
    const int64_t later = 5000000;
    for (unsigned k = 0; k < 40; ++k, ++i) {
        const int64_t capture = at(t0, i) + missing + pause + later;
        CHECK(near(lag(clock, capture, capture + kPhone, capture + way), kL + way, 1500));
    }
    CHECK(clock.stats().starts == 0);
}

// The phone's clock starts over (stamps 10 s back): everything starts over, the first message heard the latency after
// it came. Stamps far ahead with no time passed here: the same.
void startsOver() {
    MusicClock clock(kL);
    const int64_t t0 = 2000000, way = 40000;
    int i = 0;
    for (; i < 100; ++i) {
        lag(clock, at(t0, i), at(t0, i) + kPhone, at(t0, i) + way);
    }
    for (int k = 0; k < 50; ++k, ++i) {
        CHECK(near(lag(clock, at(t0, i), at(t0, i) + kPhone - 10000000, at(t0, i) + way), kL + way, 1500));
    }
    CHECK(clock.stats().starts == 1);
    for (int k = 0; k < 50; ++k, ++i) {
        CHECK(near(lag(clock, at(t0, i), at(t0, i) + kPhone + 60000000, at(t0, i) + way), kL + way, 1500));
    }
    CHECK(clock.stats().starts == 2);
}

// The floor: a slow start (300 ms) is forgotten as soon as a quicker message comes. A link that stays slow (half the
// latency, for 25 s) does not move the music: no silence put in, then dropped when it is quick again; the floor rises
// only as two clocks drift, LeastOf::kRisePerSecondUs at most. Clocks that do drift (the car's 100 ppm fast) are
// followed.
void floors() {
    MusicClock clock(kL);
    const int64_t t0 = 1000000;
    int i = 0;
    for (; i < 47; ++i) {
        CHECK(near(lag(clock, at(t0, i), at(t0, i) + kPhone, at(t0, i) + 300000), kL + 300000, 1500));
    }
    for (; i < 400; ++i) {
        CHECK(near(lag(clock, at(t0, i), at(t0, i) + kPhone, at(t0, i) + 30000), kL + 30000, 1500));
    }
    const int64_t slowFor = 25000000;
    const int64_t rose = slowFor * evo::LeastOf::kRisePerSecondUs / 1000000;
    for (const int64_t from = at(t0, i); at(t0, i) - from < slowFor; ++i) {
        const int64_t l = lag(clock, at(t0, i), at(t0, i) + kPhone, at(t0, i) + kL / 2);
        CHECK(l >= kL + 30000 - 1500 && l <= kL + 30000 + rose + 1500);
    }
    const int64_t back = i;
    for (; i < back + 100; ++i) {
        CHECK(near(lag(clock, at(t0, i), at(t0, i) + kPhone, at(t0, i) + 30000), kL + 30000, 1500));
    }
    // The car's clock runs 100 ppm fast: what comes seems to take longer and longer; followed within a few ms.
    MusicClock drifting(kL);
    for (int k = 0; k < 7000; ++k) {  // 5 min
        const int64_t capture = at(t0, k);
        const int64_t way = 30000 + static_cast<int64_t>(at(0, k) * 1e-4);
        CHECK(near(lag(drifting, capture, capture + kPhone, capture + way), kL + way, 3500));
    }
    // The floor's rise is not lost to adds that come close together (a burst, many pictures): a low value 0 s, then
    // a higher one every ms from 21 s to 41 s. The low one is forgotten from 31 s (10 to 20 s later): about 10 s of
    // rise at 500 us a second, although no single ms gives a whole us.
    evo::LeastOf often;
    often.add(0, 0);
    for (int64_t t = 21000000; t <= 41000000; t += 1000) {
        often.add(t, 100000000);
    }
    CHECK(often.value() > 4000 && often.value() < 6000);
}

// A long stream (28 min) stamped as it is captured: the places, counted in frames, never drift from the stamps, so
// nothing moves them (counted in a message's duration rounded to the us, they would drift 15 ppm).
void longSteady() {
    MusicClock clock(kL);
    const int64_t t0 = 1000000, way = 30000;
    for (int i = 0; i < 40000; ++i) {
        CHECK(near(lag(clock, at(t0, i), at(t0, i) + kPhone, at(t0, i) + way), kL + way, 2500));
    }
    CHECK(clock.stats().nudges == 0 && clock.stats().jumps == 0);
}

// The phone's sound runs 100 ppm slower than its clock: its places fall behind its stamps and are nudged forward,
// never more than about kNudgeUs off, without a jump.
void drift() {
    MusicClock clock(kL);
    const int64_t t0 = 1000000, way = 30000;
    for (int i = 0; i < 20000; ++i) {  // 14 min
        const int64_t capture = at(t0, i) + static_cast<int64_t>(at(0, i) * 1e-4);
        CHECK(near(lag(clock, capture, capture + kPhone, capture + way), kL + way, MusicClock::kNudgeUs + 2500));
    }
    CHECK(clock.stats().jumps == 0 && clock.stats().nudges >= 3);
}

// Stamps of another unit are found unusable after kCheckMessages messages: the music then plays as it comes.
void units() {
    {
        MusicClock clock(kL);  // nanoseconds where microseconds are meant: 1000 times too far apart
        bool placed = true;
        for (int i = 0; i < 100; ++i) {
            lag(clock, at(1000000, i), (at(1000000, i) + kPhone) * 1000, at(1000000, i) + 30000, &placed);
        }
        CHECK(!placed && clock.stats().unusable);
    }
    {
        MusicClock clock(kL);  // milliseconds where microseconds are meant: 1000 times too close
        bool placed = true;
        for (int i = 0; i < 100; ++i) {
            lag(clock, at(1000000, i), (at(1000000, i) + kPhone) / 1000 + 1000, at(1000000, i) + 30000, &placed);
        }
        CHECK(!placed && clock.stats().unusable);
    }
    {
        MusicClock clock(kL);  // none: not placed, not found unusable
        int64_t playAt = 0;
        CHECK(!clock.place(1000000, 0, kFrames, kRate, playAt) && !clock.stats().unusable && !clock.stats().stamped);
    }
}

// The speed: heard late, faster; early, slower; within kSpeedMostPpm; an error the output put right resets the
// smoothed one. Closed loop: an output that plays each message as long as it lasts divided by the speed, on a car
// whose clock runs 150 ppm slow, starting 20 ms late: within 5 ms in a minute, 2 ms in two, without swinging past.
void speed() {
    MusicClock clock(kL);
    int64_t now = 0;
    for (int i = 0; i < 200; ++i) {
        now += kD;
        clock.heard(now, 30, false);
    }
    CHECK(clock.speed() > 1.0029 && clock.speed() <= 1.0 + MusicClock::kSpeedMostPpm * 1e-6 + 1e-9);
    clock.heard(now, MusicClock::kNoError, false);
    const double kept = clock.speed();
    CHECK(kept > 1.0029 && clock.stats().errorMs == 30);
    clock.heard(now, 300, true);  // put right by the output: the drift only
    CHECK(clock.speed() < kept && clock.speed() > 1.0 && clock.stats().errorMs == 0);
    CHECK(clock.stats().exacts == 0);  // beyond kHardMs: not an exact correction
    for (int i = 0; i < 400; ++i) {
        now += kD;
        clock.heard(now, -30, false);
    }
    CHECK(clock.speed() < 0.997 && clock.speed() >= 1.0 - MusicClock::kSpeedMostPpm * 1e-6 - 1e-9);

    MusicClock loop(kL);
    double error = 20;  // ms
    double least = error;
    for (int i = 0; i < 1406 * 2; ++i) {  // two minutes of messages
        now += kD;
        loop.heard(now, static_cast<int>(lround(error)), false);
        // This message lasts kD / speed once converted; the car's clock plays it 150 ppm slower.
        const double lasts = kD / 1000.0 / loop.speed() * (1 + 150e-6);
        error += lasts - kD / 1000.0;
        least = error < least ? error : least;
        if (i == 1406) {
            CHECK(fabs(error) < 5);
        }
    }
    // The error is what matters; the speed takes up the 150 ppm, the drift's part of it learnt slowly (over minutes).
    CHECK(fabs(error) < 2 && least > -10);
    CHECK(loop.stats().speedPpm > 50 && loop.stats().speedPpm < 300);
}

// An error that stays (40 ms late, under kHardMs): after kExactMessages messages the next one is to be put right
// exactly (tolerance 0), then the tolerance is kHardMs again and the speed only the drift. One that comes and goes is
// left to the speed.
void exact() {
    MusicClock clock(kL);
    const int64_t t0 = 1000000, way = 30000;
    int i = 0;
    int64_t playAt = 0;
    for (; i < 50; ++i) {
        clock.place(at(t0, i) + way, stampOf(at(t0, i) + kPhone), kFrames, kRate, playAt);
        CHECK(clock.tolerance() == MusicClock::kHardMs);
        clock.heard(at(t0, i) + way, 0, false);
    }
    unsigned until = 0;
    for (; i < 200 && clock.tolerance() != 0; ++i, ++until) {
        clock.place(at(t0, i) + way, stampOf(at(t0, i) + kPhone), kFrames, kRate, playAt);
        if (clock.tolerance() != 0) {
            clock.heard(at(t0, i) + way, 40, false);
        }
    }
    CHECK(clock.tolerance() == 0 && until > MusicClock::kExactMessages && until < 3 * MusicClock::kExactMessages);
    clock.heard(at(t0, i) + way, 40, true);  // put right exactly by the output
    CHECK(clock.stats().exacts == 1 && clock.stats().errorMs == 0);
    clock.place(at(t0, i) + way, stampOf(at(t0, i) + kPhone), kFrames, kRate, playAt);
    CHECK(clock.tolerance() == MusicClock::kHardMs);
    ++i;
    // An error that comes and goes stays with the speed.
    for (int k = 0; k < 200; ++k, ++i) {
        clock.place(at(t0, i) + way, stampOf(at(t0, i) + kPhone), kFrames, kRate, playAt);
        CHECK(clock.tolerance() == MusicClock::kHardMs);
        clock.heard(at(t0, i) + way, k % 2 ? 40 : -40, false);
    }
    CHECK(clock.stats().exacts == 1);
}

// CarPlay's re-buffer. A stall of 1.6 s: the first message of what it held back came 570 ms later than the latency
// allows: kept (the output told not to drop it), the latency grown by it, nothing else of the backlog kept, the music
// then heard that much later, the pictures with it. 30 s later the latency comes back by 1 ms a second, the music
// 1000 ppm faster meanwhile, down to the base latency, never below. Past kLatencyMostUs what comes late is dropped. A
// burst read together at a stream's start (the places move earlier: the floor drops) never grows it. A new stream
// starts at the base latency.
void keptLate() {
    MusicClock clock(kL);
    const int64_t t0 = 1000000, way = 30000, pictureWay = 45000;
    int i = 0;
    for (; i < 300; ++i) {
        lag(clock, at(t0, i), at(t0, i) + kPhone, at(t0, i) + way);
        CHECK(clock.dropsLate());
    }
    const int64_t stallEnd = at(t0, i) + 1600000;  // what is captured from here on comes at stallEnd at the earliest
    int64_t now = stallEnd;
    const int first = i;
    for (; at(t0, i) < stallEnd; ++i) {
        const int64_t arrival = stallEnd > at(t0, i) + way ? stallEnd : at(t0, i) + way;
        now = arrival;
        lag(clock, at(t0, i), at(t0, i) + kPhone, arrival);
        if (i == first) {
            CHECK(!clock.dropsLate());  // came 1.6 s after its capture: kept
            const int late = static_cast<int>((arrival - at(t0, i) - way - kL) / 1000);
            CHECK(late > 1500 - kL / 1000 && late < 1600 - kL / 1000);
            clock.heard(arrival, late, false);
            CHECK(near(clock.stats().latencyMs, kL / 1000 + late, 2) && clock.stats().kept == 1);
        } else {
            CHECK(clock.dropsLate());  // the rest of the backlog: in time for the grown latency
            clock.heard(arrival, 0, false);
        }
    }
    const int64_t grown = static_cast<int64_t>(clock.stats().latencyMs) * 1000;
    CHECK(grown > 1500000 && grown < 1600000);
    int64_t due = 0;
    bool held = false;
    for (int k = 0; k < 100; ++k, ++i) {
        const int64_t capture = at(t0, i);
        now = capture + way;
        CHECK(near(lag(clock, capture, capture + kPhone, now), grown + way, 1500));
        clock.heard(now, 0, false);
        CHECK(clock.dropsLate());
        // A picture captured with this sound: due with it, the grown latency after it.
        held = clock.pictureDue(capture + pictureWay, static_cast<uint64_t>(capture + kPhone), true, due);
        if (held) {
            CHECK(near(due, capture + grown + way - MusicClock::kDecoderUs, 1500));
        }
    }
    CHECK(held);
    // Held for kLatencyHoldUs after the late message, then back by 1 ms a second, the music 1000 ppm faster.
    const int64_t keptAt = stallEnd;
    for (; at(t0, i) + way < keptAt + MusicClock::kLatencyHoldUs - 1000000; ++i) {
        lag(clock, at(t0, i), at(t0, i) + kPhone, at(t0, i) + way);
        clock.heard(at(t0, i) + way, 0, false);
    }
    CHECK(clock.stats().latencyMs * 1000 == grown && clock.speed() < 1.0 + 200e-6);
    for (; at(t0, i) + way < keptAt + MusicClock::kLatencyHoldUs + 100000000; ++i) {  // 100 s of coming back
        lag(clock, at(t0, i), at(t0, i) + kPhone, at(t0, i) + way);
        clock.heard(at(t0, i) + way, 0, false);
    }
    CHECK(near(static_cast<int64_t>(clock.stats().latencyMs) * 1000, grown - 100000, 3000));
    CHECK(clock.speed() > 1.0 + 900e-6 && clock.speed() < 1.0 + 1100e-6);
    for (; at(t0, i) + way < keptAt + MusicClock::kLatencyHoldUs + 1400000000; ++i) {  // long enough to be back
        lag(clock, at(t0, i), at(t0, i) + kPhone, at(t0, i) + way);
        clock.heard(at(t0, i) + way, 0, false);
    }
    CHECK(clock.stats().latencyMs * 1000 == kL && clock.speed() < 1.0 + 200e-6);
    CHECK(near(lag(clock, at(t0, i), at(t0, i) + kPhone, at(t0, i) + way), kL + way, 1500));
    ++i;

    // Past kLatencyMostUs: a stall of 3.5 s grows it to the most, then what is still late is dropped.
    const int64_t longEnd = at(t0, i) + 3500000;
    lag(clock, at(t0, i), at(t0, i) + kPhone, longEnd);
    CHECK(!clock.dropsLate());
    clock.heard(longEnd, 2400, false);
    CHECK(clock.stats().latencyMs * 1000 == MusicClock::kLatencyMostUs &&
          clock.latencyUs() == MusicClock::kLatencyMostUs);
    ++i;
    // Still 400 ms late at the most: dropped at once, put right exactly (tolerance 0), not half a second later.
    lag(clock, at(t0, i), at(t0, i) + kPhone, longEnd + 1000);
    CHECK(clock.dropsLate() && clock.tolerance() == 0);
    clock.heard(longEnd + 1000, 400, true);
    CHECK(clock.stats().latencyMs * 1000 == MusicClock::kLatencyMostUs && clock.stats().kept == 2);
    ++i;
    lag(clock, at(t0, i), at(t0, i) + kPhone, longEnd + 2000);
    CHECK(clock.tolerance() == MusicClock::kHardMs);  // the next ones as usual

    // A new stream while the output still holds the last one's sound: after it, up to the latency of the moment;
    // at the base latency when it holds less, or nothing.
    clock.newStream(1500000);
    CHECK(clock.latencyUs() == 1500000);  // 2 s before, 1.5 s still held: right after it
    clock.newStream(1800000);
    CHECK(clock.latencyUs() == 1500000);  // never more than the latency of the moment
    clock.newStream(kL / 2);
    CHECK(clock.latencyUs() == kL);

    // A new stream: at the base latency again. The burst read together at its start moves the floor down: never kept.
    clock.newStream();
    CHECK(clock.stats().latencyMs * 1000 == kL);
    const int64_t s0 = at(t0, i + 1000);
    const int64_t burstAt = s0 + way;
    for (int k = 0; k < 20; ++k) {
        lag(clock, s0 + k * kD, s0 + k * kD + kPhone + 50000000, burstAt + k * 100);
        CHECK(clock.dropsLate());
        clock.heard(burstAt + k * 100, k ? 700 : 0, k != 0);  // the output drops the start's silence for them
    }
    CHECK(clock.stats().latencyMs * 1000 == kL && clock.stats().kept == 2);
}

// Pictures: stamped on the music's clock, a picture is due when the sound captured with it is heard, less what the
// decoder takes, and later by what the music is heard late; stamped on a clock of their own (another base), on their
// own floor; not held without the music, without the car's output, before their stamps are checked, or with stamps of
// another unit; a still screen (a picture every 300 ms) before a video does not keep the video from being held; a
// stream of pictures that starts over (stamps 2 s back) starts its floor over.
// The car's output, as far as its holes go: when what it holds will have been heard.
struct Output {
    double endUs;
    unsigned holes, silences;
    int silenceMs;
    Output() : endUs(0), holes(0), silences(0), silenceMs(0) {}
    void push(MusicClock& clock, int64_t captureUs, int64_t nowUs) {
        int64_t at = 0;
        CHECK(clock.place(nowUs, stampOf(captureUs + kPhone), kFrames, kRate, at));
        const bool open = endUs != 0;
        if (open && nowUs > endUs) {
            ++holes;
        }
        endUs = endUs > nowUs ? endUs : nowUs;
        const int late = static_cast<int>((endUs - static_cast<double>(at)) / 1000);
        const int tolerance = open ? clock.tolerance() : 0;
        bool corrected = false;
        if (late < -tolerance) {
            endUs += -late * 1000.0;
            corrected = true;
            silences += open ? 1 : 0;
            silenceMs += open ? -late : 0;
        } else if (late > tolerance && clock.dropsLate()) {
            endUs -= late * 1000.0;
            corrected = true;
        }
        endUs += kFrames * 1e6 / kRate / clock.speed();
        clock.heard(nowUs, late, corrected);
    }
};

// A link slower than the music for a while (#79): from the limit of the latency on, each message comes 12 ms later than
// the one before, for 2 s. A hole at the first, one at the second with 200 ms more sound waited for, and none for the
// 16 messages after it: 2 holes each time, not one before each of the 47 messages. The latency is then as long as the
// worst of them needed, kept 30 s.
void slowerThanItPlays() {
    MusicClock clock(kL);
    Output out;
    const int64_t t0 = 200000000, quick = 30000;
    int i = 0;
    for (; i < 200; ++i) {
        out.push(clock, at(t0, i), at(t0, i) + quick);
    }
    CHECK(!out.holes && !out.silences && clock.stats().latencyMs * 1000 == kL);
    int64_t way = quick + kL - 100000;
    for (int k = 0; k < 8; ++k, ++i, way += 12000) {
        out.push(clock, at(t0, i), at(t0, i) + way);  // later and later, still in time
    }
    CHECK(!out.holes && clock.stats().kept == 0);
    for (int k = 0; k < 47; ++k, ++i, way += 12000) {
        out.push(clock, at(t0, i), at(t0, i) + way);
        if (k == 3) {
            CHECK(out.holes == 2 && out.silences == 1 && out.silenceMs >= 199 && out.silenceMs <= 201);
            CHECK(clock.stats().kept == 1);
        } else if (k > 3 && k < 18) {
            CHECK(out.holes == 2 && out.silences == 1);
        }
    }
    CHECK(out.holes == 6 && out.silences == 3 && out.silenceMs <= 603);
    const int grown = clock.stats().latencyMs;
    CHECK(grown * 1000 > way - 12000 - quick && grown * 1000 < way - quick + 200000);
    for (const int from = i; i < from + 200; ++i) {
        out.push(clock, at(t0, i), at(t0, i) + quick);
    }
    CHECK(out.holes == 6 && clock.stats().latencyMs == grown);
}

// Not slower, but stopped: the phone silent, then all its music at once, its first message late by less than the output
// tolerates. One hole, nothing waited for, the latency as it was; the same 5 s later. A second stall 1.3 s after the
// first is another matter: the third of them would not be heard.
void stoppedNotSlower() {
    for (int apart = 0; apart < 2; ++apart) {
        MusicClock clock(kL);
        Output out;
        const int64_t t0 = 2000000, quick = 30000;
        int i = 0;
        for (; i < 100; ++i) {
            out.push(clock, at(t0, i), at(t0, i) + quick);
        }
        for (int stall = 0; stall < 2; ++stall) {
            const int64_t until = at(t0, i) + quick + kL + 60000;
            for (; at(t0, i) + quick < until; ++i) {
                out.push(clock, at(t0, i), until);
            }
            const bool close = stall && !apart;
            CHECK(out.holes == stall + 1u && out.silences == close && clock.stats().kept == close);
            for (const int from = i; i < from + (apart ? 120 : 30); ++i) {
                out.push(clock, at(t0, i), at(t0, i) + quick);
            }
        }
        CHECK(near(clock.stats().latencyMs, kL / 1000 + (apart ? 0 : 260), 2) && out.holes == 2);
    }
    // One message a little late, then another as late 4 s on: two of a kind too far apart.
    MusicClock clock(kL);
    Output out;
    int i = 0;
    for (; i < 300; ++i) {
        const bool late = i == 100 || i == 200;
        out.push(clock, at(2000000, i), at(2000000, i) + (late ? 30000 + kL + 50000 : 30000));
    }
    CHECK(!out.silences && clock.stats().kept == 0);
}

void pictures() {
    MusicClock clock(kL);
    const int64_t t0 = 1000000, way = 30000, pictureWay = 45000;
    int64_t due = 0;
    unsigned held = 0;
    for (int i = 0; i < 600; ++i) {
        const int64_t capture = at(t0, i);
        lag(clock, capture, capture + kPhone, capture + way);
        // A picture captured with this sound, read a little later.
        if (clock.pictureDue(capture + pictureWay, static_cast<uint64_t>(capture + kPhone), true, due)) {
            ++held;
            CHECK(near(due, capture + kL + way - MusicClock::kDecoderUs, 1500));
        }
    }
    CHECK(held >= 600 - 40);  // from the second comparison of the picture's stamps, about a second
    evo::MusicClockStats s = clock.stats();
    CHECK(s.pictures == 1 && s.floorsKnown && near(s.floorsApartMs, (pictureWay - way) / 1000, 2));
    // The music heard 20 ms late (left to the speed): the picture follows it.
    for (int k = 0; k < 40; ++k) {
        clock.heard(at(t0, 599) + way, 20, false);
    }
    const int64_t capture = at(t0, 600);
    lag(clock, capture, capture + kPhone, capture + way);
    CHECK(clock.pictureDue(capture + pictureWay, static_cast<uint64_t>(capture + kPhone), true, due));
    CHECK(near(due, capture + kL + way - MusicClock::kDecoderUs + 20000, 1500));
    // Not held when the car's output does not play, nor once the music stopped coming.
    CHECK(!clock.pictureDue(capture + pictureWay, static_cast<uint64_t>(capture + kPhone), false, due));
    CHECK(!clock.pictureDue(capture + MusicClock::kActiveUs + 100000,
                            static_cast<uint64_t>(capture + MusicClock::kActiveUs + kPhone), true, due));
    CHECK(clock.stats().pictures == 0);
    // Pictures on another base (from 0): on their own floor.
    MusicClock own(kL);
    for (int i = 0; i < 600; ++i) {
        const int64_t c = at(t0, i);
        lag(own, c, c + kPhone, c + way);
        if (own.pictureDue(c + pictureWay, static_cast<uint64_t>(c - t0), true, due) && i > 100) {
            CHECK(near(due, c + pictureWay + kL - MusicClock::kDecoderUs, 1500));
        }
    }
    CHECK(own.stats().pictures == 2);
    // Starts over: stamps 2 s back, its floor learnt again (otherwise the old one would put it 2 s late), still held.
    unsigned again = 0;
    for (int i = 600; i < 700; ++i) {
        const int64_t c = at(t0, i);
        lag(own, c, c + kPhone, c + way);
        const int64_t pts = c - t0 - 2000000 - at(0, 600);
        if (own.pictureDue(c + pictureWay, static_cast<uint64_t>(pts), true, due)) {
            ++again;
            CHECK(near(due, c + pictureWay + kL - MusicClock::kDecoderUs, 1500));
        }
    }
    CHECK(again == 100);
    // Stamps of another unit (nanoseconds): never held, found unusable.
    MusicClock ns(kL);
    bool any = false;
    for (int i = 0; i < 300; ++i) {
        const int64_t c = at(t0, i);
        lag(ns, c, c + kPhone, c + way);
        any = ns.pictureDue(c + pictureWay, static_cast<uint64_t>((c + kPhone) * 1000), true, due) || any;
    }
    CHECK(!any && ns.stats().picturesUnusable);
    // Stamps unusable for 5 s (nanoseconds), then usable (microseconds): held again, the last comparisons decide.
    MusicClock changing(kL);
    unsigned heldLater = 0;
    for (int k = 0; k < 400; ++k) {  // 17 s
        const int64_t c = at(t0, k);
        lag(changing, c, c + kPhone, c + way);
        const int64_t pts = k < 120 ? (c + kPhone) * 1000 : c + kPhone;
        const bool h = changing.pictureDue(c + pictureWay, static_cast<uint64_t>(pts), true, due);
        if (k < 120) {
            CHECK(!h);
        }
        heldLater += k >= 300 && h ? 1 : 0;
    }
    CHECK(heldLater == 100);
    // A still screen first: a picture every 300 ms with the music for 9 s, then a video. Held from its first picture.
    MusicClock still(kL);
    int i = 0;
    for (int64_t next = 0; i < 220; ++i) {
        const int64_t c = at(t0, i);
        lag(still, c, c + kPhone, c + way);
        if (c >= next) {
            still.pictureDue(c + pictureWay, static_cast<uint64_t>(c + kPhone), true, due);
            next = c + 300000;
        }
    }
    unsigned videoHeld = 0;
    for (; i < 400; ++i) {
        const int64_t c = at(t0, i);
        lag(still, c, c + kPhone, c + way);
        videoHeld += still.pictureDue(c + pictureWay, static_cast<uint64_t>(c + kPhone), true, due) ? 1 : 0;
    }
    CHECK(videoHeld == 180);
    // A phone up for more than 49.7 days, or 99: the music's stamps (ms on 32 bits) have wrapped once or twice, the
    // picture's (us on 64) not: still one clock.
    for (int64_t turns = 1; turns <= 2; ++turns) {
        MusicClock wrapped(kL);
        const int64_t up = turns * (static_cast<int64_t>(1) << 32) * 1000 + 3600000000LL;
        for (int k = 0; k < 300; ++k) {
            const int64_t c = at(t0, k);
            lag(wrapped, c, c + up, c + way);
            if (wrapped.pictureDue(c + pictureWay, static_cast<uint64_t>(c + up), true, due) && k > 50) {
                CHECK(near(due, c + kL + way - MusicClock::kDecoderUs, 1500));
            }
        }
        CHECK(wrapped.stats().pictures == 1);
    }
}

}  // namespace

int main() {
    CHECK(MusicClock::latencyFor(false) == 800000 && MusicClock::latencyFor(true) == 200000);
    for (int usb = 0; usb < 2; ++usb) {
        kL = MusicClock::latencyFor(usb != 0);
        const int before = failures;
        steady();
        readTogether();
        inPairs();
        lost();
        startsOver();
        floors();
        longSteady();
        drift();
        units();
        speed();
        exact();
        pictures();
        keptLate();
        slowerThanItPlays();
        stoppedNotSlower();
        if (failures != before) {
            fprintf(stderr, "test_music_clock: with the base latency of %s\n", usb ? "USB" : "the unit's Wi-Fi");
        }
    }
    if (failures) {
        fprintf(stderr, "test_music_clock: %d failure(s)\n", failures);
        return 1;
    }
    puts(
        "PASS music clock, 0.8 s over the unit's Wi-Fi and 0.2 s over USB: each message heard the latency after its "
        "capture through link delays, stamps read "
        "together or in pairs, sound lost (silence put in exactly, then on time), pauses, a clock that starts over, a "
        "slow start, a link that stays slow (no silence, no skip), clocks that drift; stamps of another unit unused; "
        "the speed follows the error and settles, an error that stays put right exactly; pictures with their sound on "
        "one clock or on their own, after a still screen too; late sound kept and the latency grown by it, as "
        "CarPlay re-buffers, then back to the link's own, never for a stream's starting burst; music that comes slower "
        "than it plays waited for once, not cut at every message");
    return 0;
}
