// Copyright (c) 2026 Jiraiya43
// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// For the session tests: a clock that moves only when the test moves it (AASession::setClock), so that the session's
// time limits are reached in a moment instead of waited for.
#ifndef ENTRY_AAD_TESTS_SESSION_CLOCK_HPP
#define ENTRY_AAD_TESTS_SESSION_CLOCK_HPP

#include <stdint.h>
#include <unistd.h>

#include <atomic>

#include "aa_session.hpp"

namespace fake {

class SessionClock {
public:
    // How long the session waits on the phone's socket before it looks at this clock again, in real milliseconds.
    static const int kLookMs = 2;

    SessionClock() : movedMs_(0), reads_(0) {}
    // Before the session starts.
    void attach(aa::AASession& session) { session.setClock(read, this, kLookMs); }
    // Starts at an hour, as a head unit's clock reads some time after boot: the session takes 0 for "never" in places.
    uint64_t nowMs() const { return kStartMs + movedMs_.load(); }
    void advance(unsigned ms) { movedMs_ += ms; }
    // Waits until the session thread has seen the time as it is now. A turn of its loop reads the clock once at least
    // and a few times at most (the TLS deadline, the car's location, the silence, a ping's time): after kTurnReads
    // reads, a whole turn ran at that time, and what it sent then is in the socket. True at once when the session is
    // no longer active; false when its thread did not come round within 4 s.
    bool seen(const aa::AASession& session) const {
        const unsigned from = reads_.load();
        for (int waited = 0; waited < 4000; ++waited) {
            if (reads_.load() - from >= kTurnReads || !session.isActive()) {
                return true;
            }
            usleep(1000);
        }
        return false;
    }

private:
    static const uint64_t kStartMs = 3600 * 1000;
    static const unsigned kTurnReads = 8;

    // On the session thread. Counted before the time is read: a read counted after a move sees it.
    static uint64_t read(void* self) {
        SessionClock* clock = static_cast<SessionClock*>(self);
        ++clock->reads_;
        return clock->nowMs() * 1000;
    }

    std::atomic<unsigned> movedMs_;
    std::atomic<unsigned> reads_;
};

}  // namespace fake

#endif  // ENTRY_AAD_TESTS_SESSION_CLOCK_HPP
