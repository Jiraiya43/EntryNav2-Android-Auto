// Copyright (c) 2026 Jiraiya43
// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// platform/phone_audio_start.hpp: the phone's audio asked for when the car refuses its Android Auto link, on the
// timeline of a real start.
#include <stdio.h>
#include <stdlib.h>

#include "../platform/phone_audio_start.hpp"

#define CHECK(x)                                                \
    do {                                                        \
        if (!(x)) {                                             \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); \
            exit(1);                                            \
        }                                                       \
    } while (0)

namespace {

using evo::PhoneAudioStart;

const uint8_t kPhone[6] = {1, 2, 3, 4, 5, 6}, kOther[6] = {1, 2, 3, 4, 5, 7};

uint32_t ms(double seconds) {
    return static_cast<uint32_t>(seconds * 1000 + 0.5);
}

// The first moment from..to at which a request is due, asked every 250 ms as the wireless loop does; 0 for none.
uint32_t firstDue(PhoneAudioStart& s, uint32_t from, uint32_t to) {
    for (uint32_t t = from; static_cast<int32_t>(to - t) >= 0; t += 250) {
        if (s.due(t)) {
            return t;
        }
    }
    return 0;
}

// A start of the G20 (service log of 19/12): link refused at 33.8 s, calls at 34.1, link refused at 39.0, audio by
// itself at 42.1, link at 44.3. Asked for from 34.8 s on: the first request comes too early, the second connects, and
// the link refused at 39.0 is the one that opens.
void realStart() {
    PhoneAudioStart s;
    CHECK(firstDue(s, ms(31), ms(33.75)) == 0);
    s.linkRefused(kPhone, ms(33.75));
    CHECK(firstDue(s, ms(33.75), ms(40)) == ms(34.75));
    CHECK(!memcmp(s.phone(), kPhone, 6));
    CHECK(firstDue(s, ms(35), ms(35.5)) == 0);  // no answer yet: not asked twice
    s.failed(ms(35.5));
    CHECK(firstDue(s, ms(35.5), ms(40)) == ms(37));
    s.audioConnected(kPhone);
    CHECK(firstDue(s, ms(37.25), ms(120)) == 0 && s.requests() == 0);
    s.linkRefused(kPhone, ms(121));  // refused for another reason, the audio there: left alone
    CHECK(firstDue(s, ms(121), ms(130)) == 0);
    puts("PASS a real start: the audio is there for the phone's next try, 5 s sooner");
}

// Three requests for one refused link, whatever fails; the next refused link starts again, 12 requests at the most.
void bounded() {
    PhoneAudioStart s;
    unsigned asked = 0;
    for (int refusal = 0; refusal < 8; ++refusal) {
        const uint32_t at = ms(10 + 20 * refusal);
        s.linkRefused(kPhone, at);
        for (uint32_t t = at; t < at + ms(19); t += 250) {
            if (s.due(t)) {
                ++asked;
                s.failed(t + 100);
            }
        }
        CHECK(asked == (refusal < 4 ? 3u * (refusal + 1) : 12u));
    }
    // Another phone starts its own count, and so does the same one after a session.
    s.linkRefused(kOther, ms(300));
    CHECK(firstDue(s, ms(300), ms(302)) == ms(301) && !memcmp(s.phone(), kOther, 6) && s.requests() == 1);
    PhoneAudioStart q;
    q.linkRefused(kPhone, ms(0));
    CHECK(firstDue(q, ms(0), ms(2)) == ms(1) && q.requests() == 1);
    q.busy(true);
    q.busy(false);
    CHECK(q.requests() == 0);
    puts("PASS three requests for one refused link, twelve in all");
}

// A second refused link while the first one is still being answered for: the wait goes on, with three more requests.
void refusedAgain() {
    PhoneAudioStart s;
    s.linkRefused(kPhone, ms(0));
    CHECK(firstDue(s, ms(0), ms(5)) == ms(1));
    s.linkRefused(kPhone, ms(5.25));
    CHECK(firstDue(s, ms(5.25), ms(10.75)) == 0);  // no answer for 10 s: given up, asked again
    CHECK(firstDue(s, ms(11), ms(11.25)) == ms(11));
    puts("PASS one request at a time, given up after 10 s without an answer");
}

// No request without a refused link, during a session, while a phone plays, nor once the car closed that audio.
void leftAlone() {
    PhoneAudioStart s;
    s.busy(true);
    s.linkRefused(kPhone, ms(1));
    s.busy(false);
    CHECK(firstDue(s, ms(1), ms(20)) == 0);
    s.linkRefused(kPhone, ms(20));
    s.busy(true);  // the link opened by itself
    CHECK(firstDue(s, ms(20), ms(40)) == 0);
    s.busy(false);
    CHECK(firstDue(s, ms(40), ms(60)) == 0);

    s.audioConnected(kOther);  // another phone plays
    s.linkRefused(kPhone, ms(60));
    CHECK(firstDue(s, ms(60), ms(80)) == 0);
    s.audioGone(kPhone, false);  // not the one that plays
    s.linkRefused(kPhone, ms(80));
    CHECK(firstDue(s, ms(80), ms(100)) == 0);
    s.audioGone(kOther, false);
    s.linkRefused(kPhone, ms(100));
    CHECK(firstDue(s, ms(100), ms(120)) == ms(101));

    PhoneAudioStart c;  // the car closes the audio just connected: its audio is turned off in iDrive
    c.linkRefused(kPhone, ms(0));
    CHECK(firstDue(c, ms(0), ms(2)) == ms(1));
    c.audioConnected(kPhone);
    c.audioGone(kPhone, true);
    c.linkRefused(kPhone, ms(5));
    CHECK(firstDue(c, ms(5), ms(30)) == 0);
    c.linkRefused(kOther, ms(30));  // only that phone's
    CHECK(firstDue(c, ms(30), ms(32)) == ms(31));
    c.audioConnected(kPhone);  // connected again by the car or the driver: what the car wanted is over
    c.audioGone(kPhone, false);
    c.linkRefused(kPhone, ms(40));
    CHECK(firstDue(c, ms(40), ms(42)) == ms(41));

    PhoneAudioStart w;  // closed by the car while asked for
    w.linkRefused(kPhone, ms(0));
    w.audioGone(kPhone, true);
    CHECK(firstDue(w, ms(0), ms(20)) == 0);
    puts("PASS left alone: a session, a phone that plays, an audio the car closed");
}

void clockWraps() {
    PhoneAudioStart s;
    const uint32_t start = 0xFFFFFFFFu - 500;
    s.linkRefused(kPhone, start);
    CHECK(!s.due(start + 750) && s.due(start + 1000));
    puts("PASS the waits hold across the wrap of the clock");
}

}  // namespace

int main() {
    realStart();
    bounded();
    refusedAgain();
    leftAlone();
    clockWraps();
    puts("PASS phone audio at the start: asked for when the car refuses the phone's Android Auto link");
    return 0;
}
