// Copyright (c) 2026 Jiraiya43
// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The steering wheel's voice key, pressed while Android Auto is on screen: the phone's Assistant, as BMW's CarPlay
// does with Siri. Heard by the app the way it hears iDrive's skip decision
// (skip_hook.hpp). Pure; tests/test_voice_key.cpp.
//
// What the car's files show (HmiMain3D, libhmicom and libhmibase of software 202111011321):
//   - The steering wheel's keys reach iDrive as CHmiMFLControllerEvent (CHmiControlElementsMFLController::
//     sendMFLControllerEvent, CHmiMFLControllerEvent::send(key, pressed, int, long press)): the key at +0x18, pressed
//     at +0x1c, the long press at +0x24 (CarLifeVoiceRecognition::onMFLEvent reads them there). The voice key is 0x3a:
//     its press, then the same press marked long after 750 ms if still held, then its release, marked long or not.
//   - iDrive's voice dialog hears them with Speech::CDevControllerInteraction::onMFLControllerEvent, a listener of the
//     group like the app's (id 0xFFFF, adjustment 0), registered by CDevControllerInteraction::init on its singleton
//     (TDeviceSingleton<...>::s_pInstance). It acts on the voice key's release only, and a short one only:
//     DialogManager::onKeyPressedDelegate starts the dialog then, and ignores a long one by design ("PTT pressed.
//     Ignoring because of long press!"). The long press is BMW's own other use: CDevA4AVoiceSession starts the
//     phone's voice recognition over Bluetooth.
//   - BMW's CarPlay takes the short press itself, its screen in front, and starts Siri.
//   - The dispatcher (CHmiDispatcher, at +0xCC in CHmiProcUnit) runs each listener under the proc unit's mutex, the
//     one registration and removal take too, and that mutex is recursive (COSMutex: PTHREAD_MUTEX_RECURSIVE). A
//     listener taken off while an event of its key is being dispatched is skipped for the rest of it and removed once
//     it is over (_removeListener_nolock, _delegateEvent, _dispatch); one added then is appended, and called.
// So, with Android Auto on screen, the app takes iDrive's dialog listener off its proc unit's dispatcher at the voice
// key's press, which that listener ignores: the release that would start the dialog never reaches it, and a short
// release asks the service for the Assistant (the phone's key 84, SEARCH, which the description already declares).
// The listener is given back at the first press with Android Auto off screen, before the release it acts on: the voice
// key is then iDrive's again. Only a listener the dispatcher lists, read under that mutex from inside the app's own
// listener, is taken off; one not found leaves the key to iDrive. The long press stays iDrive's. The event is taken for
// one of these only with CHmiMFLControllerEvent's own vtable.
#ifndef ENTRY_AAD_HMIAPP_VOICE_KEY_HPP
#define ENTRY_AAD_HMIAPP_VOICE_KEY_HPP

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "skip_hook.hpp"

namespace evo {
namespace app {

const size_t kMflKeyOffset = 0x18;   // CHmiMFLControllerEvent: the key
const size_t kMflDownOffset = 0x1c;  // pressed (1) or released (0)
const size_t kMflLongOffset = 0x24;  // a long press
const uint32_t kMflVoiceKey = 0x3a;  // the steering wheel's voice key (MFL_PTT)

// What one event of the voice key says.
enum VoiceKeyEvent { kVoiceDown = 1, kVoiceLong = 2, kVoiceLongUp = 3, kVoiceUp = 4 };

// The vptr a CHmiMFLControllerEvent carries (its vtable's address point), set once the hook is armed; null: no event
// is taken.
inline const void*& mflEventVptr() {
    static const void* vptr = nullptr;
    return vptr;
}

// The event handed to the listener, as one of VoiceKeyEvent; -1 for another kind of event, another group or another
// key. key: the group's dispatch key (skip_hook.hpp's skipEventKey); only its group is compared, the id may be any.
inline int voiceKeyEvent(const void* event, uint32_t key) {
    if (!event || !mflEventVptr()) {
        return -1;
    }
    // The event's first word, its vptr on the car's 32-bit ARM (the dispatch key follows at +4).
    uint32_t vptr = 0;
    memcpy(&vptr, event, sizeof(vptr));
    if (vptr != static_cast<uint32_t>(reinterpret_cast<uintptr_t>(mflEventVptr()))) {
        return -1;
    }
    const char* e = static_cast<const char*>(event);
    uint32_t dispatch = 0, code = 0;
    memcpy(&dispatch, e + 4, sizeof(dispatch));
    memcpy(&code, e + kMflKeyOffset, sizeof(code));
    if ((dispatch >> 16) != (key >> 16) || code != kMflVoiceKey) {
        return -1;
    }
    const bool down = e[kMflDownOffset] != 0, held = e[kMflLongOffset] != 0;
    return down ? (held ? kVoiceLong : kVoiceDown) : (held ? kVoiceLongUp : kVoiceUp);
}

inline const char* voiceKeyEventName(int event) {
    switch (event) {
        case kVoiceDown:
            return "pressed";
        case kVoiceLong:
            return "held";
        case kVoiceLongUp:
            return "released after a long press";
        case kVoiceUp:
            return "released";
        default:
            return "?";
    }
}

// One press of the voice key: true at the release of a short press that is the app's (said at its press); a long
// press, or a press left to iDrive, never.
class VoiceKeyPress {
public:
    VoiceKeyPress() : ours_(false) {}
    // ours: read at kVoiceDown only.
    bool onEvent(int event, bool ours) {
        switch (event) {
            case kVoiceDown:
                ours_ = ours;  // a new press
                return false;
            case kVoiceUp: {
                const bool ask = ours_;
                ours_ = false;
                return ask;
            }
            case kVoiceLong:
            case kVoiceLongUp:
                ours_ = false;  // a long press: iDrive's
                return false;
            default:
                return false;
        }
    }

private:
    bool ours_;
};

// ---- iDrive's voice dialog listener, set aside while Android Auto is on screen --------------------------------------

// The newest iDrive software (first word of /etc/version, a date and time in twelve digits) on which taking the
// listener off froze iDrive: an F22 on 201811150004, at the press of the voice key with Android Auto on screen, twice,
// iDrive restarted by hand each time. The removal returns on 202111011321 (a G20, pressed for days). Why is not
// known: that iDrive's own code may not let a listener go from inside the dispatch of its event.
const char kDialogAsideFroze[] = "201811150004";

// Whether iDrive's voice dialog may be set aside on that iDrive software: one later than the software that froze.
// On that one, on an older one and on a version that does not read as twelve digits, the key stays iDrive's: the app
// hears it and calls nothing of iDrive's dispatcher.
inline bool dialogAsideAllowed(const char* version) {
    if (!version) {
        return false;
    }
    const size_t digits = strspn(version, "0123456789");
    if (digits != sizeof(kDialogAsideFroze) - 1 || strcspn(version, " \t\r\n") != digits) {
        return false;
    }
    return strncmp(version, kDialogAsideFroze, digits) > 0;
}

const size_t kProcUnitDispatcherOffset = 0xcc;  // CHmiProcUnit: its CHmiDispatcher (dispatch, doRegisterEvent)

template <typename T>
inline T loadAt(const void* base, size_t offset) {
    T value;
    memcpy(&value, static_cast<const char*>(base) + offset, sizeof(value));
    return value;
}

// Whether that CHmiDispatcher lists that listener for that dispatch key (adjustment 0). Read only, bounded; from
// inside one of its listeners only (its proc unit's mutex held). As its own code reads it: its vptr, then a
// std::map<unsigned, std::list<entry>> by dispatch key, an entry being {key, target, function, adjustment}. With P the
// size of a pointer: the tree's root at 3P; a node's left child at 2P, its right at 3P, its key at 4P, its list at 5P;
// a list node's next at 0, its entry at 2P (on the car, 4 bytes: the root at +0xC, the list at +0x14).
inline bool dispatcherListens(const void* dispatcher, uint32_t key, const void* target, uintptr_t function) {
    const size_t p = sizeof(void*);
    if (!dispatcher || !target || !function) {
        return false;
    }
    const char* node = loadAt<const char*>(dispatcher, 3 * p);
    for (unsigned depth = 0; node && depth < 64; ++depth) {
        const uint32_t k = loadAt<uint32_t>(node, 4 * p);
        if (k == key) {
            const char* const head = node + 5 * p;
            const char* entry = loadAt<const char*>(head, 0);
            for (unsigned n = 0; entry && entry != head && n < 256; ++n) {
                if (loadAt<uint32_t>(entry, 2 * p) == key && loadAt<const void*>(entry, 3 * p) == target &&
                    loadAt<uintptr_t>(entry, 4 * p) == function && loadAt<intptr_t>(entry, 5 * p) == 0) {
                    return true;
                }
                entry = loadAt<const char*>(entry, 0);
            }
            return false;
        }
        node = loadAt<const char*>(node, key < k ? 2 * p : 3 * p);
    }
    return false;
}

// What a press of the voice key did with iDrive's dialog listener.
enum DialogAtPress {
    kDialogNotSet = 0,     // nothing to do it with (not found when the hook was armed): the key is iDrive's
    kDialogSetAside = 1,   // Android Auto on screen: taken off now, the release is the app's
    kDialogAside = 2,      // Android Auto on screen: already off, the release is the app's
    kDialogNotFound = 3,   // Android Auto on screen, but the dispatcher does not list it: the key is iDrive's
    kDialogGivenBack = 4,  // Android Auto off screen: given back now, the release is iDrive's
    kDialogLeft = 5,       // Android Auto off screen: in place, the release is iDrive's
};

inline bool dialogReleaseIsOurs(int atPress) {
    return atPress == kDialogSetAside || atPress == kDialogAside;
}

inline const char* dialogAtPressName(int atPress) {
    switch (atPress) {
        case kDialogNotSet:
            return "iDrive's voice dialog not known: left to it";
        case kDialogSetAside:
            return "Android Auto on screen: iDrive's voice dialog set aside, a short press asks for the Assistant";
        case kDialogAside:
            return "Android Auto on screen: a short press asks for the Assistant";
        case kDialogNotFound:
            return "Android Auto on screen, but iDrive's voice dialog not listed on this proc unit: left to it";
        case kDialogGivenBack:
            return "Android Auto off screen: iDrive's voice dialog given back";
        case kDialogLeft:
            return "Android Auto off screen: left to iDrive's voice dialog";
        default:
            return "?";
    }
}

// iDrive's voice dialog listener (its target read from the singleton's pointer at each press, its function), taken off
// and given back on the app's proc unit. onPress runs on iDrive's thread, inside the dispatch of the voice key's
// press, from the app's own listener: one thread, the dispatcher's mutex held.
class DialogKeyListener {
public:
    DialogKeyListener()
        : unit_(nullptr),
          reg_(nullptr),
          unreg_(nullptr),
          dispatcher_(nullptr),
          group_(0),
          instance_(nullptr),
          function_(0),
          aside_(nullptr) {}

    // Once, when the hook is armed: false when an argument is missing (the key then stays iDrive's).
    bool set(void* unit, EventListenerFn reg, EventListenerFn unreg, const void* dispatcher, uint16_t group,
             void* const* instance, uintptr_t function) {
        if (!unit || !reg || !unreg || !dispatcher || !group || !instance || !function) {
            return false;
        }
        unit_ = unit;
        reg_ = reg;
        unreg_ = unreg;
        dispatcher_ = dispatcher;
        group_ = group;
        instance_ = instance;
        function_ = function;
        return true;
    }

    // At each press of the voice key (kVoiceDown): one of DialogAtPress.
    int onPress(bool aaOnScreen) {
        if (!unit_) {
            return kDialogNotSet;
        }
        void* const target = *instance_;
        const uint32_t key = skipEventKey(group_);
        const bool listed = dispatcherListens(dispatcher_, key, target, function_);
        if (aaOnScreen) {
            if (listed) {
                unreg_(unit_, target, function_, 0, group_, kAnyEventId);  // effective for the rest of this event
                aside_ = target;
                return kDialogSetAside;
            }
            return aside_ && aside_ == target ? kDialogAside : kDialogNotFound;
        }
        int result = kDialogLeft;
        if (aside_ && aside_ == target && !listed) {
            reg_(unit_, target, function_, 0, group_, kAnyEventId);  // appended: hears this press, which it ignores
            result = kDialogGivenBack;
        }
        aside_ = nullptr;
        return result;
    }

    // Whether it is off the dispatcher by the app's doing.
    bool aside() const { return aside_ != nullptr; }

private:
    DialogKeyListener(const DialogKeyListener&);
    DialogKeyListener& operator=(const DialogKeyListener&);
    void* unit_;
    EventListenerFn reg_;
    EventListenerFn unreg_;
    const void* dispatcher_;
    uint16_t group_;
    void* const* instance_;
    uintptr_t function_;
    void* aside_;  // the target taken off, until given back
};

}  // namespace app
}  // namespace evo

#endif  // ENTRY_AAD_HMIAPP_VOICE_KEY_HPP
