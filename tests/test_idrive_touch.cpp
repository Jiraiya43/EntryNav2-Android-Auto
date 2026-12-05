// Copyright (c) 2026 Jiraiya43
// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// iDrive's touchscreen switched off for iDrive while Android Auto is on screen (hmiapp/idrive_touch.hpp), with a
// stand-in for iDrive's input manager, and the port check against sockets bound as iDrive's are.
#include <errno.h>
#include <netinet/in.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#include "../hmiapp/idrive_touch.hpp"

#ifndef SO_REUSEPORT
#define SO_REUSEPORT 15
#endif

using evo::app::IdriveTouchSwitch;
using evo::app::TouchSwitchHolder;

static int failures = 0;
#define CHECK(x)                                        \
    do {                                                \
        if (!(x)) {                                     \
            printf("FAIL line %d: %s\n", __LINE__, #x); \
            ++failures;                                 \
        }                                               \
    } while (0)

// A stand-in for CHmiInputManager: one switch per device, all on, as its constructor leaves them.
struct FakeManager {
    bool on[6];
    unsigned calls;
};
static void fakeEnable(void* self, bool on, int device) {
    FakeManager* m = static_cast<FakeManager*>(self);
    m->on[device] = on;
    ++m->calls;
}
static bool fakeIsEnabled(void* self, int device) {
    return static_cast<FakeManager*>(self)->on[device];
}
static unsigned portAsked = 0;
static bool kept() {
    ++portAsked;
    return true;
}
static bool shared() {
    ++portAsked;
    return false;
}

static IdriveTouchSwitch found(FakeManager& m, int speedLockCoded) {
    for (int i = 0; i < 6; ++i) {
        m.on[i] = true;
    }
    m.calls = 0;
    IdriveTouchSwitch sw = {&m, &fakeEnable, &fakeIsEnabled, speedLockCoded};
    return sw;
}

// A UDP socket on port, bound as iDrive binds its touchscreen's: with or without asking to share it.
static int bindTouchPort(unsigned short port, bool share) {
    const int s = socket(AF_INET, SOCK_DGRAM, 0);
    const int one = 1;
    if (share) {
        setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
        setsockopt(s, SOL_SOCKET, SO_REUSEPORT, &one, sizeof(one));
    }
    sockaddr_in a;
    memset(&a, 0, sizeof(a));
    a.sin_family = AF_INET;
    a.sin_port = htons(port);
    a.sin_addr.s_addr = htonl(INADDR_ANY);
    if (bind(s, reinterpret_cast<sockaddr*>(&a), sizeof(a)) != 0) {
        close(s);
        return -1;
    }
    return s;
}

int main() {
    FakeManager m;
    // A unit that keeps the port (software 202402191339): off while the page shows, back on when it goes.
    {
        TouchSwitchHolder t;
        t.set(found(m, 0));
        CHECK(t.usable());
        CHECK(t.shown(true, &kept) == TouchSwitchHolder::kTurnedOff && !m.on[1] && t.holding());
        CHECK(m.on[0] && m.on[2]);  // the other devices (touchpad, gesture camera) untouched
        CHECK(t.shown(true, &kept) == TouchSwitchHolder::kNothing && m.calls == 1);  // shown again: once
        CHECK(t.shown(false, &kept) == TouchSwitchHolder::kTurnedOn && m.on[1] && !t.holding());
        CHECK(t.shown(false, &kept) == TouchSwitchHolder::kNothing && m.calls == 2);
        // The app ends with the page on screen: iDrive gets its touchscreen back.
        CHECK(t.shown(true, &kept) == TouchSwitchHolder::kTurnedOff && !m.on[1]);
        CHECK(t.release() == TouchSwitchHolder::kTurnedOn && m.on[1]);
        CHECK(t.release() == TouchSwitchHolder::kNothing);
    }
    // Android Auto on screen without the page (iDrive refused it over its Bluetooth source screen, #266): off from the
    // second status poll in a row, back on when the picture goes; the page shown is shown()'s business.
    {
        TouchSwitchHolder t;
        t.set(found(m, 0));
        CHECK(t.poll(false, true, &kept) == TouchSwitchHolder::kNothing &&
              m.on[1]);  // one poll: a key may be on its way
        CHECK(t.poll(false, false, &kept) == TouchSwitchHolder::kNothing &&
              m.on[1]);  // it was: picture gone, count reset
        CHECK(t.poll(false, true, &kept) == TouchSwitchHolder::kNothing && m.on[1]);
        CHECK(t.poll(false, true, &kept) == TouchSwitchHolder::kTurnedOff && !m.on[1] && t.holding());
        CHECK(t.poll(false, true, &kept) == TouchSwitchHolder::kNothing && m.calls == 1);
        CHECK(t.poll(false, false, &kept) == TouchSwitchHolder::kTurnedOn && m.on[1] && !t.holding());
        // The page shows at last: shown() turns it off, the poll leaves it; the page goes: on at once.
        CHECK(t.poll(false, true, &kept) == TouchSwitchHolder::kNothing);
        CHECK(t.shown(true, &kept) == TouchSwitchHolder::kTurnedOff && !m.on[1]);
        CHECK(t.poll(true, true, &kept) == TouchSwitchHolder::kNothing && !m.on[1]);
        CHECK(t.poll(true, false, &kept) == TouchSwitchHolder::kNothing && !m.on[1]);  // page shown: not the poll's
        CHECK(t.shown(false, &kept) == TouchSwitchHolder::kTurnedOn && m.on[1]);
        CHECK(t.poll(false, false, &kept) == TouchSwitchHolder::kNothing && m.on[1]);
        // A unit that shares the port, or a speed lock coded: the poll changes nothing either.
        portAsked = 0;
        CHECK(t.poll(false, true, &shared) == TouchSwitchHolder::kNothing);
        CHECK(t.poll(false, true, &shared) == TouchSwitchHolder::kNothing && m.on[1] && portAsked == 1);
        TouchSwitchHolder locked;
        locked.set(found(m, 1));
        CHECK(locked.poll(false, true, &kept) == TouchSwitchHolder::kNothing);
        CHECK(locked.poll(false, true, &kept) == TouchSwitchHolder::kNothing && m.on[1] && m.calls == 0);
    }
    // A unit that shares the port (the reference G20): nothing changes, the port asked each time until it is kept.
    {
        TouchSwitchHolder t;
        t.set(found(m, 0));
        portAsked = 0;
        CHECK(t.shown(true, &shared) == TouchSwitchHolder::kNothing && m.on[1] && m.calls == 0 && portAsked == 1);
        CHECK(t.shown(false, &shared) == TouchSwitchHolder::kNothing && portAsked == 1);  // not asked when it goes
    }
    // Speed lock coded, or unread: never touched, the port not even asked.
    for (int coded = -1; coded <= 1; coded += 2) {
        TouchSwitchHolder t;
        t.set(found(m, coded));
        portAsked = 0;
        CHECK(!t.usable());
        CHECK(t.shown(true, &kept) == TouchSwitchHolder::kNothing && m.on[1] && m.calls == 0 && portAsked == 0);
    }
    // Already off when the page shows (iDrive's own reasons): left off, and not turned on when the page goes.
    {
        TouchSwitchHolder t;
        t.set(found(m, 0));
        m.on[1] = false;
        CHECK(t.shown(true, &kept) == TouchSwitchHolder::kNothing && !t.holding());
        CHECK(t.shown(false, &kept) == TouchSwitchHolder::kNothing && !m.on[1] && m.calls == 0);
    }
    // Anything missing (another iDrive build, or nothing found): never touched.
    {
        IdriveTouchSwitch none = {nullptr, nullptr, nullptr, -1};
        TouchSwitchHolder t;
        CHECK(!t.usable() && t.shown(true, &kept) == TouchSwitchHolder::kNothing);  // never set
        t.set(none);
        CHECK(t.shown(true, &kept) == TouchSwitchHolder::kNothing && t.release() == TouchSwitchHolder::kNothing);
        IdriveTouchSwitch noFunctions = found(m, 0);
        noFunctions.enable = nullptr;
        t.set(noFunctions);
        CHECK(t.shown(true, &kept) == TouchSwitchHolder::kNothing && m.on[1]);
        CHECK(t.shown(true, nullptr) == TouchSwitchHolder::kNothing);
    }
    // The port check, against sockets bound as iDrive's: kept when bound without sharing, free or shared otherwise.
    {
        const unsigned short port = 30567;
        const int free = bindTouchPort(port, true);
        if (free < 0) {
            printf("SKIP port check: UDP %u already in use on this machine\n", port);
        } else {
            close(free);
            CHECK(!evo::app::touchPortKept());  // nobody on it
            const int sharing = bindTouchPort(port, true);
            CHECK(sharing >= 0 && !evo::app::touchPortKept());  // as on the G20: shared
            close(sharing);
            const int keeping = bindTouchPort(port, false);
            CHECK(keeping >= 0 && evo::app::touchPortKept());  // as on 202402191339: kept
            close(keeping);
        }
    }
    if (failures) {
        return 1;
    }
    printf(
        "PASS iDrive touchscreen switch: off while Android Auto shows on a unit that keeps the port, with or without "
        "the "
        "blank page, back on when it goes or the app ends, never with the speed lock coded, already off or anything "
        "missing; port check kept/shared\n");
    return 0;
}
