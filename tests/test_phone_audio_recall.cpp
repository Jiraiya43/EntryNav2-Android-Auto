// Copyright (c) 2026 Jiraiya43
// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// platform/phone_audio_recall.hpp: the phone's calls and audio asked for again while wireless Android Auto runs, on
// the timelines of real service logs.
#include <stdio.h>
#include <stdlib.h>

#include "../platform/phone_audio_recall.hpp"

#define CHECK(x)                                                \
    do {                                                        \
        if (!(x)) {                                             \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); \
            exit(1);                                            \
        }                                                       \
    } while (0)

namespace {

using evo::PhoneAudioRecall;

const uint64_t kCalls = PhoneAudioRecall::kCalls, kAudio = PhoneAudioRecall::kAudio, kSpp = 1, kPhonebook = 32;
const uint8_t kException = PhoneAudioRecall::kException, kLinkLoss = PhoneAudioRecall::kLinkLoss;

uint32_t ms(double seconds) {
    return static_cast<uint32_t>(seconds * 1000 + 0.5);
}

// The first moment from..to (ms, inclusive) at which a request is due, or 0; due() is asked every 250 ms, as the
// wireless loop does.
uint64_t firstDue(PhoneAudioRecall& r, uint32_t from, uint32_t to, uint32_t* at) {
    for (uint32_t t = from; static_cast<int32_t>(to - t) >= 0; t += 250) {
        const uint64_t f = r.due(t);
        if (f) {
            *at = t;
            return f;
        }
    }
    return 0;
}

// Calls, audio and the Android Auto link dropped together (reason 3), the session went on over the Wi-Fi, and nothing
// came back for 145 s, the phone in the car (MINI F56, #88, service log of 26/11, 198.395 to 343.152 s). Asked for 15 s
// later, the calls come back; the audio gets 15 s to follow by itself, then is asked for.
void phoneInTheCar() {
    PhoneAudioRecall r;
    r.session(true);
    CHECK(r.disconnected(kAudio, kException, ms(198.395)));
    CHECK(r.disconnected(kCalls, kException, ms(198.412)));
    CHECK(!r.disconnected(kSpp, kException, ms(198.415)));  // the Android Auto link is not ours to ask for
    CHECK(r.missing() == (kCalls | kAudio));
    uint32_t at = 0;
    CHECK(firstDue(r, ms(198.5), ms(213.25), &at) == 0);
    CHECK(firstDue(r, ms(213.25), ms(214), &at) == kCalls && at == ms(213.5));
    CHECK(r.connected(kCalls, true, ms(214.1)));
    CHECK(r.missing() == kAudio);
    CHECK(firstDue(r, ms(214.25), ms(229.0), &at) == 0);
    CHECK(firstDue(r, ms(229.0), ms(230), &at) == kAudio && at == ms(229.25));
    CHECK(r.connected(kAudio, true, ms(230.0)));
    CHECK(r.missing() == 0 && firstDue(r, ms(230), ms(400), &at) == 0);
    puts("PASS calls and audio dropped with the phone in the car: asked for 15 s later instead of 145 s");
}

// The driver leaves the car with the phone, Android Auto stays on over the Wi-Fi, and comes back 3 minutes later:
// asked for every 30 s meanwhile, calls and audio in turn; the request after the return connects.
void driverLeftTheCar() {
    PhoneAudioRecall r;
    r.session(true);
    CHECK(r.disconnected(kCalls, kLinkLoss, ms(1000)));
    CHECK(r.disconnected(kAudio, kLinkLoss, ms(1000.01)));
    uint32_t at = 0;
    uint64_t expected = kCalls;
    for (double t = 1015; t < 1180; t += 30) {  // 1015, 1045, ... 1165: the phone is away, nothing answers
        CHECK(firstDue(r, ms(t - 14), ms(t + 1), &at) == expected && at == ms(t));
        CHECK(!r.connected(expected, false, ms(t + 5.12)));  // page timeout: no sign of the phone
        expected = expected == kCalls ? kAudio : kCalls;
    }
    CHECK(r.requests() == 6 && r.missing() == (kCalls | kAudio));
    CHECK(firstDue(r, ms(1166), ms(1194.75), &at) == 0);  // back in the car at 1180 s
    CHECK(firstDue(r, ms(1195), ms(1196), &at) == kCalls);
    CHECK(r.connected(kCalls, true, ms(1195.6)));
    CHECK(firstDue(r, ms(1196), ms(1210.5), &at) == 0);
    CHECK(firstDue(r, ms(1210.75), ms(1211), &at) == kAudio);
    CHECK(r.connected(kAudio, true, ms(1211.2)) && r.missing() == 0);
    puts("PASS phone away 3 minutes: asked for every 30 s, both back within 31 s of the return");
}

// The car or the phone connects them again on their own within a few seconds (F45 of skha-max, 424.998 s: calls back
// at 428.756 s, audio at 454.720 s): no request for the calls; the audio, still missing 15 s after the calls came
// back, is asked for once.
void carReconnectsByItself() {
    PhoneAudioRecall r;
    r.session(true);
    CHECK(r.disconnected(kCalls, kException, ms(424.998)));
    CHECK(r.disconnected(kAudio, kException, ms(425.010)));
    uint32_t at = 0;
    CHECK(firstDue(r, ms(425), ms(428.75), &at) == 0);
    CHECK(r.connected(kCalls, true, ms(428.756)));
    CHECK(firstDue(r, ms(429), ms(443.5), &at) == 0);
    CHECK(firstDue(r, ms(443.75), ms(444), &at) == kAudio);
    CHECK(r.requests() == 1);
    CHECK(r.connected(kAudio, true, ms(454.720)) && r.missing() == 0);
    puts("PASS what the car connects again by itself is not asked for");
}

// A drop the car or the phone chose: Bluetooth turned off on the phone (reason 2), another phone picked (reason 1).
void chosenDrops() {
    PhoneAudioRecall r;
    r.session(true);
    CHECK(!r.disconnected(kCalls, PhoneAudioRecall::kByPhone, ms(10)));
    CHECK(!r.disconnected(kAudio, PhoneAudioRecall::kByCar, ms(10)));
    CHECK(!r.disconnected(kAudio, 0, ms(10)) && !r.disconnected(kAudio, 5, ms(10)));  // unknown reasons
    uint32_t at = 0;
    CHECK(r.missing() == 0 && firstDue(r, ms(10), ms(600), &at) == 0);
    // Lost first, then turned off on the phone while asked for: left alone from then on.
    CHECK(r.disconnected(kCalls, kLinkLoss, ms(1000)));
    CHECK(firstDue(r, ms(1000), ms(1015), &at) == kCalls);
    CHECK(!r.disconnected(kCalls, PhoneAudioRecall::kByPhone, ms(1020)));
    CHECK(r.missing() == 0 && firstDue(r, ms(1020), ms(1600), &at) == 0);
    puts("PASS a drop the car or the phone chose is left alone");
}

// Outside a wireless session nothing changes; a session that ends forgets what dropped.
void outsideSession() {
    PhoneAudioRecall r;
    CHECK(!r.disconnected(kCalls, kLinkLoss, ms(5)));
    uint32_t at = 0;
    CHECK(firstDue(r, ms(5), ms(100), &at) == 0);
    r.session(true);
    CHECK(r.disconnected(kCalls, kLinkLoss, ms(100)));
    r.session(false);  // the session was lost: the car is being left, or it goes on over USB
    CHECK(r.missing() == 0 && firstDue(r, ms(100), ms(300), &at) == 0);
    r.session(true);  // a new session: what dropped before it is not asked for
    CHECK(firstDue(r, ms(300), ms(500), &at) == 0);
    CHECK(!r.connected(kCalls, true, ms(310)));
    puts("PASS outside a wireless session, nothing is asked for");
}

// The phone back within reach after a quiet spell (it opens its Android Auto link): the next request comes 3 s later,
// 10 s after the previous one at the soonest. Activity of a phone in reach brings nothing forward.
void phoneShowsUp() {
    PhoneAudioRecall r;
    r.session(true);
    CHECK(r.disconnected(kCalls, kException, ms(0)));
    uint32_t at = 0;
    CHECK(firstDue(r, ms(0), ms(15), &at) == kCalls);
    CHECK(firstDue(r, ms(15.25), ms(45), &at) == kCalls && at == ms(45));
    CHECK(!r.connected(kSpp, true, ms(50)));  // nothing of the phone for 50 s: it is back
    CHECK(firstDue(r, ms(50.25), ms(54.75), &at) == 0);
    CHECK(firstDue(r, ms(55), ms(56), &at) == kCalls && at == ms(55));
    for (double t = 56; t < 84; t += 2) {  // the phonebook in and out, every 2 s: a phone in reach
        CHECK(!r.connected(kPhonebook, true, ms(t)));
        CHECK(!r.disconnected(kPhonebook, PhoneAudioRecall::kByCar, ms(t + 0.5)));
    }
    CHECK(firstDue(r, ms(55.25), ms(84.75), &at) == 0);
    CHECK(firstDue(r, ms(85), ms(86), &at) == kCalls);
    CHECK(firstDue(r, ms(85.25), ms(115), &at) == kCalls && at == ms(115));
    // Quiet again for 30 s, then seen 1 s after a request (its Android Auto link, failing: still a sign of the phone):
    // the next request waits for the 10 s between two.
    CHECK(!r.connected(kSpp, false, ms(116)));
    CHECK(firstDue(r, ms(115.25), ms(124.75), &at) == 0);
    CHECK(firstDue(r, ms(125), ms(126), &at) == kCalls && at == ms(125));
    puts("PASS the phone back within reach is asked for 3 s later, never twice within 10 s");
}

// After 10 requests every 30 s, one every 2 minutes, for as long as the session runs.
void slowsDown() {
    PhoneAudioRecall r;
    r.session(true);
    CHECK(r.disconnected(kAudio, kLinkLoss, ms(0)));
    uint32_t at = 0, previous = 0;
    for (unsigned i = 1; i <= 14; ++i) {
        CHECK(firstDue(r, previous + 250, previous + ms(200), &at) == kAudio);
        if (i == 1) {
            CHECK(at == ms(15));
        } else {
            CHECK(at - previous == (i <= 10 ? ms(30) : ms(120)));
        }
        previous = at;
    }
    CHECK(r.requests() == 14);
    puts("PASS every 30 s for 5 minutes, then every 2 minutes");
}

// The monotonic clock in ms wraps after 49 days: the waits still hold across it.
void clockWraps() {
    PhoneAudioRecall r;
    r.session(true);
    const uint32_t start = 0xFFFFFFFFu - 5000;
    CHECK(r.disconnected(kCalls, kLinkLoss, start));
    uint32_t at = 0;
    CHECK(firstDue(r, start, start + 14750, &at) == 0);
    CHECK(firstDue(r, start + 15000, start + 15250, &at) == kCalls && at == start + 15000);
    CHECK(r.sinceDrop(at) == 15000);
    puts("PASS the waits hold across the wrap of the clock");
}

// A second function that drops later joins the requests already planned; the turn goes to the one not asked last.
void secondDropJoins() {
    PhoneAudioRecall r;
    r.session(true);
    CHECK(r.disconnected(kAudio, kLinkLoss, ms(0)));
    uint32_t at = 0;
    CHECK(firstDue(r, ms(0), ms(15), &at) == kAudio);
    CHECK(r.disconnected(kCalls, kException, ms(20)));
    CHECK(firstDue(r, ms(15.25), ms(44.75), &at) == 0);
    CHECK(firstDue(r, ms(45), ms(45), &at) == kCalls);
    CHECK(firstDue(r, ms(45.25), ms(75), &at) == kAudio);
    CHECK(!r.connected(kCalls | kAudio, false, ms(76)));
    puts("PASS a later drop joins the planned requests, in turn");
}

}  // namespace

int main() {
    phoneInTheCar();
    driverLeftTheCar();
    carReconnectsByItself();
    chosenDrops();
    outsideSession();
    phoneShowsUp();
    slowsDown();
    clockWraps();
    secondDropJoins();
    puts("PASS phone audio recall: calls and audio asked for again while wireless Android Auto runs");
    return 0;
}
