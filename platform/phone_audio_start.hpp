// Copyright (c) 2026 Jiraiya43
// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The phone's Bluetooth audio, asked for before wireless Android Auto starts, when the car refuses the phone's link.
//
// The car refuses the phone's Android Auto link (status 4) as long as the phone's audio is not connected, and the phone
// tries again every 5.2 s only. After the car starts, the phone connects its calls first and its audio 8 to 12 s
// later: one or two tries are lost. Reported by xexu059 (#496) and counted in the logs of five cars: 64 serial links of
// the phone refused before its audio, none after it.
//
// So when the phone's link is refused, the stack is asked to connect that phone's audio 1 s later (the calls are often
// still connecting, which makes the stack refuse), then 1.5 s after each failure, three times for one refused link:
// the audio is there for the phone's next try. Nothing is asked:
// - for a phone that did not try to open Android Auto, a paired one that is away for instance;
// - while any phone's audio is connected: a second phone does not take the place of the one that plays;
// - once the car itself closed the audio of that phone (its audio turned off in iDrive, another phone picked);
// - while a session runs or the link is open (phone_audio_recall.hpp then looks after what drops);
// - past 12 requests without the audio or the link.
//
// Pure: the requests are sent by the caller (platform/alps_spp.cpp). tests/test_phone_audio_start.cpp.
#ifndef ENTRY_AAD_PLATFORM_PHONE_AUDIO_START_HPP
#define ENTRY_AAD_PLATFORM_PHONE_AUDIO_START_HPP

#include <stdint.h>
#include <string.h>

namespace evo {

class PhoneAudioStart {
public:
    static const uint8_t kLinkRefused = 4;    // ConnectInd's status, EVTRES_OPERATION_FAIL
    static const uint32_t kFirstMs = 1000;    // after the refused link
    static const uint32_t kAgainMs = 1500;    // after a request that failed
    static const uint32_t kAnswerMs = 10000;  // a request without an answer for that long is given up
    static const unsigned kPerRefusal = 3, kMost = 12;

    PhoneAudioStart()
        : busy_(false),
          wanted_(false),
          asking_(false),
          audioOn_(false),
          leftAlone_(false),
          next_(0),
          askedAt_(0),
          tries_(0),
          asked_(0) {
        memset(phone_, 0, sizeof(phone_));
        memset(audioOf_, 0, sizeof(audioOf_));
        memset(closedOf_, 0, sizeof(closedOf_));
    }

    // Whether Android Auto's link is open or a session runs, told on every turn of the wireless loop.
    void busy(bool on) {
        busy_ = on;
        if (on) {
            wanted_ = false;
            asked_ = 0;
        }
    }

    // The car refused the Android Auto link of that phone.
    void linkRefused(const uint8_t* address, uint32_t now) {
        if (busy_ || audioOn_ || (leftAlone_ && same(closedOf_, address))) {
            return;
        }
        if (!same(phone_, address)) {
            memcpy(phone_, address, sizeof(phone_));
            asked_ = 0;
            wanted_ = false;
        }
        if (!wanted_) {
            wanted_ = true;
            next_ = now + kFirstMs;
        }
        tries_ = 0;
    }

    // A phone's audio connected, or disconnected (byCar: the car closed it).
    void audioConnected(const uint8_t* address) {
        memcpy(audioOf_, address, sizeof(audioOf_));
        audioOn_ = true;
        wanted_ = asking_ = false;
        asked_ = 0;
        if (same(closedOf_, address)) {
            leftAlone_ = false;
        }
    }
    void audioGone(const uint8_t* address, bool byCar) {
        if (audioOn_ && same(audioOf_, address)) {
            audioOn_ = false;
        }
        if (byCar) {
            memcpy(closedOf_, address, sizeof(closedOf_));
            leftAlone_ = true;
            wanted_ = wanted_ && !same(phone_, address);
        }
    }

    // The last request failed.
    void failed(uint32_t now) {
        asking_ = false;
        next_ = now + kAgainMs;
    }

    // Whether to ask now for the audio of phone(). Counted as asked.
    bool due(uint32_t now) {
        if (asking_ && reached(now, askedAt_ + kAnswerMs)) {
            asking_ = false;
        }
        if (busy_ || !wanted_ || asking_ || !reached(now, next_)) {
            return false;
        }
        if (tries_ >= kPerRefusal || asked_ >= kMost) {
            wanted_ = false;  // until the phone's next refused link
            return false;
        }
        ++tries_;
        ++asked_;
        asking_ = true;
        askedAt_ = now;
        return true;
    }

    const uint8_t* phone() const { return phone_; }
    unsigned requests() const { return asked_; }

private:
    static bool reached(uint32_t now, uint32_t at) { return static_cast<int32_t>(now - at) >= 0; }
    static bool same(const uint8_t* a, const uint8_t* b) { return !memcmp(a, b, 6); }

    bool busy_, wanted_, asking_, audioOn_, leftAlone_;
    uint32_t next_, askedAt_;
    unsigned tries_, asked_;  // since the last refused link; since the phone's first one
    uint8_t phone_[6];        // the phone whose link was refused
    uint8_t audioOf_[6];      // whose audio is connected (audioOn_)
    uint8_t closedOf_[6];     // whose audio the car closed (leftAlone_)
};

}  // namespace evo

#endif
