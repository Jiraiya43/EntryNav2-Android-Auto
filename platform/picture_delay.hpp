// Copyright (c) 2026 Jiraiya43
// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// A video's picture shown with its sound.
//
// The car plays the phone's music on the phone's clock, a fixed latency after the quickest way through the link
// (platform/music_clock.hpp), while the picture would go to the decoder as it comes: a video's sound would be heard
// that latency after its picture. So while the phone's picture is a video (picture_load.hpp), each frame waits until
// its due time on that same clock (MusicClock::pictureDue): sound and picture come out together.
//
// PictureDelay keeps the frames that wait and hands them over on a thread of its own, in their order. A frame that
// does not wait, when none waits before it, is handed over on the caller's thread before put() returns, as without
// this class: outside a video nothing changes.
#ifndef ENTRY_AAD_PLATFORM_PICTURE_DELAY_HPP
#define ENTRY_AAD_PLATFORM_PICTURE_DELAY_HPP

#include <errno.h>
#include <pthread.h>
#include <stddef.h>
#include <stdint.h>
#include <time.h>

#include <deque>
#include <vector>

#include "evo_log.hpp"

namespace evo {

class PictureDelay {
public:
    // The frame's taker (the decoder's feed). The data is the caller's until it returns.
    typedef void (*Sink)(const uint8_t* data, size_t len, uint64_t pts, void* user);
    // What may wait: beyond, everything goes at once (the phone sends far more than a video weighs).
    static const size_t kMostBytes = 6u << 20;
    static const unsigned kMostFrames = 200;
    // Frames that go "at once" (the hold ended, or too much waits) still go this far apart: the decoder takes them
    // one by one, and a frame that finds no buffer free within 20 ms is lost (EvoVideo::postVideoFrame).
    static const uint32_t kRushGapMs = 10;

    PictureDelay()
        : sink_(nullptr),
          user_(nullptr),
          started_(false),
          quit_(false),
          handing_(false),
          rush_(false),
          handedMs_(0),
          bytes_(0),
          held_(0),
          longestMs_(0) {
        pthread_condattr_t attr;
        pthread_condattr_init(&attr);
        pthread_condattr_setclock(&attr, CLOCK_MONOTONIC);
        pthread_mutex_init(&mu_, nullptr);
        pthread_cond_init(&cv_, &attr);
        pthread_cond_init(&idle_, &attr);
        pthread_condattr_destroy(&attr);
    }
    ~PictureDelay() {
        stop();
        pthread_cond_destroy(&idle_);
        pthread_cond_destroy(&cv_);
        pthread_mutex_destroy(&mu_);
    }

    // Starts the thread. Without it (false) frames are still handed over, all on the caller's thread.
    bool start(Sink sink, void* user) {
        sink_ = sink;
        user_ = user;
        if (!started_) {
            quit_ = false;
            handedMs_ = monoMs();
            started_ = pthread_create(&thread_, nullptr, stub, this) == 0;
        }
        return started_;
    }
    // What waits is dropped. Not while put() runs.
    void stop() {
        if (started_) {
            pthread_mutex_lock(&mu_);
            quit_ = true;
            pthread_cond_broadcast(&cv_);
            pthread_mutex_unlock(&mu_);
            pthread_join(thread_, nullptr);
            started_ = false;
        }
        drop();
    }

    // The longest a frame waits: a due time further than that is taken as that.
    static const uint32_t kLongestMs = 3000;

    // One frame, read at nowMs: held until dueMs (monoMs(); not before nowMs, not after kLongestMs), or not held (at
    // once, after those that wait). One caller at a time.
    void put(const uint8_t* data, size_t len, uint64_t pts, uint32_t nowMs, bool hold, uint32_t dueMs) {
        pthread_mutex_lock(&mu_);
        const int32_t waitMs = hold ? static_cast<int32_t>(dueMs - nowMs) : 0;
        hold = hold && waitMs > 0;
        if (!hold || !started_) {
            if (frames_.empty() && !handing_) {
                handing_ = true;
                pthread_mutex_unlock(&mu_);
                sink_(data, len, pts, user_);
                pthread_mutex_lock(&mu_);
                handing_ = false;
                pthread_cond_broadcast(&idle_);
                pthread_mutex_unlock(&mu_);
                return;
            }
            rush_ = true;  // those that wait go now, this one behind them
        } else {
            rush_ = false;
        }
        Frame frame;
        frame.pts = pts;
        const uint32_t asked = static_cast<uint32_t>(waitMs > 0 ? waitMs : 0);
        const uint32_t holdMs = hold ? (asked < kLongestMs ? asked : +kLongestMs) : 0;
        frame.dueMs = nowMs + holdMs;
        frames_.push_back(frame);
        frames_.back().data.assign(data, data + len);
        bytes_ += len;
        if (hold) {
            ++held_;
            longestMs_ = holdMs > longestMs_ ? holdMs : longestMs_;
        }
        if (bytes_ > kMostBytes || frames_.size() > kMostFrames) {
            rush_ = true;
        }
        pthread_cond_broadcast(&cv_);
        pthread_mutex_unlock(&mu_);
    }

    // The session ended: what waits is dropped, and no frame is being handed over when this returns.
    void drop() {
        pthread_mutex_lock(&mu_);
        frames_.clear();
        bytes_ = 0;
        rush_ = false;
        while (handing_) {
            pthread_cond_wait(&idle_, &mu_);
        }
        pthread_mutex_unlock(&mu_);
    }

    // For the log: the frames held since the last call, the longest hold among them, and those waiting now.
    void take(unsigned& held, uint32_t& longestMs, unsigned& waiting) {
        pthread_mutex_lock(&mu_);
        held = held_;
        longestMs = longestMs_;
        waiting = static_cast<unsigned>(frames_.size());
        held_ = 0;
        longestMs_ = 0;
        pthread_mutex_unlock(&mu_);
    }

private:
    struct Frame {
        std::vector<uint8_t> data;
        uint64_t pts;
        uint32_t dueMs;
    };

    static void* stub(void* self) {
        static_cast<PictureDelay*>(self)->loop();
        return nullptr;
    }

    void loop() {
        pthread_mutex_lock(&mu_);
        while (!quit_) {
            if (frames_.empty()) {
                rush_ = false;
                pthread_cond_wait(&cv_, &mu_);
                continue;
            }
            const uint32_t nowMs = monoMs();
            const int32_t leftMs = rush_ ? static_cast<int32_t>(handedMs_ + kRushGapMs - nowMs)
                                         : static_cast<int32_t>(frames_.front().dueMs - nowMs);
            if (leftMs > 0) {
                struct timespec until;
                clock_gettime(CLOCK_MONOTONIC, &until);
                const long waitMs = leftMs > 100 ? 100 : leftMs;  // a rush or a stop is seen within that
                until.tv_nsec += waitMs * 1000000L;
                if (until.tv_nsec >= 1000000000L) {
                    until.tv_nsec -= 1000000000L;
                    ++until.tv_sec;
                }
                pthread_cond_timedwait(&cv_, &mu_, &until);
                continue;
            }
            Frame frame;
            frame.data.swap(frames_.front().data);
            frame.pts = frames_.front().pts;
            frames_.pop_front();
            bytes_ -= frame.data.size();
            handing_ = true;
            pthread_mutex_unlock(&mu_);
            sink_(frame.data.data(), frame.data.size(), frame.pts, user_);
            pthread_mutex_lock(&mu_);
            handing_ = false;
            handedMs_ = monoMs();
            pthread_cond_broadcast(&idle_);
        }
        pthread_mutex_unlock(&mu_);
    }

    Sink sink_;
    void* user_;
    pthread_t thread_;
    pthread_mutex_t mu_;
    pthread_cond_t cv_;    // a frame queued, a rush, stop()
    pthread_cond_t idle_;  // no frame is being handed over
    bool started_;
    // Under mu_.
    bool quit_;
    bool handing_;       // a frame is in the sink, on either thread
    bool rush_;          // those that wait go at once, kRushGapMs apart
    uint32_t handedMs_;  // when the thread last came back from the sink
    std::deque<Frame> frames_;
    size_t bytes_;
    unsigned held_;
    uint32_t longestMs_;
};

}  // namespace evo

#endif  // ENTRY_AAD_PLATFORM_PICTURE_DELAY_HPP
