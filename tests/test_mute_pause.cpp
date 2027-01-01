// Copyright (c) 2026 Jiraiya43
// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// platform/mute_pause.hpp: the phone's music pauses while the car is muted and plays on after, only what the mute did
// being undone; and the mute as the car's own table gives it (platform/audio_routes.hpp).
#include <stdio.h>
#include <stdlib.h>

#include <vector>

#include "../platform/audio_routes.hpp"
#include "../platform/mute_pause.hpp"

#define CHECK(x)                                                \
    do {                                                        \
        if (!(x)) {                                             \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); \
            exit(1);                                            \
        }                                                       \
    } while (0)

namespace {

namespace A = evo::audio;
using A::MusicResume;
using A::MutePause;

// A phone and a car seen by the rule, on one clock. The phone answers a key after answerMs, as a real one does.
struct Drive {
    MutePause rule;
    uint32_t now;
    bool listed, wanted, muted, obeys;
    uint32_t state, answerMs, answerAt, answer;
    unsigned pauses, plays;

    Drive()
        : now(5000),
          listed(true),
          wanted(true),
          muted(false),
          obeys(true),
          state(0),
          answerMs(250),
          answerAt(0),
          answer(0),
          pauses(0),
          plays(0) {
        rule.sessionStarted();
        phone(MusicResume::kPlaying);
        run(1000);
    }
    void phone(uint32_t s) {
        state = s;
        rule.phoneState(s, now);
    }
    void turn() {
        now += 50;
        if (answer && now >= answerAt) {
            const uint32_t s = answer;
            answer = 0;
            phone(s);
        }
        A::MusicSwitch s = A::MusicSwitch();
        s.listed = listed;
        s.wanted = wanted;
        s.muted = muted;
        rule.route(s, now);
        const MutePause::Key key = rule.take(now);
        if (key != MutePause::kNoKey) {
            const bool pause = key == MutePause::kPauseKey;
            ++(pause ? pauses : plays);
            CHECK(!pause || state == MusicResume::kPlaying);  // never a pause to a phone that doesn't play
            if (obeys) {
                answer = pause ? MusicResume::kPaused : MusicResume::kPlaying;
                answerAt = now + answerMs;
            }
        }
    }
    void run(uint32_t ms) {
        for (uint32_t end = now + ms; now < end;) {
            turn();
        }
    }
    void mute(bool on, uint32_t ms = 1000) {
        muted = on;
        run(ms);
    }
    bool sent(unsigned p, unsigned q) const { return pauses == p && plays == q; }
};

void mutedAndBack() {
    Drive d;
    CHECK(d.sent(0, 0));
    d.mute(true);
    CHECK(d.sent(1, 0) && d.state == MusicResume::kPaused);
    d.run(600000);  // ten minutes: once
    CHECK(d.sent(1, 0));
    d.mute(false);
    CHECK(d.sent(1, 1) && d.state == MusicResume::kPlaying);
    d.run(60000);
    CHECK(d.sent(1, 1));
    d.mute(true);
    d.mute(false);
    CHECK(d.sent(2, 2) && d.state == MusicResume::kPlaying);
}

void quickPresses() {
    // The sound back before the phone said it paused: it plays on once it did.
    Drive d;
    d.answerMs = 700;
    d.mute(true, 200);
    CHECK(d.sent(1, 0));
    d.mute(false, 200);
    CHECK(d.sent(1, 0));
    d.run(2000);
    CHECK(d.sent(1, 1) && d.state == MusicResume::kPlaying);
    // Muted again before the phone said it plays: paused once it does.
    d.mute(true, 1000);
    d.mute(false, 100);
    CHECK(d.sent(2, 2) && d.state == MusicResume::kPaused);
    d.mute(true, 100);
    CHECK(d.sent(2, 2));
    d.run(2000);
    CHECK(d.sent(3, 2) && d.state == MusicResume::kPaused);
    // Muted again before it was told to play: still paused, nothing sent twice.
    Drive e;
    e.mute(true);
    e.rule.microphone(true, e.now);
    e.mute(false, 200);
    e.mute(true, 200);
    e.rule.microphone(false, e.now);
    e.run(A::kVoiceAnswerMs + 1000);
    CHECK(e.sent(1, 0));
    e.mute(false);
    CHECK(e.sent(1, 1));
    // Three presses before the phone answered the first: one pause is enough.
    Drive f;
    f.answerMs = 700;
    f.mute(true, 100);
    f.mute(false, 100);
    f.mute(true, 2000);
    CHECK(f.sent(1, 0) && f.state == MusicResume::kPaused);
    f.mute(false);
    CHECK(f.sent(1, 1));
}

void onlyWhatTheMuteDid() {
    {  // The driver's own pause: nothing at the mute, nothing at its end.
        Drive d;
        d.phone(MusicResume::kPaused);
        d.mute(true);
        d.mute(false);
        CHECK(d.sent(0, 0));
    }
    {  // Not known whether it plays.
        Drive d;
        d.rule.sessionStarted();
        d.mute(false);
        d.mute(true);
        d.mute(false);
        CHECK(d.sent(0, 0));
    }
    {  // Muted before the music came: left alone, muted.
        Drive d;
        d.rule.sessionStarted();
        d.phone(MusicResume::kPlaying);
        d.mute(true);
        CHECK(d.sent(0, 0));
        d.mute(false);
        CHECK(d.sent(0, 0));
        d.mute(true);  // from here, as any
        CHECK(d.sent(1, 0));
    }
    {  // Played on by the driver while muted, then paused by them: theirs.
        Drive d;
        d.mute(true);
        d.phone(MusicResume::kPlaying);
        d.run(1000);
        d.phone(MusicResume::kPaused);
        d.mute(false);
        CHECK(d.sent(1, 0));
    }
    {  // The music stopped meanwhile (its app closed).
        Drive d;
        d.mute(true);
        d.phone(MusicResume::kStopped);
        d.mute(false);
        CHECK(d.sent(1, 0));
    }
    {  // A phone that doesn't pause on the key, then paused by the driver.
        Drive d;
        d.obeys = false;
        d.mute(true, A::kMuteAnswerMs + 500);
        CHECK(d.sent(1, 0));
        d.phone(MusicResume::kPaused);
        d.mute(false);
        CHECK(d.sent(1, 0));
    }
}

void callsRoutesSessions() {
    {  // A call while muted, as on an F20 (#545: muted at 646 s, a call from 672 to 700 s, the sound back at 803 s):
       // the phone, paused before the call, stays paused after it, and plays on with the sound.
        Drive d;
        d.mute(true, 26000);
        d.rule.callChanged(true, d.now);
        d.run(27500);
        d.rule.callChanged(false, d.now);
        d.run(103500);
        CHECK(d.sent(1, 0) && d.state == MusicResume::kPaused);
        d.mute(false);
        CHECK(d.sent(1, 1) && d.state == MusicResume::kPlaying);
    }
    {  // The sound back during the call: the music waits for its end, and for the phone's own doing right after it.
        Drive d;
        d.mute(true);
        d.rule.callChanged(true, d.now);
        d.mute(false, 5000);
        CHECK(d.sent(1, 0));
        d.rule.callChanged(false, d.now);
        d.run(A::kMuteAfterCallMs - 100);
        CHECK(d.sent(1, 0));
        d.run(500);
        CHECK(d.sent(1, 1) && d.state == MusicResume::kPlaying);
    }
    {  // The same, with a phone that plays on by itself after the call: told nothing.
        Drive d;
        d.mute(true);
        d.rule.callChanged(true, d.now);
        d.mute(false, 5000);
        d.rule.callChanged(false, d.now);
        d.run(500);
        d.phone(MusicResume::kPlaying);
        d.run(5000);
        CHECK(d.sent(1, 0));
    }
    {  // A mute during a call pauses nothing, nor one just before it that the phone was not told yet.
        Drive d;
        d.rule.callChanged(true, d.now);
        d.mute(true);
        d.rule.callChanged(false, d.now);
        d.run(1000);
        CHECK(d.sent(0, 0));
        Drive e;
        A::MusicSwitch s = A::MusicSwitch();
        s.listed = s.wanted = s.muted = true;
        e.rule.route(s, e.now);
        e.rule.callChanged(true, e.now);
        CHECK(e.rule.take(e.now) == MutePause::kNoKey);
    }
    {  // The Assistant: the play waits for its answer.
        Drive d;
        d.mute(true);
        d.rule.microphone(true, d.now);
        d.mute(false, 3000);
        CHECK(d.sent(1, 0));
        d.rule.microphone(false, d.now);
        d.run(A::kVoiceAnswerMs - 100);
        CHECK(d.sent(1, 0));
        d.run(500);
        CHECK(d.sent(1, 1));
    }
    {  // Another source picked in iDrive while muted: the music is not played over it.
        Drive d;
        d.mute(true);
        d.listed = d.wanted = false;
        d.run(1000);
        d.muted = false;
        d.run(1000);
        d.listed = d.wanted = true;
        d.run(1000);
        CHECK(d.sent(1, 0));
    }
    {  // The car drops the route and gives it back, the sound meanwhile back: played on.
        Drive d;
        d.mute(true);
        d.listed = false;
        d.mute(false);
        CHECK(d.sent(1, 0));
        d.listed = true;
        d.run(200);
        CHECK(d.sent(1, 1));
    }
    {  // The sound back during the Assistant, then the route dropped: the play waits for the route too.
        Drive d;
        d.mute(true);
        d.rule.microphone(true, d.now);
        d.mute(false, 200);
        d.listed = false;
        d.rule.microphone(false, d.now);
        d.run(A::kVoiceAnswerMs + 1000);
        CHECK(d.sent(1, 0));
        d.listed = true;
        d.run(200);
        CHECK(d.sent(1, 1));
    }
    {  // The next session at once, the car no longer muted: the same.
        Drive d;
        d.mute(true);
        d.rule.sessionEnded();
        d.phone(MusicResume::kPaused);
        CHECK(d.rule.take(d.now) == MutePause::kNoKey);
        d.rule.sessionStarted();
        d.phone(MusicResume::kPaused);
        d.mute(false);
        CHECK(d.sent(1, 0));
    }
    {  // The session over: nothing is owed to the next one.
        Drive d;
        d.mute(true);
        d.rule.sessionEnded();
        d.mute(false);
        d.rule.sessionStarted();
        d.phone(MusicResume::kPaused);
        d.run(1000);
        CHECK(d.sent(1, 0));
    }
}

// A phone told to play at the mute's end, which says it plays and pauses again by itself (an F20, #545: within 1.1 s).
void pausedAgain() {
    {
        Drive d;
        d.mute(true);
        d.mute(false, 500);
        CHECK(d.sent(1, 1) && d.state == MusicResume::kPlaying);
        d.phone(MusicResume::kPaused);
        d.run(A::kPlayAgainMs - 100);
        CHECK(d.sent(1, 1));
        d.run(500);
        CHECK(d.sent(1, 2) && d.state == MusicResume::kPlaying);
        d.phone(MusicResume::kPaused);  // once more: it does not want to
        d.run(20000);
        CHECK(d.sent(1, 2));
        d.phone(MusicResume::kPlaying);  // the next mute starts over
        d.mute(true);
        d.mute(false, 500);
        d.phone(MusicResume::kPaused);
        d.run(1000);
        CHECK(d.sent(2, 4) && d.state == MusicResume::kPlaying);
    }
    {  // Later, or with the driver, a call or the Assistant behind it: that pause is not the phone's own.
        for (int why = 0; why < 4; ++why) {
            Drive d;
            d.mute(true);
            d.mute(false, 500);
            CHECK(d.sent(1, 1) && d.state == MusicResume::kPlaying);
            if (why == 0) {
                d.run(A::kPausedAgainMs);
            } else if (why == 1) {
                d.rule.driverInput();
            } else if (why == 2) {
                d.rule.callChanged(true, d.now);
                d.rule.callChanged(false, d.now);
            } else {
                d.rule.microphone(true, d.now);
                d.rule.microphone(false, d.now);
            }
            d.phone(MusicResume::kPaused);
            d.run(20000);
            CHECK(d.sent(1, 1));
        }
    }
    {  // Muted again before it is told once more: with the sound then.
        Drive d;
        d.mute(true);
        d.mute(false, 500);
        d.phone(MusicResume::kPaused);
        d.mute(true, 5000);
        CHECK(d.sent(1, 1));
        d.mute(false);
        CHECK(d.sent(1, 2) && d.state == MusicResume::kPlaying);
    }
    {  // It plays on by itself before that, or stops: told nothing.
        for (int stops = 0; stops < 2; ++stops) {
            Drive d;
            d.mute(true);
            d.mute(false, 500);
            d.phone(MusicResume::kPaused);
            d.run(100);
            d.phone(stops ? MusicResume::kStopped : MusicResume::kPlaying);
            d.run(20000);
            CHECK(d.sent(1, 1));
        }
    }
    {  // The session over meanwhile: the next one's phone owes nothing.
        Drive d;
        d.mute(true);
        d.mute(false, 500);
        d.rule.sessionStarted();
        d.phone(MusicResume::kPaused);
        d.run(20000);
        CHECK(d.sent(1, 1));
    }
}

// The mute in the car's own table: record 0x008 beside the music's, as read on two G20s.
void carsTable() {
    A::AudioRoutes routes;
    const uint8_t playing[] = {0, 0, 0x00, 0x84, 0, 0x00, 0x85, 0, 0x03, 0x15, 0};
    const uint8_t muted[] = {0, 0, 0x00, 0x08, 0, 0x00, 0x84, 0, 0x00, 0x85, 0, 0x03, 0x15, 0};
    routes.message(A::kTableFkt, A::kOpStatus, playing, sizeof(playing), 1000);
    CHECK(!routes.musicSwitch().muted);
    routes.message(A::kTableFkt, A::kOpStatus, muted, sizeof(muted), 1500);
    CHECK(routes.musicSwitch().muted);
    routes.message(A::kTableFkt, A::kOpStatus, playing, sizeof(playing), 2000);
    CHECK(!routes.musicSwitch().muted);
    CHECK(!A::isEntertainment(A::kMuteConnection));  // never taken for a source that played
}

}  // namespace

int main() {
    mutedAndBack();
    quickPresses();
    onlyWhatTheMuteDid();
    callsRoutesSessions();
    pausedAgain();
    carsTable();
    puts(
        "PASS mute pause: the music paused while the car is muted and played on after, once each; quick presses; not "
        "the driver's own pause, nor played on, stopped or unknown; a call, the Assistant, another source, a route "
        "given back, the session's end; a phone that pauses again by itself told once more; the mute read in the "
        "car's table");
    return 0;
}
