// Copyright (c) 2026 Jiraiya43
// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The buttons file (button_map.hpp): its reading, and short and long presses through the real controller reader
// (EvoKnob) on a clock of the test's own. Without a file, every button acts as before.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#include <string>

#include "evo_knob.hpp"

#define CHECK(x)                                                 \
    do {                                                         \
        if (!(x)) {                                              \
            fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #x); \
            exit(1);                                             \
        }                                                        \
    } while (0)

namespace {

uint32_t gNow = 1000;
uint32_t testClock() {
    return gNow;
}

struct Rec {
    static void ev(const aa::CcsEvent& e, void* u) {
        Rec* r = static_cast<Rec*>(u);
        if (r->n < 64) {
            r->e[r->n++] = e;
        }
    }
    static void local(const char* name, void* u) {
        Rec* r = static_cast<Rec*>(u);
        snprintf(r->localKey, sizeof(r->localKey), "%s", name);
        ++r->locals;
    }
    static void app(const char* name, void* u) {
        Rec* r = static_cast<Rec*>(u);
        snprintf(r->appKey, sizeof(r->appKey), "%s", name);
        ++r->apps;
    }
    void clear() {
        n = locals = apps = 0;
        localKey[0] = appKey[0] = 0;
    }
    // Event i is a key, its press or its release.
    bool key(int i, uint32_t code, int down) const {
        return i < n && e[i].kind == 1 && e[i].keycode == code && e[i].down == down;
    }
    // Events from..from+1 are one tap of that key.
    bool tap(int from, uint32_t code) const { return key(from, code, 1) && key(from + 1, code, 0); }
    aa::CcsEvent e[64];
    int n, locals, apps;
    char localKey[24], appKey[24];
};

// One controller (CCS35up, PushButtonsState) and steering wheel bench around a knob.
struct Bench {
    explicit Bench(const char* buttons) {
        rec.clear();
        if (buttons) {
            evo::ButtonMap map;
            int bad = 0;
            map.parse(buttons, &bad);
            CHECK(bad == 0);
            knob.setButtonMap(map);
        }
        knob.setClockForTest(testClock);
        knob.attachForTest(evo::INPUT_FORWARD, &Rec::ev, &rec);
        knob.setOwned(true);
        knob.setHardKeyCallback(&Rec::local, &rec);
        knob.setAppKeyCallback(&Rec::app, &rec);
        keys(0xFF);  // all released: the decoder learns the state
    }
    // Controller keys, one bit per byte: MENU BACK OPTIONS COM MEDIA NAV MAP (G-style coding).
    void keys(unsigned bits) {
        uint8_t d[7];
        for (int i = 0; i < 7; ++i) {
            d[i] = bits == 0xFF ? 0 : (bits >> i) & 1;
        }
        evo::VmostMsgView v;
        memset(&v, 0, sizeof(v));
        v.addr = 0x0100;
        v.fblock = 0xE5;
        v.inst = 0x03;
        v.fkt = 0xC47;
        v.op = 0xC;
        v.len = 7;
        v.data = d;
        knob.onMessage(v);
    }
    void wheel(uint16_t fkt, uint8_t state) {
        uint8_t d[1] = {state};
        evo::VmostMsgView v;
        memset(&v, 0, sizeof(v));
        v.addr = 0x0100;
        v.fblock = 0x15;
        v.inst = 0x02;
        v.fkt = fkt;
        v.op = 0xC;
        v.len = 1;
        v.data = d;
        knob.onMessage(v);
    }
    // The knob thread's turns, every 100 ms, for ms.
    void wait(uint32_t ms) {
        for (uint32_t t = 0; t < ms; t += 100) {
            gNow += 100;
            knob.pollTurnForTest();
        }
    }
    Rec rec;
    evo::EvoKnob knob;
};

enum { kBack = 1 << 1, kOptions = 1 << 2, kCom = 1 << 3, kMedia = 1 << 4, kNav = 1 << 5, kMap = 1 << 6 };

void parsing() {
    evo::ButtonMap m;
    CHECK(m.empty() && m.longMs() == 700);
    CHECK(m.shortKey(evo::kButtonCom, aa::AAK_TEL) == aa::AAK_TEL && !m.hasLong(evo::kButtonCom));
    CHECK(m.shortKey(evo::kButtonWheelVoice, 0) == 0 && !m.takes(evo::kButtonWheelVoice));
    int bad = -1;
    const int got = m.parse(
        "# the driver's buttons\n"
        "COM.long = assistant\n"
        "  media.LONG=PlayPause   # pause from the controller\r\n"
        "\n"
        "WHEEL_PHONE.long = assistant\n"
        "MAP = media\n"
        "long-ms = 900\n",
        &bad);
    CHECK(got == 5 && bad == 0);
    CHECK(m.longKey(evo::kButtonCom) == aa::AAK_SEARCH && m.shortKey(evo::kButtonCom, aa::AAK_TEL) == aa::AAK_TEL);
    CHECK(m.longKey(evo::kButtonMedia) == aa::AAK_MEDIA_PLAY_PAUSE);
    CHECK(m.longKey(evo::kButtonWheelPhone) == aa::AAK_SEARCH && m.hasLong(evo::kButtonWheelPhone));
    CHECK(m.shortKey(evo::kButtonMap, aa::AAK_NAVIGATION) == aa::AAK_MEDIA && !m.hasLong(evo::kButtonMap));
    CHECK(!m.takes(evo::kButtonNav) && !m.takes(evo::kButtonWheelVoice) && m.longMs() == 900 && !m.empty());
    char line[256];
    m.describe(line, sizeof(line));
    CHECK(!strcmp(line, "COM.long=assistant MEDIA.long=playpause MAP=media WHEEL_PHONE.long=assistant long-ms=900"));
    // Lines not understood change nothing, and the first one is named.
    evo::ButtonMap w;
    CHECK(w.parse("COM.long = assistant\nMENU = home\nNAV = coffee\nBACK.short = home\nlong-ms = 50\nnonsense\n",
                  &bad) == 1);
    CHECK(bad == 2 && w.longMs() == 700 && !w.takes(evo::kButtonNav) && !w.takes(evo::kButtonBack));
    CHECK(w.parse("long-ms = 3001\nlong-ms=12x\nlong-ms=\n", &bad) == 0 && bad == 1 && w.longMs() == 700);
    CHECK(w.parse("long-ms = 300\n", &bad) == 1 && w.longMs() == 300);
    // "default" gives the built-in key back; a line too long is not understood.
    CHECK(w.parse("COM.long = default\n", &bad) == 1 && !w.hasLong(evo::kButtonCom) && w.empty());
    std::string longLine = "COM.long = assistant " + std::string(200, ' ') + "\n";
    CHECK(w.parse(longLine.c_str(), &bad) == 0 && bad == 1 && w.empty());
    evo::ButtonMap none;
    none.describe(line, sizeof(line));
    CHECK(!strcmp(line, "no change long-ms=700") && !none.wheelLog());
    // wheel-log: on or off, nothing else; it maps no button.
    evo::ButtonMap wl;
    CHECK(wl.parse("wheel-log = ON\n", &bad) == 1 && bad == 0 && wl.wheelLog() && wl.empty());
    wl.describe(line, sizeof(line));
    CHECK(!strcmp(line, "no change long-ms=700 wheel-log=on"));
    CHECK(wl.parse("wheel-log = yes\n", &bad) == 0 && bad == 1 && wl.wheelLog());
    CHECK(wl.parse("wheel-log=off\n", &bad) == 1 && !wl.wheelLog());
    // The voice button's long press: never before 1200 ms; a longer long-ms applies to it as to the others.
    CHECK(wl.longMsFor(evo::kButtonWheelVoice) == 1200 && wl.longMsFor(evo::kButtonCom) == 700 &&
          wl.longMsFor(evo::kButtonWheelPhone) == 700);
    CHECK(wl.parse("long-ms = 2000\n", &bad) == 1 && wl.longMsFor(evo::kButtonWheelVoice) == 2000 &&
          wl.longMsFor(evo::kButtonMedia) == 2000);
    char tiny[12];
    m.describe(tiny, sizeof(tiny));  // cut short, still a string
    CHECK(strlen(tiny) == sizeof(tiny) - 1);
    // Every action names a key the service discovery declares (core/include/dhu_sdp.h, input channel 7).
    const char* const actions[] = {"assistant", "playpause", "next",  "previous", "home",
                                   "back",      "nav",       "media", "phone"};
    const uint32_t keys[] = {84, 85, 87, 88, 3, 4, 65538, 65537, 65540};
    for (size_t i = 0; i < sizeof(keys) / sizeof(keys[0]); ++i) {
        uint32_t k = 0;
        CHECK(evo::ButtonMap::actionKey(actions[i], &k) && k == keys[i]);
        CHECK(!strcmp(evo::ButtonMap::actionName(k), actions[i]));
    }
    // Controller keys by the decoder's names; MENU and OPTIONS are never mapped.
    CHECK(evo::ButtonMap::ofController("COM") == evo::kButtonCom &&
          evo::ButtonMap::ofController("BACK") == evo::kButtonBack);
    CHECK(evo::ButtonMap::ofController("MENU") < 0 && evo::ButtonMap::ofController("OPTIONS") < 0 &&
          evo::ButtonMap::ofController("TILT_LEFT") < 0 && evo::ButtonMap::ofController("PUSH") < 0 &&
          evo::ButtonMap::ofController(nullptr) < 0);
}

void loading() {
    char path[] = "/tmp/test-buttons-XXXXXX";
    const int fd = mkstemp(path);
    CHECK(fd >= 0);
    const char text[] = "COM.long = assistant\nNAV = phone\nwhat\n";
    CHECK(write(fd, text, sizeof(text) - 1) == static_cast<ssize_t>(sizeof(text) - 1));
    close(fd);
    evo::ButtonMap m;
    int bad = 0;
    CHECK(m.load(path, &bad) && bad == 3 && m.hasLong(evo::kButtonCom) &&
          m.shortKey(evo::kButtonNav, aa::AAK_NAVIGATION) == aa::AAK_TEL);
    // Too long for a settings file: not read at all.
    FILE* f = fopen(path, "w");
    CHECK(f);
    for (int i = 0; i < 300; ++i) {
        fputs("NAV = media    \n", f);
    }
    fclose(f);
    evo::ButtonMap big;
    CHECK(!big.load(path, &bad) && big.empty());
    unlink(path);
    CHECK(!big.load(path, &bad) && !big.load(nullptr, &bad) && big.empty());
}

void timer() {
    evo::PressTimer t;
    CHECK(!t.active() && !t.due(5000, 700) && !t.release(evo::kButtonCom));
    t.press(evo::kButtonCom, aa::AAK_TEL, 0xFFFFFF00u);  // the clock wraps during the press
    CHECK(!t.due(0xFFFFFF00u + 699, 700) && !t.release(evo::kButtonMedia) && t.active());
    CHECK(t.due(0xFFFFFF00u + 700, 700) && !t.due(0xFFFFFF00u + 900, 700) && t.fired());
    CHECK(!t.release(evo::kButtonCom) && !t.active());  // the long press went: no short one
    t.press(evo::kButtonMedia, aa::AAK_MEDIA, 10);
    CHECK(t.release(evo::kButtonMedia) && t.shortKey() == aa::AAK_MEDIA && !t.release(evo::kButtonMedia));
    t.press(evo::kButtonMedia, aa::AAK_MEDIA, 10);
    t.cancel();
    CHECK(!t.active() && !t.due(5000, 700) && !t.release(evo::kButtonMedia));
}

// Without a file: every key acts on its press, as before (the same expectations as tests/test_evo_input.cpp).
void withoutFile() {
    Bench b(nullptr);
    b.keys(kCom);
    CHECK(b.rec.n == 1 && b.rec.key(0, aa::AAK_TEL, 1) && b.rec.apps == 1 && !strcmp(b.rec.appKey, "COM"));
    b.wait(2000);  // held: nothing more, no long press
    CHECK(b.rec.n == 1);
    b.keys(0);
    CHECK(b.rec.n == 2 && b.rec.key(1, aa::AAK_TEL, 0));
    b.wheel(evo::kMflTelephoneFkt, 1);
    CHECK(b.rec.n == 4 && b.rec.tap(2, aa::AAK_TEL) && !strcmp(b.rec.appKey, "WHEEL_PHONE"));
    b.wait(1000);
    b.wheel(evo::kMflTelephoneFkt, 0);
    CHECK(b.rec.n == 4);
    b.wheel(evo::kMflVoiceFkt, 1);  // the voice button stays iDrive's
    b.wait(1000);
    b.wheel(evo::kMflVoiceFkt, 0);
    CHECK(b.rec.n == 4 && b.rec.apps == 2);
    b.keys(kOptions);
    CHECK(b.rec.locals == 1 && !strcmp(b.rec.localKey, "OPTIONS") && b.rec.n == 4);
    b.keys(0);
}

void controllerLongPress() {
    Bench b("COM.long = assistant\nMEDIA.long = playpause\nBACK.long = home\n");
    // A short COM: nothing on its press but iDrive's switch reported, the phone app on its release.
    b.keys(kCom);
    CHECK(b.rec.n == 0 && b.rec.apps == 1 && !strcmp(b.rec.appKey, "COM"));
    b.wait(300);
    CHECK(b.rec.n == 0);
    b.keys(0);
    CHECK(b.rec.n == 2 && b.rec.tap(0, aa::AAK_TEL));
    b.wait(1000);
    CHECK(b.rec.n == 2);  // nothing once released
    // A long COM: the Assistant at 700 ms, once, nothing on its release.
    b.rec.clear();
    b.keys(kCom);
    b.wait(600);
    CHECK(b.rec.n == 0);
    b.wait(100);
    CHECK(b.rec.n == 2 && b.rec.tap(0, aa::AAK_SEARCH) && !strcmp(b.rec.e[0].what, "COM_LONG"));
    CHECK(b.rec.apps == 2 && !strcmp(b.rec.appKey, "COM_LONG"));
    b.wait(2000);
    b.keys(0);
    CHECK(b.rec.n == 2);
    // MEDIA held: play or pause; a short MEDIA still opens Android Auto's media.
    b.rec.clear();
    b.keys(kMedia);
    b.wait(800);
    b.keys(0);
    CHECK(b.rec.n == 2 && b.rec.tap(0, aa::AAK_MEDIA_PLAY_PAUSE));
    b.keys(kMedia);
    b.keys(0);
    CHECK(b.rec.n == 4 && b.rec.tap(2, aa::AAK_MEDIA));
    // BACK: back on a short press, home on a long one; reported as BACK on its press, as before.
    b.rec.clear();
    b.keys(kBack);
    CHECK(b.rec.apps == 1 && !strcmp(b.rec.appKey, "BACK"));
    b.keys(0);
    b.keys(kBack);
    b.wait(700);
    b.keys(0);
    CHECK(b.rec.n == 4 && b.rec.tap(0, aa::AAK_BACK) && b.rec.tap(2, aa::AAK_HOME));
    // NAV has no long press: on its press, as before.
    b.rec.clear();
    b.keys(kNav);
    CHECK(b.rec.n == 1 && b.rec.key(0, aa::AAK_NAVIGATION, 1));
    b.keys(0);
    CHECK(b.rec.n == 2 && b.rec.key(1, aa::AAK_NAVIGATION, 0));
    // COM still waiting when NAV comes: COM was a short press, sent first.
    b.rec.clear();
    b.keys(kCom);
    b.keys(kCom | kNav);
    CHECK(b.rec.n == 3 && b.rec.tap(0, aa::AAK_TEL) && b.rec.key(2, aa::AAK_NAVIGATION, 1));
    b.keys(kNav);  // COM up: already sent
    b.keys(0);
    CHECK(b.rec.n == 4 && b.rec.key(3, aa::AAK_NAVIGATION, 0));
    // Two timed buttons: MEDIA comes while COM waits; COM goes short, MEDIA is timed on its own.
    b.rec.clear();
    b.keys(kCom);
    b.keys(kCom | kMedia);
    CHECK(b.rec.n == 2 && b.rec.tap(0, aa::AAK_TEL));
    b.wait(700);
    CHECK(b.rec.n == 4 && b.rec.tap(2, aa::AAK_MEDIA_PLAY_PAUSE));
    b.keys(0);
    CHECK(b.rec.n == 4);
    // MENU and OPTIONS stay iDrive's.
    b.rec.clear();
    b.keys(kOptions);
    b.wait(1000);
    b.keys(0);
    CHECK(b.rec.n == 0 && b.rec.locals == 1 && !strcmp(b.rec.localKey, "OPTIONS"));
}

void controllerGuards() {
    Bench b("COM.long = assistant\nMEDIA.long = playpause\n");
    // The picture leaves while COM is held: nothing is sent, not even on its release.
    b.keys(kCom);
    b.knob.setOwned(false);
    b.wait(1000);
    b.knob.setOwned(true);
    b.keys(0);
    CHECK(b.rec.n == 0);
    // Pressed while iDrive has the screen: its release, the picture back, sends nothing either.
    b.knob.setOwned(false);
    b.keys(kMedia);
    b.knob.setOwned(true);
    b.wait(1000);
    b.keys(0);
    CHECK(b.rec.n == 0);
    // A call starts while COM is held: neither the Assistant nor the phone app.
    b.keys(kCom);
    b.knob.setPhoneToIdrive(true);
    b.wait(1000);
    b.keys(0);
    CHECK(b.rec.n == 0);
    // During the call COM is iDrive's call screen, as before, held or not.
    const int locals = b.rec.locals;
    b.keys(kCom);
    b.wait(1000);
    b.keys(0);
    CHECK(b.rec.n == 0 && b.rec.locals == locals + 1 && !strcmp(b.rec.localKey, "COM"));
    // MEDIA held during a call: no play or pause either.
    b.keys(kMedia);
    b.wait(1000);
    b.keys(0);
    CHECK(b.rec.n == 0);
    b.knob.setPhoneToIdrive(false);
    b.keys(kCom);
    b.keys(0);
    CHECK(b.rec.n == 2 && b.rec.tap(0, aa::AAK_TEL));
}

void shortRemap() {
    Bench b("MAP = media\n");
    // MAP sends MEDIA, held like any key; reported as MAP (iDrive acts on MAP).
    b.keys(kMap);
    CHECK(b.rec.n == 1 && b.rec.key(0, aa::AAK_MEDIA, 1) && !strcmp(b.rec.appKey, "MAP"));
    b.knob.setOwned(false);  // the picture leaves while MAP is held: MEDIA released, once
    b.wait(100);
    CHECK(b.rec.n == 2 && b.rec.key(1, aa::AAK_MEDIA, 0));
    b.knob.setOwned(true);
    b.keys(0);
    CHECK(b.rec.n == 2);
    b.keys(kMap);
    b.keys(0);
    CHECK(b.rec.n == 4 && b.rec.key(2, aa::AAK_MEDIA, 1) && b.rec.key(3, aa::AAK_MEDIA, 0));
}

void wheelPhone() {
    Bench b("WHEEL_PHONE.long = assistant\nlong-ms = 1000\n");
    // Short: the phone app on the release; iDrive's switch reported on the press.
    b.wheel(evo::kMflTelephoneFkt, 1);
    CHECK(b.rec.n == 0 && b.rec.apps == 1 && !strcmp(b.rec.appKey, "WHEEL_PHONE"));
    b.wait(500);
    b.wheel(evo::kMflTelephoneFkt, 0);
    CHECK(b.rec.n == 2 && b.rec.tap(0, aa::AAK_TEL));
    // Long: the Assistant after 1000 ms, nothing on the release.
    b.rec.clear();
    b.wheel(evo::kMflTelephoneFkt, 1);
    b.wheel(evo::kMflTelephoneFkt, 1);  // the same status again: still one press
    b.wait(900);
    CHECK(b.rec.n == 0);
    b.wait(100);
    CHECK(b.rec.n == 2 && b.rec.tap(0, aa::AAK_SEARCH));
    b.wheel(evo::kMflTelephoneFkt, 0);
    CHECK(b.rec.n == 2);
    // 3 while held decides nothing (no information, or iDrive's own long press): the press length still does.
    b.rec.clear();
    b.wheel(evo::kMflTelephoneFkt, 1);
    b.wait(200);
    b.wheel(evo::kMflTelephoneFkt, 3);
    CHECK(b.rec.n == 0);
    b.wait(800);
    CHECK(b.rec.n == 2 && b.rec.tap(0, aa::AAK_SEARCH));
    b.wheel(evo::kMflTelephoneFkt, 0);
    CHECK(b.rec.n == 2);
    b.wheel(evo::kMflTelephoneFkt, 1);  // a 3 then the release, quickly: a short press
    b.wheel(evo::kMflTelephoneFkt, 3);
    b.wait(200);
    b.wheel(evo::kMflTelephoneFkt, 0);
    CHECK(b.rec.n == 4 && b.rec.tap(2, aa::AAK_TEL));
    // Any other value (2) changes nothing: the press is still timed.
    b.rec.clear();
    b.wheel(evo::kMflTelephoneFkt, 1);
    b.wheel(evo::kMflTelephoneFkt, 2);
    CHECK(b.rec.n == 0);
    b.wait(1000);
    CHECK(b.rec.n == 2 && b.rec.tap(0, aa::AAK_SEARCH));
    b.wheel(evo::kMflTelephoneFkt, 0);
    // During a call it stays iDrive's, short or long.
    b.rec.clear();
    b.knob.setPhoneToIdrive(true);
    b.wheel(evo::kMflTelephoneFkt, 1);
    b.wait(2000);
    b.wheel(evo::kMflTelephoneFkt, 0);
    CHECK(b.rec.n == 0 && b.rec.apps == 0);
    b.knob.setPhoneToIdrive(false);
    // Android Auto not on screen: iDrive's.
    b.knob.setOwned(false);
    b.wheel(evo::kMflTelephoneFkt, 1);
    b.wait(2000);
    b.wheel(evo::kMflTelephoneFkt, 0);
    CHECK(b.rec.n == 0 && b.rec.apps == 0);
}

void wheelVoice() {
    {
        // A short voice press is never mapped: it is iDrive's voice dialog, and both would start.
        evo::ButtonMap m;
        int bad = 0;
        CHECK(m.parse("WHEEL_VOICE = assistant\nWHEEL_VOICE = phone\nWHEEL_VOICE = default\n", &bad) == 1 && bad == 1);
        CHECK(!m.takes(evo::kButtonWheelVoice) && m.empty());
        Bench b("WHEEL_VOICE = default\n");
        b.wheel(evo::kMflVoiceFkt, 1);
        b.wait(2000);
        b.wheel(evo::kMflVoiceFkt, 0);
        CHECK(b.rec.n == 0 && b.rec.apps == 0);
    }
    {
        // During a call the long press stays iDrive's too.
        Bench b("WHEEL_VOICE.long = assistant\n");
        b.knob.setPhoneToIdrive(true);
        b.wheel(evo::kMflVoiceFkt, 1);
        b.wait(2000);
        b.wheel(evo::kMflVoiceFkt, 0);
        CHECK(b.rec.n == 0 && b.rec.apps == 0);
    }
    {
        // Long press only: a short press stays iDrive's (nothing sent, nothing reported), a long one is the Assistant.
        Bench b("WHEEL_VOICE.long = assistant\n");
        b.wheel(evo::kMflVoiceFkt, 1);
        b.wait(300);
        b.wheel(evo::kMflVoiceFkt, 0);
        CHECK(b.rec.n == 0 && b.rec.apps == 0);
        // A long press of the voice button waits 1200 ms whatever long-ms says: iDrive takes it as long after 1000 ms.
        b.wheel(evo::kMflVoiceFkt, 1);
        b.wait(1100);
        CHECK(b.rec.n == 0);
        b.wait(100);
        CHECK(b.rec.n == 2 && b.rec.tap(0, aa::AAK_SEARCH) && b.rec.apps == 1 &&
              !strcmp(b.rec.appKey, "WHEEL_VOICE_LONG"));
        b.wheel(evo::kMflVoiceFkt, 0);
        CHECK(b.rec.n == 2);
        // The phone button is untouched by it: on its press, as before.
        b.wheel(evo::kMflTelephoneFkt, 1);
        CHECK(b.rec.n == 4 && b.rec.tap(2, aa::AAK_TEL));
        b.wheel(evo::kMflTelephoneFkt, 0);
        // PTTButton1 3: the car cancelled the press; nothing is sent, even held long. The next 1 is a new press.
        b.rec.clear();
        b.wheel(evo::kMflVoiceFkt, 1);
        b.wait(300);
        b.wheel(evo::kMflVoiceFkt, 3);
        b.wait(1000);
        CHECK(b.rec.n == 0 && b.rec.apps == 0);
        b.wheel(evo::kMflVoiceFkt, 1);
        b.wait(1200);
        CHECK(b.rec.n == 2 && b.rec.tap(0, aa::AAK_SEARCH));
        b.wheel(evo::kMflVoiceFkt, 0);
        // Held 900 ms: long for the controller keys (700), short for iDrive and so for the voice button too: nothing.
        b.rec.clear();
        b.wheel(evo::kMflVoiceFkt, 1);
        b.wait(900);
        b.wheel(evo::kMflVoiceFkt, 0);
        CHECK(b.rec.n == 0 && b.rec.apps == 0);
        // 2: ignored, the press goes on and becomes long.
        b.wheel(evo::kMflVoiceFkt, 1);
        b.wait(300);
        b.wheel(evo::kMflVoiceFkt, 2);
        b.wait(900);
        CHECK(b.rec.n == 2 && b.rec.tap(0, aa::AAK_SEARCH));
        b.wheel(evo::kMflVoiceFkt, 0);
        CHECK(b.rec.n == 2);
    }
    // The decoder: 1 pressed, 0 released, anything else or another function: -1.
    evo::VmostMsgView v;
    memset(&v, 0, sizeof(v));
    uint8_t one[1] = {1}, zero[1] = {0}, three[1] = {3};
    v.fblock = 0x15;
    v.inst = 0x02;
    v.fkt = 0x512;
    v.op = 0xC;
    v.len = 1;
    v.data = one;
    CHECK(evo::decodeVoiceButton(v) == 1 && evo::isWheelButtonStatus(v, evo::kMflVoiceFkt));
    v.data = zero;
    CHECK(evo::decodeVoiceButton(v) == 0);
    v.data = three;
    CHECK(evo::decodeVoiceButton(v) == -1 && evo::isWheelButtonStatus(v, evo::kMflVoiceFkt));
    v.fkt = 0x400;
    CHECK(evo::decodeVoiceButton(v) == -1 && !evo::isWheelButtonStatus(v, evo::kMflVoiceFkt));
    v.fkt = 0x512;
    v.op = 0xF;
    CHECK(evo::decodeVoiceButton(v) == -1 && !evo::isWheelButtonStatus(v, evo::kMflVoiceFkt));
    v.op = 0xC;
    v.inst = 0x0C;
    CHECK(evo::decodeVoiceButton(v) == -1);
    // Decoded control elements; every other status of FBlock 0x15 is only logged, nothing is sent for it.
    CHECK(evo::isDecodedControlElement(0x02, 0x400) && evo::isDecodedControlElement(0x02, 0x401) &&
          evo::isDecodedControlElement(0x02, 0x512) && evo::isDecodedControlElement(0x0C, 0xC01) &&
          evo::isDecodedControlElement(0x0C, 0xC04));
    CHECK(!evo::isDecodedControlElement(0x02, 0x511) && !evo::isDecodedControlElement(0x02, 0x513) &&
          !evo::isDecodedControlElement(0x02, 0xC30) && !evo::isDecodedControlElement(0x0C, 0x400));
}

// MODE (0x513) and the thumbwheel (0xC30 position, 0xC31 press) are iDrive's: logged as not decoded, a bounded
// number of lines, and never a key to Android Auto, with or without a buttons file.
void wheelOthersLogged() {
    Bench b("WHEEL_PHONE.long = assistant\nWHEEL_VOICE.long = assistant\nwheel-log = on\n");
    b.wheel(0x513, 1);
    b.wheel(0x513, 0);
    b.wheel(0xC30, 0x7B);
    b.wheel(0xC30, 0x7F);
    b.wheel(0xC31, 1);
    b.wheel(0xC31, 0);
    b.wheel(0x511, 2);
    // MODE (0x513): never a key to Android Auto.
    CHECK(b.rec.n == 0 && b.rec.apps == 0 && b.knob.wheelStatusesLoggedForTest() == 7);
    for (int i = 0; i < 50; ++i) {  // the same bytes again (an idle frame the car repeats): not written again
        b.wheel(0x511, 2);
        b.wheel(0xC30, 0x7F);
    }
    CHECK(b.knob.wheelStatusesLoggedForTest() == 7);
    b.wheel(evo::kMflTelephoneFkt, 1);  // with wheel-log, the decoded ones are written too (raw bytes)
    b.wheel(evo::kMflTelephoneFkt, 3);
    b.wheel(evo::kMflTelephoneFkt, 0);
    CHECK(b.knob.wheelStatusesLoggedForTest() == 10 && b.rec.n == 2);
    for (int i = 0; i < 300; ++i) {
        b.wheel(0xC30, static_cast<uint8_t>(0x7B + i % 8));
    }
    CHECK(b.knob.wheelStatusesLoggedForTest() == evo::kWheelRawLogMax && b.rec.n == 2);
    // A long press of the phone button still works with them coming in between.
    b.rec.clear();
    b.wheel(evo::kMflTelephoneFkt, 1);
    b.wheel(0xC30, 0x7C);
    b.wheel(0x513, 1);
    b.wait(700);
    CHECK(b.rec.n == 2 && b.rec.tap(0, aa::AAK_SEARCH));
    b.wheel(evo::kMflTelephoneFkt, 0);
    {
        // Without wheel-log: only what the service does not decode is written; the decoded buttons act as before.
        Bench q(nullptr);
        q.wheel(evo::kMflTelephoneFkt, 1);
        q.wheel(evo::kMflTelephoneFkt, 0);
        q.wheel(evo::kMflVoiceFkt, 1);
        q.wheel(evo::kMflVoiceFkt, 0);
        CHECK(q.knob.wheelStatusesLoggedForTest() == 0 && q.rec.n == 2 && q.rec.tap(0, aa::AAK_TEL));
        q.wheel(0x513, 1);
        q.wheel(0x513, 1);
        q.wheel(0x513, 0);
        CHECK(q.knob.wheelStatusesLoggedForTest() == 2 && q.rec.n == 2);
    }
    {
        // wheel-log alone reads the voice button for the log: nothing goes to Android Auto for it, short or long.
        Bench v("wheel-log = on\n");
        v.wheel(evo::kMflVoiceFkt, 1);
        v.wait(3000);
        v.wheel(evo::kMflVoiceFkt, 0);
        CHECK(v.rec.n == 0 && v.rec.apps == 0 && v.knob.wheelStatusesLoggedForTest() == 2);
    }
}

void ignoreKey(const aa::CcsEvent&, void*) {}

std::string readText(const std::string& path) {
    std::string text;
    FILE* f = fopen(path.c_str(), "r");
    if (f) {
        char buf[4096];
        size_t n;
        while ((n = fread(buf, 1, sizeof(buf), f)) > 0) {
            text.append(buf, n);
        }
        fclose(f);
    }
    return text;
}

// The reads the reader sends at its start, on the stand-in vMOST library (tests/fake_vmostclient.c), with and
// without a buttons file: the voice button is read (which opens vmostd's filter for it) only when the file names it.
std::string startReads(const char* lib, const char* buttons) {
    char dir[] = "/tmp/entry-buttons-test-XXXXXX";
    CHECK(mkdtemp(dir));
    const std::string sock = std::string(dir) + "/vmost_sockstream", log = std::string(dir) + "/vmost.log";
    const int s = socket(AF_UNIX, SOCK_STREAM, 0);  // vmostd's socket, so that the reader loads the library
    CHECK(s >= 0);
    sockaddr_un a;
    memset(&a, 0, sizeof(a));
    a.sun_family = AF_UNIX;
    strncpy(a.sun_path, sock.c_str(), sizeof(a.sun_path) - 1);
    CHECK(bind(s, reinterpret_cast<sockaddr*>(&a), sizeof(a)) == 0);
    setenv("FAKE_VMOST_LOG", log.c_str(), 1);
    evo::setVmostForTest(sock.c_str(), lib);
    {
        evo::EvoKnob knob;
        if (buttons) {
            evo::ButtonMap map;
            map.parse(buttons);
            knob.setButtonMap(map);
        }
        CHECK(knob.start(evo::INPUT_OBSERVE, &ignoreKey, nullptr));
        // The volume level's copy comes after the steering wheel's reads: they are all sent by then.
        for (int i = 0; i < 500 && readText(log).find("register 20.00") == std::string::npos; ++i) {
            usleep(10000);
        }
        knob.stop();
    }
    const std::string text = readText(log);
    close(s);
    unlink(sock.c_str());
    unlink(log.c_str());
    rmdir(dir);
    unsetenv("FAKE_VMOST_LOG");
    CHECK(text.find("register 20.00") != std::string::npos);
    CHECK(text.find("send addr=ffff 15.02.400 op=1") != std::string::npos);  // the phone button, always
    return text;
}

void voiceRead(const char* lib) {
    CHECK(startReads(lib, nullptr).find("15.02.512") == std::string::npos);
    CHECK(startReads(lib, "COM.long = assistant\nWHEEL_PHONE.long = assistant\n").find("15.02.512") ==
          std::string::npos);
    CHECK(startReads(lib, "WHEEL_VOICE.long = assistant\n").find("send addr=ffff 15.02.512 op=1") != std::string::npos);
    // wheel-log = on: MODE and the thumbwheel are read too (and only then).
    const char* const others[] = {"15.02.511", "15.02.513", "15.02.c30", "15.02.c31"};
    const std::string plain = startReads(lib, "WHEEL_VOICE.long = assistant\n");
    const std::string logged = startReads(lib, "wheel-log = on\n");
    for (size_t i = 0; i < sizeof(others) / sizeof(others[0]); ++i) {
        CHECK(plain.find(others[i]) == std::string::npos);
        CHECK(logged.find(std::string("send addr=ffff ") + others[i] + " op=1") != std::string::npos);
    }
    CHECK(logged.find("send addr=ffff 15.02.512 op=1") != std::string::npos);  // the voice button, for the log only
}

}  // namespace

int main(int argc, char** argv) {
    parsing();
    loading();
    timer();
    withoutFile();
    controllerLongPress();
    controllerGuards();
    shortRemap();
    wheelPhone();
    wheelVoice();
    wheelOthersLogged();
    if (argc > 1) {
        voiceRead(argv[1]);
    }
    printf("PASS: buttons file, short and long presses, controller and steering wheel%s\n",
           argc > 1 ? ", reads at the start" : "");
    return 0;
}
