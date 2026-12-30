// Copyright (c) 2026 Jiraiya43
// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// platform/music_resume.hpp: the music paused by the switch from the car's Bluetooth audio plays on, once. First the
// switches of the cars' logs, in ms from the request for 0x315; then what must never make a phone play; then the
// switches as the car's routes tell them (platform/audio_routes.hpp), iDrive's Bluetooth audio brought back included.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <vector>

#include "../platform/audio_routes.hpp"
#include "../platform/music_resume.hpp"

#define CHECK(x)                                                \
    do {                                                        \
        if (!(x)) {                                             \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); \
            exit(1);                                            \
        }                                                       \
    } while (0)

namespace {

namespace A = evo::audio;
using A::AudioRoutes;
using A::MusicResume;
using A::MusicSwitch;

const int kNone = 1 << 30;  // did not happen

// The reader's turns come every 100 ms at most.
const uint32_t kTurnMs = 50;

// One start of a session, in ms from the request (the session a few seconds before it).
struct Start {
    const char* car;
    bool bluetooth;  // 0x0C7 in the table read just before the request
    int playing;     // the phone said "playing"
    int paused;      // and "paused"
    int listed;      // the car listed 0x315 (its grant, and the table read after)
    int again;       // the phone said "playing" once more, by itself
    bool plays;      // it is to be told to play
};

const Start kStarts[] = {
    // A G20 (software 202402191339), Bluetooth audio connected.
    {"G20", true, -200, 230, 765, kNone, true},
    {"G20", true, -200, 300, 790, kNone, true},
    {"G20", true, -200, 260, 785, kNone, true},
    {"G20", true, -200, 330, 905, kNone, true},
    {"G20, playing by itself 1.2 s after: told before that", true, -200, 55, 435, 1200, true},
    {"G20", true, -200, 230, 770, kNone, true},
    {"G20", true, -200, 320, 900, kNone, true},
    {"G20", true, -200, 210, 725, kNone, true},
    {"G20", true, -200, 300, 650, kNone, true},
    {"G20, the second session of a drive", true, -200, 260, 790, kNone, true},
    {"G20, the third", true, -200, 260, 825, kNone, true},
    {"G20", true, -200, 400, 1000, kNone, true},
    {"G20", true, -200, 280, 825, kNone, true},
    {"G20", true, -200, 290, 845, kNone, true},
    {"G20, not paused", true, -200, kNone, 700, kNone, false},
    {"G20, nothing connected before", false, -200, kNone, 305, kNone, false},
    {"G20, the radio before", false, -200, kNone, 345, kNone, false},
    // Another G20 (202111011321).
    {"G20 2021", true, -200, 125, 700, kNone, true},
    {"G20 2021, its music went on under a paused state", true, -200, 235, 700, kNone, true},
    {"G20 2021, paused just before, after a call", true, -100, -20, 700, kNone, false},
    // An F55: "playing" said around the request, up to 100 ms after it.
    {"F55", true, -30, 370, 830, kNone, true},
    {"F55", true, 100, 370, 830, kNone, true},
};

MusicSwitch at(unsigned asked, bool bluetooth, bool listed, bool wanted) {
    MusicSwitch s = MusicSwitch();
    s.asked = asked;
    s.fromBluetooth = bluetooth;
    s.listed = listed;
    s.wanted = wanted;
    return s;
}

// When the phone was told to play, from the request; kNone for never, and once at most.
int told(MusicResume& r, unsigned asked, const Start& s, uint32_t ask) {
    int play = kNone;
    for (int t = -500; t <= 15000; ++t) {
        const uint32_t now = ask + static_cast<uint32_t>(t);
        if (t == s.playing || t == s.again) {
            r.phoneState(MusicResume::kPlaying, now);
        }
        if (t == s.paused) {
            r.phoneState(MusicResume::kPaused, now);
        }
        if (t % static_cast<int>(kTurnMs) == 0) {
            r.route(t < 0 ? at(asked - 1, false, false, asked > 1) : at(asked, s.bluetooth, t >= s.listed, true), now);
            if (r.takePlay(now)) {
                CHECK(play == kNone);
                play = t;
                r.phoneState(MusicResume::kPlaying, now + 1);
            }
        }
    }
    return play;
}

void checkCars() {
    for (const Start& s : kStarts) {
        MusicResume r;
        r.sessionStarted(5000);
        const int play = told(r, 1, s, 8000);
        if ((play != kNone) != s.plays) {
            printf("%s, paused at %d ms: %s\n", s.car, s.paused, play == kNone ? "not told to play" : "told to play");
        }
        CHECK((play != kNone) == s.plays);
        const int settle = static_cast<int>(A::kResumeSettleMs);
        CHECK(play == kNone ||
              (play >= s.listed + settle && play <= s.listed + settle + 2 * static_cast<int>(kTurnMs)));
    }
    puts("PASS music resume: the starts of the cars' logs, played on 0.4 s after the car lists the music's route");
}

// A switch from Bluetooth asked 3 s after the session's start, the phone playing, paused 0.3 s later.
struct Switch {
    MusicResume r;
    uint32_t ask;
    explicit Switch(bool paused = true) : ask(13000) {
        r.sessionStarted(ask - 3000);
        r.phoneState(MusicResume::kPlaying, ask - 200);
        turn(0, false);
        if (paused) {
            r.phoneState(MusicResume::kPaused, ask + 300);
        }
    }
    void turn(uint32_t ms, bool listed, bool wanted = true, unsigned asked = 1, bool bluetooth = true) {
        r.route(at(asked, bluetooth, listed, wanted), ask + ms);
    }
    // Listed at 700 ms, unless it was before; told to play then?
    bool plays() {
        turn(700, true);
        const bool early = r.takePlay(ask + 700) || r.takePlay(ask + 700 + A::kResumeSettleMs - 1);
        CHECK(!early);
        const bool play = r.takePlay(ask + 700 + A::kResumeSettleMs);
        CHECK(!r.takePlay(ask + 1200) && !r.takePlay(ask + 5000));  // once
        return play;
    }
};

void checkNever() {
    {
        Switch s;
        CHECK(s.plays());
    }
    {
        // Nothing the phone said: nothing sent. The same for one that was paused or stopped, or said it plays only
        // later than a phone does around the request.
        for (int state = 0; state <= 3; ++state) {
            for (int late = 0; late < 2; ++late) {
                MusicResume r;
                r.sessionStarted(1000);
                if (state) {
                    r.phoneState(static_cast<uint32_t>(state), 2000);
                }
                r.route(at(1, true, false, true), 3000);
                if (late) {
                    r.phoneState(MusicResume::kPlaying, 3000 + A::kResumeLateStateMs + 1);
                }
                r.phoneState(MusicResume::kPaused, 3400);
                r.route(at(1, true, true, true), 3700);
                CHECK(r.takePlay(4500) == (state == MusicResume::kPlaying));
            }
        }
    }
    {
        // Paused for another reason, later; within the time, but after it had stopped; in the last ms of it.
        Switch late(false), stopped(false), last(false);
        late.r.phoneState(MusicResume::kPaused, late.ask + A::kResumePauseMs + 1);
        late.turn(3000, true);
        CHECK(!late.r.takePlay(late.ask + 4000));
        stopped.r.phoneState(MusicResume::kStopped, stopped.ask + 200);
        stopped.r.phoneState(MusicResume::kPaused, stopped.ask + 300);
        CHECK(!stopped.plays());
        last.turn(700, true);
        last.r.phoneState(MusicResume::kPaused, last.ask + A::kResumePauseMs);
        CHECK(!last.r.takePlay(last.ask + A::kResumePauseMs + A::kResumeSettleMs - 1));  // 0.4 s after the pause too
        CHECK(last.r.takePlay(last.ask + A::kResumePauseMs + A::kResumeSettleMs));
    }
    {
        // The driver: what they do after the request is theirs, before the pause or after it. What they did before it
        // (the play button that started it all) is not a pause.
        Switch before(false), after, earlier(false);
        before.r.driverInput();
        before.r.phoneState(MusicResume::kPaused, before.ask + 300);
        CHECK(!before.plays());
        after.r.driverInput();
        CHECK(!after.plays());
        MusicResume r;
        r.sessionStarted(1000);
        r.phoneState(MusicResume::kPlaying, 2000);
        r.driverInput();
        r.route(at(1, true, false, true), 2100);
        r.phoneState(MusicResume::kPaused, 2400);
        r.route(at(1, true, true, true), 2700);
        CHECK(r.takePlay(3100));
    }
    {
        // It plays again, or gives its music up, by itself.
        Switch again, stopped;
        again.r.phoneState(MusicResume::kPlaying, again.ask + 600);
        again.r.phoneState(MusicResume::kPaused, again.ask + 650);  // paused once more: no longer the switch's doing
        CHECK(!again.plays());
        stopped.r.phoneState(MusicResume::kStopped, stopped.ask + 600);
        CHECK(!stopped.plays());
    }
    {
        // A call: one that comes, one that runs at the request, one that ended less than 10 s before; the call status
        // iDrive's app gives at its start (no call) is not the end of one.
        Switch comes;
        comes.r.callChanged(true, comes.ask + 500);
        CHECK(!comes.plays());
        for (int c = 0; c < 4; ++c) {
            MusicResume r;
            if (c < 3) {
                r.callChanged(true, 1000);  // before the session, kept through its start
            }
            r.sessionStarted(2000);
            if (c > 0) {
                r.callChanged(false, 3000);
            }
            const uint32_t ask = c == 2 ? 3000 + A::kResumeAfterCallMs + 1 : 3000 + A::kResumeAfterCallMs;
            r.phoneState(MusicResume::kPlaying, ask - 100);
            r.route(at(1, true, false, true), ask);
            r.phoneState(MusicResume::kPaused, ask + 300);
            r.route(at(1, true, true, true), ask + 700);
            CHECK(r.takePlay(ask + 1200) == (c >= 2));
        }
    }
    {
        // The Assistant: listening while the music waits, at the request, or closed less than 5 s before it.
        Switch opens;
        opens.r.microphone(true, opens.ask + 500);
        CHECK(!opens.plays());
        for (int c = 0; c < 3; ++c) {
            MusicResume r;
            r.sessionStarted(1000);
            r.microphone(true, 1500);
            if (c > 0) {
                r.microphone(false, 2000);
            }
            const uint32_t ask = 2000 + A::kVoiceAnswerMs + (c == 2 ? 1 : 0);
            r.phoneState(MusicResume::kPlaying, ask - 100);
            r.route(at(1, true, false, true), ask);
            r.phoneState(MusicResume::kPaused, ask + 300);
            r.route(at(1, true, true, true), ask + 700);
            CHECK(r.takePlay(ask + 1200) == (c == 2));
        }
    }
    {
        // The route refused, taken by another source or lost, the phone told so: its pause is that one.
        Switch refused, taken;
        refused.turn(500, false, false);
        CHECK(!refused.plays());
        taken.turn(700, true);
        taken.turn(900, false, false);
        taken.turn(1000, true);
        CHECK(!taken.r.takePlay(taken.ask + 2000));
    }
    {
        // Not listed, or listed beside Bluetooth audio still: not yet; listed too late, the pause is left after 10 s.
        Switch waits, never;
        waits.turn(1000, false);
        CHECK(!waits.r.takePlay(waits.ask + 5000));
        waits.turn(5000, true);
        CHECK(!waits.r.takePlay(waits.ask + 5000) && waits.r.takePlay(waits.ask + 5000 + A::kResumeSettleMs));
        never.turn(A::kResumeOwedMs - A::kResumeSettleMs, true);
        CHECK(!never.r.takePlay(never.ask + 300 + A::kResumeOwedMs + 1));
    }
    {
        // The session: past its first 30 s; over; and the next one of the same drive, looked at like the first.
        for (int c = 0; c < 2; ++c) {
            MusicResume r;
            r.sessionStarted(1000);
            const uint32_t ask = 1000 + A::kResumeSessionMs + (c ? 1 : 0);
            r.phoneState(MusicResume::kPlaying, ask - 100);
            r.route(at(1, true, false, true), ask);
            r.phoneState(MusicResume::kPaused, ask + 300);
            r.route(at(1, true, true, true), ask + 700);
            CHECK(r.takePlay(ask + 1200) == (c == 0));
        }
        Switch over;
        over.r.sessionEnded();
        CHECK(!over.plays());
        over.r.phoneState(MusicResume::kPlaying, over.ask + 6000);
        over.turn(6000, false, true, 2);  // a request with no session of ours: nothing
        over.r.phoneState(MusicResume::kPaused, over.ask + 6300);
        over.turn(6700, true, true, 2);
        CHECK(!over.r.takePlay(over.ask + 7200));
        over.r.sessionStarted(over.ask + 20000);
        over.r.phoneState(MusicResume::kPlaying, over.ask + 21000);
        over.turn(21100, false, true, 3);
        over.r.phoneState(MusicResume::kPaused, over.ask + 21400);
        over.turn(21700, true, true, 3);
        CHECK(over.r.takePlay(over.ask + 22100));
        // What the phone said in the last session says nothing in this one.
        MusicResume r;
        r.sessionStarted(1000);
        r.phoneState(MusicResume::kPlaying, 2000);
        r.sessionStarted(5000);
        r.route(at(1, true, false, true), 6000);
        r.phoneState(MusicResume::kPaused, 6300);
        r.route(at(1, true, true, true), 6700);
        CHECK(!r.takePlay(7200));
    }
    {
        // Two switches of a session are played on, never a third.
        MusicResume r;
        r.sessionStarted(1000);
        for (unsigned n = 1; n <= A::kResumesASession + 1; ++n) {
            const uint32_t ask = 1000 + n * 4000;
            r.phoneState(MusicResume::kPlaying, ask - 100);
            r.route(at(n, true, false, true), ask);
            r.phoneState(MusicResume::kPaused, ask + 300);
            r.route(at(n, true, true, true), ask + 700);
            CHECK(r.takePlay(ask + 1200) == (n <= A::kResumesASession));
        }
    }
    puts(
        "PASS music resume: nothing for a phone that did not play or said nothing, a later pause, the driver's own, a "
        "call, the Assistant, a route refused, taken or lost, a source other than Bluetooth, after 30 s, twice at "
        "most");
}

// ---- with the car's routes ----------------------------------------------------------------------------------------

const uint16_t kFm = 0x001, kNavOwn = 0x058, kBtAudio = 0x0C7;

// The routes, the car's table of the moment and the music's switch, turned as the controller reader does.
struct Car {
    AudioRoutes routes;
    MusicResume resume;
    std::vector<uint16_t> connected;
    std::vector<uint32_t> asks, plays;
    uint32_t now, grantAt;
    uint16_t handle;
    bool refuses, silent;  // 0x315 refused; no answer to the reads of the table

    explicit Car(uint16_t source) : now(1000), grantAt(0), handle(0), refuses(false), silent(false) {
        connected.push_back(kNavOwn);
        if (source) {
            connected.push_back(source);
        }
        routes.begin(now);
        run(100);
        const char* why = nullptr;
        CHECK(routes.check() == AudioRoutes::kUsable && routes.sessionAsks(now, why));
        resume.sessionStarted(now);
        run(500);
        phone(MusicResume::kPlaying);
        run(200);
        routes.mediaStarted(now);
    }
    void phone(uint32_t state) { resume.phoneState(state, now); }
    void table() {
        std::vector<uint8_t> t(2, 0);
        for (uint16_t c : connected) {
            t.push_back(static_cast<uint8_t>(c >> 8));
            t.push_back(static_cast<uint8_t>(c));
            t.push_back(1);
        }
        routes.message(A::kTableFkt, A::kOpStatus, t.data(), t.size(), now);
    }
    void drop(uint16_t connection) {
        for (size_t i = connected.size(); i-- > 0;) {
            if (connected[i] == connection) {
                connected.erase(connected.begin() + static_cast<long>(i));
            }
        }
    }
    void run(uint32_t ms) {
        for (const uint32_t end = now + ms; now < end; now += 10) {
            if (grantAt && now >= grantAt) {
                grantAt = 0;
                const uint8_t data[4] = {static_cast<uint8_t>(handle >> 8), static_cast<uint8_t>(handle), 0x41, 0x15};
                if (!refuses) {
                    connected.push_back(A::kMediaConnection);
                }
                routes.message(A::kBuildFkt, refuses ? A::kOpErrorAck : A::kOpResultAck, data, refuses ? 4 : 2, now);
            }
            A::RouteRequest q;
            bool read = false;
            while (routes.nextRequest(now, q)) {
                read = read || q.fkt == A::kTableFkt;
                if (q.fkt == A::kBuildFkt && ((q.data[2] << 8) | q.data[3]) == A::kMediaConnection) {
                    asks.push_back(now);
                    handle = static_cast<uint16_t>((q.data[0] << 8) | q.data[1]);
                    grantAt = now + 800;
                    drop(kBtAudio);
                    drop(kFm);
                }
            }
            if (read && !silent) {
                table();
            }
            resume.route(routes.musicSwitch(), now);
            if (resume.takePlay(now)) {
                plays.push_back(now);
            }
        }
    }
};

void checkWithRoutes() {
    {
        Car car(kBtAudio);  // from Bluetooth audio: played on once the car lists 0x315
        car.run(300);
        CHECK(car.asks.size() == 1);
        car.phone(MusicResume::kPaused);
        car.run(10000);
        CHECK(car.plays.size() == 1 && car.plays[0] >= car.asks[0] + 800 + A::kResumeSettleMs &&
              car.plays[0] <= car.asks[0] + 1300);
    }
    for (int radio = 0; radio < 2; ++radio) {
        Car car(radio ? kFm : 0);  // from the radio, or from nothing: a pause is not the switch's
        car.run(300);
        car.phone(MusicResume::kPaused);
        car.run(10000);
        CHECK(car.asks.size() == 1 && car.plays.empty());
    }
    {
        // The next session, the car silent before the request: what 0x315 takes the place of is not known (the table
        // of the session before does not count), nothing sent.
        Car car(kBtAudio);
        car.run(300);
        car.phone(MusicResume::kPaused);
        car.run(2000);
        CHECK(car.asks.size() == 1 && car.plays.size() == 1);
        car.routes.sessionEnded(car.now);
        car.resume.sessionEnded();
        car.run(3000);
        car.drop(A::kMediaConnection);
        car.connected.push_back(kBtAudio);
        car.run(5000);
        const char* why = nullptr;
        CHECK(car.routes.sessionAsks(car.now, why));
        car.resume.sessionStarted(car.now);
        car.phone(MusicResume::kPlaying);
        car.silent = true;
        car.routes.mediaStarted(car.now);
        car.run(A::kTableAnswerMs + 300);
        CHECK(car.asks.size() == 2);
        car.silent = false;
        car.phone(MusicResume::kPaused);
        car.run(8000);
        CHECK(car.routes.mediaHeld() && car.plays.size() == 1);
    }
    for (int from = 0; from < 2; ++from) {
        // iDrive brings its Bluetooth audio back a second after the grant, and 0x315 is asked again (#411): a second
        // switch, from Bluetooth this time whatever the first one replaced. Played on after each pause.
        Car car(from ? kBtAudio : kFm);
        car.run(300);
        if (from) {
            car.phone(MusicResume::kPaused);
        }
        car.run(1500);
        CHECK(car.plays.size() == (from ? 1u : 0u));
        car.phone(MusicResume::kPlaying);
        car.drop(A::kMediaConnection);
        car.connected.push_back(kBtAudio);
        car.table();
        car.run(A::kReaskMs + 300);
        CHECK(car.asks.size() == 2 && !car.routes.takeLost());
        car.phone(MusicResume::kPaused);
        car.run(10000);
        CHECK(car.plays.size() == (from ? 2u : 1u) && car.plays.back() >= car.asks[1] + 800 + A::kResumeSettleMs);
    }
    {
        // Brought back before the phone was told to play: told once, after the second switch.
        Car car(kBtAudio);
        car.run(300);
        car.phone(MusicResume::kPaused);
        car.run(650);
        CHECK(car.routes.mediaHeld() && car.plays.empty());
        car.drop(A::kMediaConnection);
        car.connected.push_back(kBtAudio);
        car.table();
        car.run(10000);
        CHECK(car.asks.size() == 2 && car.plays.size() == 1 && car.plays[0] > car.asks[1] + 800);
    }
    {
        // The driver picks the radio meanwhile (their input was iDrive's): the phone is told of the loss, not to play.
        Car car(kBtAudio);
        car.run(300);
        car.phone(MusicResume::kPaused);
        car.run(650);
        car.routes.driverInput(car.now);
        car.drop(A::kMediaConnection);
        car.connected.push_back(kFm);
        car.table();
        car.run(10000);
        CHECK(car.routes.takeLost() && car.plays.empty());
    }
    {
        // The ignition off, the phone still there: the car refuses 0x315 with nothing connected. No play either.
        Car car(kBtAudio);
        car.refuses = true;
        car.run(300);
        car.phone(MusicResume::kPaused);
        car.run(10000);
        CHECK(car.routes.takeLost() && car.plays.empty());
    }
    puts(
        "PASS music resume with the car's routes: from Bluetooth audio, never from the radio, nothing or not known; "
        "iDrive's "
        "Bluetooth audio brought back is a second switch; none when the driver picked a source or the car refused");
}

}  // namespace

int main() {
    checkCars();
    checkNever();
    checkWithRoutes();
    return 0;
}
