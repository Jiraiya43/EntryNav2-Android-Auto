// Copyright (c) 2026 Jiraiya43
// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The skip hook's own side (hmiapp/skip_hook.hpp) on a stand-in dispatcher, and the gate both track key
// sources go through (platform/track_key_gate.hpp): registered once with the arguments iDrive's own listeners use,
// given back once with the same, the event read where iDrive writes it, next and previous only; a key never sent twice
// for the same press, the rocker silent once iDrive's decision has sent one.
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include <string>
#include <vector>

#include "../hmiapp/skip_hook.hpp"
#include "aa_input.hpp"
#include "thumbwheel.hpp"
#include "track_key_gate.hpp"

#define CHECK(c)                                                 \
    do {                                                         \
        if (!(c)) {                                              \
            fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #c); \
            _exit(1);                                            \
        }                                                        \
    } while (0)

namespace {

namespace A = evo::app;

// The dispatcher as the hook sees it: what it was registered and given back with.
struct Call {
    void* unit;
    void* target;
    uintptr_t function;
    intptr_t adjustment;
    unsigned group, id;
};
std::vector<Call> g_registered, g_removed;
void doRegister(void* unit, void* target, uintptr_t function, intptr_t adjustment, unsigned group, unsigned id) {
    Call c = {unit, target, function, adjustment, group, id};
    g_registered.push_back(c);
}
void doUnregister(void* unit, void* target, uintptr_t function, intptr_t adjustment, unsigned group, unsigned id) {
    Call c = {unit, target, function, adjustment, group, id};
    g_removed.push_back(c);
}

std::vector<int> g_reasons;
void onSkip(int reason) {
    g_reasons.push_back(reason);
}

// An event as CHmiSkipEvent::createEvent lays it out: key at +4, the reason at +0x18, 0x20 bytes.
void event(uint8_t (&e)[A::kSkipEventSize], uint32_t key, uint32_t reason) {
    memset(e, 0xA5, sizeof(e));
    memcpy(e + A::kEventKeyOffset, &key, sizeof(key));
    memcpy(e + A::kSkipReasonOffset, &reason, sizeof(reason));
}

// What the dispatcher does with a registration: calls function(target, event) for an adjustment of 0.
void deliver(const Call& c, const void* e) {
    CHECK(c.adjustment == 0);
    void (*fn)(void*, const void*) = nullptr;
    memcpy(&fn, &c.function, sizeof(fn));
    fn(c.target, e);
}

void hook() {
    CHECK(A::skipEventKey(0x1234) == 0x1234FFFFu);
    uint8_t e[A::kSkipEventSize];
    for (uint32_t r = 0; r < 8; ++r) {
        event(e, 0x0042FFFF, r);
        CHECK(A::skipReason(e, 0x0042FFFF) == (r >= 1 && r <= 5 ? static_cast<int>(r) : -1));
        CHECK(A::skipReason(e, 0x0043FFFF) == -1);  // another group's event
    }
    CHECK(A::skipReason(nullptr, 0x0042FFFF) == -1);
    CHECK(!strcmp(A::skipMessage(1), "skip next") && !strcmp(A::skipMessage(2), "skip prev"));
    CHECK(!A::skipMessage(3) && !A::skipMessage(4) && !A::skipMessage(5) && !A::skipMessage(-1));

    A::SkipHook h;
    int unit = 0;
    CHECK(!h.armed() && !h.disarm() && g_removed.empty());
    CHECK(!h.arm(nullptr, &doRegister, &doUnregister, 0x42, &onSkip));
    CHECK(!h.arm(&unit, nullptr, &doUnregister, 0x42, &onSkip) && !h.arm(&unit, &doRegister, nullptr, 0x42, &onSkip));
    CHECK(!h.arm(&unit, &doRegister, &doUnregister, 0, &onSkip) &&
          !h.arm(&unit, &doRegister, &doUnregister, 0x42, nullptr));
    CHECK(g_registered.empty() && !h.armed());
    // Registered once: this proc unit, the hook as target, its handler with no adjustment, the group, every id.
    CHECK(h.arm(&unit, &doRegister, &doUnregister, 0x42, &onSkip) && h.armed());
    CHECK(!h.arm(&unit, &doRegister, &doUnregister, 0x42, &onSkip));  // never twice: iDrive asserts on a repeat
    CHECK(g_registered.size() == 1);
    const Call& r = g_registered[0];
    CHECK(r.unit == &unit && r.target == &h && r.function == A::SkipHook::method() && r.adjustment == 0 &&
          r.group == 0x42 && r.id == 0xFFFF);
    // The dispatcher's calls: next and previous reach the callback, as every reason does; another key does not.
    event(e, 0x0042FFFF, 1);
    deliver(r, e);
    event(e, 0x0042FFFF, 2);
    deliver(r, e);
    event(e, 0x0042FFFF, 3);
    deliver(r, e);
    event(e, 0x0041FFFF, 1);
    deliver(r, e);
    event(e, 0x0042FFFF, 9);
    deliver(r, e);
    CHECK(g_reasons.size() == 3 && g_reasons[0] == 1 && g_reasons[1] == 2 && g_reasons[2] == 3);
    // Given back once, with exactly what it was registered with; then armed again on the same terms.
    CHECK(h.disarm() && !h.armed() && !h.disarm());
    CHECK(g_removed.size() == 1);
    const Call& d = g_removed[0];
    CHECK(d.unit == r.unit && d.target == r.target && d.function == r.function && d.adjustment == r.adjustment &&
          d.group == r.group && d.id == r.id);
    CHECK(h.arm(&unit, &doRegister, &doUnregister, 0x42, &onSkip) && h.disarm() && g_removed.size() == 2);
    puts("PASS iDrive skip hook: registered and given back once, with iDrive's own arguments; next and previous read");
}

void gate() {
    typedef evo::TrackKeyGate G;
    const uint32_t next = aa::AAK_MEDIA_NEXT, previous = aa::AAK_MEDIA_PREVIOUS;
    uint32_t since = 0;
    {
        // The rocker first, iDrive's decision for the same press after: dropped; another press later: both sent.
        G g;
        CHECK(g.offer(G::kRocker, next, 1000, &since) == G::kSend);
        CHECK(g.offer(G::kIdrive, next, 1030, &since) == G::kDuplicate && since == 30);
        CHECK(g.offer(G::kRocker, next, 1500, &since) == G::kSend);      // two presses of the rocker: both
        CHECK(g.offer(G::kIdrive, previous, 1600, &since) == G::kSend);  // another key: sent, and the rocker muted
        CHECK(g.idriveSent());
        CHECK(g.offer(G::kRocker, previous, 1610, &since) == G::kMuted);
        CHECK(g.offer(G::kRocker, next, 9000, &since) == G::kMuted);
    }
    {
        // iDrive's decision first: sent, the rocker's same press muted, and every later one.
        G g;
        CHECK(!g.idriveSent());
        CHECK(g.offer(G::kIdrive, next, 2000, &since) == G::kSend && g.idriveSent());
        CHECK(g.offer(G::kRocker, next, 2010, &since) == G::kMuted);
        CHECK(g.offer(G::kIdrive, next, 2300, &since) == G::kSend);  // iDrive's two presses: both
        CHECK(g.offer(G::kIdrive, next, 2301, &since) == G::kSend);
    }
    {
        // The window: 699 ms dropped, 700 ms sent; the clock wrapping.
        G g;
        CHECK(g.offer(G::kRocker, next, 0xFFFFFF00u, &since) == G::kSend);
        CHECK(g.offer(G::kIdrive, next, 0xFFFFFF00u + 699, &since) == G::kDuplicate && since == 699);
        G h;
        CHECK(h.offer(G::kRocker, next, 5000, &since) == G::kSend);
        CHECK(h.offer(G::kIdrive, next, 5700, nullptr) == G::kSend);
    }
    {
        // The thumbwheel, which iDrive's decision does not cover: never muted by it, one key for the same skip.
        G g;
        CHECK(g.offer(G::kIdrive, next, 1000, &since) == G::kSend);
        CHECK(g.offer(G::kThumbwheel, next, 1020, &since) == G::kDuplicate && since == 20);
        CHECK(g.offer(G::kThumbwheel, next, 3000, &since) == G::kSend);
        CHECK(g.offer(G::kIdrive, next, 3010, &since) == G::kDuplicate);
        CHECK(g.offer(G::kThumbwheel, previous, 4000, &since) == G::kSend);
    }
    puts(
        "PASS track key gate: one key per press from the rocker and iDrive's decision, the rocker muted after "
        "iDrive's");
}

void thumbwheel() {
    typedef evo::Thumbwheel T;
    const uint32_t next = aa::AAK_MEDIA_NEXT, previous = aa::AAK_MEDIA_PREVIOUS;
    const uint16_t steps = evo::kWheelStepsFkt, press = evo::kWheelPressFkt;
    {
        // The reference car's own statuses: at the start, one turn in two bursts, one step the other way.
        T w;
        CHECK(!w.status(steps, 0xFF, false, 100) && !w.status(press, 3, false, 100) &&
              !w.status(steps, 0x7F, false, 200));
        CHECK(w.status(steps, 0x7D, false, 6691) == next);
        CHECK(!w.status(steps, 0x7F, false, 6792) && !w.status(steps, 0x7E, false, 6893) &&
              !w.status(steps, 0x7F, false, 6993));
        CHECK(w.status(steps, 0x80, false, 9000) == previous && !w.status(steps, 0x7F, false, 9101));
    }
    {
        // A long turn changes one track, however long; the next one after kStillMs still. The clock wraps.
        T w;
        uint32_t t = 0xFFFFFE00u;
        CHECK(w.status(steps, 0x01, false, t) == next);
        for (int i = 0; i < 20; ++i) {
            CHECK(!w.status(steps, i % 2 ? 0x7E : 0x90, false, t += T::kStillMs - 1));
        }
        CHECK(w.status(steps, 0xFE, false, t += T::kStillMs) == previous);
    }
    const uint16_t openers[] = {evo::kWheelPhoneFkt, evo::kWheelModeFkt, evo::kWheelVoiceFkt};
    for (uint16_t opener : openers) {
        // A list on the cluster: its turns, and a press that picks, are iDrive's, kListMs after the last one.
        T w;
        CHECK(!w.status(opener, 0, false, 500) && w.status(steps, 0x7E, false, 1000) == next);  // released: no list
        CHECK(!w.status(opener, 1, false, 5000) && !w.status(opener, 0, false, 5100));
        CHECK(!w.status(steps, 0x7E, false, 5000 + T::kListMs - 1));
        CHECK(!w.status(press, 1, false, 5000 + 2 * T::kListMs - 2) &&
              !w.status(press, 0, false, 5100 + 2 * T::kListMs - 2) && !w.status(press, 0, false, 40000));
        CHECK(!w.status(steps, 0x7E, false, 5000 + 3 * T::kListMs - 3));
        CHECK(w.status(steps, 0x7E, false, 5000 + 4 * T::kListMs - 3) == next);
    }
    {
        // A press with no list open opens none; during a call every turn is the cluster's, and just after it too.
        T w;
        CHECK(!w.status(press, 1, false, 1000) && w.status(steps, 0x80, false, 1500) == previous);
        CHECK(!w.status(steps, 0x80, true, 3000) && !w.status(steps, 0x80, false, 5000));
        CHECK(w.status(steps, 0x80, false, 5000 + T::kListMs) == previous);
    }
    const uint32_t toggle = aa::AAK_MEDIA_PLAY_PAUSE;
    {
        // An F20's own presses: one key each, at the release, however often the car repeats a status.
        T w;
        CHECK(!w.status(press, 3, false, 41322) && !w.status(press, 0, false, 41400));
        CHECK(!w.status(press, 1, false, 130405) && !w.status(press, 1, false, 130450) &&
              w.status(press, 0, false, 130546) == toggle && !w.status(press, 0, false, 130600));
        CHECK(!w.status(press, 1, false, 133794) && w.status(press, 0, false, 133956) == toggle);
        CHECK(!w.status(press, 1, false, 134100) && w.status(press, 0, false, 134180) == toggle);
        // Held kLongPressMs, repeated or not, or its release never known: nothing.
        CHECK(!w.status(press, 1, false, 140000) && !w.status(press, 1, false, 140900) &&
              !w.status(press, 0, false, 140000 + T::kLongPressMs));
        CHECK(!w.status(press, 1, false, 150000) && !w.status(press, 3, false, 150050) &&
              !w.status(press, 0, false, 150100));
        CHECK(!w.status(press, 1, false, 160000) && w.status(press, 0, false, 160000 + T::kLongPressMs - 1) == toggle);
    }
    {
        // The same F20's turns that press the wheel too: the track changes, the music plays on.
        T w;
        CHECK(w.status(steps, 0x7E, false, 132099) == next && !w.status(press, 1, false, 132100) &&
              !w.status(steps, 0x7E, false, 132100) && !w.status(press, 0, false, 132260));
        CHECK(w.status(steps, 0x7E, false, 134903) == next && !w.status(press, 1, false, 134943) &&
              !w.status(press, 0, false, 135004));
        CHECK(!w.status(press, 1, false, 136000) && w.status(steps, 0x80, false, 136040) == previous &&
              !w.status(press, 1, false, 136600) && !w.status(press, 0, false, 136700));
        CHECK(!w.status(press, 1, false, 136040 + T::kStillMs + 700) &&
              w.status(press, 0, false, 136040 + T::kStillMs + 800) == toggle);
    }
    {
        // A press during a call, or that a call or a list comes into, is the cluster's; so is one just after a call.
        T w;
        CHECK(!w.status(press, 1, true, 1000) && !w.status(press, 0, true, 1100));
        CHECK(!w.status(press, 1, false, 5000) && !w.status(press, 0, false, 5100));
        CHECK(!w.status(press, 1, false, 30000) && !w.status(press, 0, true, 30100));
        CHECK(!w.status(press, 1, false, 50000) && !w.status(evo::kWheelPhoneFkt, 1, false, 50050) &&
              !w.status(press, 0, false, 50100));
        CHECK(!w.status(press, 1, false, 70000) && w.status(press, 0, false, 70100) == toggle);
    }
    puts(
        "PASS thumbwheel: one track per turn, iDrive's way round; a short press alone pauses or plays; left to the "
        "cluster's lists and calls");
}

}  // namespace

int main() {
    hook();
    gate();
    thumbwheel();
    return 0;
}
