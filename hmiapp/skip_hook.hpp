// Copyright (c) 2026 Jiraiya43
// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// iDrive's own skip decision, heard by the app (experimental, contract::kSkipHook): a listener of HmiMain3D's
// CHmiSkipEvent on iDrive's event dispatcher, registered and given back as iDrive's own listeners are.

// What the car's files show (HmiMain3D and libhmicom of software 202111011321):
//   - iDrive's skip service posts a CHmiSkipEvent for each skip it decides, whatever the input: the wheel's rocker
//     (CEntSkipService::searchUp / searchDown, on its release), the centre console's buttons, the cluster's list (its
//     CHmiSendSkipEvent ends in CEntSkipService::sendSkip). The event (CHmiSkipEvent::createEvent, 0x20 bytes) holds
//     its dispatch key at +4, group << 16 | 0xFFFF, and IEntSkipService::REASON at +0x18: 1 next, 2 previous, 3 and 4
//     the long pushes (seeking), 5 their end (CEntSkipService::skip reads it there).
//   - A listener is added with the thread's IHmiProcUnit (getHmiProcUnit(), libhmicom), vtable slot 9,
//     doRegisterEvent(target, method, group, id), and taken off with slot 10, doUnregisterEvent, same arguments
//     (CEntSkipService::init registers its own so, id 0xFFFF: every event of the group). The method is a pointer to
//     member {function, adjustment}, in r2 and r3; group and id on the stack. The dispatcher calls function(target,
//     event) when the adjustment is 0 (CHmiDispatcher::_delegateEvent), on the proc unit's thread, under the proc
//     unit's mutex, which registration and removal take too (recursive): once doUnregisterEvent has returned, the
//     handler is neither running nor called again; a removal from inside the handler is deferred by the dispatcher.
//   - HmiMain3D calls the app's destroy before it unloads the library (CAppManager::shutdown: destroy, then free).
// The registration and removal themselves (finding the proc unit and checking its vtable) are in idrive_coding.cpp,
// with iDrive's other lookups; this holds the hook's state and its handler, tested on the PC
// (tests/test_skip_hook.cpp).
#ifndef ENTRY_AAD_HMIAPP_SKIP_HOOK_HPP
#define ENTRY_AAD_HMIAPP_SKIP_HOOK_HPP

#include <pthread.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

namespace evo {
namespace app {

const size_t kEventKeyOffset = 4;       // CHmiEvent: its dispatch key
const size_t kSkipReasonOffset = 0x18;  // CHmiSkipEvent: the REASON
const size_t kSkipEventSize = 0x20;
const unsigned kAnyEventId = 0xFFFF;
const int kSkipNext = 1, kSkipPrevious = 2;

inline uint32_t skipEventKey(uint16_t group) {
    return static_cast<uint32_t>(group) << 16 | kAnyEventId;
}

// The reason of an event handed to the listener; -1 for another event (another key) or a reason out of 1..5.
inline int skipReason(const void* event, uint32_t key) {
    if (!event) {
        return -1;
    }
    uint32_t k = 0, reason = 0;
    memcpy(&k, static_cast<const char*>(event) + kEventKeyOffset, sizeof(k));
    if (k != key) {
        return -1;
    }
    memcpy(&reason, static_cast<const char*>(event) + kSkipReasonOffset, sizeof(reason));
    return reason >= 1 && reason <= 5 ? static_cast<int>(reason) : -1;
}

// The control message for the service (platform/evo_control.hpp): "skip next", "skip prev"; null for the long pushes.
inline const char* skipMessage(int reason) {
    return reason == kSkipNext ? "skip next" : reason == kSkipPrevious ? "skip prev" : nullptr;
}

// doRegisterEvent / doUnregisterEvent as called: the proc unit (this), the target, the method's function and
// adjustment, the group and the id.
typedef void (*EventListenerFn)(void* procUnit, void* target, uintptr_t function, intptr_t adjustment, unsigned group,
                                unsigned id);
typedef void (*SkipCallback)(int reason);
// What an event says, for the callback: > 0 is handed over, anything else ignored (skipReason, or voice_key.hpp's
// voiceKeyEvent for the steering wheel's voice key).
typedef int (*EventDecode)(const void* event, uint32_t key);

// One listener at most, registered once and given back once. Any thread; the handler on iDrive's. The same class hears
// another group of events with its own decode (voice_key.hpp).
class SkipHook {
public:
    SkipHook()
        : unit_(nullptr),
          unregister_(nullptr),
          group_(0),
          key_(0),
          callback_(nullptr),
          decode_(nullptr),
          armed_(false) {
        pthread_mutex_init(&mu_, nullptr);
    }
    ~SkipHook() { pthread_mutex_destroy(&mu_); }

    // Registers the listener on that proc unit; false when one is already there or an argument is missing.
    bool arm(void* unit, EventListenerFn reg, EventListenerFn unreg, uint16_t group, SkipCallback callback,
             EventDecode decode = &skipReason) {
        pthread_mutex_lock(&mu_);
        const bool ok = !armed_ && unit && reg && unreg && group && callback && decode;
        if (ok) {
            unit_ = unit;
            unregister_ = unreg;
            group_ = group;
            key_ = skipEventKey(group);
            callback_ = callback;
            decode_ = decode;
            reg(unit, this, method(), 0, group, kAnyEventId);
            armed_ = true;
        }
        pthread_mutex_unlock(&mu_);
        return ok;
    }
    // Takes the listener off, if registered: true when it did.
    bool disarm() {
        pthread_mutex_lock(&mu_);
        const bool was = armed_;
        if (was) {
            unregister_(unit_, this, method(), 0, group_, kAnyEventId);
            armed_ = false;
        }
        pthread_mutex_unlock(&mu_);
        return was;
    }
    bool armed() {
        pthread_mutex_lock(&mu_);
        const bool a = armed_;
        pthread_mutex_unlock(&mu_);
        return a;
    }
    // What the dispatcher calls: the target in r0 (this hook), the event in r1.
    static void handler(void* target, const void* event) {
        SkipHook* hook = static_cast<SkipHook*>(target);
        const int reason = hook && hook->decode_ ? hook->decode_(event, hook->key_) : -1;
        if (reason > 0 && hook->callback_) {
            hook->callback_(reason);
        }
    }
    static uintptr_t method() { return reinterpret_cast<uintptr_t>(&SkipHook::handler); }

private:
    SkipHook(const SkipHook&);
    SkipHook& operator=(const SkipHook&);
    pthread_mutex_t mu_;
    void* unit_;
    EventListenerFn unregister_;
    uint16_t group_;
    uint32_t key_;           // set before the registration: read by the handler only while registered
    SkipCallback callback_;  // likewise
    EventDecode decode_;     // likewise
    bool armed_;
};

}  // namespace app
}  // namespace evo

#endif
