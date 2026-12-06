// Copyright (c) 2026 Jiraiya43
// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// What the car's buttons send to Android Auto, short press and long press, read from the optional file
// /var/local/data/AA/buttons (contract::kButtons). Without the file nothing changes.
//
//   # one setting per line; upper or lower case; spaces allowed around '='
//   COM.long = assistant         held COM: Google Assistant; a short COM still opens the phone app
//   MEDIA.long = playpause       held MEDIA: play or pause
//   WHEEL_PHONE.long = assistant held steering wheel phone button: Google Assistant
//   WHEEL_VOICE.long = assistant held steering wheel voice button (at least 1200 ms): Google Assistant (see below)
//   long-ms = 700                how long a press must last to be a long press (300 to 3000)
//   wheel-log = on               also read the wheel's MODE and thumbwheel functions, only to log their statuses
//
// Buttons: COM, MEDIA, NAV, MAP, BACK (the controller keys that already reach Android Auto), WHEEL_PHONE, WHEEL_VOICE.
// MENU and OPTION stay iDrive's: they are how one leaves Android Auto. Actions: assistant, playpause, next, previous,
// home, back, nav, media, phone, default (the key the button sends without the file).
//
// A button with a long press no longer acts on its press: it waits for its release (short) or for long-ms held
// (long). Every other button acts on its press, as before. The keys are the ones the service discovery already
// declares on the input channel (core/include/dhu_sdp.h): nothing new is announced to the phone.
//
// iDrive receives every button too. The voice button made iDrive answer "function not available" when it went to the
// Assistant (ROADMAP, discussion #193), and a short press starts iDrive's own voice dialog: it stays iDrive's unless
// the file gives it a long press, and its short press is never mapped (a WHEEL_VOICE = line is refused). iDrive may
// start the phone's own assistant on a long press (Bluetooth hands-free): check on the car before using it. MODE and
// the thumbwheel are not buttons here at all: iDrive changes the audio source and drives the cluster's lists with them
// (with Bluetooth audio, previous/next go to the phone over AVRCP). No I/O except load(); tested in
// tests/test_button_map.cpp.
#ifndef ENTRY_AAD_PLATFORM_BUTTON_MAP_HPP
#define ENTRY_AAD_PLATFORM_BUTTON_MAP_HPP

#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "aa_input.hpp"

namespace evo {

enum Button {
    kButtonCom,
    kButtonMedia,
    kButtonNav,
    kButtonMap,
    kButtonBack,
    kButtonWheelPhone,
    kButtonWheelVoice,
    kButtonCount
};

class ButtonMap {
public:
    // No change: the button sends what it sends without the file (WHEEL_VOICE: nothing, it stays iDrive's).
    static const uint32_t kBuiltIn = 0;
    static const uint32_t kLongMinMs = 300, kLongMaxMs = 3000, kLongDefaultMs = 700, kVoiceLongMinMs = 1200;
    static const size_t kMaxFileBytes = 4096;

    ButtonMap() : longMs_(kLongDefaultMs), wheelLog_(false) {
        for (int i = 0; i < kButtonCount; ++i) {
            short_[i] = long_[i] = kBuiltIn;
        }
    }

    static const char* name(int button) {
        static const char* const kNames[kButtonCount] = {"COM",  "MEDIA",       "NAV",        "MAP",
                                                         "BACK", "WHEEL_PHONE", "WHEEL_VOICE"};
        return button >= 0 && button < kButtonCount ? kNames[button] : "?";
    }
    // The name of a long press, for the log and the key events.
    static const char* longName(int button) {
        static const char* const kNames[kButtonCount] = {"COM_LONG",  "MEDIA_LONG",       "NAV_LONG",        "MAP_LONG",
                                                         "BACK_LONG", "WHEEL_PHONE_LONG", "WHEEL_VOICE_LONG"};
        return button >= 0 && button < kButtonCount ? kNames[button] : "?";
    }
    // The button of a controller key as the decoder names it (CcsDecoder::slotName); -1 for MENU, OPTIONS, the tilt,
    // the push and anything else.
    static int ofController(const char* what) {
        for (int b = kButtonCom; what && b <= kButtonBack; ++b) {
            if (!strcmp(what, name(b))) {
                return b;
            }
        }
        return -1;
    }

    // An action's key; false when the word is not an action. "default" gives kBuiltIn.
    static bool actionKey(const char* word, uint32_t* key) {
        static const struct {
            const char* word;
            uint32_t key;
        } kActions[] = {
            {"default", kBuiltIn},        {"assistant", aa::AAK_SEARCH},        {"playpause", aa::AAK_MEDIA_PLAY_PAUSE},
            {"next", aa::AAK_MEDIA_NEXT}, {"previous", aa::AAK_MEDIA_PREVIOUS}, {"home", aa::AAK_HOME},
            {"back", aa::AAK_BACK},       {"nav", aa::AAK_NAVIGATION},          {"media", aa::AAK_MEDIA},
            {"phone", aa::AAK_TEL}};
        for (size_t i = 0; word && i < sizeof(kActions) / sizeof(kActions[0]); ++i) {
            if (sameWord(word, kActions[i].word)) {
                *key = kActions[i].key;
                return true;
            }
        }
        return false;
    }
    static const char* actionName(uint32_t key) {
        switch (key) {
            case kBuiltIn:
                return "default";
            case aa::AAK_SEARCH:
                return "assistant";
            case aa::AAK_MEDIA_PLAY_PAUSE:
                return "playpause";
            case aa::AAK_MEDIA_NEXT:
                return "next";
            case aa::AAK_MEDIA_PREVIOUS:
                return "previous";
            case aa::AAK_HOME:
                return "home";
            case aa::AAK_BACK:
                return "back";
            case aa::AAK_NAVIGATION:
                return "nav";
            case aa::AAK_MEDIA:
                return "media";
            case aa::AAK_TEL:
                return "phone";
            default:
                return "?";
        }
    }

    // The key a short press sends: the file's, else builtIn (the decoder's key; 0 for WHEEL_VOICE, left to iDrive).
    uint32_t shortKey(int button, uint32_t builtIn) const {
        return valid(button) && short_[button] != kBuiltIn ? short_[button] : builtIn;
    }
    // The key a long press sends; kBuiltIn: the button has no long press and acts on its press.
    uint32_t longKey(int button) const {
        if (!valid(button)) {
            return kBuiltIn;  // by value: a static const bound to a ?: operand needs a definition (GCC 4.7 link)
        }
        return long_[button];
    }
    bool hasLong(int button) const { return longKey(button) != kBuiltIn; }
    // The file gives this button something to send (the voice button is read only then).
    bool takes(int button) const { return valid(button) && (short_[button] != kBuiltIn || long_[button] != kBuiltIn); }
    uint32_t longMs() const { return longMs_; }
    // The hold that makes this button's press long. The voice button never before kVoiceLongMinMs: iDrive itself
    // takes a press as long after 1000 ms (TIMESPAN_LONG_PRESS in the unit's HMI KeyCodes.lua), and a shorter hold
    // would be long here but short for iDrive, which then opens its own voice dialog too.
    uint32_t longMsFor(int button) const {
        if (button == kButtonWheelVoice && longMs_ < kVoiceLongMinMs) {
            return kVoiceLongMinMs;
        }
        return longMs_;
    }
    // wheel-log = on: the wheel's other functions are read too, for the log only (evo_knob.hpp, kWheelObservedFkts).
    bool wheelLog() const { return wheelLog_; }
    bool empty() const {
        for (int i = 0; i < kButtonCount; ++i) {
            if (takes(i)) {
                return false;
            }
        }
        return true;
    }

    // The file's text. Returns how many settings were understood; *bad gets the number of the first line that was
    // not (0 when every line was), and that line changes nothing.
    int parse(const char* text, int* bad = nullptr) {
        int understood = 0, lineNo = 0;
        if (bad) {
            *bad = 0;
        }
        const char* p = text;
        while (p && *p) {
            const char* end = strchr(p, '\n');
            const size_t n = end ? static_cast<size_t>(end - p) : strlen(p);
            ++lineNo;
            char line[128];
            const int verdict = n < sizeof(line) ? parseLine(copy(line, p, n)) : -1;
            if (verdict > 0) {
                ++understood;
            } else if (verdict < 0 && bad && !*bad) {
                *bad = lineNo;
            }
            p = end ? end + 1 : nullptr;
        }
        return understood;
    }

    // The file, at most kMaxFileBytes. False when it is absent, unreadable or too long: the map stays as it was.
    bool load(const char* path, int* bad) {
        FILE* f = path ? fopen(path, "re") : nullptr;
        if (!f) {
            return false;
        }
        char text[kMaxFileBytes + 2];
        const size_t got = fread(text, 1, sizeof(text) - 1, f);
        const bool whole = !ferror(f) && got <= kMaxFileBytes;
        fclose(f);
        if (!whole) {
            return false;
        }
        text[got] = 0;
        parse(text, bad);
        return true;
    }

    // One line for the log: "COM.long=assistant MEDIA.long=playpause long-ms=700", or "no change".
    void describe(char* out, size_t room) const {
        if (!out || !room) {
            return;
        }
        out[0] = 0;
        size_t used = 0;
        for (int b = 0; b < kButtonCount; ++b) {
            if (short_[b] != kBuiltIn) {
                used = append(out, room, used, "%s=%s ", name(b), actionName(short_[b]));
            }
            if (long_[b] != kBuiltIn) {
                used = append(out, room, used, "%s.long=%s ", name(b), actionName(long_[b]));
            }
        }
        if (!used) {
            used = append(out, room, used, "no change ");
        }
        used = append(out, room, used, "long-ms=%u", static_cast<unsigned>(longMs_));
        if (wheelLog_) {
            append(out, room, used, " wheel-log=on");
        }
    }

private:
    static bool valid(int button) { return button >= 0 && button < kButtonCount; }
    static char lower(char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; }
    static bool sameWord(const char* a, const char* b) {
        for (; *a && *b; ++a, ++b) {
            if (lower(*a) != lower(*b)) {
                return false;
            }
        }
        return !*a && !*b;
    }
    static bool space(char c) { return c == ' ' || c == '\t' || c == '\r'; }
    static char* copy(char* to, const char* from, size_t n) {
        memcpy(to, from, n);
        to[n] = 0;
        return to;
    }
    static char* trim(char* s) {
        while (space(*s)) {
            ++s;
        }
        size_t n = strlen(s);
        while (n && space(s[n - 1])) {
            s[--n] = 0;
        }
        return s;
    }
    // Writes at out + used, never past room (cut short then); returns the new length.
    static size_t __attribute__((format(printf, 4, 5))) append(char* out, size_t room, size_t used, const char* fmt,
                                                               ...) {
        if (used + 1 >= room) {
            return used;
        }
        va_list ap;
        va_start(ap, fmt);
        const int n = vsnprintf(out + used, room - used, fmt, ap);
        va_end(ap);
        return n < 0 ? used : used + static_cast<size_t>(n) >= room ? room - 1 : used + static_cast<size_t>(n);
    }

    // 1 a setting, 0 a blank line or a comment, -1 not understood (nothing changed).
    int parseLine(char* line) {
        char* hash = strchr(line, '#');
        if (hash) {
            *hash = 0;
        }
        char* s = trim(line);
        if (!*s) {
            return 0;
        }
        char* eq = strchr(s, '=');
        if (!eq) {
            return -1;
        }
        *eq = 0;
        char* key = trim(s);
        char* value = trim(eq + 1);
        if (sameWord(key, "wheel-log")) {
            if (sameWord(value, "on") || sameWord(value, "off")) {
                wheelLog_ = sameWord(value, "on");
                return 1;
            }
            return -1;
        }
        if (sameWord(key, "long-ms")) {
            char* stop = nullptr;
            const unsigned long ms = strtoul(value, &stop, 10);
            if (!*value || !stop || *stop || ms < kLongMinMs || ms > kLongMaxMs) {
                return -1;
            }
            longMs_ = static_cast<uint32_t>(ms);
            return 1;
        }
        bool held = false;
        char* dot = strchr(key, '.');
        if (dot) {
            *dot = 0;
            if (!sameWord(dot + 1, "long")) {
                return -1;
            }
            held = true;
        }
        int button = -1;
        for (int b = 0; b < kButtonCount; ++b) {
            if (sameWord(key, name(b))) {
                button = b;
            }
        }
        uint32_t action = kBuiltIn;
        if (button < 0 || !actionKey(value, &action)) {
            return -1;
        }
        if (button == kButtonWheelVoice && !held && action != kBuiltIn) {
            return -1;  // a short voice press is iDrive's own voice dialog: both would start (see above)
        }
        (held ? long_ : short_)[button] = action;
        return 1;
    }

    uint32_t short_[kButtonCount], long_[kButtonCount];
    uint32_t longMs_;
    bool wheelLog_;
};

// One gesture at a time: a button with a long press, held until its release or until the long press is due.
class PressTimer {
public:
    PressTimer() : active_(false), fired_(false), button_(-1), shortKey_(0), at_(0) {}

    // The button went down at now; shortKey is what its release sends if it comes first (0: nothing).
    void press(int button, uint32_t shortKey, uint32_t now) {
        active_ = true;
        fired_ = false;
        button_ = button;
        shortKey_ = shortKey;
        at_ = now;
    }
    bool active() const { return active_; }
    bool fired() const { return fired_; }
    int button() const { return button_; }
    uint32_t shortKey() const { return shortKey_; }
    // True once, when the button has been held longMs (monotonic milliseconds, compared with wrap-around).
    bool due(uint32_t now, uint32_t longMs) {
        if (!active_ || fired_ || static_cast<uint32_t>(now - at_) < longMs) {
            return false;
        }
        fired_ = true;
        return true;
    }
    // The button came up: true when its short press is due (released before its long press). Any other button: false.
    bool release(int button) {
        if (!active_ || button != button_) {
            return false;
        }
        active_ = false;
        return !fired_;
    }
    // The picture left, a call started: neither press is sent.
    void cancel() { active_ = false; }

private:
    bool active_, fired_;
    int button_;
    uint32_t shortKey_, at_;
};

}  // namespace evo

#endif  // ENTRY_AAD_PLATFORM_BUTTON_MAP_HPP
