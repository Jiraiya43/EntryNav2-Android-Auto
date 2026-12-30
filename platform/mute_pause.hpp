// Copyright (c) 2026 Jiraiya43
// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The phone's music pauses while the car is muted, and plays on when the sound comes back, as iDrive does with the
// car's own Bluetooth audio (car_audio.hpp, sound through Android Auto).
//
// The mute is read in the car, not guessed from the audio knob: iDrive's own mute is a connection of its class MUTE,
// 0x008 (libhmiaudio's table, source 0x59), built beside the music's in the table the routes already follow
// (audio_routes.hpp). In the logs of two G20s it came 0.2 to 0.5 s after each of the knob's presses that muted 0x315
// and left after the next press or volume step, 21 presses out of 21, and it was there from the start when the driver
// had muted the car before.
//
// Only what the mute did is undone. The phone is told to pause only if it said it was playing, and to play only if it
// then said it was paused and nothing else happened to its music since: played on by the driver, stopped, a call, the
// route lost to another source, the session over. A car already muted when the music comes is left alone. During the
// Assistant the play waits. Pause and play are the plain keys, never the toggle.
//
// Pure and tested on the PC (tests/test_mute_pause.cpp). The caller locks.
#ifndef ENTRY_AAD_PLATFORM_MUTE_PAUSE_HPP
#define ENTRY_AAD_PLATFORM_MUTE_PAUSE_HPP

#include <stdint.h>

#include "audio_routes.hpp"
#include "music_resume.hpp"

namespace evo {
namespace audio {

const uint32_t kMuteAnswerMs = 3000;  // the phone says it paused, or plays, this soon after the key; else it did not

class MutePause {
public:
    enum Key { kNoKey, kPauseKey, kPlayKey };

    MutePause()
        : inSession_(false),
          state_(0),
          known_(false),
          muted_(false),
          pauseDue_(false),
          mutedAt_(0),
          ours_(false),
          confirmed_(false),
          pausedAt_(0),
          played_(false),
          playedAt_(0),
          inCall_(false),
          micOpen_(false),
          micClosed_(false),
          micClosedAt_(0) {}

    // A session whose sound goes through Android Auto starts; it ended.
    void sessionStarted() {
        sessionEnded();
        inSession_ = true;
    }
    void sessionEnded() {
        forget();
        inSession_ = known_ = muted_ = played_ = micOpen_ = micClosed_ = false;
        state_ = 0;
    }

    // The phone says its music plays, is paused or stopped (MusicResume's states).
    void phoneState(uint32_t state) {
        state_ = state;
        if (state == MusicResume::kPlaying) {
            played_ = false;
            if (confirmed_) {
                forget();  // played on by the driver, or by the phone itself: theirs
            }
        } else if (state == MusicResume::kPaused) {
            confirmed_ = ours_;
        } else {
            forget();
        }
    }

    // The music's route and the car's mute, as the car's last table has them, at each turn.
    void route(const MusicSwitch& now, uint32_t nowMs) {
        if (!inSession_ || !now.wanted) {
            forget();
        }
        if (!inSession_ || !now.listed) {
            known_ = false;
            return;
        }
        const bool changed = known_ && now.muted != muted_;
        known_ = true;
        muted_ = now.muted;
        if (!changed || inCall_) {
            return;
        }
        pauseDue_ = muted_ && !ours_;
        mutedAt_ = nowMs;
    }

    // iDrive's call status; the phone's microphone (the Assistant).
    void callChanged(bool on) {
        if (on) {
            forget();  // the phone pauses for a call, and plays on after it, by itself
        }
        inCall_ = on;
    }
    void microphone(bool open, uint32_t nowMs) {
        if (!open && micOpen_) {
            micClosed_ = true;
            micClosedAt_ = nowMs;
        }
        micOpen_ = open;
    }

    // Once a mute, and once its end: the key the phone is to be sent now.
    Key take(uint32_t nowMs) {
        if (pauseDue_) {
            // A phone just told to play may not have said so yet: its pause waits for it.
            const bool soon = played_ && nowMs - playedAt_ <= kMuteAnswerMs && nowMs - mutedAt_ <= kMuteAnswerMs;
            if (muted_ && state_ == MusicResume::kPlaying) {
                pauseDue_ = false;
                ours_ = true;
                confirmed_ = false;
                pausedAt_ = nowMs;
                return kPauseKey;
            }
            pauseDue_ = muted_ && soon;
        }
        if (ours_ && !confirmed_ && nowMs - pausedAt_ > kMuteAnswerMs) {
            forget();  // it plays on, muted: not a phone that pauses on the key
        }
        const bool assistant = micOpen_ || (micClosed_ && nowMs - micClosedAt_ <= kVoiceAnswerMs);
        if (!ours_ || !confirmed_ || !known_ || muted_ || assistant) {
            return kNoKey;
        }
        forget();
        played_ = true;
        playedAt_ = nowMs;
        return kPlayKey;
    }

private:
    void forget() { pauseDue_ = ours_ = confirmed_ = false; }

    bool inSession_;
    uint32_t state_;         // the phone's last, 0 not known
    bool known_, muted_;     // the car lists the music's route, and its mute
    bool pauseDue_;          // muted, the phone not told yet
    uint32_t mutedAt_;       // the mute's last change
    bool ours_, confirmed_;  // paused by our key; the phone said so
    uint32_t pausedAt_;
    bool played_;  // told to play on, not said yet
    uint32_t playedAt_;
    bool inCall_, micOpen_, micClosed_;
    uint32_t micClosedAt_;
};

}  // namespace audio
}  // namespace evo

#endif  // ENTRY_AAD_PLATFORM_MUTE_PAUSE_HPP
