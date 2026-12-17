// Copyright (c) 2026 Jiraiya43
// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The supervisor's wait between two start checks: its 5 s, ended early by a stop, or by the BMW hotspot coming up.
//
// At boot the start check finds the hotspot off, asks wland for it (evo_wlan.hpp), and used to sleep its whole 5 s
// before checking again, although wland has the hotspot up well before: on a G20 (software 202402191339) every start
// at boot lost those seconds (#393). When the check was refused for the hotspot alone and wland was asked for it not
// long ago, the wait looks at the hotspot after each slice and ends as soon as it is up.
//  - Only for kLookMs after a request: a hotspot wland never brings up is not looked at for the 2 minutes the checks
//    last (each look starts hostapd_cli).
//  - Timed on the clock, not counted in slices: a look can take a while itself (hostapd_cli is given 2 s to answer).
// Pure, the clock, the sleep and the looks given by the caller (tests/test_preflight_wait.cpp).
#ifndef ENTRY_AAD_PLATFORM_PREFLIGHT_WAIT_HPP
#define ENTRY_AAD_PLATFORM_PREFLIGHT_WAIT_HPP

#include <stdint.h>

namespace evo {

const uint32_t kPreflightWaitMs = 5000;  // between two start checks
const uint32_t kPreflightSliceMs = 500;  // how soon a stop, or the hotspot, is seen

// When wland was last asked for the hotspot: whether the wait after a refused check should look at it.
class HotspotWatch {
public:
    static const uint32_t kLookMs = 20000;

    HotspotWatch() : asked_(false), askedAt_(0) {}

    // A request reached wland (sent, or the hotspot reported on), now.
    void asked(uint32_t nowMs) {
        asked_ = true;
        askedAt_ = nowMs;
    }
    bool worthLooking(uint32_t nowMs) const { return asked_ && nowMs - askedAt_ < kLookMs; }  // wraps with the clock

private:
    bool asked_;
    uint32_t askedAt_;
};

enum PreflightWaitEnd {
    kWaitOver,     // the whole wait
    kWaitStopped,  // a stop was asked
    kWaitReady     // what was looked at is there
};

// Waits kPreflightWaitMs in slices. stop() is asked before each slice, ready() after each one when look is set.
template <typename Clock, typename Sleep, typename Stop, typename Ready>
PreflightWaitEnd preflightWait(bool look, Clock nowMs, Sleep sleepMs, Stop stop, Ready ready) {
    const uint32_t start = nowMs();
    for (;;) {
        if (stop()) {
            return kWaitStopped;
        }
        const uint32_t waited = nowMs() - start;
        if (waited >= kPreflightWaitMs) {
            return kWaitOver;
        }
        const uint32_t left = kPreflightWaitMs - waited;
        sleepMs(left < kPreflightSliceMs ? left : kPreflightSliceMs);
        if (look && !stop() && ready()) {
            return kWaitReady;
        }
    }
}

}  // namespace evo

#endif  // ENTRY_AAD_PLATFORM_PREFLIGHT_WAIT_HPP
