// Copyright (c) 2026 Jiraiya43
// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The music that plays on over the switch from the car's Bluetooth audio to Android Auto's sound (car_audio.hpp).
//
// A phone that already plays over Bluetooth when it comes starts its Android Auto music, the car is asked for 0x315,
// and Bluetooth audio (0x0C7) loses its place: the phone then paused its music, 0.05 to 0.4 s after the request and
// before the car's answer, until the driver played it again. So on a G20 at 17 of the 20 such switches logged, and on
// another G20 and a MINI F55; at none of 15 on that first G20 when the route took the place of another source, or of
// none. So: a phone seen playing at the request, and paused right after it, is told once to play on, when the car plays
// its music.
//
// Never otherwise. Nothing for a phone that was not playing, or whose state is not known; nothing once the driver did
// anything since the request, in Android Auto or in iDrive (their pause is theirs); nothing during a call, right after
// one, or while the Assistant listens or answers; nothing when the route was refused, taken by another source or lost;
// and only for a switch asked in the session's first kResumeSessionMs, where all those pauses were. iDrive may bring
// its Bluetooth audio back a moment later, and 0x315 is then asked again (AudioRoutes::adoptOwnSource): a second
// switch, a second pause, so one play a switch and kResumesASession at most.
//
// Pure and tested on the PC with the cars' own timelines (tests/test_music_resume.cpp). The caller locks.
#ifndef ENTRY_AAD_PLATFORM_MUSIC_RESUME_HPP
#define ENTRY_AAD_PLATFORM_MUSIC_RESUME_HPP

#include <stdint.h>

#include "audio_routes.hpp"

namespace evo {
namespace audio {

const uint32_t kResumeSessionMs = 30000;    // from the session's start: a switch asked later is not looked at
const uint32_t kResumeLateStateMs = 300;    // the phone's "playing" may come this long after the request
const uint32_t kResumePauseMs = 2000;       // from the request: a pause later than this has another reason
const uint32_t kResumeSettleMs = 400;       // after the car lists the route, and after the pause: then the phone plays
const uint32_t kResumeOwedMs = 10000;       // a pause older than this is left (the route never came)
const uint32_t kResumeAfterCallMs = 10000;  // after a call: the phone plays on by itself, or not at all
const unsigned kResumesASession = 2;

class MusicResume {
public:
    // The phone's playback state (media status, field 1).
    enum { kStopped = 1, kPlaying = 2, kPaused = 3 };

    MusicResume()
        : phase_(kOff),
          inSession_(false),
          sessionAt_(0),
          state_(0),
          asked_(0),
          askedAt_(0),
          played_(false),
          pausedAt_(0),
          listed_(false),
          listedAt_(0),
          plays_(0),
          inCall_(false),
          callEnded_(false),
          callEndedAt_(0),
          micOpen_(false),
          micClosed_(false),
          micClosedAt_(0) {}

    // A session whose sound goes through Android Auto starts; it ended.
    void sessionStarted(uint32_t nowMs) {
        sessionEnded();
        inSession_ = true;
        sessionAt_ = nowMs;
    }
    void sessionEnded() {
        phase_ = kOff;
        inSession_ = false;
        state_ = 0;
        plays_ = 0;
        micOpen_ = micClosed_ = false;
    }

    // The phone says its music plays, is paused or stopped.
    void phoneState(uint32_t state, uint32_t nowMs) {
        const bool played = state_ == kPlaying;
        state_ = state;
        if (phase_ == kOwed && state != kPaused) {
            phase_ = kOff;  // it plays on by itself, or gave its music up
        } else if (phase_ == kWatching && state == kPlaying) {
            played_ = played_ || nowMs - askedAt_ <= kResumeLateStateMs;
        } else if (phase_ == kWatching && state == kPaused) {
            phase_ = played_ && played && nowMs - askedAt_ <= kResumePauseMs ? kOwed : kOff;
            pausedAt_ = nowMs;
        }
    }

    // Where the switch to 0x315 stands (AudioRoutes::musicSwitch), at each turn.
    void route(const MusicSwitch& now, uint32_t nowMs) {
        if (now.asked != asked_) {
            asked_ = now.asked;
            listed_ = false;
            if (!inSession_ || nowMs - sessionAt_ > kResumeSessionMs || busy(nowMs) || plays_ >= kResumesASession) {
                phase_ = kOff;
            } else if (phase_ != kOwed) {  // asked again before the phone played on: still owed
                phase_ = now.fromBluetooth ? kWatching : kOff;
                played_ = state_ == kPlaying;
                askedAt_ = nowMs;
            }
        }
        if (!now.wanted) {
            phase_ = kOff;
        }
        if (now.listed && !listed_) {
            listedAt_ = nowMs;
        }
        listed_ = now.listed;
    }

    // The driver did something, sent to the phone or left to iDrive: the music is theirs from here, until a new switch.
    void driverInput() { phase_ = kOff; }

    // iDrive's call status; the phone's microphone (the Assistant).
    void callChanged(bool on, uint32_t nowMs) {
        if (on) {
            phase_ = kOff;
        } else if (inCall_) {
            callEnded_ = true;
            callEndedAt_ = nowMs;
        }
        inCall_ = on;
    }
    void microphone(bool open, uint32_t nowMs) {
        if (open) {
            phase_ = kOff;
        } else if (micOpen_) {
            micClosed_ = true;
            micClosedAt_ = nowMs;
        }
        micOpen_ = open;
    }

    // Once a switch: the phone is to be told to play now.
    bool takePlay(uint32_t nowMs) {
        if (phase_ != kOwed) {
            return false;
        }
        if (nowMs - pausedAt_ > kResumeOwedMs) {
            phase_ = kOff;
            return false;
        }
        if (!listed_ || nowMs - listedAt_ < kResumeSettleMs || nowMs - pausedAt_ < kResumeSettleMs) {
            return false;
        }
        phase_ = kOff;
        ++plays_;
        return true;
    }

private:
    enum Phase { kOff, kWatching, kOwed };  // kWatching: a switch from Bluetooth asked; kOwed: it paused the phone

    // A call, or the Assistant: a pause may be its doing.
    bool busy(uint32_t nowMs) const {
        return inCall_ || (callEnded_ && nowMs - callEndedAt_ <= kResumeAfterCallMs) || micOpen_ ||
               (micClosed_ && nowMs - micClosedAt_ <= kVoiceAnswerMs);
    }

    Phase phase_;
    bool inSession_;
    uint32_t sessionAt_;
    uint32_t state_;     // the phone's last, 0 not known
    unsigned asked_;     // the requests for 0x315 seen
    uint32_t askedAt_;   // the last one
    bool played_;        // the phone played then
    uint32_t pausedAt_;  // and paused
    bool listed_;        // the car lists 0x315, Bluetooth audio gone
    uint32_t listedAt_;
    unsigned plays_;  // in this session
    bool inCall_, callEnded_;
    uint32_t callEndedAt_;
    bool micOpen_, micClosed_;
    uint32_t micClosedAt_;
};

}  // namespace audio
}  // namespace evo

#endif  // ENTRY_AAD_PLATFORM_MUSIC_RESUME_HPP
