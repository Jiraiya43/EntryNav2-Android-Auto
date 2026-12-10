// Copyright (c) 2026 Jiraiya43
// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The phone's music jumping back or to another track just after a key the car sent it: what the log needs to tell who
// skipped (#298).
#ifndef ENTRY_AAD_CORE_TRACK_JUMP_HPP
#define ENTRY_AAD_CORE_TRACK_JUMP_HPP

#include <stdint.h>

#include "media_metadata.hpp"

namespace aa {

// Pressing the iDrive controller on one icon of Android Auto's rail also took the music to the previous track (#298).
// The service only sends that press as KEYCODE_DPAD_CENTER, down then up, and the phone's music could also have been
// skipped by iDrive itself (AVRCP over Bluetooth, from a screen of its own under Android Auto) or by the phone's
// Android Auto. Nothing in the log tied a skip to a press: the playback state goes to paused and back for a pause as
// for a skip, and the key lines stop after a few hundred keys and rotary steps. This watches the two signs of a jump on
// the media status channel, the position in the track going back (0x8001 field 3, playback seconds) and the track
// details changing (0x8003), within kAfterKeyMs of a key's press sent to the phone, and tells it with that key: which
// one, how long after its press, whether its release had gone. Each sign once per press. Rotary steps are not keys
// here. Session thread only; the clock is the caller's, in milliseconds. Pure, tested on the PC
// (tests/test_media_metadata.cpp).
struct TrackJump {
    bool trackChanged;      // the track details changed; false: the position went back in the same details
    bool toTrackBefore;     // trackChanged: back to the details shown before the current ones
    uint32_t fromS, toS;    // !trackChanged: the position before and after, in seconds
    uint32_t keycode;       // the key last pressed
    uint32_t afterPressMs;  // the sign came this long after its press was sent
    int32_t heldMs;         // its release went this long after its press; -1: not released yet
};

class TrackJumpWatch {
public:
    static const uint32_t kAfterKeyMs = 3000;  // a sign later than this after the press is not told with it
    static const uint32_t kBackS = 3;          // the position going back at least this far; a second's jitter is not

    TrackJumpWatch() { reset(); }

    // A new session: no key, no position, no track known.
    void reset() {
        pressed_ = released_ = havePosition_ = haveTrack_ = haveBefore_ = false;
        toldBack_ = toldTrack_ = false;
        keycode_ = seconds_ = 0;
        pressMs_ = releaseMs_ = 0;
        track_ = before_ = MediaMetadata();
    }
    // A key event sent to the phone (not a rotary step). A press starts a new watch; a release is noted for that press.
    void key(uint32_t keycode, bool down, uint64_t nowMs) {
        if (down) {
            pressed_ = true;
            released_ = toldBack_ = toldTrack_ = false;
            keycode_ = keycode;
            pressMs_ = nowMs;
        } else if (pressed_ && !released_ && keycode == keycode_) {
            released_ = true;
            releaseMs_ = nowMs;
        }
    }
    // The playback position the phone reports (seconds). True, with out filled, when it went back kBackS or more soon
    // after a press.
    bool position(uint32_t seconds, uint64_t nowMs, TrackJump& out) {
        const bool known = havePosition_;
        const uint32_t from = seconds_;
        havePosition_ = true;
        seconds_ = seconds;
        if (!known || seconds > from || from - seconds < kBackS || toldBack_ || !soon(nowMs)) {
            return false;
        }
        toldBack_ = true;
        fill(out, nowMs);
        out.fromS = from;
        out.toS = seconds;
        return true;
    }
    // New track details (the caller already dropped a repeat of the current ones). The first of a session is no jump.
    bool track(const MediaMetadata& m, uint64_t nowMs, TrackJump& out) {
        const bool known = haveTrack_;
        const bool back = haveBefore_ && m == before_;
        before_ = track_;
        haveBefore_ = haveTrack_;
        track_ = m;
        haveTrack_ = true;
        if (!known || toldTrack_ || !soon(nowMs)) {
            return false;
        }
        toldTrack_ = true;
        fill(out, nowMs);
        out.trackChanged = true;
        out.toTrackBefore = back;
        return true;
    }

private:
    bool soon(uint64_t nowMs) const { return pressed_ && nowMs >= pressMs_ && nowMs - pressMs_ <= kAfterKeyMs; }
    void fill(TrackJump& out, uint64_t nowMs) const {
        out.trackChanged = out.toTrackBefore = false;
        out.fromS = out.toS = 0;
        out.keycode = keycode_;
        out.afterPressMs = static_cast<uint32_t>(nowMs - pressMs_);
        out.heldMs = released_ ? static_cast<int32_t>(releaseMs_ - pressMs_) : -1;
    }

    bool pressed_, released_, havePosition_, haveTrack_, haveBefore_;
    bool toldBack_, toldTrack_;  // each sign once per press
    uint32_t keycode_, seconds_;
    uint64_t pressMs_, releaseMs_;
    MediaMetadata track_, before_;  // compared only, never logged
};

}  // namespace aa

#endif  // ENTRY_AAD_CORE_TRACK_JUMP_HPP
