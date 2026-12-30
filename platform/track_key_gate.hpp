// Copyright (c) 2026 Jiraiya43
// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// One gate for the phone's next and previous track keys, which may come from three sources: the wheel's track rocker
// and its thumbwheel, read on vMOST (evo_knob), and iDrive's own skip decision (the iDrive app's hook). A skip never
// reaches the phone twice.

// The rules, for the same press seen by both: the same key from the other source within kSameWithinMs of the one sent
// is dropped; once iDrive's decision has sent a key, the rocker sends none for the rest of the run (iDrive's decision
// covers the rocker and its other inputs: the centre console's buttons, the track selection the thumbwheel opens), but
// the thumbwheel still does: it is a source only where iDrive has no such selection (thumbwheel.hpp). Pure, tested on
// the PC (tests/test_skip_hook.cpp); the caller keeps it behind a lock when the two sources run on two threads.
#ifndef ENTRY_AAD_PLATFORM_TRACK_KEY_GATE_HPP
#define ENTRY_AAD_PLATFORM_TRACK_KEY_GATE_HPP

#include <stdint.h>

namespace evo {

class TrackKeyGate {
public:
    enum Source { kRocker, kThumbwheel, kIdrive };
    enum Verdict { kSend, kDuplicate, kMuted };
    static const uint32_t kSameWithinMs = 700;

    TrackKeyGate() : lastKey_(0), lastSource_(kRocker), lastMs_(0), any_(false), idriveSent_(false) {}

    // A key from a source at nowMs: kSend (and remembered), kDuplicate (*sinceMs: how long after the other source sent
    // it) or kMuted (the rocker, once iDrive's decision has sent a key).
    Verdict offer(Source source, uint32_t key, uint32_t nowMs, uint32_t* sinceMs) {
        if (source == kRocker && idriveSent_) {
            return kMuted;
        }
        if (any_ && key == lastKey_ && source != lastSource_ && nowMs - lastMs_ < kSameWithinMs) {
            if (sinceMs) {
                *sinceMs = nowMs - lastMs_;
            }
            return kDuplicate;
        }
        any_ = true;
        lastKey_ = key;
        lastSource_ = source;
        lastMs_ = nowMs;
        idriveSent_ = idriveSent_ || source == kIdrive;
        return kSend;
    }
    bool idriveSent() const { return idriveSent_; }

private:
    uint32_t lastKey_;
    Source lastSource_;
    uint32_t lastMs_;
    bool any_;
    bool idriveSent_;
};

}  // namespace evo

#endif
