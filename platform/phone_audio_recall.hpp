// Copyright (c) 2026 Jiraiya43
// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The phone's calls and audio over Bluetooth, asked for again while wireless Android Auto runs.
//
// A wireless session needs Bluetooth only to start: the picture and the touches then go over Wi-Fi. Calls (function 2
// of the Alps stack, hands-free) and audio (function 4, streaming) still reach the car's speakers over Bluetooth. When
// that connection drops on its own (reason 3 "Exception" or 4 "Linkloss", as the BMW Bluetooth service btmbt names
// them: the phone left Bluetooth range, or the radio failed), Android Auto stays on the screen over the Wi-Fi with no
// sound, and the car does not always connect the phone again. Seen for 145 s on a MINI F56 (#88) and 129 s on an X1 F48
// (#203), the phone in the car: no Bluetooth activity at all, until a stop of the car made btmbt try again, and the
// phone connected at once. And for good when the phone comes back after the 70 s the stack tries by itself
// (evo_config.xml, auto_reconnect_timeout_hfp and _avp = 0x46): the driver who left the car a moment finds Android Auto
// on the screen and no sound.
//
// So while the session runs, the stack is asked to connect what dropped (BtApplDeviceConnectReq, the request btmbt and
// the car's CarPlay make): 15 s after the drop if the car or the phone have not done it (they usually do within 10 s),
// then every 30 s for 5 minutes, every 2 minutes after that. Calls and audio in turn while both are missing; once one
// is back, the other gets 15 s to follow by itself. The phone showing up on Bluetooth after 30 s without a sign of it
// (a connection of anything else, its Android Auto link for instance) brings the next request forward to 3 s, 10 s
// after the previous one at the soonest. A request that fails is no sign of the phone. A drop the car or the phone
// chose (reason 1 or 2: Bluetooth turned off on the phone, another phone picked in the iDrive) is left alone, as is
// everything outside a wireless session: what the car does then is unchanged.
//
// Pure: the requests are sent by the caller (platform/alps_spp.cpp). tests/test_phone_audio_recall.cpp.
#ifndef ENTRY_AAD_PLATFORM_PHONE_AUDIO_RECALL_HPP
#define ENTRY_AAD_PLATFORM_PHONE_AUDIO_RECALL_HPP

#include <stdint.h>

namespace evo {

class PhoneAudioRecall {
public:
    static const uint64_t kCalls = 2;  // hands-free
    static const uint64_t kAudio = 4;  // streaming
    // BtApplDeviceDisconnectInd's reason, as btmbt names it: 1 Local Device, 2 Remote Device, 3 Exception, 4 Linkloss.
    static const uint8_t kByCar = 1, kByPhone = 2, kException = 3, kLinkLoss = 4;
    static const uint32_t kFirstMs = 15000;  // after a drop, or after the other function came back
    static const uint32_t kEveryMs = 30000;  // for the first kSlowAfter requests
    static const unsigned kSlowAfter = 10;
    static const uint32_t kSlowMs = 120000;
    static const uint32_t kQuietMs = 30000;  // no sign of the phone for that long, then one: it is back
    static const uint32_t kSoonMs = 3000;
    static const uint32_t kGapMs = 10000;  // between two requests, at the least

    PhoneAudioRecall()
        : running_(false), lost_(0), last_(0), lostAt_(0), next_(0), askedAt_(0), seenAt_(0), asked_(0) {}

    // Whether a wireless session runs, told on every turn of the wireless loop. One that ends forgets what dropped.
    void session(bool running) {
        running_ = running;
        if (!running) {
            lost_ = 0;
        }
    }

    // The stack reports a disconnection of the phone. True when it is one to ask for again.
    bool disconnected(uint64_t function, uint8_t reason, uint32_t now) {
        const uint64_t audio = function & (kCalls | kAudio);
        if (!running_) {
            return false;
        }
        if (!audio) {
            seen(now);
            return false;
        }
        if (reason != kException && reason != kLinkLoss) {
            lost_ &= ~audio;  // the car or the phone chose it
            return false;
        }
        if (!lost_) {
            lostAt_ = now;
            next_ = now + kFirstMs;
            asked_ = 0;
        }
        lost_ |= audio;
        seenAt_ = now;
        return true;
    }

    // The stack reports a connection of the phone (ok: connected, otherwise an attempt that failed). True when it
    // brings back a function that had dropped.
    bool connected(uint64_t function, bool ok, uint32_t now) {
        if (!lost_) {
            return false;
        }
        if (function & lost_) {
            if (!ok) {
                return false;  // a request that failed, ours or the car's
            }
            lost_ &= ~function;
            seenAt_ = now;
            if (lost_) {
                next_ = now + kFirstMs;  // the other one often follows by itself
            }
            return true;
        }
        seen(now);
        return false;
    }

    // The function to ask the stack to connect now, 0 for none. Counted as asked.
    uint64_t due(uint32_t now) {
        if (!running_ || !lost_ || !reached(now, next_)) {
            return 0;
        }
        const uint64_t pick = (lost_ & ~last_) ? (lost_ & ~last_) : lost_;
        const uint64_t function = (pick & kCalls) ? kCalls : kAudio;
        last_ = function;
        ++asked_;
        askedAt_ = now;
        next_ = now + (asked_ < kSlowAfter ? kEveryMs : kSlowMs);
        return function;
    }

    uint64_t missing() const { return lost_; }
    unsigned requests() const { return asked_; }
    uint32_t sinceDrop(uint32_t now) const { return now - lostAt_; }

    static const char* name(uint64_t function) {
        return function == kCalls ? "calls (hands-free)" : function == kAudio ? "audio (streaming)" : "calls and audio";
    }

private:
    static bool reached(uint32_t now, uint32_t at) { return static_cast<int32_t>(now - at) >= 0; }

    // Something of the phone on Bluetooth while a function is missing: after a quiet spell, it is back within reach.
    void seen(uint32_t now) {
        if (!lost_) {
            return;
        }
        const bool back = reached(now, seenAt_ + kQuietMs);
        seenAt_ = now;
        if (!back) {
            return;
        }
        uint32_t soon = now + kSoonMs;
        if (asked_ && !reached(soon, askedAt_ + kGapMs)) {
            soon = askedAt_ + kGapMs;
        }
        if (reached(next_, soon)) {
            next_ = soon;
        }
    }

    bool running_;
    uint64_t lost_, last_;
    uint32_t lostAt_, next_, askedAt_, seenAt_;
    unsigned asked_;
};

}  // namespace evo

#endif
