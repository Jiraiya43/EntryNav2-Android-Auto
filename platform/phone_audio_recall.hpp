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
// after the previous one at the soonest. A request that fails is no sign of the phone.
//
// Bluetooth turned off on the phone drops calls and audio together, within a few tenths of a second: both with reason 2
// (the phone closed them), or one with 2 and the other on its own (3). Turned on again, the phone does not always
// connect them back. On the G20 (01/12): once the audio came back by itself 79 s later and the calls never; once the
// calls came back at 15 s and the audio only at 114 s, and until then the car refused every serial link of the phone
// (its Android Auto link included, EVTRES_OPERATION_FAIL every few seconds) and iDrive showed it as not connected; the
// links opened within a second of the audio (the same on a MINI F56 and an X1 F48). So calls and audio that drop within
// 2 s of each other are one drop of the phone's link: when one of them dropped on its own, both are asked for again as
// above; when the phone closed both, nothing is asked while it is away, and once it is back on Bluetooth (any
// connection of it that succeeds: the audio, its Android Auto link) what is still missing is asked for 15 s later, as
// after a drop. One of them alone closed by the phone (a profile turned off for the car in its settings), or a drop
// the car chose (reason 1: another phone picked in the iDrive), is left alone, as is everything outside a wireless
// session: what the car does then is unchanged.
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
    static const uint32_t kGapMs = 10000;      // between two requests, at the least
    static const uint32_t kTogetherMs = 2000;  // calls and audio closed by the phone that close: its Bluetooth went off

    // What a report of the stack changed (kNothing is 0: false).
    enum Event {
        kNothing = 0,
        kAskLater,   // dropped on its own: asked for again later
        kWaitPhone,  // calls and audio turned off on the phone: asked for again once it is back
        kBack,       // a missing function connected again
        kPhoneBack,  // the phone back on Bluetooth after it was turned off: what is still missing asked for later
    };

    PhoneAudioRecall()
        : running_(false),
          awayBoth_(false),
          lost_(0),
          last_(0),
          away_(0),
          lostAt_(0),
          next_(0),
          askedAt_(0),
          seenAt_(0),
          awayAt_(0),
          backAfter_(0),
          asked_(0) {
        dropAt_[0] = dropAt_[1] = 0;
        dropKnown_[0] = dropKnown_[1] = false;
    }

    // Whether a wireless session runs, told on every turn of the wireless loop. One that ends forgets what dropped.
    void session(bool running) {
        running_ = running;
        if (!running) {
            lost_ = away_ = 0;
            awayBoth_ = false;
            dropKnown_[0] = dropKnown_[1] = false;
        }
    }

    // The stack reports a disconnection of the phone.
    Event disconnected(uint64_t function, uint8_t reason, uint32_t now) {
        const uint64_t audio = function & (kCalls | kAudio);
        if (!running_) {
            return kNothing;
        }
        if (!audio) {
            seen(now);
            return kNothing;
        }
        Event result = kNothing;
        for (uint64_t f = kCalls; f <= kAudio; f <<= 1) {
            if (audio & f) {
                const Event e = dropOne(f, reason, now);
                result = e != kNothing ? e : result;
            }
        }
        return result;
    }

    // The stack reports a connection of the phone (ok: connected, otherwise an attempt that failed).
    Event connected(uint64_t function, bool ok, uint32_t now) {
        if (function & away_) {
            if (!ok) {
                return kNothing;  // the car's tries while the phone's Bluetooth is off
            }
            away_ &= ~function;
            backAfter_ = now - awayAt_;
            if (awayBoth_ && away_) {
                return phoneBack(now);
            }
            awayBoth_ = awayBoth_ && away_;
            return kBack;
        }
        if (awayBoth_ && ok) {
            return phoneBack(now);
        }
        if (!lost_) {
            return kNothing;
        }
        if (function & lost_) {
            if (!ok) {
                return kNothing;  // a request that failed, ours or the car's
            }
            lost_ &= ~function;
            seenAt_ = now;
            backAfter_ = now - lostAt_;
            if (lost_) {
                next_ = now + kFirstMs;  // the other one often follows by itself
            }
            return kBack;
        }
        seen(now);
        return kNothing;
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

    // Missing: dropped on its own, or turned off on the phone with the other one (asked for once it is back).
    uint64_t missing() const { return lost_ | (awayBoth_ ? away_ : 0); }
    unsigned requests() const { return asked_; }
    uint32_t sinceDrop(uint32_t now) const { return now - lostAt_; }
    uint32_t backAfter() const { return backAfter_; }  // the last function back (kBack): ms since it dropped

    static const char* name(uint64_t function) {
        return function == kCalls ? "calls (hands-free)" : function == kAudio ? "audio (streaming)" : "calls and audio";
    }

private:
    static bool reached(uint32_t now, uint32_t at) { return static_cast<int32_t>(now - at) >= 0; }

    // One function dropped (see disconnected), the other one's last drop at hand.
    Event dropOne(uint64_t f, uint8_t reason, uint32_t now) {
        const bool byPhone = reason == kByPhone, onItsOwn = reason == kException || reason == kLinkLoss;
        if (!byPhone && !onItsOwn) {
            lost_ &= ~f;  // the car chose it
            away_ &= ~f;
            return kNothing;
        }
        const int i = f == kCalls ? 0 : 1, o = 1 - i;
        const uint64_t other = f == kCalls ? kAudio : kCalls;
        const bool together = dropKnown_[o] && static_cast<int32_t>(now - dropAt_[o]) <= int32_t(kTogetherMs) &&
                              ((lost_ | away_) & other);
        dropAt_[i] = now;
        dropKnown_[i] = true;
        if (onItsOwn || (together && (lost_ & other))) {
            // Dropped on its own, or closed by the phone as the other one dropped on its own: the phone's link went.
            if (together && (away_ & other)) {
                away_ &= ~other;
                lose(other, dropAt_[o]);
            }
            away_ &= ~f;
            lose(f, now);
            return kAskLater;
        }
        lost_ &= ~f;
        if (!away_) {
            awayAt_ = now;
            awayBoth_ = false;
        }
        away_ |= f;
        if (together && !awayBoth_) {
            awayBoth_ = true;  // closed by the phone with the other one: its Bluetooth went off
            return kWaitPhone;
        }
        return kNothing;
    }

    // Missing since at: asked for again later (the first of a drop sets the wait).
    void lose(uint64_t f, uint32_t at) {
        if (!lost_) {
            lostAt_ = at;
            next_ = at + kFirstMs;
            asked_ = 0;
        }
        lost_ |= f;
        seenAt_ = at;
    }

    // The phone back on Bluetooth after calls and audio were turned off on it: what is still missing is asked for as
    // after a drop, the car and the phone given 15 s first.
    Event phoneBack(uint32_t now) {
        if (!lost_) {
            lostAt_ = awayAt_;
            asked_ = 0;
            next_ = now + kFirstMs;
        } else if (reached(next_, now + kFirstMs)) {
            next_ = now + kFirstMs;
        }
        lost_ |= away_;
        away_ = 0;
        awayBoth_ = false;
        seenAt_ = now;
        return kPhoneBack;
    }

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

    bool running_, awayBoth_;
    uint64_t lost_, last_, away_;
    uint32_t lostAt_, next_, askedAt_, seenAt_, awayAt_, backAfter_;
    unsigned asked_;
    uint32_t dropAt_[2];  // the last drop of the calls [0] and of the audio [1], by the phone or on its own
    bool dropKnown_[2];
};

}  // namespace evo

#endif
