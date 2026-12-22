// Copyright (c) 2026 Jiraiya43
// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The centre-console MEDIA hard key, pressed while Android Auto is on screen: prevent iDrive's sources popup
// (screen 2026, FM / Bluetooth Audio) from appearing over Android Auto.
//
// What HmiMain3D does (EntryNav2 binary):
//   - CHmiCCSController::forwardPushButtonEvent / CDevCCS35up::forwardPushButtonEvent sends CHmiControllerEvent with
//     the key code at +0x18, pressed at +0x1c, and long-press at +0x24.
//   - CHmiHomeApplication::controllerEvent(CHmiEvent const*) handles codes 4, 5 and 15 as MEDIA, calling
//     processHardKey -> CEntModeButtonService::onMediaHardkeyPressed -> openSourcesPopup (2026), ONLY when pressed
//     is 1 and long-press (+0x24) is 0.
//   - Unlike the steering-wheel phone listener, CHmiHomeApplication::controllerEvent is iDrive's central controller
//     handler for MENU, BACK and OPTION as well, so it must NEVER be unregistered. Instead, we place our listener
//     before it once at arm time and mark matching MEDIA presses as long (+0x24 = 1) while Android Auto is on screen.
#ifndef ENTRY_AAD_HMIAPP_MEDIA_KEY_HPP
#define ENTRY_AAD_HMIAPP_MEDIA_KEY_HPP

#include "voice_key.hpp"

namespace evo {
namespace app {

inline void* dispatcherListener(const void* dispatcher, uint32_t key, const void* vptr, uintptr_t function) {
    const size_t p = sizeof(void*);
    if (!dispatcher || !vptr || !function) {
        return nullptr;
    }
    const char* node = loadAt<const char*>(dispatcher, 3 * p);
    for (unsigned depth = 0; node && depth < 64; ++depth) {
        const uint32_t k = loadAt<uint32_t>(node, 4 * p);
        if (k == key) {
            const char* const head = node + 5 * p;
            const char* entry = loadAt<const char*>(head, 0);
            for (unsigned n = 0; entry && entry != head && n < 256; ++n) {
                if (loadAt<uint32_t>(entry, 2 * p) == key && loadAt<uintptr_t>(entry, 4 * p) == function &&
                    loadAt<intptr_t>(entry, 5 * p) == 0) {
                    void* const target = const_cast<void*>(loadAt<const void*>(entry, 3 * p));
                    if (isDispatcher(target, vptr)) {
                        return target;
                    }
                }
                entry = loadAt<const char*>(entry, 0);
            }
            return nullptr;
        }
        node = loadAt<const char*>(node, key < k ? 2 * p : 3 * p);
    }
    return nullptr;
}

inline const void*& controllerEventVptr() {
    static const void* vptr = nullptr;
    return vptr;
}

typedef bool (*MediaOnScreenFn)();
inline MediaOnScreenFn& mediaKeyOnScreen() {
    static MediaOnScreenFn fn = nullptr;
    return fn;
}

inline bool isMediaKeyCode(uint32_t code) {
    return code == 4 || code == 5 || code == 15;
}

// EventDecode for SkipHook: returns code (4, 5, 15) when a MEDIA press is observed, with bit 0x100 set if it was
// marked as long-press to keep iDrive's sources popup closed while Android Auto is on screen; -1 otherwise.
inline int mediaKeyEvent(const void* event, uint32_t key) {
    const void* const vptr = controllerEventVptr();
    if (!event || !vptr) {
        return -1;
    }
    uint32_t evVptr = 0;
    memcpy(&evVptr, event, sizeof(evVptr));
    if (evVptr != static_cast<uint32_t>(reinterpret_cast<uintptr_t>(vptr))) {
        return -1;
    }
    const char* const bytes = static_cast<const char*>(event);
    uint32_t k = 0, code = 0, down = 0, longPress = 0;
    memcpy(&k, bytes + kEventKeyOffset, sizeof(k));
    if (k != key) {
        return -1;
    }
    memcpy(&code, bytes + kMflKeyOffset, sizeof(code));
    if (!isMediaKeyCode(code)) {
        return -1;
    }
    memcpy(&down, bytes + kMflDownOffset, sizeof(down));
    memcpy(&longPress, bytes + kMflLongOffset, sizeof(longPress));
    if (down != 1 || longPress != 0) {
        return -1;
    }
    const MediaOnScreenFn onScreen = mediaKeyOnScreen();
    if (onScreen && onScreen()) {
        const uint8_t one = 1;
        memcpy(const_cast<char*>(bytes) + kMflLongOffset, &one, sizeof(one));
        return static_cast<int>(code | 0x100u);
    }
    return static_cast<int>(code);
}

}  // namespace app
}  // namespace evo

#endif
