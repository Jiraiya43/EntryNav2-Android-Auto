// Copyright (c) 2026 Jiraiya43
// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Whether the phone shows a video (a film, a clip) rather than its own screens, told from what its
// picture weighs.
//
// The music is heard a latency after the quickest way through the link (platform/music_clock.hpp) and the picture
// would be shown as it comes: fine for music under a map, not for a video, whose sound then comes that much after its
// picture. Android Auto does not say which
// one it sends, and the frame rate does not either (25 to 30 a second in both, car logs 17 to 19/12). The weight
// does: a map or a list is a few tens of kB a second, a video 200 to 700 (car, 19/12). So: every one of the last
// kOnS seconds at kVideoBytes or more is a video; every one of the last kOffS seconds under kStillBytes is the
// phone's screens again. A map scrolled by hand weighs like a video for a second or two: kOnS is longer. A session
// opens with a few heavy seconds of its own (its first pictures, its screens sliding in): nothing is called a video in
// its first kSettleS seconds. A map in motion weighs what a video does, and standing still it hardly weighs: the
// caller restarts the count when the car stops and when it moves off (restart()), so that a map that scrolled is not
// taken for a video once the car stands still. Lists and menus gone through at a standstill weigh what a video does
// too (car log 22/12: 150 to 230 kB/s, every picture then 1 s late): nothing is a video while the driver uses Android
// Auto, nor in the kInputS seconds after (input()).
//
// Pure: the bytes are the caller's count, the clock too.
#ifndef ENTRY_AAD_PLATFORM_PICTURE_LOAD_HPP
#define ENTRY_AAD_PLATFORM_PICTURE_LOAD_HPP

#include <stdint.h>

namespace evo {

class PictureLoad {
public:
    static const uint32_t kVideoBytes = 150000;  // a second
    static const uint32_t kStillBytes = 60000;   // a second
    static const unsigned kOnS = 3, kOffS = 10, kSettleS = 15, kInputS = 5;

    PictureLoad() { reset(); }

    // A new session: its screens until told otherwise.
    void reset() {
        started_ = video_ = false;
        filled_ = age_ = 0;
        since_ = total_ = sum_ = lastSecond_ = 0;
        calm_ = kInputS;
        for (unsigned i = 0; i < kOffS; ++i) {
            seconds_[i] = 0;
        }
    }

    // The car stopped or moved off: what the picture weighed before counts no longer, and it is the phone's screens
    // until kOnS whole seconds weigh a video again. The session's first seconds are not waited for a second time.
    void restart(uint32_t nowMs) {
        video_ = false;
        filled_ = 0;
        sum_ = 0;
        if (started_) {
            since_ = nowMs;
        }
        for (unsigned i = 0; i < kOffS; ++i) {
            seconds_[i] = 0;
        }
    }

    // The driver turned, pressed or touched something in Android Auto: its screens move, and must follow at once.
    void input(uint32_t nowMs) {
        restart(nowMs);
        calm_ = 0;
    }

    // total: the bytes of picture received so far, wrapping at 2^32. Any pace; true when video() changed.
    bool add(uint32_t nowMs, uint32_t total) {
        if (!started_) {
            started_ = true;
            since_ = nowMs;
            total_ = total;
            return false;
        }
        sum_ += total - total_;
        total_ = total;
        const bool was = video_;
        while (nowMs - since_ >= 1000) {
            since_ += 1000;
            for (unsigned i = kOffS - 1; i > 0; --i) {
                seconds_[i] = seconds_[i - 1];
            }
            seconds_[0] = lastSecond_ = sum_;
            if (calm_ < kInputS) {
                ++calm_;
                seconds_[0] = 0;  // the driver's doing: weighs nothing
            }
            sum_ = 0;  // a pause of the caller: the seconds it skipped weigh nothing
            filled_ = filled_ < kOffS ? filled_ + 1 : filled_;
            age_ = age_ < kSettleS ? age_ + 1 : age_;
            if (!video_ && age_ >= kSettleS && every(kOnS, true)) {
                video_ = true;
            } else if (video_ && every(kOffS, false)) {
                video_ = false;
            }
        }
        return video_ != was;
    }

    bool video() const { return video_; }
    // The bytes of the last whole second.
    uint32_t lastSecond() const { return lastSecond_; }

private:
    // Each of the last n seconds weighs a video (heavy), or weighs the phone's screens.
    bool every(unsigned n, bool heavy) const {
        if (filled_ < n) {
            return false;
        }
        for (unsigned i = 0; i < n; ++i) {
            if (heavy ? seconds_[i] < kVideoBytes : seconds_[i] >= kStillBytes) {
                return false;
            }
        }
        return true;
    }

    bool started_, video_;
    uint32_t since_, total_, sum_, lastSecond_;
    uint32_t seconds_[kOffS];  // the newest first
    unsigned calm_;            // whole seconds since the driver's last input, up to kInputS
    unsigned filled_, age_;    // whole seconds so far, up to kOffS and kSettleS
};

}  // namespace evo

#endif  // ENTRY_AAD_PLATFORM_PICTURE_LOAD_HPP
