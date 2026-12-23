// Copyright (c) 2026 Jiraiya43
// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// hmiapp/hold_machine.cpp: which iDrive event and which control message, scenario by scenario, against a recorder.
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <string>
#include <vector>

#include "../hmiapp/hold_machine.hpp"
#include "../hmiapp/mono_clock.hpp"
#include "../hmiapp/rhmi_ids.hpp"

// The milliseconds of the app's monotonic clock reach 2^31 after 24.8 days: never in a long, 32 bits on the car (code
// review of 25/11, M11).
static_assert(sizeof(evo::app::monoMs()) == sizeof(int64_t), "monoMs() must not wrap on the car");

namespace {

using evo::app::HoldIo;
using evo::app::HoldMachine;
using evo::app::kAaState;
using evo::app::kHelpState;
using evo::app::kMenuState;
using evo::app::ServiceState;

int g_failures = 0;

#define CHECK(x)                                                \
    do {                                                        \
        if (!(x)) {                                             \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); \
            ++g_failures;                                       \
        }                                                       \
    } while (0)

// What the machine did since the last check, in order: "event 52", control messages as sent, "app key removed".
#define CHECK_OUT(car, expected)                                                                               \
    do {                                                                                                       \
        const std::string got_ = (car).take();                                                                 \
        if (got_ != (expected)) {                                                                              \
            printf("FAIL %s:%d: did \"%s\", expected \"%s\"\n", __FILE__, __LINE__, got_.c_str(), (expected)); \
            ++g_failures;                                                                                      \
        }                                                                                                      \
    } while (0)

class Recorder : public HoldIo {
public:
    Recorder()
        : appKey(false),
          appKeyAt(0),
          hardKey(false),
          hardKeyAt(0),
          phoneAudio(true),
          now(nullptr),
          reads(0),
          backs(0),
          traceBacks(false) {}
    void triggerEvent(unsigned event) override {
        char text[16];
        snprintf(text, sizeof(text), "event %u", event);
        out.push_back(text);
    }
    void ownPopup(bool open) override { out.push_back(open ? "own popup 1" : "own popup 0"); }
    void send(const char* message) override { out.push_back(message); }
    void log(const char* line) override { logs.push_back(line); }
    ServiceState readService() override {
        ++reads;
        return service;
    }
    bool appKeyAge(long* seconds) override {
        if (!appKey) {
            return false;
        }
        *seconds = *now - appKeyAt;
        return true;
    }
    void removeAppKey() override {
        appKey = false;
        out.push_back("app key removed");
    }
    bool hardKeyAge(long* seconds) override {
        if (!hardKey) {
            return false;
        }
        *seconds = *now - hardKeyAt;
        return true;
    }
    bool phoneAudioOn() override { return phoneAudio; }
    // Counted; written among the other outputs only where a test traces it (the others would all change).
    void pictureBack() override {
        ++backs;
        if (traceBacks) {
            out.push_back("picture back");
        }
    }

    std::vector<std::string> out;
    std::vector<std::string> logs;
    ServiceState service;
    bool appKey;
    long appKeyAt;  // when the service wrote the file, on the car's clock below
    bool hardKey;   // the service's file of the last key left to iDrive
    long hardKeyAt;
    bool phoneAudio;  // the "Android Auto sound" box
    const long* now;  // that clock
    int reads;
    int backs;        // pictureBack calls
    bool traceBacks;  // "picture back" among the outputs
};

// The machine in the car: its clocks, the service, iDrive's notifications.
// How many times `what` appears in `text`.
size_t countOf(const std::string& text, const char* what) {
    size_t n = 0;
    for (size_t at = text.find(what); at != std::string::npos; at = text.find(what, at + 1)) {
        ++n;
    }
    return n;
}

struct Car {
    Recorder io;
    HoldMachine hold;
    long now;    // seconds since the head unit started
    int64_t ms;  // the same clock, milliseconds (hmiapp/mono_clock.hpp)

    Car() : hold(io), now(1000), ms(50000) { io.now = &now; }

    // The status poll, a second after the previous one, with the service as it is now.
    void poll() {
        now += 1;
        ms += 1000;
        hold.tellService(io.service);
        hold.poll(io.service, now);
    }
    void polls(int n) {
        for (int i = 0; i < n; ++i) {
            poll();
        }
    }
    void service(const char* state, int pid, int overlay) { io.service = ServiceState(state, pid, overlay); }
    void overlay(int on) { io.service.overlay = on; }

    // iDrive's notifications.
    void menu(bool focused) { hold.menuFocus(kMenuState, focused, now, ms); }
    void blankFocus(bool focused) { hold.aaFocus(focused, now); }
    // A call: iDrive raises its call screen over the blank state, which stays visible (F20's order).
    void callOverBlank() {
        screen(evo::app::kCallScreen);
        call(true);
        blankFocus(false);
    }
    void blankVisible(bool visible) { hold.aaVisible(visible, now); }
    // iDrive on the blank state: the menu loses the focus, the blank state takes it and shows.
    void blankShown() {
        menu(false);
        blankFocus(true);
        blankVisible(true);
    }
    // iDrive on one of its own screens: the blank state loses the focus and hides.
    void blankLeft() {
        blankFocus(false);
        blankVisible(false);
    }
    void call(bool on) { hold.callChanged(on, now); }
    void screen(int visibleContext) { hold.screenChanged(visibleContext); }
    // iDrive raises its FM station page by itself: the screen is reported, then the blank state loses the focus.
    void radioPage() {
        screen(evo::app::kRadioStationScreen);
        blankLeft();
    }
    // MEDIA with Android Auto on screen: the service writes its app key file, iDrive opens its list of sources over the
    // blank state, which stays visible.
    void mediaOverBlank() {
        io.appKey = true;
        io.appKeyAt = now;
        screen(evo::app::kSourceListScreen);
        blankFocus(false);
    }
    bool gear(int value) { return hold.gearChanged(value, now); }

    std::string take() {
        std::string all;
        for (size_t i = 0; i < io.out.size(); ++i) {
            all += (i ? ", " : "") + io.out[i];
        }
        io.out.clear();
        return all;
    }
    bool logged(const char* text) const {
        for (size_t i = 0; i < io.logs.size(); ++i) {
            if (strstr(io.logs[i].c_str(), text)) {
                return true;
            }
        }
        return false;
    }
};

// A connected phone, gear 1, nothing on screen yet; the service already told the call and the gear.
void connected(Car& c) {
    c.gear(1);
    c.service("connected", 42, 0);
    c.poll();
    CHECK_OUT(c, "await, call 0, gear 1");
}

// Android Auto on screen over the blank state, which has the focus: opened from the menu's Open row.
void heldOnBlank(Car& c) {
    connected(c);
    c.menu(true);
    c.hold.showAndHold("Open row", c.now);
    c.blankShown();
    c.overlay(1);
    c.poll();
    CHECK_OUT(c, "show, event 52");
    CHECK(c.hold.holding() && c.hold.blankShown());
    c.io.logs.clear();
}

void manualOpen() {
    Car c;
    connected(c);
    c.menu(true);
    CHECK_OUT(c, "");  // the menu's focus alone does nothing while nothing is held
    CHECK(c.io.reads == 0);
    c.hold.showAndHold("Open row", c.now);
    CHECK_OUT(c, "show, event 52");  // at once, not at the next poll
    CHECK(c.logged("hold: event 52 -> state 13 (Open row, try 1)"));
    c.blankShown();
    CHECK_OUT(c, "");
    c.overlay(1);
    c.polls(10);
    CHECK_OUT(c, "");  // held: nothing more to do
    CHECK(c.hold.holding() && c.hold.blankShown());
}

void openButNeverCame() {
    Car c;
    connected(c);
    c.menu(true);
    c.hold.showAndHold("entry button", c.now);
    c.blankShown();
    CHECK_OUT(c, "show, event 52");
    c.polls(2);
    CHECK_OUT(c, "");  // the session dropped meanwhile: no overlay, wait 3 s
    c.poll();
    CHECK_OUT(c, "event 51");  // the menu back instead of a blank screen
    CHECK(!c.hold.holding());
    c.polls(3);
    CHECK_OUT(c, "");
}

void automaticStartOverIdriveScreen() {
    Car c;
    connected(c);  // iDrive shows one of its own screens: none of our states
    c.overlay(1);  // Android Auto came up by itself
    c.poll();
    CHECK_OUT(c, "event 51");  // our menu first: event 52 can be refused over iDrive's screens
    CHECK(c.logged("Android Auto came on screen over an iDrive screen, try 1"));
    c.menu(true);
    CHECK_OUT(c, "event 52");  // the menu's focus asks for the blank state at once
    CHECK(c.io.reads == 1);
    c.blankShown();
    c.polls(5);
    CHECK_OUT(c, "");
    CHECK(c.hold.holding() && c.hold.blankShown());
}

void automaticStartRefused() {
    {  // the menu never opens: a menu try, our popup and event 52 under it, two more menu tries a second apart,
       // event 52 once, then Android Auto stays unheld
        Car c;
        connected(c);
        c.overlay(1);
        c.poll();
        CHECK_OUT(c, "event 51");
        c.poll();
        CHECK_OUT(c, "own popup 1");
        CHECK(c.logged("iDrive refused our menu over its screen: our own popup opened (event 53)"));
        c.poll();
        CHECK_OUT(c, "event 52, own popup 0");
        CHECK(c.logged("asked under our popup over an iDrive screen, popup closed"));
        c.poll();
        CHECK_OUT(c, "event 51");
        c.poll();
        CHECK_OUT(c, "event 51");
        c.poll();
        CHECK_OUT(c, "event 52");
        CHECK(c.logged("our menu did not open: state directly"));
        c.poll();
        CHECK_OUT(c, "");  // Android Auto stays on screen: iDrive may refuse until a key is pressed
        CHECK(c.hold.holding());
        CHECK(c.logged("even through our menu: Android Auto stays, without the hold"));
        c.polls(3);
        CHECK_OUT(c, "event 51, event 51, event 50");  // our menu every second, the third time iDrive's main menu
        c.menu(true);                                  // iDrive performs our events again
        CHECK_OUT(c, "event 52");
        c.blankShown();
        c.polls(20);
        CHECK_OUT(c, "");
        CHECK(c.logged("Android Auto is held"));
    }
    {  // the menu never opens, event 52 under our popup works; once the blank state has the focus, the tries start
       // over
        Car c;
        connected(c);
        c.overlay(1);
        c.polls(3);
        CHECK_OUT(c, "event 51, own popup 1, event 52, own popup 0");
        c.blankFocus(true);  // the focus, without a visibility notification
        c.polls(5);
        CHECK_OUT(c, "");
        CHECK(c.hold.holding());
        c.io.appKey = true;  // later, NAV: event 52, refused over iDrive's navigation
        c.io.appKeyAt = c.now;
        c.blankLeft();
        CHECK_OUT(c, "app key removed, event 52");
        c.poll();
        CHECK_OUT(c, "event 51");  // through our menu again, not given up
    }
    {  // the menu opens but refuses the blank state: event 52 at each poll, 8 at most
        Car c;
        connected(c);
        c.overlay(1);
        c.poll();
        CHECK_OUT(c, "event 51");
        c.menu(true);
        CHECK_OUT(c, "event 52");
        for (int i = 0; i < 7; ++i) {
            c.poll();
            CHECK_OUT(c, "event 52");
        }
        CHECK(c.logged("BACK returned to our menu, try 8"));
        c.polls(3);
        CHECK_OUT(c, "");
        CHECK(c.logged("hold: not entering state 13 (BACK returned to our menu): already tried 8 times"));
        CHECK(c.hold.holding());  // Android Auto stays: the menu is ours, not an iDrive screen
        c.menu(false);
        c.blankVisible(true);  // the blank state shows at last, without a focus notification: the tries start over
        c.ms += 1000;
        c.hold.menuFocus(kHelpState, true, c.now, c.ms);  // a stray push opened Help
        CHECK_OUT(c, "event 52");
    }
}

// iDrive performs no focus event of an app while one of its own popups is on top (seen on the car, opened but not
// started: refused until a key was pressed). The service keeps Android Auto aside when a phone connects ("await")
// while our menu is asked for; after 3 refusals Android Auto shows without the hold, and the asking goes on.
void waitsAsideForIdrive() {
    {  // nothing in the way: our menu opens at the first request, Android Auto comes up on the blank state
        Car c;
        connected(c);
        c.overlay(2);  // a phone has connected: Android Auto aside, waiting for our "show"
        c.poll();
        CHECK_OUT(c, "event 51");
        CHECK(c.logged("Android Auto waits aside: event 51 -> our menu"));
        c.menu(true);
        CHECK_OUT(c, "show, event 52");
        CHECK(c.logged("our menu is open after 0 s and 1 request(s)"));
        c.blankShown();
        c.overlay(1);
        c.polls(20);
        CHECK_OUT(c, "");
        CHECK(c.hold.holding() && c.hold.blankShown());
    }
    {  // iDrive refuses our menu: the blank state is asked for under our own popup, and iDrive performs it
        Car c;
        connected(c);
        c.overlay(2);
        c.polls(3);
        CHECK_OUT(c, "event 51, own popup 1, event 52, own popup 0, show");
        CHECK(c.logged("asked under our popup, popup closed: Android Auto comes up after 2 s"));
        c.blankVisible(true);  // shown, the focus still with what refused our menu
        c.overlay(1);
        c.polls(30);
        CHECK_OUT(c, "");  // held; no popup peek, no event while it has not had the focus
        CHECK(c.hold.holding() && c.hold.blankShown() && !c.hold.popupPeek());
        c.blankFocus(true);
        c.blankFocus(false);  // from now on a lost focus is an iDrive popup again
        c.polls(2);
        CHECK_OUT(c, "popup 1");
    }
    {  // iDrive refuses even that: on screen without the hold, our menu every second; a key frees iDrive later
        Car c;
        connected(c);
        c.overlay(2);
        c.polls(3);
        CHECK_OUT(c, "event 51, own popup 1, event 52, own popup 0, show");
        CHECK(c.hold.holding());
        c.overlay(1);
        c.poll();
        CHECK_OUT(c, "");  // the poll that sees it on screen
        c.polls(60);
        const std::string asked = c.take();
        CHECK(asked.size() == 60 * 8 + 59 * 2);  // an event at each poll, nothing else
        // The first request once shown without the hold is for one of iDrive's own screens (the one it shows is not
        // known: its main menu, then its Media/Radio list), then one in five; the others are for our menu.
        CHECK(asked.find("event 50, event 51, event 51, event 51, event 51, event 54, event 51, event 51, event 51, "
                         "event 51, event 50, event 51") == 0);
        CHECK(countOf(asked, "event 50") + countOf(asked, "event 54") == 12 && countOf(asked, "event 52") == 0);
        c.polls(30);  // past the first minute, one request in thirty
        const std::string later = c.take();
        CHECK(countOf(later, "event 50") + countOf(later, "event 54") == 1 &&
              later.compare(0, 18, "event 50, event 51") == 0);
        c.menu(true);
        CHECK_OUT(c, "event 52");
        CHECK(c.logged("iDrive opened our menu after 92 request(s), 13 of them for its own screen: taking the hold"));
        c.blankShown();
        c.polls(20);
        CHECK_OUT(c, "");
        CHECK(c.hold.holding() && c.hold.blankShown());
    }
    {  // iDrive on its main menu refuses: its Media/Radio list is asked for, then its main menu once it shows the list
        Car c;
        connected(c);
        c.screen(evo::app::kMainMenuScreen);
        c.overlay(2);
        c.polls(3);
        c.overlay(1);
        c.poll();
        c.take();
        c.polls(2);
        CHECK_OUT(c, "event 54, event 51");
        c.screen(20);  // iDrive performed it and shows its list: still refused, its main menu next time
        c.polls(5);
        CHECK_OUT(c, "event 51, event 51, event 51, event 50, event 51");
        c.menu(true);  // and now our menu
        CHECK_OUT(c, "event 52");
        CHECK(c.logged("iDrive opened our menu after 9 request(s), 2 of them for its own screen: taking the hold"));
    }
    {  // shown without the hold, then MENU: the service steps aside, nothing more is asked
        Car c;
        connected(c);
        c.overlay(2);
        c.polls(3);
        c.overlay(1);
        c.polls(3);
        c.take();
        c.overlay(0);
        c.polls(10);
        CHECK_OUT(c, "");
        CHECK(!c.hold.holding());
    }
    {  // the driver waits in our menu for the phone: Android Auto comes up at once, no event 51
        Car c;
        connected(c);
        c.menu(true);
        c.take();
        c.overlay(2);
        c.poll();
        CHECK_OUT(c, "show, event 52");
        CHECK(c.logged("one of our pages has the focus"));
    }
    {  // a call, then the reverse gear: iDrive's call screen and the camera are left alone, then it goes on
        Car c;
        connected(c);
        c.call(true);
        c.overlay(2);
        c.polls(10);
        CHECK_OUT(c, "");
        c.call(false);
        c.gear(evo::app::kReverseGear);
        c.polls(10);
        CHECK_OUT(c, "");
        c.gear(1);
        c.poll();
        CHECK_OUT(c, "event 51");
        c.menu(true);
        CHECK_OUT(c, "show, event 52");
    }
    {  // the phone leaves while Android Auto waits: nothing more is asked
        Car c;
        connected(c);
        c.overlay(2);
        c.polls(2);
        c.take();
        c.service("connecting", 42, 0);
        c.polls(10);
        CHECK_OUT(c, "own popup 0");    // the popup opened for it is closed
        c.service("connected", 42, 2);  // and comes back
        c.poll();
        CHECK_OUT(c, "call 0, gear 1, event 51");
    }
    {  // the "show" got lost: the service still waits, it is sent again
        Car c;
        connected(c);
        c.overlay(2);
        c.poll();
        c.menu(true);
        CHECK_OUT(c, "event 51, show, event 52");
        c.blankShown();
        c.poll();  // still 2: not shown
        CHECK_OUT(c, "show, event 52");
        c.overlay(1);
        c.polls(5);
        CHECK_OUT(c, "");
    }
}

// A service that does not know "await" (an older one) shows Android Auto by itself: after iDrive's refusals it stays
// on screen, and our menu is asked for every second the same way.
void olderServiceRefused() {
    Car c;
    connected(c);
    c.overlay(1);
    c.polls(7);
    CHECK_OUT(c, "event 51, own popup 1, event 52, own popup 0, event 51, event 51, event 52");
    c.polls(3);
    CHECK_OUT(c, "event 51, event 51, event 50");  // the third request for iDrive's main menu
    c.menu(true);
    CHECK_OUT(c, "event 52");
    c.blankShown();
    c.polls(20);
    CHECK_OUT(c, "");
    CHECK(c.hold.holding());
}

void comesUpOverOurMenu() {
    Car c;
    connected(c);
    c.menu(true);  // Start in the menu, the phone connects meanwhile
    c.overlay(1);
    c.poll();
    CHECK_OUT(c, "event 52");
    CHECK(c.logged("Android Auto came on screen over our menu"));
}

void backToOurMenu() {
    Car c;
    heldOnBlank(c);
    c.blankVisible(false);
    c.menu(true);  // BACK / tilt-left popped iDrive to our menu
    CHECK_OUT(c, "event 52");
    CHECK(c.logged("BACK/tilt popped to our menu (immediate)"));
    c.ms += 250;
    c.hold.menuFocus(kHelpState, true, c.now, c.ms);  // a stray push opened Help within 300 ms
    CHECK_OUT(c, "");
    c.ms += 50;
    c.hold.menuFocus(kHelpState, true, c.now, c.ms);
    CHECK_OUT(c, "event 52");
    c.blankShown();
    c.polls(3);
    CHECK_OUT(c, "");
}

void popupOverBlank() {
    Car c;
    heldOnBlank(c);
    c.blankFocus(false);  // an iDrive popup takes the focus, the blank state stays visible
    CHECK_OUT(c, "");
    c.poll();
    CHECK_OUT(c, "popup 1");  // Android Auto steps aside so the driver sees it
    CHECK(c.hold.popupPeek());
    CHECK(c.logged("popup: iDrive took the focus over state 13 (gear 1): Android Auto picture removed"));
    c.polls(30);  // an alert longer than 10 s: still aside, no event 52 over it
    CHECK_OUT(c, "");
    c.blankFocus(true);  // the popup closes
    c.poll();
    CHECK_OUT(c, "popup 0");
    c.polls(3);
    CHECK_OUT(c, "");
    CHECK(c.hold.holding());
}

void drivingModeThenBack() {
    Car c;
    heldOnBlank(c);
    c.hold.driveModeChanged(c.now);
    c.blankFocus(false);  // iDrive's driving mode display, without a screen change
    c.polls(15);
    CHECK_OUT(c, "");  // its own shorter peek shows it (no popup 1), and its focus loss is not fought for 15 s
    c.poll();
    CHECK_OUT(c, "event 52");  // then after two polls without focus
    CHECK(c.logged("state lost focus, try 1"));
    for (int i = 2; i <= 8; ++i) {  // the focus does not come back: every two polls, 8 at most
        c.poll();
        CHECK_OUT(c, "");
        c.poll();
        CHECK_OUT(c, "event 52");
    }
    c.polls(4);
    CHECK_OUT(c, "");
    CHECK(c.logged("(state lost focus): already tried 8 times"));
    c.blankFocus(true);  // the focus comes back: the hold worked, its tries start over
    c.poll();
    CHECK_OUT(c, "");
    c.blankVisible(false);
    c.menu(true);              // the next BACK
    CHECK_OUT(c, "event 52");  // not left under Android Auto
}

void reverseGear() {
    {  // the camera: Android Auto steps aside by itself, iDrive is not moved
        Car c;
        heldOnBlank(c);
        CHECK(c.gear(2));
        c.blankFocus(false);
        c.overlay(0);
        c.poll();
        CHECK_OUT(c, "");  // neither the menu nor the main menu over the camera
        CHECK(c.logged("stepped aside (state 13 visible 1, hard key 0, gear 2)"));
        CHECK(!c.hold.holding());
        c.blankVisible(true);  // iDrive back on the blank state while in reverse: no show
        CHECK_OUT(c, "");
        CHECK(!c.gear(0));
        CHECK(!c.gear(1));  // Only the latest gear is forwarded after the camera closes.
        c.polls(3);
        CHECK_OUT(c, "");
        CHECK(c.hold.cameraWins());
        c.blankFocus(true);
        CHECK_OUT(c, "gear 1");
        c.overlay(1);  // reverse ended, Android Auto back over the blank state
        c.poll();
        CHECK_OUT(c, "");
        CHECK(c.hold.holding());
    }
    {  // in reverse, iDrive away from the blank state: no hard key step aside, no app key hold, no popup peek
        Car c;
        heldOnBlank(c);
        c.gear(2);
        c.io.appKey = true;
        c.io.appKeyAt = c.now;
        c.blankLeft();
        c.polls(5);
        CHECK_OUT(c, "");
        CHECK(c.io.appKey);
    }
    {  // in reverse, the blank state unfocused under Android Auto is not a popup
        Car c;
        heldOnBlank(c);
        c.gear(2);
        c.blankFocus(false);
        c.poll();
        CHECK_OUT(c, "");
        CHECK(!c.hold.popupPeek());
        c.polls(4);  // the camera keeps the focus before Android Auto steps aside: no event 52 over it
        CHECK_OUT(c, "");
        CHECK(!c.gear(1));
        c.overlay(0);
        c.poll();
        CHECK_OUT(c, "");  // Not an OPTION popup even if the overlay falls after the gear change.
        CHECK(!c.hold.popupPeek());
    }
    {  // A second reverse cycle keeps the camera in charge, including across a service restart.
        Car c;
        heldOnBlank(c);
        CHECK(c.gear(2));
        c.blankLeft();
        c.overlay(0);
        c.poll();
        CHECK(!c.gear(1));
        CHECK(c.gear(2));
        CHECK(!c.gear(1));
        c.service("idle", 0, 0);
        c.poll();
        CHECK_OUT(c, "");
        c.service("running", 43, 0);
        c.poll();
        CHECK_OUT(c, "await, call 0, gear 2");
        c.blankFocus(true);
        CHECK_OUT(c, "gear 1");
    }
    {  // No focus callback: release the gear after the timeout, but keep honoring park assist.
        Car c;
        heldOnBlank(c);
        c.gear(2);
        c.blankLeft();
        c.overlay(0);
        c.poll();
        c.hold.pdcChanged(evo::app::kParkAssistOn);
        CHECK_OUT(c, "pdc 1");
        CHECK(!c.gear(1));
        c.polls(HoldMachine::kCameraWaitS - 1);
        CHECK_OUT(c, "");
        c.poll();
        CHECK_OUT(c, "gear 1");
        CHECK(c.hold.cameraWins());
        c.hold.pdcChanged(0);
        CHECK_OUT(c, "pdc 0");
        CHECK(!c.hold.cameraWins());
    }
    {  // Park assist ends out of reverse while iDrive is back on one of its own screens (no focus callback): the
       // gear goes at once, before "pdc 0", not at the timeout (#393, a G20: the picture back 11 s late).
        Car c;
        heldOnBlank(c);
        c.gear(2);
        c.blankLeft();
        c.overlay(0);
        c.poll();
        c.hold.pdcChanged(evo::app::kParkAssistOn);
        CHECK_OUT(c, "pdc 1");
        CHECK(!c.gear(1));
        c.polls(3);
        CHECK_OUT(c, "");
        CHECK(c.hold.cameraWins());
        c.hold.pdcChanged(0);
        CHECK_OUT(c, "gear 1, pdc 0");
        CHECK(!c.hold.cameraWins() && c.logged("park assist ended, its view closed"));
        c.polls(HoldMachine::kCameraWaitS);
        CHECK(c.take().find("gear") == std::string::npos);  // nothing more at the timeout
    }
    {  // Still in reverse when park assist ends: the camera keeps the screen, the gear is not touched.
        Car c;
        heldOnBlank(c);
        CHECK(c.gear(2));
        c.blankLeft();
        c.overlay(0);
        c.poll();
        c.hold.pdcChanged(evo::app::kParkAssistOn);
        CHECK_OUT(c, "pdc 1");
        c.hold.pdcChanged(0);
        CHECK_OUT(c, "pdc 0");
        CHECK(c.hold.cameraWins());
        CHECK(!c.gear(1));  // out of reverse afterwards: held back for the camera, as before
        c.polls(HoldMachine::kCameraWaitS);
        CHECK(c.take().find("gear 1") != std::string::npos);
    }
    {  // Returning to our menu releases the gear before showing a waiting session.
        Car c;
        heldOnBlank(c);
        c.gear(2);
        c.blankLeft();
        c.overlay(0);
        c.poll();
        CHECK(!c.gear(1));
        c.overlay(2);
        c.poll();
        c.menu(false);
        CHECK_OUT(c, "");
        c.menu(true);
        CHECK_OUT(c, "gear 1, show, event 52");
    }
    {  // An explicit choice can end the wait even without a focus callback and still override park assist.
        Car c;
        heldOnBlank(c);
        c.gear(2);
        c.blankLeft();
        c.overlay(0);
        c.poll();
        c.hold.pdcChanged(evo::app::kParkAssistOn);
        CHECK_OUT(c, "pdc 1");
        CHECK(!c.gear(1));
        c.hold.showAndHold("Open row", c.now);
        CHECK_OUT(c, "gear 1, pdc 0, show, event 52");
        CHECK(!c.hold.cameraWins());
    }
    {  // No handoff when the camera did not interrupt Android Auto.
        Car c;
        connected(c);
        CHECK(c.gear(2));
        CHECK(c.gear(1));
    }
    {  // No handoff when the blank state already has focus.
        Car c;
        heldOnBlank(c);
        CHECK(c.gear(2));
        CHECK(c.gear(1));
        CHECK(!c.hold.cameraWins());
    }
}

// Park assist (sensors.PDCStatus), opened by its button without reverse (#26): like the camera in reverse.
void parkAssist() {
    {  // its view: Android Auto steps aside, iDrive is not moved; back by itself when it ends
        Car c;
        heldOnBlank(c);
        c.hold.pdcChanged(evo::app::kParkAssistOn);
        CHECK_OUT(c, "pdc 1");
        CHECK(c.hold.cameraWins());
        c.blankLeft();  // iDrive shows the park assist view
        c.overlay(0);
        c.poll();
        CHECK_OUT(c, "");  // neither the menu nor the main menu over it
        CHECK(!c.hold.holding());
        c.polls(5);
        CHECK_OUT(c, "");  // no hard key step aside: it is not a key
        c.hold.pdcChanged(0);
        CHECK_OUT(c, "pdc 0");
        c.overlay(1);    // the service shows the picture again at once
        c.blankShown();  // iDrive back where it was
        c.poll();
        CHECK_OUT(c, "");
        CHECK(c.hold.holding());
    }
    {  // still on after reverse: the driver who picks Android Auto gets it until park assist changes
        Car c;
        heldOnBlank(c);
        c.hold.pdcChanged(evo::app::kParkAssistOn);
        c.overlay(0);
        c.blankLeft();
        c.poll();
        CHECK_OUT(c, "pdc 1");
        c.hold.pdcChanged(evo::app::kParkAssistOn);  // the same value again changes nothing
        CHECK_OUT(c, "");
        c.hold.showAndHold("Open row", c.now);
        CHECK_OUT(c, "pdc 0, show, event 52");
        CHECK(!c.hold.cameraWins() && c.logged("Android Auto chosen over it"));
        c.blankShown();
        c.overlay(1);
        c.poll();
        CHECK_OUT(c, "");
        c.hold.pdcChanged(0);  // it ends: nothing to tell, Android Auto is already up
        CHECK_OUT(c, "");
        c.hold.pdcChanged(evo::app::kParkAssistOn);  // a new one: it owns the screen again
        CHECK_OUT(c, "pdc 1");
    }
    {  // still on after reverse, its view closed (BACK): iDrive back on the blank state brings Android Auto back (#88)
        Car c;
        heldOnBlank(c);
        CHECK(c.gear(2));
        c.blankFocus(false);  // the camera takes the focus, the blank state still visible under it (car log)
        c.overlay(0);
        c.poll();
        c.hold.pdcChanged(evo::app::kParkAssistOn);
        CHECK_OUT(c, "pdc 1");
        CHECK(!c.gear(1));  // out of reverse, park assist stays on
        c.polls(3);
        CHECK_OUT(c, "");
        c.blankFocus(true);  // its view closed: the focus back on the blank state
        CHECK_OUT(c, "gear 1, pdc 0");
        CHECK(!c.hold.cameraWins() && c.logged("its view closed"));
        c.overlay(1);
        c.poll();
        CHECK_OUT(c, "");  // held, nothing more to ask
        CHECK(c.hold.holding());
        c.hold.pdcChanged(2);  // it ends: Android Auto is already up
        CHECK_OUT(c, "");
    }
    {  // in reverse, the focus back on the blank state is not the view closing: the camera keeps the screen
        Car c;
        heldOnBlank(c);
        CHECK(c.gear(2));
        c.hold.pdcChanged(evo::app::kParkAssistOn);
        CHECK_OUT(c, "pdc 1");
        c.blankLeft();
        c.blankFocus(true);
        CHECK_OUT(c, "");
        CHECK(c.hold.cameraWins() && c.hold.parkAssistOwns());
    }
    {  // opened by its button: its view closed while still on, the picture back the same way
        Car c;
        heldOnBlank(c);
        c.hold.pdcChanged(evo::app::kParkAssistOn);
        CHECK_OUT(c, "pdc 1");
        c.blankFocus(false);  // its view
        c.overlay(0);
        c.poll();
        CHECK_OUT(c, "");
        c.blankFocus(true);
        CHECK_OUT(c, "pdc 0");
        CHECK(!c.hold.parkAssistOwns());
    }
    {  // a service started meanwhile is told, with the call
        Car c;
        c.hold.pdcChanged(evo::app::kParkAssistOn);
        CHECK_OUT(c, "pdc 1");
        c.service("running", 42, 0);
        c.poll();
        CHECK_OUT(c, "await, call 0, pdc 1");
    }
    {  // shown without the hold (iDrive refused our pages), then park assist: iDrive still refuses them when the
       // picture comes back (car logs), so our menu is asked for once a second, without our popup and the other tries
        Car c;
        connected(c);
        c.overlay(1);
        c.polls(7);
        CHECK_OUT(c, "event 51, own popup 1, event 52, own popup 0, event 51, event 51, event 52");
        CHECK(c.logged("Android Auto stays, without the hold"));
        c.io.logs.clear();
        c.hold.pdcChanged(evo::app::kParkAssistOn);
        CHECK_OUT(c, "pdc 1");
        c.overlay(0);  // the service steps aside for its view
        c.polls(40);
        CHECK_OUT(c, "");  // nothing is asked over it
        c.hold.pdcChanged(2);
        CHECK_OUT(c, "pdc 0");
        c.overlay(1);  // the picture back over the same iDrive screen
        c.poll();
        CHECK_OUT(c, "");
        CHECK(c.hold.holding());
        c.polls(3);
        CHECK_OUT(c, "event 51, event 51, event 50");  // the third request for iDrive's main menu
        CHECK(!c.logged("without the hold") && !c.logged("our own popup opened") && !c.logged("try 1"));
        c.menu(true);  // iDrive moved to its main menu: it performs our events again
        CHECK_OUT(c, "event 52");
        CHECK(c.logged("iDrive opened our menu after 3 request(s), 1 of them for its own screen: taking the hold"));
        c.blankShown();
        c.polls(5);
        CHECK_OUT(c, "");
        CHECK(c.logged("Android Auto is held"));
    }
    {  // the same after reverse, the camera's focus never back to a blank state that was not shown
        Car c;
        connected(c);
        c.overlay(1);
        c.polls(7);
        c.take();
        c.io.logs.clear();
        CHECK(c.gear(2));
        c.overlay(0);
        c.polls(3);
        CHECK(!c.gear(1));
        c.polls(HoldMachine::kCameraWaitS);
        CHECK_OUT(c, "gear 1");
        c.overlay(1);
        c.poll();
        CHECK_OUT(c, "");
        c.poll();
        CHECK_OUT(c, "event 51");
        CHECK(!c.logged("without the hold") && !c.logged("our own popup opened") && !c.logged("try 1"));
    }
    {  // the picture back long after park assist ended (the driver's doing): the hold is asked for from the start
        Car c;
        connected(c);
        c.overlay(1);
        c.polls(7);
        c.take();
        c.io.logs.clear();
        c.hold.pdcChanged(evo::app::kParkAssistOn);
        c.overlay(0);
        c.polls(3);
        c.hold.pdcChanged(2);
        c.polls(HoldMachine::kRefusedGraceS + 1);
        CHECK_OUT(c, "pdc 1, pdc 0");
        c.overlay(1);
        c.poll();
        CHECK_OUT(c, "event 51");
        CHECK(c.logged("Android Auto came on screen over an iDrive screen, try 1"));
    }
    {  // aside for anything but the camera or park assist: the hold is asked for from the start
        Car c;
        connected(c);
        c.overlay(1);
        c.polls(7);
        c.take();
        c.io.logs.clear();
        c.overlay(0);
        c.poll();
        CHECK_OUT(c, "");
        c.overlay(1);
        c.poll();
        CHECK_OUT(c, "event 51");
        CHECK(c.logged("Android Auto came on screen over an iDrive screen, try 1"));
    }
    {  // held before park assist: iDrive gives the blank state its focus back, nothing changes
        Car c;
        heldOnBlank(c);
        c.hold.pdcChanged(evo::app::kParkAssistOn);
        c.blankLeft();
        c.overlay(0);
        c.polls(3);
        c.hold.pdcChanged(2);
        c.overlay(1);  // the service shows the picture again at once
        c.blankShown();
        c.polls(3);
        CHECK_OUT(c, "pdc 1, pdc 0");
        CHECK(c.hold.holding() && c.hold.blankShown());
    }
}

void optionPanel(Car& c);

// Android Auto's picture on top or kept aside for one of iDrive's screens, and "picture back" before each message that
// may bring it back: on the units that keep the touchscreen's port, iDrive's touch follows them
// (hmiapp/idrive_touch.hpp, tests/test_idrive_touch.cpp).
void pictureOnTop() {
    {  // an iDrive popup: aside from "popup 1", back just before "popup 0"
        Car c;
        heldOnBlank(c);
        c.io.traceBacks = true;
        c.io.backs = 0;
        CHECK(c.hold.pictureOnTop(c.io.service));
        c.blankFocus(false);
        CHECK(c.hold.pictureOnTop(c.io.service));  // until the poll steps aside for it
        c.poll();
        CHECK_OUT(c, "popup 1");
        CHECK(c.hold.popupAside() && c.hold.pictureKeptAside() && !c.hold.pictureOnTop(c.io.service));
        c.polls(20);
        CHECK_OUT(c, "");
        c.blankFocus(true);
        c.poll();
        CHECK_OUT(c, "picture back, popup 0");
        CHECK(c.hold.pictureOnTop(c.io.service) && c.io.backs == 1);
    }
    {  // a popup still open near the service's limit: back a few seconds before the service brings the picture
        Car c;
        heldOnBlank(c);
        c.io.traceBacks = true;
        c.io.backs = 0;
        c.blankFocus(false);
        c.poll();
        CHECK_OUT(c, "popup 1");
        c.polls(HoldMachine::kPopupAsideS - 1);
        CHECK_OUT(c, "");
        CHECK(c.hold.popupAside());
        c.poll();
        CHECK_OUT(c, "picture back");
        CHECK(!c.hold.popupAside() && c.hold.popupPeek() && c.hold.pictureOnTop(c.io.service));
        CHECK(c.logged("popup: still open after 115 s: Android Auto picture back over it within 5 s"));
        CHECK(HoldMachine::kPopupAsideS < static_cast<int>(evo::kPopupShowMs / 1000));
        c.polls(30);
        CHECK_OUT(c, "");  // still no event 52 over it
        c.blankFocus(true);
        c.poll();
        CHECK_OUT(c, "picture back, popup 0");
    }
    {  // the F45's log: reverse, then park assist, the blank state visible all along
        Car c;
        heldOnBlank(c);
        c.io.traceBacks = true;
        c.io.backs = 0;
        CHECK(c.gear(2));
        c.blankFocus(false);  // hold: state 13 focus -> 0
        c.hold.pdcChanged(evo::app::kParkAssistOn);
        CHECK_OUT(c, "pdc 1");
        c.overlay(0);  // the service hides the picture
        c.poll();
        CHECK(c.logged("stepped aside (state 13 visible 1, hard key 0, gear 2)"));
        CHECK(c.hold.pictureKeptAside() && !c.hold.pictureOnTop(c.io.service));
        CHECK(!c.gear(3));
        CHECK(c.logged("out of reverse, waiting for camera focus to return"));
        c.polls(HoldMachine::kCameraWaitS);
        CHECK_OUT(c, "gear 3");  // park assist still keeps the picture aside: nothing comes back with it
        CHECK(c.logged("camera focus wait timed out: service told \"gear 3\""));
        CHECK(c.hold.pictureKeptAside());
        c.hold.pdcChanged(0);  // park assist ends
        CHECK_OUT(c, "picture back, pdc 0");
        c.overlay(1);
        CHECK(c.hold.pictureOnTop(c.io.service) && c.io.backs == 1);
    }
    {  // the same, its view closed by BACK while park assist is on: the gear, then back before "pdc 0"
        Car c;
        heldOnBlank(c);
        c.io.traceBacks = true;
        c.io.backs = 0;
        c.gear(2);
        c.blankFocus(false);
        c.hold.pdcChanged(evo::app::kParkAssistOn);
        c.overlay(0);
        c.poll();
        CHECK(!c.gear(3));
        CHECK_OUT(c, "pdc 1");
        c.blankFocus(true);
        CHECK_OUT(c, "gear 3, picture back, pdc 0");
    }
    {  // reverse alone: back before the gear once the camera gives the focus back; not for a gear change in drive
        Car c;
        heldOnBlank(c);
        c.io.traceBacks = true;
        c.io.backs = 0;
        CHECK(c.gear(2));
        c.blankFocus(false);
        c.overlay(0);
        c.poll();
        CHECK(!c.gear(1));
        c.blankFocus(true);
        CHECK_OUT(c, "picture back, gear 1");
        c.overlay(1);
        c.poll();
        CHECK(c.gear(3));
        CHECK_OUT(c, "");
        CHECK(c.io.backs == 1);
    }
    {  // reverse while Android Auto was not held: the caller tells the gear, back first
        Car c;
        connected(c);
        c.io.traceBacks = true;
        c.io.backs = 0;
        CHECK(c.gear(2));
        CHECK_OUT(c, "");
        CHECK(c.gear(1));
        CHECK_OUT(c, "picture back");
    }
    {  // Android Auto chosen in reverse: the service still sees the reverse gear, nothing comes back
        Car c;
        heldOnBlank(c);
        c.io.traceBacks = true;
        c.io.backs = 0;
        c.gear(2);
        c.blankFocus(false);
        c.overlay(0);
        c.poll();
        c.hold.showAndHold("Open row", c.now);
        CHECK_OUT(c, "show, event 52");
        CHECK(c.io.backs == 0);
    }
    {  // a popup during a call: no step aside, the picture stays on top
        Car c;
        heldOnBlank(c);
        c.io.backs = 0;
        c.call(true);
        c.blankFocus(false);
        c.polls(5);
        CHECK(c.hold.pictureOnTop(c.io.service) && !c.hold.pictureKeptAside() && c.io.backs == 0);
    }
    {  // the blank state asked for under our own popup (iDrive refused our menu, an invisible popup of its own on
       // top): shown without the focus, which is no popup to step aside for: the picture stays on top
        Car c;
        connected(c);
        c.overlay(2);
        c.polls(3);
        CHECK_OUT(c, "event 51, own popup 1, event 52, own popup 0, show");
        c.blankVisible(true);
        c.overlay(1);
        c.polls(30);
        CHECK(!c.hold.popupPeek() && c.hold.pictureOnTop(c.io.service));
    }
    {  // OPTION: stepped aside under iDrive's panel, back before "show" when the panel closes
        Car c;
        optionPanel(c);
        c.io.traceBacks = true;
        c.io.backs = 0;
        CHECK(!c.hold.pictureOnTop(c.io.service) && !c.hold.pictureKeptAside());
        c.blankFocus(true);
        CHECK_OUT(c, "picture back, show");
    }
}

void calls() {
    {  // Android Auto comes up during a call, over iDrive's call screen: event 52 directly, the call screen not fought
        Car c;
        connected(c);
        c.call(true);
        c.overlay(1);
        c.poll();
        CHECK_OUT(c, "event 52");
        CHECK(c.logged("Android Auto came on screen during a call"));
        c.polls(20);
        CHECK_OUT(c, "");  // no menu route, no step aside during the call
        c.call(false);
        c.poll();
        CHECK_OUT(c, "event 52");  // the call ended: back on the blank state
        CHECK(c.logged("call ended"));
        c.blankShown();
        c.polls(3);
        CHECK_OUT(c, "");
    }
    {  // a call while Android Auto is held: no popup peek, no event 52, no immediate hold from the menu
        Car c;
        heldOnBlank(c);
        c.call(true);
        c.blankFocus(false);
        c.polls(5);
        CHECK_OUT(c, "");
        c.blankVisible(false);
        c.menu(true);
        CHECK_OUT(c, "");
        CHECK(c.io.reads == 0);
        c.blankShown();  // the call screen closed by itself before the call ended
        c.call(false);
        c.poll();
        CHECK_OUT(c, "");  // the blank state shows: the ended call needs nothing
        c.blankLeft();     // later, a hard key
        c.poll();
        CHECK_OUT(c, "");
        c.poll();
        CHECK_OUT(c, "hide");  // a hard key, not "call ended"
    }
    {  // Android Auto shown again by iDrive returning to the blank state: not during a call
        Car c;
        connected(c);
        c.call(true);
        c.blankVisible(true);
        CHECK_OUT(c, "");
    }
}

// iDrive's call screen under Android Auto's picture: the knob drove both, and a press hung up (F20).
void callScreen() {
    {  // closed at once under our own popup, the picture never aside, for the whole call
        Car c;
        heldOnBlank(c);
        c.callOverBlank();
        CHECK_OUT(c, "own popup 1");  // before any poll
        c.poll();
        CHECK_OUT(c, "");
        c.poll();
        CHECK_OUT(c, "event 52, own popup 0");
        c.blankFocus(true);
        c.polls(130);
        CHECK_OUT(c, "");
        CHECK(c.hold.holding() && !c.hold.popupPeek());
        c.call(false);
        c.polls(3);
        CHECK_OUT(c, "");
        c.callOverBlank();  // the next call
        CHECK_OUT(c, "own popup 1");
    }
    {  // iDrive gives the focus back as soon as our popup opened: nothing more to ask
        Car c;
        heldOnBlank(c);
        c.callOverBlank();
        c.take();
        c.blankFocus(true);
        CHECK_OUT(c, "own popup 0");
        c.polls(5);
        CHECK_OUT(c, "");
    }
    {  // iDrive keeps it: Android Auto steps aside, so that the knob never drives a screen the driver does not see
        Car c;
        heldOnBlank(c);
        c.callOverBlank();
        c.polls(4);
        CHECK_OUT(c, "own popup 1, event 52, own popup 0, popup 1");
        c.polls(10);
        CHECK_OUT(c, "");
        c.call(false);
        c.poll();
        CHECK_OUT(c, "");  // the screen is still there
        c.blankFocus(true);
        c.poll();
        CHECK_OUT(c, "popup 0");
    }
    {  // 508 reported again while our popup is open (e.g. call answered): closed again, Android Auto stays
        Car c;
        heldOnBlank(c);
        c.callOverBlank();
        c.screen(evo::app::kCallScreen);
        c.polls(4);
        CHECK_OUT(c, "own popup 1, event 52, own popup 0, own popup 1");
        c.polls(2);
        CHECK_OUT(c, "event 52, own popup 0");
        c.blankFocus(true);
        c.polls(5);
        CHECK_OUT(c, "");
        CHECK(c.hold.holding() && !c.hold.popupPeek());
    }
    {  // raised over and over during one call, however far apart: bounded, then aside; the next call starts over
        Car c;
        heldOnBlank(c);
        for (int i = 0; i < HoldMachine::kCallBacksMax; ++i) {
            c.callOverBlank();
            c.polls(2);
            c.blankFocus(true);
            CHECK_OUT(c, "own popup 1, event 52, own popup 0");
            c.polls(30);
        }
        c.callOverBlank();
        CHECK_OUT(c, "");
        c.poll();
        CHECK_OUT(c, "popup 1");
        c.blankFocus(true);
        c.call(false);
        c.poll();
        CHECK_OUT(c, "popup 0");
        c.callOverBlank();
        CHECK_OUT(c, "own popup 1");
    }
    {  // COM, the service's state not up to date yet: the driver asked for the call screen, it is not closed
        Car c;
        heldOnBlank(c);
        c.call(true);
        c.io.hardKey = true;
        c.io.hardKeyAt = c.now;
        c.callOverBlank();
        CHECK_OUT(c, "");
        CHECK(c.logged("hold: iDrive's call screen 0 s after a key left to iDrive: the driver's choice"));
        c.polls(10);
        CHECK_OUT(c, "popup 1");  // still said to be on screen: aside for it, never closed later either
        Car d;                    // seen at the poll only
        heldOnBlank(d);
        d.call(true);
        d.screen(511);
        d.blankFocus(false);
        d.io.hardKey = true;
        d.io.hardKeyAt = d.now;
        d.screen(evo::app::kCallScreen);
        d.poll();
        CHECK_OUT(d, "popup 1");
        Car e;  // a key 7 s before, or dated after now: not the reason
        heldOnBlank(e);
        e.io.hardKey = true;
        e.io.hardKeyAt = e.now - 7;
        e.callOverBlank();
        CHECK_OUT(e, "own popup 1");
        e.blankFocus(true);
        e.take();
        e.io.hardKeyAt = e.now + 5;
        e.callOverBlank();
        CHECK_OUT(e, "own popup 1");
    }
    {  // closed, but another iDrive screen came instead of the blank state: not fought, no step aside
        Car c;
        heldOnBlank(c);
        c.callOverBlank();
        c.polls(2);
        CHECK_OUT(c, "own popup 1, event 52, own popup 0");
        c.screen(511);
        c.polls(10);
        CHECK_OUT(c, "");
        c.screen(evo::app::kCallScreen);  // back: closed again
        c.poll();
        CHECK_OUT(c, "own popup 1");
    }
    {  // the blank state shows under it without the focus: it may still be there, Android Auto steps aside
        Car c;
        connected(c);
        c.screen(evo::app::kCallScreen);
        c.call(true);
        c.overlay(1);
        c.polls(4);
        CHECK_OUT(c, "event 52, own popup 1, event 52, own popup 0");
        c.blankVisible(true);
        c.polls(2);
        CHECK_OUT(c, "popup 1");
    }
    {  // Android Auto left the screen since the last poll: nothing opened when the focus changes
        Car c;
        heldOnBlank(c);
        c.overlay(0);
        c.callOverBlank();
        CHECK_OUT(c, "");
    }
    {  // another call right after one: iDrive's screens follow each other without a focus change, seen at the poll
        Car c;
        heldOnBlank(c);
        c.screen(511);
        c.blankFocus(false);
        c.poll();
        CHECK_OUT(c, "popup 1");
        c.screen(evo::app::kCallScreen);
        c.call(true);
        c.poll();
        CHECK_OUT(c, "own popup 1");
        c.polls(2);
        CHECK_OUT(c, "event 52, own popup 0");
        c.blankFocus(true);
        c.poll();
        CHECK_OUT(c, "popup 0");
    }
    {  // Android Auto comes up over a call screen already there, iDrive not on the blank state
        Car c;
        connected(c);
        c.screen(evo::app::kCallScreen);
        c.call(true);
        c.overlay(1);
        c.poll();
        CHECK_OUT(c, "event 52");
        c.polls(3);
        CHECK_OUT(c, "own popup 1, event 52, own popup 0");
        c.blankShown();
        c.polls(3);
        CHECK_OUT(c, "");
    }
    {  // the call ends, the camera comes or Android Auto goes before our popup was used: not left open
        Car c;
        heldOnBlank(c);
        c.callOverBlank();
        c.take();
        c.call(false);
        c.poll();
        CHECK(countOf(c.take(), "own popup 0") == 1);
        Car d;
        heldOnBlank(d);
        d.callOverBlank();
        d.take();
        d.gear(evo::app::kReverseGear);
        d.polls(3);
        CHECK_OUT(d, "own popup 0");
        Car e;
        heldOnBlank(e);
        e.callOverBlank();
        e.take();
        e.overlay(0);
        e.poll();
        CHECK(countOf(e.take(), "own popup 0") == 1);
    }
    {  // Android Auto not on screen, or another iDrive screen (an incoming call to answer): not touched
        Car c;
        connected(c);
        c.blankShown();
        c.take();
        c.callOverBlank();
        c.polls(3);
        CHECK_OUT(c, "");
        Car d;
        heldOnBlank(d);
        d.screen(510);
        d.call(true);
        d.blankFocus(false);
        d.polls(5);
        CHECK_OUT(d, "");
    }
}

void appKeys() {
    {  // NAV opened Android Auto's navigation: iDrive switched to its own underneath, event 52 at once
        Car c;
        heldOnBlank(c);
        c.io.appKey = true;
        c.io.appKeyAt = c.now;
        c.now += 1;
        c.blankLeft();
        CHECK_OUT(c, "app key removed, event 52");
        CHECK(c.logged("a key kept Android Auto on screen, try 1"));
        c.blankShown();
        c.polls(3);
        CHECK_OUT(c, "");
        // Later, BACK in Android Auto's map (the service writes the same file): iDrive walks back to its navigation
        // screen, not to our menu. Seen on an F30 (#43): Android Auto stepped aside. Now: event 52 at once, no "hide".
        c.now += 5;
        c.io.appKey = true;
        c.io.appKeyAt = c.now;
        c.blankLeft();
        CHECK_OUT(c, "app key removed, event 52");
        c.blankShown();
        c.polls(4);
        CHECK_OUT(c, "");
    }
    {  // no file (MENU removed the one BACK wrote just before): iDrive left the blank state for a hard key
        Car c;
        heldOnBlank(c);
        c.blankLeft();
        CHECK_OUT(c, "");
        c.poll();
        CHECK_OUT(c, "");
        c.poll();
        CHECK_OUT(c, "hide");
    }
    {  // the key file appears after iDrive left the blank state: the poll catches it
        Car c;
        heldOnBlank(c);
        c.blankLeft();
        CHECK_OUT(c, "");
        c.io.appKey = true;
        c.io.appKeyAt = c.now + 1;
        c.poll();
        CHECK_OUT(c, "app key removed, event 52");
        CHECK(c.logged("a key kept Android Auto on screen (poll)"));
    }
    {  // a key file older than 2 s is a hard key
        Car c;
        heldOnBlank(c);
        c.io.appKey = true;
        c.io.appKeyAt = c.now - 3;
        c.blankLeft();
        CHECK_OUT(c, "");
        c.poll();
        CHECK_OUT(c, "");
        c.poll();
        CHECK_OUT(c, "hide");
        CHECK(c.io.appKey);
    }
    {  // during a call the key file is left alone
        Car c;
        heldOnBlank(c);
        c.call(true);
        c.io.appKey = true;
        c.io.appKeyAt = c.now;
        c.blankLeft();
        CHECK_OUT(c, "");
        CHECK(c.io.appKey);
    }
}

// #138: on an X1 F48 once moving, iDrive raised its FM station page by itself whenever the tuner followed the station
// to another frequency, and Android Auto stepped aside as for a hard key.
void radioPage() {
    {  // no key: back to the blank state at the first poll, no step aside
        Car c;
        heldOnBlank(c);
        c.radioPage();
        CHECK_OUT(c, "");
        c.poll();
        CHECK_OUT(c, "event 52");
        CHECK(c.logged("hold: iDrive raised its radio page (screen 523) without a key: back to state 13, 1 of 4"));
        c.blankShown();
        c.polls(5);
        CHECK_OUT(c, "");
        CHECK(c.hold.holding());
    }
    {  // a key left to iDrive 2 s before: the driver's choice, the hard key step aside
        Car c;
        heldOnBlank(c);
        c.io.hardKey = true;
        c.io.hardKeyAt = c.now - 2;
        c.radioPage();
        c.poll();
        CHECK_OUT(c, "");
        c.poll();
        CHECK_OUT(c, "hide");
        CHECK(c.logged("radio page 3 s after a key left to iDrive"));
    }
    {  // a key file older than 6 s does not explain it
        Car c;
        heldOnBlank(c);
        c.io.hardKey = true;
        c.io.hardKeyAt = c.now - 7;
        c.radioPage();
        c.poll();
        CHECK_OUT(c, "event 52");
    }
    {  // another iDrive screen without a key (a warning, BMW navigation): still the step aside
        Car c;
        heldOnBlank(c);
        c.screen(300);
        c.blankLeft();
        c.poll();
        CHECK_OUT(c, "");
        c.poll();
        CHECK_OUT(c, "hide");
    }
    {  // no screen reported (a car whose iDrive does not publish it): as before
        Car c;
        heldOnBlank(c);
        c.blankLeft();
        c.poll();
        c.poll();
        CHECK_OUT(c, "hide");
    }
    {  // the radio page seen before the blank state showed is forgotten: a later departure is a hard key
        Car c;
        connected(c);
        c.menu(true);
        c.screen(evo::app::kRadioStationScreen);
        c.hold.showAndHold("Open row", c.now);
        c.blankShown();
        c.overlay(1);
        c.poll();
        CHECK_OUT(c, "show, event 52");
        c.blankLeft();
        c.poll();
        CHECK_OUT(c, "");
        c.poll();
        CHECK_OUT(c, "hide");
    }
    {  // 4 times in 10 s, then Android Auto steps aside; 10 s later it is won back again
        Car c;
        heldOnBlank(c);
        for (int i = 0; i < 4; ++i) {
            c.radioPage();
            c.poll();
            CHECK_OUT(c, "event 52");
            c.blankShown();
            c.poll();
        }
        c.radioPage();  // the 5th, 8 s after the first
        c.poll();
        CHECK_OUT(c, "");
        CHECK(c.logged("radio page again, 4 times in 10 s: Android Auto steps aside this time"));
        c.poll();
        CHECK_OUT(c, "hide");
    }
    {  // the window starts over
        Car c;
        heldOnBlank(c);
        for (int i = 0; i < 4; ++i) {
            c.radioPage();
            c.poll();
            c.blankShown();
            c.poll();
        }
        CHECK_OUT(c, "event 52, event 52, event 52, event 52");
        c.now += 10;
        c.radioPage();
        c.poll();
        CHECK_OUT(c, "event 52");
    }
    {  // during a call iDrive's screens are not fought
        Car c;
        heldOnBlank(c);
        c.call(true);
        c.radioPage();
        c.polls(3);
        CHECK_OUT(c, "");
    }
}

// F20, 2026-12-22: the phone's music started, the car granted 0x315 and iDrive opened its Media/Radio list 20 ms later,
// no key pressed. Android Auto stepped aside as for a hard key.
void mediaListRaised() {
    {
        Car c;
        heldOnBlank(c);
        c.screen(evo::app::kMediaListScreen);
        c.blankLeft();
        c.poll();
        CHECK_OUT(c, "event 52");
        CHECK(c.logged("hold: iDrive raised its Media/Radio list (screen 20) without a key: back to state 13, 1 of 4"));
        c.blankShown();
        c.polls(5);
        CHECK_OUT(c, "");
        CHECK(c.hold.holding());
    }
    {  // event 52 refused over the list: through our menu, never a step aside
        Car c;
        heldOnBlank(c);
        c.screen(evo::app::kMediaListScreen);
        c.blankLeft();
        c.polls(2);
        CHECK_OUT(c, "event 52, event 51");
        c.menu(true);
        CHECK_OUT(c, "event 52");
        c.blankShown();
        c.polls(3);
        CHECK_OUT(c, "");
    }
    {  // "Android Auto sound" not ticked: no such route, the list is a screen like any other
        Car c;
        heldOnBlank(c);
        c.io.phoneAudio = false;
        c.screen(evo::app::kMediaListScreen);
        c.blankLeft();
        c.polls(2);
        CHECK_OUT(c, "hide");
        Car d;  // the radio page does not depend on it
        heldOnBlank(d);
        d.io.phoneAudio = false;
        d.radioPage();
        d.poll();
        CHECK_OUT(d, "event 52");
    }
    {  // MENU, then the list: the driver's choice
        Car c;
        heldOnBlank(c);
        c.io.hardKey = true;
        c.io.hardKeyAt = c.now;
        c.screen(evo::app::kMediaListScreen);
        c.blankLeft();
        c.polls(2);
        CHECK_OUT(c, "hide");
    }
}

// MEDIA with Android Auto on screen: iDrive's list of sources (FM, Bluetooth audio) took the picture's place (F20).
void sourceList() {
    {  // closed under our own popup, the picture never aside
        Car c;
        heldOnBlank(c);
        c.mediaOverBlank();
        CHECK_OUT(c, "app key removed, own popup 1");  // before any poll
        CHECK(c.logged("our own popup opened (event 53) to ask under it"));
        c.poll();
        CHECK_OUT(c, "");
        c.poll();
        CHECK_OUT(c, "event 52, own popup 0");
        CHECK(c.logged("asked under our popup over an iDrive screen, popup closed"));
        c.blankFocus(true);
        c.polls(5);
        CHECK_OUT(c, "");
        CHECK(c.hold.holding() && !c.hold.popupPeek());
        c.mediaOverBlank();  // again at the next press
        CHECK_OUT(c, "app key removed, own popup 1");
        c.blankFocus(true);  // pressed again and again between two polls
        c.mediaOverBlank();
        CHECK_OUT(c, "own popup 0, app key removed, own popup 1");
    }
    {  // the service's app key file written after the focus changed: at the poll
        Car c;
        heldOnBlank(c);
        c.screen(evo::app::kSourceListScreen);
        c.blankFocus(false);
        CHECK_OUT(c, "");
        c.io.appKey = true;
        c.io.appKeyAt = c.now;
        c.poll();
        CHECK_OUT(c, "app key removed, own popup 1");
    }
    {  // Android Auto left the screen since the last poll: nothing opened when the focus changes
        Car c;
        heldOnBlank(c);
        c.overlay(0);
        c.mediaOverBlank();
        CHECK_OUT(c, "");
    }
    {  // the list closed, another popup in its place: no step aside for the list, that popup has its own poll
        Car c;
        heldOnBlank(c);
        c.mediaOverBlank();
        c.polls(2);
        c.take();
        c.screen(681);
        c.polls(2);
        CHECK_OUT(c, "");
        c.poll();
        CHECK_OUT(c, "popup 1");
        Car d;  // the blank state back meanwhile
        heldOnBlank(d);
        d.mediaOverBlank();
        d.polls(2);
        d.take();
        d.screen(681);
        d.polls(2);
        d.blankFocus(true);
        d.polls(3);
        CHECK_OUT(d, "");
    }
    {  // iDrive keeps its list: a popup like any other, then back when it closes
        Car c;
        heldOnBlank(c);
        c.mediaOverBlank();
        c.polls(3);
        CHECK_OUT(c, "app key removed, own popup 1, event 52, own popup 0");
        c.poll();
        CHECK_OUT(c, "popup 1");
        c.polls(5);
        CHECK_OUT(c, "");
        c.blankFocus(true);
        c.poll();
        CHECK_OUT(c, "popup 0");
    }
    {  // closed by the driver before our popup was used, or iDrive on another screen: our popup is not left open
        Car c;
        heldOnBlank(c);
        c.mediaOverBlank();
        c.poll();
        c.take();
        c.blankFocus(true);
        CHECK_OUT(c, "own popup 0");
        c.polls(3);
        CHECK_OUT(c, "");
        c.mediaOverBlank();
        c.poll();
        c.take();
        c.blankVisible(false);
        c.poll();
        CHECK_OUT(c, "own popup 0");
    }
    {  // a call or the camera over it: our popup closed, nothing asked
        Car c;
        heldOnBlank(c);
        c.mediaOverBlank();
        c.poll();
        c.take();
        c.call(true);
        c.polls(3);
        CHECK_OUT(c, "own popup 0");
        Car d;
        heldOnBlank(d);
        d.mediaOverBlank();
        d.poll();
        d.take();
        d.gear(evo::app::kReverseGear);
        d.polls(3);
        CHECK_OUT(d, "own popup 0");
    }
    {  // Android Auto gone meanwhile
        Car c;
        heldOnBlank(c);
        c.mediaOverBlank();
        c.poll();
        c.take();
        c.overlay(0);
        c.poll();
        CHECK(countOf(c.take(), "own popup 0") == 1);
    }
    {  // another popup, or that list without the key: Android Auto steps aside at once, as before
        Car c;
        heldOnBlank(c);
        c.io.appKey = true;
        c.io.appKeyAt = c.now;
        c.screen(681);
        c.blankFocus(false);
        c.poll();
        CHECK_OUT(c, "popup 1");
        Car d;
        heldOnBlank(d);
        d.screen(evo::app::kSourceListScreen);
        d.blankFocus(false);
        d.poll();
        CHECK_OUT(d, "popup 1");
    }
}

void hardKeys() {
    {  // MENU: confirmed on a second poll, Android Auto steps aside; no event when it does
        Car c;
        heldOnBlank(c);
        c.blankLeft();
        CHECK_OUT(c, "");
        c.poll();
        CHECK_OUT(c, "");
        c.poll();
        CHECK_OUT(c, "hide");
        CHECK(c.logged("hold: iDrive left state 13 (hard key): asked the service to step aside"));
        CHECK(!c.hold.holding());
        c.overlay(0);
        c.poll();
        CHECK_OUT(c, "");  // iDrive already went elsewhere: no main menu
        CHECK(c.logged("stepped aside (state 13 visible 0, hard key 1, gear 1)"));
    }
    {  // two sightings more than 3 s apart start over
        Car c;
        heldOnBlank(c);
        c.blankLeft();
        c.poll();
        c.now += 4;
        c.poll();
        CHECK_OUT(c, "");
        c.poll();
        CHECK_OUT(c, "hide");
    }
    {  // away for one poll, back, then away for one poll again within 3 s: two short departures are not a hard key
        Car c;
        heldOnBlank(c);
        c.blankLeft();
        c.poll();  // first sighting
        c.blankShown();
        c.poll();  // back on the blank state: that sighting is forgotten
        c.blankLeft();
        c.poll();  // a new first sighting, not the confirmation of the old one
        CHECK_OUT(c, "");
        CHECK(c.hold.holding());
        c.poll();  // still away a second later: a hard key
        CHECK_OUT(c, "hide");
    }
    {  // iDrive back on the blank state before the service stepped aside: still no main menu, it was asked to go
        Car c;
        heldOnBlank(c);
        c.blankLeft();
        c.polls(2);
        CHECK_OUT(c, "hide");
        c.blankShown();
        CHECK_OUT(c, "");  // Android Auto still on screen: no show
        c.overlay(0);
        c.poll();
        CHECK_OUT(c, "");
    }
}

void stepsAsideByItself() {
    {  // the phone's exit icon: iDrive main menu
        Car c;
        heldOnBlank(c);
        c.overlay(0);
        c.poll();
        CHECK_OUT(c, "event 50");
        CHECK(!c.hold.holding());
    }
    {  // OPTION: iDrive's option panel over the blank state, the app's menu
        Car c;
        heldOnBlank(c);
        c.blankFocus(false);
        c.overlay(0);
        c.poll();
        CHECK_OUT(c, "event 51");
        CHECK(c.logged("hold: OPTION: event 51 -> Android Auto menu"));
    }
}

// OPTION under Android Auto: the service steps aside, iDrive opens its option panel over the blank state (still
// visible, no longer focused), and the app asks for its menu. iDrive ignores that event under its panel (MINI F54,
// #137); BACK then gives the focus back to the blank state.
void optionPanel(Car& c) {
    heldOnBlank(c);
    c.blankFocus(false);
    c.overlay(0);
    c.poll();
    CHECK_OUT(c, "event 51");
    CHECK(c.logged("hold: OPTION: event 51 -> Android Auto menu"));
}

void optionPanelThenBack() {
    {  // BACK closes the panel: Android Auto back at once, not a blank page
        Car c;
        optionPanel(c);
        c.polls(12);  // the event is ignored for as long as the panel is open: nothing more meanwhile
        CHECK_OUT(c, "");
        c.blankFocus(true);  // BACK, tilt left or a touch at the left edge
        CHECK_OUT(c, "show");
        CHECK(c.logged("hold: OPTION panel closed, iDrive back on the Android Auto page"));
        c.overlay(1);
        c.poll();
        CHECK_OUT(c, "");  // the blank state is already shown and focused: nothing more
        CHECK(c.hold.holding() && c.hold.blankShown());
        c.polls(5);
        CHECK_OUT(c, "");
        c.blankVisible(false);
        c.menu(true);              // the next BACK
        CHECK_OUT(c, "event 52");  // held again: back to the blank state
    }
    {  // event 51 performed (a BMW): our menu, as before; its focus cancels the show
        Car c;
        optionPanel(c);
        c.menu(true);
        CHECK_OUT(c, "");
        c.menu(false);
        c.blankFocus(true);
        c.polls(3);
        CHECK_OUT(c, "");
    }
    {  // a choice in the panel took iDrive elsewhere: Android Auto stays aside
        Car c;
        optionPanel(c);
        c.blankVisible(false);
        c.polls(3);
        CHECK_OUT(c, "");
        c.blankFocus(true);
        c.polls(3);
        CHECK_OUT(c, "");
        CHECK(!c.hold.holding());
    }
    {  // the phone's exit icon, then an iDrive popup that opens and closes over the blank state: no show
        Car c;
        heldOnBlank(c);
        c.overlay(0);
        c.poll();
        CHECK_OUT(c, "event 50");
        c.blankFocus(false);
        c.poll();
        c.blankFocus(true);
        c.polls(3);
        CHECK_OUT(c, "");
    }
    {  // a call came meanwhile: iDrive's call screen is not fought
        Car c;
        optionPanel(c);
        c.call(true);
        c.blankFocus(true);
        c.polls(3);
        CHECK_OUT(c, "");
        c.call(false);
        c.blankFocus(false);
        c.blankFocus(true);  // the panel already counted once: no show later either
        CHECK_OUT(c, "");
    }
    {  // reverse gear meanwhile: the camera wins
        Car c;
        optionPanel(c);
        CHECK(c.gear(2));
        c.blankFocus(true);
        c.polls(3);
        CHECK_OUT(c, "");
    }
    {  // the phone gone meanwhile: our menu, accepted now that the panel is closed, instead of a blank page
        Car c;
        optionPanel(c);
        c.service("running", 42, 0);
        c.blankFocus(true);
        CHECK_OUT(c, "event 51");
        CHECK(c.logged("hold: OPTION panel closed, no phone connected (running): event 51 -> Android Auto menu"));
        c.menu(true);
        c.polls(3);
        CHECK_OUT(c, "");
    }
}

void backToBlankWhileMinimized() {
    Car c;
    heldOnBlank(c);
    c.blankLeft();  // a hard key: Android Auto steps aside
    c.polls(2);
    c.overlay(0);
    c.poll();
    CHECK_OUT(c, "hide");
    const int reads = c.io.reads;
    c.blankShown();  // BACK walked iDrive's history back to the blank state
    CHECK_OUT(c, "show");
    CHECK(c.io.reads == reads + 1);
    CHECK(c.logged("iDrive went back to the Android Auto screen"));
    c.overlay(1);
    c.poll();
    CHECK_OUT(c, "");  // over the blank state already
    CHECK(c.hold.holding());
    {
        Car d;  // not while the phone is not connected
        d.service("running", 42, 0);
        d.poll();
        d.take();
        d.blankVisible(true);
        CHECK_OUT(d, "");
    }
}

void startWhileRunning() {
    Car c;
    connected(c);
    c.menu(true);
    c.hold.requestShow();  // Start while the service runs
    CHECK_OUT(c, "show");
    c.overlay(1);
    c.poll();
    CHECK_OUT(c, "event 52");
}

void serviceRestart() {
    {  // started in reverse: the call and the gear when it becomes reachable, again when the phone connects
        Car c;
        c.gear(2);
        c.service("connecting", -1, 0);  // the supervisor in its preflight
        c.poll();
        CHECK_OUT(c, "");
        c.service("running", 42, 0);
        c.poll();
        CHECK_OUT(c, "await, call 0, gear 2");  // "await": a phone that connects waits for our "show"
        c.poll();
        CHECK_OUT(c, "");
        c.service("connected", 42, 0);
        c.poll();
        CHECK_OUT(c, "call 0, gear 2");
        c.poll();
        CHECK_OUT(c, "");
        c.call(true);
        c.service("idle", 0, 0);  // the service ends and starts again
        c.poll();
        CHECK_OUT(c, "");
        c.service("running", 43, 0);
        c.poll();
        CHECK_OUT(c, "await, call 1, gear 2");
    }
    {  // no gear received yet: only the call
        Car c;
        c.service("running", 42, 0);
        c.poll();
        CHECK_OUT(c, "await, call 0");
    }
    {  // restarted while Android Auto was held: iDrive main menu, then the new overlay is held again
        Car c;
        heldOnBlank(c);
        c.service("idle", 0, 0);
        c.poll();
        CHECK_OUT(c, "event 50");
        c.blankLeft();  // iDrive on its main menu
        c.service("connected", 43, 1);
        c.poll();
        CHECK_OUT(c, "await, call 0, gear 1, event 51");
        c.menu(true);
        CHECK_OUT(c, "event 52");
    }
}

}  // namespace

// The machine counts in seconds since the head unit started, never with the date (which the GPS sets while driving):
// right after a start, when that clock is still close to 0, every delay holds.
void shortlyAfterStart() {
    Car c;
    c.now = 1;
    c.ms = 1000;
    heldOnBlank(c);
    c.blankLeft();  // a hard key
    c.poll();
    CHECK_OUT(c, "");
    c.poll();
    CHECK_OUT(c, "hide");
    {  // an app key file written a second ago, as the app reports its age
        Car d;
        d.now = 1;
        heldOnBlank(d);
        d.io.appKey = true;
        d.io.appKeyAt = d.now - 1;
        d.blankLeft();
        CHECK_OUT(d, "app key removed, event 52");
    }
}

// Android Auto brought back over iDrive's media screen (double MEDIA), which refuses our pages: our own popup gets the
// blank state under it, so the knob stops driving the media screen underneath (seen on the car).
static void heldThenMediaScreen(Car& c) {
    heldOnBlank(c);
    c.blankLeft();  // MEDIA: iDrive's media screen
    c.polls(2);
    CHECK_OUT(c, "hide");  // the hard key, confirmed on a second poll
    c.overlay(0);
    c.poll();
    c.take();
    c.hold.showAndHold("double MEDIA", c.now);
    CHECK_OUT(c, "show, event 52");
    c.overlay(1);
    c.poll();
    CHECK_OUT(c, "event 51");
    c.poll();
    CHECK_OUT(c, "own popup 1");
}
void recallOverIdriveScreen() {
    {
        Car c;
        heldThenMediaScreen(c);
        c.poll();
        CHECK_OUT(c, "event 52, own popup 0");
        c.blankVisible(true);  // iDrive performed it: shown, the focus still with its screen
        c.polls(10);
        CHECK_OUT(c, "");  // held; no popup peek, no event while it has not had the focus
        CHECK(c.hold.holding() && c.hold.blankShown() && !c.hold.popupPeek());
        c.blankFocus(true);
        c.polls(3);
        CHECK_OUT(c, "");
    }
    {  // Android Auto steps aside while our popup is open: the popup goes with it
        Car c;
        heldThenMediaScreen(c);
        c.overlay(0);
        c.poll();
        CHECK(c.take().find("own popup 0") != std::string::npos);
        CHECK(!c.hold.holding());
        c.polls(3);
        CHECK_OUT(c, "");
    }
}

// Our own popup only serves to ask for the blank state under it at the next poll. Seen in the code review (audit of
// 25/11, H10): iDrive showed the blank state under it before that poll, the popup stayed open, and the blank state,
// visible without the focus (our popup had it), was taken for an iDrive popup: "popup 1", Android Auto hidden behind an
// empty popup that nothing closed.
static void popupOverIdriveScreen(Car& c) {
    connected(c);
    c.overlay(1);  // Android Auto came up by itself over an iDrive screen
    c.polls(2);
    CHECK_OUT(c, "event 51, own popup 1");
}
void ownPopupClosed() {
    {  // the blank state shows under our popup before the next poll: closed at once, never an iDrive popup
        Car c;
        popupOverIdriveScreen(c);
        c.blankVisible(true);
        CHECK_OUT(c, "own popup 0");
        c.polls(30);
        CHECK_OUT(c, "");  // held: no "popup 1", no event while the blank state has not had the focus
        CHECK(c.hold.holding() && c.hold.blankShown() && !c.hold.popupPeek());
        c.blankFocus(true);
        c.blankFocus(false);  // from now on a lost focus is an iDrive popup again
        c.polls(2);
        CHECK_OUT(c, "popup 1");
    }
    {  // the blank state takes the focus under it
        Car c;
        popupOverIdriveScreen(c);
        c.blankFocus(true);
        CHECK_OUT(c, "own popup 0");
        c.polls(10);
        CHECK_OUT(c, "");
        CHECK(c.hold.holding() && c.hold.blankShown() && !c.hold.popupPeek());
    }
    {  // our menu takes the focus: closed, then the blank state at once
        Car c;
        popupOverIdriveScreen(c);
        c.menu(true);
        CHECK_OUT(c, "own popup 0, event 52");
        c.blankShown();
        c.polls(10);
        CHECK_OUT(c, "");
    }
    {  // a call: not left over iDrive's call screen; tried again once the call is over
        Car c;
        popupOverIdriveScreen(c);
        c.call(true);
        c.poll();
        CHECK_OUT(c, "own popup 0");
        c.polls(10);
        CHECK_OUT(c, "");
        c.call(false);
        c.poll();
        CHECK_OUT(c, "event 52");  // the call ended
        c.poll();
        CHECK_OUT(c, "own popup 1");
        c.poll();
        CHECK_OUT(c, "event 52, own popup 0");
        c.blankVisible(true);
        c.polls(5);
        CHECK_OUT(c, "");
    }
    {  // reverse gear: not left over the camera
        Car c;
        popupOverIdriveScreen(c);
        CHECK(c.gear(evo::app::kReverseGear));
        c.poll();
        CHECK_OUT(c, "own popup 0");
        c.overlay(0);  // Android Auto steps aside for the camera
        c.polls(5);
        CHECK_OUT(c, "");
    }
    {  // Start while it is open (Android Auto asked to the front): closed
        Car c;
        popupOverIdriveScreen(c);
        c.hold.requestShow();
        CHECK_OUT(c, "own popup 0, show");
    }
    {  // waiting aside: a call while it is open closes it; afterwards our menu is asked for again, then the popup
        Car c;
        connected(c);
        c.overlay(2);
        c.polls(2);
        CHECK_OUT(c, "event 51, own popup 1");
        c.call(true);
        c.poll();
        CHECK_OUT(c, "own popup 0");
        c.polls(10);
        CHECK_OUT(c, "");
        c.call(false);
        c.polls(3);
        CHECK_OUT(c, "event 51, own popup 1, event 52, own popup 0, show");
    }
    {  // waiting aside: the blank state shows under it before the next poll; Android Auto comes up on it
        Car c;
        connected(c);
        c.overlay(2);
        c.polls(2);
        CHECK_OUT(c, "event 51, own popup 1");
        c.blankVisible(true);
        CHECK_OUT(c, "own popup 0, show");
        c.overlay(1);
        c.polls(10);
        CHECK_OUT(c, "");  // held, no popup peek, the popup not closed twice
        CHECK(c.hold.holding() && c.hold.blankShown() && !c.hold.popupPeek());
    }
}

// The clocks (code review of 25/11, M11): the files' ages come from the car's date, which can move back after the
// service wrote them; the menu's milliseconds go past 2^31 after 24.8 days of the monotonic clock.
void clockAndDates() {
    {  // an app key file dated an hour after now: its age is unknown, not recent; a hard key steps aside as without it
        Car c;
        heldOnBlank(c);
        c.io.appKey = true;
        c.io.appKeyAt = c.now + 3600;
        c.blankLeft();
        CHECK_OUT(c, "");
        c.poll();
        CHECK_OUT(c, "");
        c.poll();
        CHECK_OUT(c, "hide");
        CHECK(c.io.appKey);  // left to the service
    }
    {  // the last key left to iDrive dated an hour after now: it does not explain iDrive's radio page, won back
        Car c;
        heldOnBlank(c);
        c.io.hardKey = true;
        c.io.hardKeyAt = c.now + 3600;
        c.radioPage();
        c.poll();
        CHECK_OUT(c, "event 52");
    }
    {  // the milliseconds past 2^31: BACK to our menu still asks for the blank state at once, at most every 300 ms
        Car c;
        c.ms = 2147483648LL + 500;
        heldOnBlank(c);
        c.blankVisible(false);
        c.menu(true);
        CHECK_OUT(c, "event 52");
        c.ms += 100;
        c.hold.menuFocus(kHelpState, true, c.now, c.ms);
        CHECK_OUT(c, "");
        c.ms += 200;
        c.hold.menuFocus(kHelpState, true, c.now, c.ms);
        CHECK_OUT(c, "event 52");
    }
    {  // and across 2^31
        Car c;
        c.ms = 2147483647LL - 100;
        heldOnBlank(c);
        c.blankVisible(false);
        c.menu(true);
        CHECK_OUT(c, "event 52");
        c.ms += 100;
        c.hold.menuFocus(kHelpState, true, c.now, c.ms);
        CHECK_OUT(c, "");
        c.ms += 200;  // past 2^31
        c.hold.menuFocus(kHelpState, true, c.now, c.ms);
        CHECK_OUT(c, "event 52");
    }
    {  // restarted between two polls (PID changed without observing idle): car state is still resent
        Car c;
        c.gear(2);
        c.call(true);
        c.hold.pdcChanged(evo::app::kParkAssistOn);
        c.take();
        c.service("connected", 42, 0);
        c.poll();
        CHECK_OUT(c, "await, call 1, gear 2, pdc 1");
        c.service("connected", 43, 0);  // new PID directly on next poll
        c.poll();
        CHECK_OUT(c, "await, call 1, gear 2, pdc 1");
    }
}

int main() {
    shortlyAfterStart();
    clockAndDates();
    manualOpen();
    openButNeverCame();
    automaticStartOverIdriveScreen();
    automaticStartRefused();
    waitsAsideForIdrive();
    olderServiceRefused();
    recallOverIdriveScreen();
    ownPopupClosed();
    comesUpOverOurMenu();
    backToOurMenu();
    popupOverBlank();
    drivingModeThenBack();
    reverseGear();
    parkAssist();
    pictureOnTop();
    calls();
    callScreen();
    appKeys();
    radioPage();
    mediaListRaised();
    sourceList();
    hardKeys();
    stepsAsideByItself();
    optionPanelThenBack();
    backToBlankWhileMinimized();
    startWhileRunning();
    serviceRestart();
    if (g_failures) {
        printf("FAIL hold machine: %d checks failed\n", g_failures);
        return 1;
    }
    puts(
        "PASS hold machine: clocks and file dates, manual open, automatic start through the menu, refusals, waiting "
        "aside, recall over an iDrive screen, our own popup closed, BACK, popups, driving mode, "
        "reverse, park assist, Android Auto's picture on top or aside, calls, app keys, radio page raised by iDrive, "
        "hard keys, stepping aside, OPTION panel then BACK, service restart");
    return 0;
}
