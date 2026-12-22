// Copyright (c) 2026 Jiraiya43
// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The steering wheel's voice key (hmiapp/voice_key.hpp) on a stand-in dispatcher: the event read where iDrive writes
// it, taken only with CHmiMFLControllerEvent's own vtable and the voice key, whatever its id in the group; one
// Assistant per short press that is the app's, never for a long one; iDrive's voice dialog listener found in a
// dispatcher laid out as iDrive's (a std::map of std::lists), set aside with Android Auto on screen and given back
// off screen, never registered twice, never touched when not listed; the dispatcher taken only with CHmiDispatcher's
// own vtable; the hook registered and given back as the skip hook's.
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include <list>
#include <map>
#include <vector>

#include "../hmiapp/media_key.hpp"
#include "../hmiapp/skip_hook.hpp"
#include "../hmiapp/voice_key.hpp"

#define CHECK(c)                                                 \
    do {                                                         \
        if (!(c)) {                                              \
            fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #c); \
            _exit(1);                                            \
        }                                                        \
    } while (0)

namespace {

namespace A = evo::app;

// Stand-ins: CHmiMFLControllerEvent's vtable (its address point) and another event class's.
const void* g_mflVtable[4];
const void* g_otherVtable[4];

// An event as CHmiMFLControllerEvent::send lays it out: vptr, dispatch key at +4, key at +0x18, pressed at +0x1c, the
// long press at +0x24.
struct Event {
    uint8_t bytes[0x28];
};
Event mfl(const void* vptr, uint32_t dispatch, uint32_t key, bool down, bool held) {
    Event e;
    memset(e.bytes, 0, sizeof(e.bytes));
    const uint32_t word = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(vptr));  // 4 bytes, as on the car's ARM
    memcpy(e.bytes, &word, sizeof(word));
    memcpy(e.bytes + 4, &dispatch, sizeof(dispatch));
    memcpy(e.bytes + A::kMflKeyOffset, &key, sizeof(key));
    e.bytes[A::kMflDownOffset] = down ? 1 : 0;
    e.bytes[A::kMflLongOffset] = held ? 1 : 0;
    return e;
}

// iDrive's CHmiDispatcher as its code reads it: its vptr, then the listeners by dispatch key.
struct Entry {
    uint32_t key;
    void* target;
    uintptr_t function;
    intptr_t adjustment;
};
struct Dispatcher {
    void* vptr;
    std::map<uint32_t, std::list<Entry>> listeners;
};

const uint16_t kGroup = 0x0077;
const uint32_t kKey = 0x0077FFFF;  // the group, every id: the app's and iDrive's dialog's

struct Call {
    void* target;
    uintptr_t function;
    intptr_t adjustment;
    unsigned group, id;
};

// The hook's own registration, recorded only.
std::vector<Call> g_registered, g_removed;
void doRegister(void*, void* target, uintptr_t function, intptr_t adjustment, unsigned group, unsigned id) {
    Call c = {target, function, adjustment, group, id};
    g_registered.push_back(c);
}
void doUnregister(void*, void* target, uintptr_t function, intptr_t adjustment, unsigned group, unsigned id) {
    Call c = {target, function, adjustment, group, id};
    g_removed.push_back(c);
}

// The dialog listener's, on the stand-in dispatcher (the unit is the dispatcher here): recorded and applied.
std::vector<Call> g_dialogAdded, g_dialogTaken;
void dialogRegister(void* unit, void* target, uintptr_t function, intptr_t adjustment, unsigned group, unsigned id) {
    Call c = {target, function, adjustment, group, id};
    g_dialogAdded.push_back(c);
    Entry e = {static_cast<uint32_t>(group << 16 | id), target, function, adjustment};
    static_cast<Dispatcher*>(unit)->listeners[e.key].push_back(e);
}
void dialogUnregister(void* unit, void* target, uintptr_t function, intptr_t adjustment, unsigned group, unsigned id) {
    Call c = {target, function, adjustment, group, id};
    g_dialogTaken.push_back(c);
    std::list<Entry>& l = static_cast<Dispatcher*>(unit)->listeners[static_cast<uint32_t>(group << 16 | id)];
    for (std::list<Entry>::iterator i = l.begin(); i != l.end(); ++i) {
        if (i->target == target && i->function == function && i->adjustment == adjustment) {
            l.erase(i);
            return;
        }
    }
}

void deliver(const Call& c, const Event& e) {
    void (*fn)(void*, const void*) = nullptr;
    memcpy(&fn, &c.function, sizeof(fn));
    fn(c.target, e.bytes);
}

void decode() {
    const uint32_t key = A::skipEventKey(kGroup);
    A::mflEventVptr() = nullptr;
    Event e = mfl(g_mflVtable, 0x0077FFFF, A::kMflVoiceKey, true, false);
    CHECK(A::voiceKeyEvent(e.bytes, key) == -1);  // not armed: no vtable to compare with
    A::mflEventVptr() = g_mflVtable;
    CHECK(A::voiceKeyEvent(e.bytes, key) == A::kVoiceDown);
    e = mfl(g_mflVtable, 0x00770012, A::kMflVoiceKey, true, true);  // another id of the group: the same
    CHECK(A::voiceKeyEvent(e.bytes, key) == A::kVoiceLong);
    e = mfl(g_mflVtable, 0x0077FFFF, A::kMflVoiceKey, false, true);
    CHECK(A::voiceKeyEvent(e.bytes, key) == A::kVoiceLongUp);
    e = mfl(g_mflVtable, 0x0077FFFF, A::kMflVoiceKey, false, false);
    CHECK(A::voiceKeyEvent(e.bytes, key) == A::kVoiceUp);
    e = mfl(g_otherVtable, 0x0077FFFF, A::kMflVoiceKey, true, true);  // another class of event
    CHECK(A::voiceKeyEvent(e.bytes, key) == -1);
    e = mfl(g_mflVtable, 0x0078FFFF, A::kMflVoiceKey, true, true);  // another group
    CHECK(A::voiceKeyEvent(e.bytes, key) == -1);
    e = mfl(g_mflVtable, 0x0077FFFF, 0x38, true, true);  // another key of the wheel (the roller's push)
    CHECK(A::voiceKeyEvent(e.bytes, key) == -1);
    CHECK(A::voiceKeyEvent(nullptr, key) == -1);
    CHECK(!strcmp(A::voiceKeyEventName(A::kVoiceLong), "held") && !strcmp(A::voiceKeyEventName(-1), "?"));
}

// The Assistant at the release of a short press that is the app's; a long press, or a press left to iDrive, never.
void presses() {
    struct Step {
        int event;
        bool ours;  // read at kVoiceDown only
    };
    struct Case {
        std::vector<Step> steps;
        unsigned asked;
    };
    const Case cases[] = {
        {{{A::kVoiceDown, true}, {A::kVoiceUp, false}}, 1},                            // a short press, the app's
        {{{A::kVoiceDown, false}, {A::kVoiceUp, true}}, 0},                            // a short press, iDrive's
        {{{A::kVoiceDown, true}, {A::kVoiceLong, true}, {A::kVoiceLongUp, true}}, 0},  // held: iDrive's
        {{{A::kVoiceDown, true}, {A::kVoiceLongUp, true}}, 0},                         // marked only at its release
        {{{A::kVoiceUp, true}}, 0},                                                    // a release without a press
        {{{A::kVoiceDown, true}, {A::kVoiceUp, true}, {A::kVoiceUp, true}}, 1},        // one release per press
        {{{A::kVoiceDown, true}, {A::kVoiceUp, true}, {A::kVoiceDown, true}, {A::kVoiceUp, true}}, 2},  // two presses
        {{{A::kVoiceDown, true}, {-1, false}, {A::kVoiceUp, false}}, 1},  // other events: nothing
    };
    for (const Case& c : cases) {
        A::VoiceKeyPress p;
        unsigned asked = 0;
        for (const Step& s : c.steps) {
            asked += p.onEvent(s.event, s.ours) ? 1 : 0;
        }
        CHECK(asked == c.asked);
    }
}

// The lookup on a dispatcher laid out by this machine's std::map and std::list, as iDrive's is on the car's.
void lookup() {
    int dialog = 0, other = 0;
    const uintptr_t fn = 0x02ffc1c5, otherFn = 0x02ffc089;
    Dispatcher d;
    d.vptr = nullptr;
    CHECK(!A::dispatcherListens(&d, kKey, &dialog, fn));  // empty
    // Many keys around it, for a tree of some depth on both sides.
    for (uint32_t k = 1; k < 200; ++k) {
        Entry e = {k << 16 | 0xFFFF, &other, otherFn, 0};
        if (e.key != kKey) {
            d.listeners[e.key].push_back(e);
        }
    }
    CHECK(!A::dispatcherListens(&d, kKey, &dialog, fn));  // not under its key
    Entry app = {kKey, &other, 0x1235, 0};
    Entry it = {kKey, &dialog, fn, 0};
    d.listeners[kKey].push_back(app);
    d.listeners[kKey].push_back(it);
    CHECK(A::dispatcherListens(&d, kKey, &dialog, fn));
    CHECK(!A::dispatcherListens(&d, kKey, &other, fn));        // another target
    CHECK(!A::dispatcherListens(&d, kKey, &dialog, otherFn));  // another function
    CHECK(!A::dispatcherListens(&d, 0x0078FFFF, &dialog, fn));
    CHECK(!A::dispatcherListens(nullptr, kKey, &dialog, fn) && !A::dispatcherListens(&d, kKey, nullptr, fn) &&
          !A::dispatcherListens(&d, kKey, &dialog, 0));
    d.listeners[kKey].back().adjustment = 2;  // a virtual function's adjustment: not iDrive's dialog's
    CHECK(!A::dispatcherListens(&d, kKey, &dialog, fn));
    d.listeners[kKey].back().adjustment = 0;
    CHECK(A::dispatcherListens(&d, 0x0001FFFF, &other, otherFn) &&
          A::dispatcherListens(&d, 0x00C7FFFF, &other, otherFn));
}

// Set aside with Android Auto on screen, given back off screen; never registered twice, never touched when not
// listed.
void dialog() {
    int first = 0, second = 0;
    void* instance = &first;  // the singleton's pointer
    const uintptr_t fn = 0x02ffc1c5;
    Dispatcher d;
    d.vptr = nullptr;
    Entry it = {kKey, &first, fn, 0};
    d.listeners[kKey].push_back(it);

    A::DialogKeyListener none;
    CHECK(none.onPress(true) == A::kDialogNotSet && !A::dialogReleaseIsOurs(A::kDialogNotSet));
    CHECK(!none.set(&d, &dialogRegister, &dialogUnregister, &d, kGroup, &instance, 0));  // no function: not set
    CHECK(none.onPress(true) == A::kDialogNotSet);

    A::DialogKeyListener l;
    CHECK(l.set(&d, &dialogRegister, &dialogUnregister, &d, kGroup, &instance, fn));
    CHECK(l.onPress(false) == A::kDialogLeft && g_dialogTaken.empty() && g_dialogAdded.empty());
    CHECK(l.onPress(true) == A::kDialogSetAside && l.aside());
    CHECK(g_dialogTaken.size() == 1 && g_dialogTaken[0].target == &first && g_dialogTaken[0].function == fn &&
          g_dialogTaken[0].adjustment == 0 && g_dialogTaken[0].group == kGroup &&
          g_dialogTaken[0].id == A::kAnyEventId);
    CHECK(!A::dispatcherListens(&d, kKey, &first, fn));
    CHECK(l.onPress(true) == A::kDialogAside && g_dialogTaken.size() == 1);  // still off: nothing more
    CHECK(A::dialogReleaseIsOurs(A::kDialogSetAside) && A::dialogReleaseIsOurs(A::kDialogAside));
    CHECK(l.onPress(false) == A::kDialogGivenBack && !l.aside());
    CHECK(g_dialogAdded.size() == 1 && g_dialogAdded[0].target == &first && g_dialogAdded[0].function == fn &&
          g_dialogAdded[0].group == kGroup && g_dialogAdded[0].id == A::kAnyEventId);
    CHECK(A::dispatcherListens(&d, kKey, &first, fn));
    CHECK(l.onPress(false) == A::kDialogLeft && g_dialogAdded.size() == 1);
    CHECK(!A::dialogReleaseIsOurs(A::kDialogGivenBack) && !A::dialogReleaseIsOurs(A::kDialogLeft));

    // iDrive registers it again on its own while it is aside: taken off again on screen, not added twice off screen.
    CHECK(l.onPress(true) == A::kDialogSetAside && g_dialogTaken.size() == 2);
    d.listeners[kKey].push_back(it);
    CHECK(l.onPress(true) == A::kDialogSetAside && g_dialogTaken.size() == 3);
    d.listeners[kKey].push_back(it);
    CHECK(l.onPress(false) == A::kDialogLeft && g_dialogAdded.size() == 1 && !l.aside());
    CHECK(A::dispatcherListens(&d, kKey, &first, fn));

    // Another singleton meanwhile: the old one is never registered again.
    CHECK(l.onPress(true) == A::kDialogSetAside);
    instance = &second;
    CHECK(l.onPress(true) == A::kDialogNotFound);  // the new one is not listed: the key is iDrive's
    CHECK(l.onPress(false) == A::kDialogLeft && g_dialogAdded.size() == 1 && !l.aside());
    instance = nullptr;  // none at all
    CHECK(l.onPress(true) == A::kDialogNotFound && l.onPress(false) == A::kDialogLeft);

    // Not on this dispatcher (registered on another proc unit): left to iDrive, untouched.
    Dispatcher elsewhere;
    elsewhere.vptr = nullptr;
    instance = &first;
    A::DialogKeyListener e;
    CHECK(e.set(&elsewhere, &dialogRegister, &dialogUnregister, &elsewhere, kGroup, &instance, fn));
    const size_t taken = g_dialogTaken.size();
    CHECK(e.onPress(true) == A::kDialogNotFound && e.onPress(false) == A::kDialogLeft);
    CHECK(g_dialogTaken.size() == taken && g_dialogAdded.size() == 1);
    CHECK(strstr(A::dialogAtPressName(A::kDialogSetAside), "set aside") && !strcmp(A::dialogAtPressName(9), "?"));
}

// The dispatcher taken only with CHmiDispatcher's own vptr, its vtable's address point (past the offset to top and the
// type info); another class, or memory that is no dispatcher, never.
void* g_dispatcherVtable[4];
void dispatcherClass() {
    const void* const vptr = &g_dispatcherVtable[2];
    Dispatcher d;
    d.vptr = &g_dispatcherVtable[2];
    CHECK(A::isDispatcher(&d, vptr));
    d.vptr = &g_dispatcherVtable[0];  // its vtable, but not its address point
    CHECK(!A::isDispatcher(&d, vptr));
    d.vptr = &g_otherVtable[2];  // another class
    CHECK(!A::isDispatcher(&d, vptr));
    d.vptr = nullptr;
    CHECK(!A::isDispatcher(&d, vptr));
    d.vptr = &g_dispatcherVtable[2];
    CHECK(!A::isDispatcher(nullptr, vptr) && !A::isDispatcher(&d, nullptr));
}

// The hook with the voice key's decode, the dialog set aside at the press: registered on the group like the skip
// hook, every id; each event of the voice key handed over, nothing else; given back once.
std::vector<int> g_events;
A::VoiceKeyPress g_press;
A::DialogKeyListener g_dialog;
bool g_onScreen = false;
unsigned g_asked = 0;
void onVoice(int event) {
    g_events.push_back(event);
    const int atPress = event == A::kVoiceDown ? g_dialog.onPress(g_onScreen) : -1;
    g_asked += g_press.onEvent(event, A::dialogReleaseIsOurs(atPress)) ? 1 : 0;
}

void hook() {
    A::mflEventVptr() = g_mflVtable;
    int target = 0;
    void* instance = &target;
    Dispatcher d;
    d.vptr = nullptr;
    Entry it = {kKey, &target, 0x02ffc1c5, 0};
    d.listeners[kKey].push_back(it);
    CHECK(g_dialog.set(&d, &dialogRegister, &dialogUnregister, &d, kGroup, &instance, it.function));

    A::SkipHook h;
    int unit = 0;
    CHECK(h.arm(&unit, &doRegister, &doUnregister, kGroup, &onVoice, &A::voiceKeyEvent));
    CHECK(g_registered.size() == 1 && g_registered[0].group == kGroup && g_registered[0].id == A::kAnyEventId &&
          g_registered[0].target == &h);
    const Call& c = g_registered[0];
    // Off screen: a short press is iDrive's.
    deliver(c, mfl(g_mflVtable, 0x0077FFFF, A::kMflVoiceKey, true, false));
    deliver(c, mfl(g_mflVtable, 0x0077FFFF, A::kMflVoiceKey, false, false));
    CHECK(g_asked == 0 && A::dispatcherListens(&d, kKey, &target, it.function));
    // On screen: a short press is the app's; a long one iDrive's; other keys and classes never handed over.
    g_onScreen = true;
    deliver(c, mfl(g_mflVtable, 0x0077FFFF, A::kMflVoiceKey, true, false));
    CHECK(!A::dispatcherListens(&d, kKey, &target, it.function));
    deliver(c, mfl(g_mflVtable, 0x0077FFFF, 0x38, false, false));               // another key: not handed over
    deliver(c, mfl(g_otherVtable, 0x0077FFFF, A::kMflVoiceKey, false, false));  // another class: likewise
    deliver(c, mfl(g_mflVtable, 0x0077FFFF, A::kMflVoiceKey, false, false));
    CHECK(g_asked == 1);
    deliver(c, mfl(g_mflVtable, 0x0077FFFF, A::kMflVoiceKey, true, false));
    deliver(c, mfl(g_mflVtable, 0x0077FFFF, A::kMflVoiceKey, true, true));
    deliver(c, mfl(g_mflVtable, 0x0077FFFF, A::kMflVoiceKey, false, true));
    CHECK(g_asked == 1);
    // Off screen again: given back at the press, the release iDrive's.
    g_onScreen = false;
    deliver(c, mfl(g_mflVtable, 0x0077FFFF, A::kMflVoiceKey, true, false));
    CHECK(A::dispatcherListens(&d, kKey, &target, it.function));
    deliver(c, mfl(g_mflVtable, 0x0077FFFF, A::kMflVoiceKey, false, false));
    CHECK(g_asked == 1);
    CHECK(g_events == std::vector<int>({A::kVoiceDown, A::kVoiceUp, A::kVoiceDown, A::kVoiceUp, A::kVoiceDown,
                                        A::kVoiceLong, A::kVoiceLongUp, A::kVoiceDown, A::kVoiceUp}));
    CHECK(h.disarm() && !h.disarm());
    CHECK(g_removed.size() == 1 && g_removed[0].group == kGroup && g_removed[0].function == c.function);
}

}  // namespace

int main() {
    decode();
    presses();
    lookup();
    dialog();
    dispatcherClass();
    hook();
    // MEDIA key hook: codes 4, 5, 15 marked long only when Android Auto is on screen.
    {
        static bool s_onScreen = false;
        struct OnScreen {
            static bool get() { return s_onScreen; }
        };
        A::controllerEventVptr() = g_mflVtable;
        A::mediaKeyOnScreen() = &OnScreen::get;
        const uint32_t codes[] = {4, 5, 15};
        for (size_t i = 0; i < 3; ++i) {
            Event ev = mfl(g_mflVtable, kKey, codes[i], true, false);
            s_onScreen = false;
            CHECK(A::mediaKeyEvent(ev.bytes, kKey) == static_cast<int>(codes[i]));
            CHECK(ev.bytes[A::kMflLongOffset] == 0);
            s_onScreen = true;
            CHECK(A::mediaKeyEvent(ev.bytes, kKey) == static_cast<int>(codes[i] | 0x100u));
            CHECK(ev.bytes[A::kMflLongOffset] == 1);
            Event rel = mfl(g_mflVtable, kKey, codes[i], false, false);
            CHECK(A::mediaKeyEvent(rel.bytes, kKey) == -1 && rel.bytes[A::kMflLongOffset] == 0);
            Event lng = mfl(g_mflVtable, kKey, codes[i], true, true);
            CHECK(A::mediaKeyEvent(lng.bytes, kKey) == -1);
        }
        Event other = mfl(g_mflVtable, kKey, 1, true, false);
        CHECK(A::mediaKeyEvent(other.bytes, kKey) == -1 && other.bytes[A::kMflLongOffset] == 0);
        Event wrongVptr = mfl(g_otherVtable, kKey, 4, true, false);
        CHECK(A::mediaKeyEvent(wrongVptr.bytes, kKey) == -1 && wrongVptr.bytes[A::kMflLongOffset] == 0);
    }
    puts(
        "PASS voice key: the steering wheel's voice key read where iDrive writes it, with its event class's own vtable "
        "and any id of the group; the Assistant at a short press with Android Auto on screen, iDrive's voice dialog "
        "set aside then and given back off screen, found in a dispatcher laid out as iDrive's and taken only with its "
        "class's own vtable, never registered twice; a long press iDrive's");
    return 0;
}
