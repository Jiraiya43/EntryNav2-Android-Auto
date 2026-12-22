// Copyright (c) 2026 Jiraiya43
// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// iDrive's touchscreen switched off for iDrive while Android Auto is on screen (hmiapp/idrive_touch.hpp), with a
// stand-in for iDrive's input manager; then wired to the hold machine as the app wires them, through the camera, park
// assist and iDrive's popups over Android Auto's page; and the port check against sockets bound as iDrive's are.
#include <errno.h>
#include <netinet/in.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#include <string>
#include <vector>

#include "../hmiapp/hold_machine.hpp"
#include "../hmiapp/idrive_touch.hpp"

#ifndef SO_REUSEPORT
#define SO_REUSEPORT 15
#endif

using evo::app::HoldIo;
using evo::app::HoldMachine;
using evo::app::IdriveTouchSwitch;
using evo::app::ServiceState;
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

// ---- the switch alone -----------------------------------------------------------------------------------------------
static void switchAlone() {
    FakeManager m;
    // A unit that keeps the port (software 202402191339): off while the page shows, back on when it goes.
    {
        TouchSwitchHolder t;
        t.set(found(m, 0));
        CHECK(t.usable());
        CHECK(t.shown(true, false, &kept) == TouchSwitchHolder::kTurnedOff && !m.on[1] && t.holding());
        CHECK(m.on[0] && m.on[2]);  // the other devices (touchpad, gesture camera) untouched
        CHECK(t.shown(true, false, &kept) == TouchSwitchHolder::kNothing && m.calls == 1);  // shown again: once
        CHECK(t.shown(false, false, &kept) == TouchSwitchHolder::kTurnedOn && m.on[1] && !t.holding());
        CHECK(t.shown(false, false, &kept) == TouchSwitchHolder::kNothing && m.calls == 2);
        // The app ends with the page on screen: iDrive gets its touchscreen back.
        CHECK(t.shown(true, false, &kept) == TouchSwitchHolder::kTurnedOff && !m.on[1]);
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
        CHECK(t.shown(true, false, &kept) == TouchSwitchHolder::kTurnedOff && !m.on[1]);
        CHECK(t.poll(true, true, &kept) == TouchSwitchHolder::kNothing && !m.on[1]);
        CHECK(t.poll(true, false, &kept) == TouchSwitchHolder::kNothing && !m.on[1]);  // aside one poll: not yet
        CHECK(t.shown(false, false, &kept) == TouchSwitchHolder::kTurnedOn && m.on[1]);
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
    // One of iDrive's screens over the page (camera, park assist, a popup): the page stays shown, the picture goes
    // aside. Handed back at the second poll in a row that finds it aside, taken again as soon as it may come back.
    {
        TouchSwitchHolder t;
        t.set(found(m, 0));
        CHECK(t.shown(true, false, &kept) == TouchSwitchHolder::kTurnedOff && !m.on[1]);
        CHECK(t.poll(true, true, &kept) == TouchSwitchHolder::kNothing);
        CHECK(t.poll(true, false, &kept) == TouchSwitchHolder::kNothing && !m.on[1]);  // the service may be hiding it
        CHECK(t.poll(true, false, &kept) == TouchSwitchHolder::kHandedBack && m.on[1] && t.handedBack());
        CHECK(t.poll(true, false, &kept) == TouchSwitchHolder::kNothing && m.calls == 2);
        CHECK(t.back(true, &kept) == TouchSwitchHolder::kTakenAgain && !m.on[1] && !t.handedBack());
        CHECK(t.back(true, &kept) == TouchSwitchHolder::kNothing && m.calls == 3);
        CHECK(t.poll(true, true, &kept) == TouchSwitchHolder::kNothing);
        // The picture back by the service's own doing: the poll that finds it on top takes it again.
        CHECK(t.poll(true, false, &kept) == TouchSwitchHolder::kNothing);
        CHECK(t.poll(true, false, &kept) == TouchSwitchHolder::kHandedBack && m.on[1]);
        CHECK(t.poll(true, true, &kept) == TouchSwitchHolder::kTakenAgain && !m.on[1]);
        // A picture coming back between two polls starts the count over.
        CHECK(t.poll(true, false, &kept) == TouchSwitchHolder::kNothing);
        CHECK(t.back(true, &kept) == TouchSwitchHolder::kNothing && !m.on[1]);
        CHECK(t.poll(true, false, &kept) == TouchSwitchHolder::kNothing && !m.on[1]);
        CHECK(t.poll(true, false, &kept) == TouchSwitchHolder::kHandedBack && m.on[1]);
        // The page leaves meanwhile: left on, nothing to tell. It shows again over the camera: still iDrive's.
        CHECK(t.shown(false, true, &kept) == TouchSwitchHolder::kNothing && m.on[1] && !t.handedBack());
        CHECK(t.shown(true, true, &kept) == TouchSwitchHolder::kNothing && m.on[1]);
        CHECK(t.poll(true, false, &kept) == TouchSwitchHolder::kNothing && m.on[1]);
        CHECK(t.poll(true, false, &kept) == TouchSwitchHolder::kNothing && m.on[1]);  // not the app's to hand back
        // The camera gone: the picture may come back over the page, off first.
        CHECK(t.back(true, &kept) == TouchSwitchHolder::kTurnedOff && !m.on[1]);
        // Without the page, back() leaves it to the poll.
        CHECK(t.shown(false, false, &kept) == TouchSwitchHolder::kTurnedOn && m.on[1]);
        CHECK(t.back(false, &kept) == TouchSwitchHolder::kNothing && m.on[1]);
    }
    // A unit that shares the port (the reference G20): nothing changes, the port asked each time until it is kept.
    {
        TouchSwitchHolder t;
        t.set(found(m, 0));
        portAsked = 0;
        CHECK(t.shown(true, false, &shared) == TouchSwitchHolder::kNothing && m.on[1] && m.calls == 0 &&
              portAsked == 1);
        CHECK(t.shown(false, false, &shared) == TouchSwitchHolder::kNothing && portAsked == 1);  // not when it goes
        CHECK(t.poll(true, false, &shared) == TouchSwitchHolder::kNothing);
        CHECK(t.poll(true, false, &shared) == TouchSwitchHolder::kNothing && m.calls == 0);  // never held: not handed
    }
    // Speed lock coded, or unread: never touched, the port not even asked.
    for (int coded = -1; coded <= 1; coded += 2) {
        TouchSwitchHolder t;
        t.set(found(m, coded));
        portAsked = 0;
        CHECK(!t.usable());
        CHECK(t.shown(true, false, &kept) == TouchSwitchHolder::kNothing && m.on[1] && m.calls == 0 && portAsked == 0);
        CHECK(t.poll(true, false, &kept) == TouchSwitchHolder::kNothing);
        CHECK(t.poll(true, false, &kept) == TouchSwitchHolder::kNothing);
        CHECK(t.back(true, &kept) == TouchSwitchHolder::kNothing && m.calls == 0 && portAsked == 0);
    }
    // Already off when the page shows (iDrive's own reasons): left off, and not turned on when the page goes, nor
    // handed back for one of iDrive's screens.
    {
        TouchSwitchHolder t;
        t.set(found(m, 0));
        m.on[1] = false;
        CHECK(t.shown(true, false, &kept) == TouchSwitchHolder::kNothing && !t.holding());
        CHECK(t.poll(true, false, &kept) == TouchSwitchHolder::kNothing);
        CHECK(t.poll(true, false, &kept) == TouchSwitchHolder::kNothing && !m.on[1]);
        CHECK(t.shown(false, false, &kept) == TouchSwitchHolder::kNothing && !m.on[1] && m.calls == 0);
    }
    // Anything missing (another iDrive build, or nothing found): never touched.
    {
        IdriveTouchSwitch none = {nullptr, nullptr, nullptr, -1};
        TouchSwitchHolder t;
        CHECK(!t.usable() && t.shown(true, false, &kept) == TouchSwitchHolder::kNothing);  // never set
        t.set(none);
        CHECK(t.shown(true, false, &kept) == TouchSwitchHolder::kNothing && t.release() == TouchSwitchHolder::kNothing);
        IdriveTouchSwitch noFunctions = found(m, 0);
        noFunctions.enable = nullptr;
        t.set(noFunctions);
        CHECK(t.shown(true, false, &kept) == TouchSwitchHolder::kNothing && m.on[1]);
        CHECK(t.shown(true, false, nullptr) == TouchSwitchHolder::kNothing);
    }
}

// ---- the switch, the hold machine and the service together ----------------------------------------------------------
// What the service shows, from the messages it got (platform/service_app.cpp, Turn::shown): on screen with the focus,
// out of reverse and park assist; not shown while it steps aside for a popup, which it ends by itself after
// kPopupShowMs. Each message is taken at once, never 100 ms later: the strictest order for the check below.
struct Picture {
    bool focus, reverse, parkAssist, popup;
    long popupSince;
    Picture() : focus(false), reverse(false), parkAssist(false), popup(false), popupSince(0) {}
    void message(const char* m, long now) {
        int arg = 0;
        const char* space = strchr(m, ' ');
        if (space) {
            arg = atoi(space + 1);
        }
        if (!strcmp(m, "show")) {
            focus = true;
        } else if (!strcmp(m, "hide")) {
            focus = false;
        } else if (!strncmp(m, "gear ", 5)) {
            reverse = arg == evo::app::kReverseGear;
        } else if (!strncmp(m, "pdc ", 4)) {
            parkAssist = arg != 0;
        } else if (!strncmp(m, "popup ", 6)) {
            popup = arg != 0 && onScreen();
            popupSince = now;
        }
    }
    void turn(long now) {
        if (popup && (now - popupSince) * 1000 >= static_cast<long>(evo::kPopupShowMs)) {
            popup = false;  // the service's limit: the picture back over a popup still open
        }
    }
    bool onScreen() const { return focus && !reverse && !parkAssist; }
    bool shown() const { return onScreen() && !popup; }
};

// The app around them, wired as entry_aa_app.cpp wires them: iDrive's page and focus, the car's gear and park assist,
// the status poll. What happens, in order: control messages as sent, and "touch <action>" at each turn of the switch.
// After every step, the rule the fix is for: never iDrive's touch on while Android Auto's picture shows over the
// page (#266: a tap on Android Auto would press iDrive's page under it too).
struct App : public HoldIo {
    HoldMachine hold;
    TouchSwitchHolder touch;
    FakeManager m;
    Picture picture;
    ServiceState service;  // the service's state as the next poll reads it
    bool pageVisible;
    long now;
    bool (*port)();
    bool guarded;  // the switch is ours to turn here: the rule applies
    unsigned broken;
    std::vector<std::string> out;

    explicit App(int speedLockCoded = 0, bool (*portCheck)() = &kept)
        : hold(*this), pageVisible(false), now(1000), port(portCheck), guarded(true), broken(0) {
        touch.set(found(m, speedLockCoded));
        guarded = speedLockCoded == 0 && portCheck == &kept;
    }

    // HoldIo
    void triggerEvent(unsigned) override {}
    void ownPopup(bool) override {}
    void send(const char* message) override {
        out.push_back(message);
        picture.message(message, now);
        rule(message);
    }
    void log(const char*) override {}
    ServiceState readService() override { return service; }
    bool appKeyAge(long*) override { return false; }
    void removeAppKey() override {}
    bool hardKeyAge(long*) override { return false; }
    bool phoneAudioOn() override { return false; }
    void pictureBack() override { note(touch.back(pageVisible, port)); }

    void note(TouchSwitchHolder::Action a) {
        static const char* const names[] = {"", "touch off", "touch on", "touch handed back", "touch taken again"};
        if (a != TouchSwitchHolder::kNothing) {
            out.push_back(names[a]);
        }
    }
    void rule(const char* after) {
        if (guarded && pageVisible && picture.shown() && m.on[evo::app::kTouchScreenDevice]) {
            ++broken;
            printf("FAIL: iDrive's touch on while Android Auto shows over the page, after \"%s\"\n", after);
        }
    }

    // iDrive and the car
    void visible(bool v) {
        hold.aaVisible(v, now);
        pageVisible = v;
        note(touch.shown(v, hold.pictureKeptAside(), port));
        rule("page visible");
    }
    void focus(bool f) {
        hold.aaFocus(f, now);
        rule("focus");
    }
    void gear(int g) {
        if (hold.gearChanged(g, now)) {  // car_signals.cpp tells the service
            char msg[16];
            snprintf(msg, sizeof(msg), "gear %d", g);
            send(msg);
        }
    }
    void pdc(int status) { hold.pdcChanged(status); }
    // The status poll, a second after the previous one.
    void poll() {
        ++now;
        picture.turn(now);
        rule("the service's turn");
        hold.tellService(service);
        hold.poll(service, now);
        note(touch.poll(pageVisible, hold.pictureOnTop(service), port));
        rule("poll");
    }
    void polls(int n) {
        for (int i = 0; i < n; ++i) {
            poll();
        }
    }
    std::string take() {
        std::string all;
        for (size_t i = 0; i < out.size(); ++i) {
            all += (i ? ", " : "") + out[i];
        }
        out.clear();
        return all;
    }
};

#define CHECK_OUT(app, expected)                                                                     \
    do {                                                                                             \
        const std::string got_ = (app).take();                                                       \
        if (got_ != (expected)) {                                                                    \
            printf("FAIL line %d: did \"%s\", expected \"%s\"\n", __LINE__, got_.c_str(), expected); \
            ++failures;                                                                              \
        }                                                                                            \
    } while (0)

// A phone connected, Android Auto opened from the menu's Open row and held on its page.
static void held(App& a) {
    a.gear(1);
    a.service = ServiceState("connected", 42, 0);
    a.poll();
    a.hold.showAndHold("Open row", a.now);
    a.focus(true);
    a.visible(true);
    a.service.overlay = 1;
    a.poll();
    const std::string got = a.take();
    CHECK(got == "gear 1, await, call 0, gear 1, show" + std::string(a.guarded ? ", touch off" : ""));
    CHECK(a.picture.shown() && (!a.guarded || !a.m.on[1]));
}

static void withHold() {
    // The F45's log: reverse with Android Auto on screen, park assist on; the page visible all along, only its focus
    // lost. Before, iDrive's touch stayed off under the camera and park assist's view.
    {
        App a;
        held(a);
        a.gear(2);
        a.focus(false);  // hold: state 13 focus -> 0
        a.pdc(1);        // park assist 1
        CHECK_OUT(a, "gear 2, pdc 1");
        a.service.overlay = 0;  // the service has taken the picture away
        a.poll();               // hold: Android Auto stepped aside (state 13 visible 1, hard key 0, gear 2)
        CHECK_OUT(a, "");
        CHECK(!a.m.on[1]);
        a.poll();
        CHECK_OUT(a, "touch handed back");
        CHECK(a.m.on[1] && a.pageVisible);  // the camera view's buttons answer
        a.gear(3);                          // out of reverse, waiting for camera focus to return
        CHECK_OUT(a, "");
        a.polls(HoldMachine::kCameraWaitS);  // camera focus wait timed out: service told "gear 3"
        CHECK_OUT(a, "gear 3");
        CHECK(a.m.on[1]);  // park assist's view still up: still iDrive's
        a.pdc(0);          // park assist ends: off before the picture comes back
        CHECK_OUT(a, "touch taken again, pdc 0");
        a.focus(true);  // its view closed
        a.service.overlay = 1;
        a.polls(3);
        CHECK_OUT(a, "");
        CHECK(!a.m.on[1] && a.m.calls == 3 && a.broken == 0);
    }
    // The same, park assist's view closed by touch (its own button) while it is still on: the focus comes back.
    {
        App a;
        held(a);
        a.gear(2);
        a.focus(false);
        a.pdc(1);
        a.service.overlay = 0;
        a.polls(2);
        CHECK_OUT(a, "gear 2, pdc 1, touch handed back");
        a.gear(3);
        a.polls(2);
        a.focus(true);
        CHECK_OUT(a, "gear 3, touch taken again, pdc 0");  // "gear 3" alone leaves it aside: park assist still on
        a.service.overlay = 1;
        a.polls(3);
        CHECK_OUT(a, "");
        CHECK(!a.m.on[1] && a.broken == 0);
    }
    // Reverse alone: given back under the camera, taken again before "gear 1" once the camera lets go.
    {
        App a;
        held(a);
        a.gear(2);
        a.focus(false);
        a.service.overlay = 0;
        a.polls(2);
        CHECK_OUT(a, "gear 2, touch handed back");
        a.visible(false);  // the camera as a screen of its own: the page goes, the touch stays iDrive's
        a.visible(true);   // back over the page while still in reverse: still iDrive's
        CHECK_OUT(a, "");
        CHECK(a.m.on[1]);
        a.gear(1);
        a.polls(2);
        CHECK_OUT(a, "");
        a.focus(true);
        CHECK_OUT(a, "touch off, gear 1");
        CHECK(!a.m.on[1] && a.broken == 0);
    }
    // A warning popup over Android Auto: given back while it is up, closed by touch, taken again before the picture.
    {
        App a;
        held(a);
        a.focus(false);
        a.poll();
        CHECK_OUT(a, "popup 1");  // the picture goes aside within one turn of the service
        CHECK(!a.m.on[1]);
        a.poll();
        CHECK_OUT(a, "touch handed back");
        a.polls(20);
        CHECK_OUT(a, "");
        CHECK(a.m.on[1]);
        a.focus(true);  // closed
        a.poll();
        CHECK_OUT(a, "touch taken again, popup 0");
        a.polls(3);
        CHECK_OUT(a, "");
        CHECK(!a.m.on[1] && a.broken == 0);  // Android Auto's again
    }
    // A popup still open at the service's limit: taken again before the service brings the picture back over it.
    {
        App a;
        held(a);
        a.focus(false);
        a.polls(2);
        CHECK_OUT(a, "popup 1, touch handed back");
        a.polls(HoldMachine::kPopupAsideS - 2);
        CHECK_OUT(a, "");
        a.poll();
        CHECK_OUT(a, "touch taken again");
        CHECK(!a.m.on[1] && a.picture.popup);  // still aside for a few seconds
        a.polls(10);
        CHECK(!a.picture.popup && a.picture.shown());  // back over the popup
        a.focus(true);
        a.poll();
        CHECK_OUT(a, "popup 0");
        CHECK(!a.m.on[1] && a.broken == 0);
    }
    // OPTION: the service stepped aside, iDrive's panel over the page; given back, taken again when BACK closes it.
    {
        App a;
        held(a);
        a.picture.focus = false;  // the service's own step aside at the key
        a.focus(false);
        a.service.overlay = 0;
        a.polls(2);
        CHECK_OUT(a, "touch handed back");
        a.focus(true);
        CHECK_OUT(a, "touch taken again, show");
        CHECK(!a.m.on[1] && a.broken == 0);
    }
    // #266: the focus taken by what cannot be seen never gives iDrive the touch while the picture shows. iDrive refused
    // our menu (an invisible popup of its own on top, 215): the page asked for under our own popup shows without the
    // focus, which is not a popup to step aside for.
    {
        App a;
        a.gear(1);
        a.service = ServiceState("connected", 42, 2);  // a phone connected, aside until "show"
        a.polls(3);
        CHECK_OUT(a, "gear 1, await, call 0, gear 1, show");
        a.visible(true);  // shown, the focus still with what refused our menu
        CHECK_OUT(a, "touch off");
        a.service.overlay = 1;
        a.polls(30);
        CHECK_OUT(a, "");
        CHECK(!a.m.on[1] && a.broken == 0);
    }
    // During a call, or at a driving mode change, iDrive's focus loss is no step aside: Android Auto's stays.
    {
        App a;
        held(a);
        a.hold.callChanged(true, a.now);
        a.focus(false);
        a.polls(10);
        CHECK_OUT(a, "");
        CHECK(!a.m.on[1] && a.broken == 0);
    }
    {
        App a;
        held(a);
        a.hold.driveModeChanged(a.now);
        a.focus(false);
        a.polls(20);
        CHECK_OUT(a, "");
        CHECK(!a.m.on[1] && a.broken == 0);
    }
    // Speed lock coded, a unit that shares the port, or iDrive's touch already off: the same reverse never turns it.
    for (int which = 0; which < 3; ++which) {
        App a(which == 0 ? 1 : 0, which == 1 ? &shared : &kept);
        if (which == 2) {
            a.m.on[1] = false;
            a.guarded = false;
        }
        const bool before = a.m.on[1];
        held(a);
        a.gear(2);
        a.focus(false);
        a.pdc(1);
        a.service.overlay = 0;
        a.polls(3);
        a.gear(1);
        a.polls(HoldMachine::kCameraWaitS);
        a.pdc(0);
        a.service.overlay = 1;
        a.polls(2);
        CHECK(a.m.calls == 0 && a.m.on[1] == before);
        CHECK(a.take().find("touch") == std::string::npos);
    }
}

int main() {
    switchAlone();
    withHold();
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
        "the blank page, back on when it goes or the app ends; given back under the camera, park assist and iDrive's "
        "popups, taken again before the picture returns, never while it shows (invisible popup, call, driving mode); "
        "never with the speed lock coded, already off or anything missing; port check kept/shared\n");
    return 0;
}
