// Copyright (c) 2026 Jiraiya43
// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// platform/picture_delay.hpp: the order and the thread on which PictureDelay hands the frames
// over, each at the time it is given (the music clock's, platform/music_clock.hpp), never two in the sink at once.
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include <vector>

#include "../platform/picture_delay.hpp"

static int failures = 0;
#define CHECK(cond)                                                         \
    do {                                                                    \
        if (!(cond)) {                                                      \
            ++failures;                                                     \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        }                                                                   \
    } while (0)

using evo::PictureDelay;

// ---- PictureDelay: the thread ----

struct Taken {
    unsigned number;
    uint32_t atMs;
    bool onCaller;
};

static pthread_mutex_t g_mu = PTHREAD_MUTEX_INITIALIZER;
static std::vector<Taken> g_taken;
static pthread_t g_caller;
static unsigned g_slowMs = 0;
static unsigned g_inside = 0, g_entered = 0;  // under g_mu
static bool g_overlap = false;                // two threads in the sink at once

static void sink(const uint8_t* data, size_t len, uint64_t, void*) {
    Taken t;
    t.number = len ? data[0] : 0;
    t.atMs = evo::monoMs();
    t.onCaller = pthread_equal(pthread_self(), g_caller) != 0;
    pthread_mutex_lock(&g_mu);
    g_overlap = g_overlap || g_inside != 0;
    ++g_inside;
    ++g_entered;
    const unsigned slowMs = g_slowMs;
    pthread_mutex_unlock(&g_mu);
    if (slowMs) {
        usleep(slowMs * 1000);
    }
    pthread_mutex_lock(&g_mu);
    --g_inside;
    g_taken.push_back(t);
    pthread_mutex_unlock(&g_mu);
}

static void slow(unsigned ms) {
    pthread_mutex_lock(&g_mu);
    g_slowMs = ms;
    pthread_mutex_unlock(&g_mu);
}

// The sink was entered `n` times in all (the last one may still be inside).
static bool waitEntered(unsigned n, unsigned withinMs) {
    for (unsigned waited = 0;; waited += 2) {
        pthread_mutex_lock(&g_mu);
        const bool there = g_entered >= n;
        pthread_mutex_unlock(&g_mu);
        if (there || waited >= withinMs) {
            return there;
        }
        usleep(2000);
    }
}

static size_t taken() {
    pthread_mutex_lock(&g_mu);
    const size_t n = g_taken.size();
    pthread_mutex_unlock(&g_mu);
    return n;
}

static bool waitTaken(size_t n, unsigned withinMs) {
    for (unsigned waited = 0; waited < withinMs; waited += 5) {
        if (taken() >= n) {
            return true;
        }
        usleep(5000);
    }
    return taken() >= n;
}

// A frame held waitMs (0: not held).
static void put(PictureDelay& delay, unsigned number, uint64_t ptsUs, uint32_t waitMs) {
    uint8_t frame[64];
    memset(frame, static_cast<int>(number), sizeof(frame));
    const uint32_t now = evo::monoMs();
    delay.put(frame, sizeof(frame), ptsUs, now, waitMs != 0, now + waitMs);
}

// The holds PictureDelay counted since the last call.
static unsigned heldSince(PictureDelay& delay, uint32_t& longestMs) {
    unsigned held = 0, waiting = 0;
    delay.take(held, longestMs, waiting);
    return held;
}

static void checkThread() {
    g_caller = pthread_self();
    PictureDelay delay;
    CHECK(delay.start(sink, nullptr));

    // No wait, nothing waiting: handed over on the caller's thread, before put() returns.
    put(delay, 1, 1000000, 0);
    CHECK(taken() == 1 && g_taken[0].number == 1 && g_taken[0].onCaller);

    // A wait: handed over that much later, on the other thread, in order.
    const uint32_t t0 = evo::monoMs();
    put(delay, 2, 2000000, 200);
    put(delay, 3, 2033000, 200);
    CHECK(taken() == 1);  // not yet
    CHECK(waitTaken(3, 1000));
    CHECK(g_taken[1].number == 2 && g_taken[2].number == 3 && !g_taken[1].onCaller && !g_taken[2].onCaller);
    CHECK(g_taken[1].atMs - t0 >= 190 && g_taken[1].atMs - t0 <= 900);  // a busy PC wakes the thread late
    CHECK(g_taken[2].atMs >= g_taken[1].atMs);

    // A frame with no wait behind frames that wait: after them, never before, and they go at once.
    const uint32_t t1 = evo::monoMs();
    put(delay, 4, 3000000, 800);
    put(delay, 5, 3033000, 800);
    put(delay, 6, 3066000, 0);
    CHECK(waitTaken(6, 600));  // well before the 800 ms
    CHECK(g_taken[3].number == 4 && g_taken[4].number == 5 && g_taken[5].number == 6);
    CHECK(g_taken[5].atMs - t1 < 600);
    // Once they are gone the next one is handed over on the caller's thread again.
    put(delay, 7, 3100000, 0);
    CHECK(taken() == 7 && g_taken[6].number == 7 && g_taken[6].onCaller);

    // drop(): what waits never reaches the sink, and no frame is in the sink when it returns.
    uint32_t longest = 0;
    heldSince(delay, longest);
    slow(150);
    put(delay, 8, 4000000, 1);  // in the sink within a few ms, for 150 ms
    put(delay, 9, 4033000, 2000);
    put(delay, 10, 4066000, 2000);
    CHECK(waitEntered(8, 2000));
    delay.drop();
    const size_t afterDrop = taken();
    CHECK(afterDrop == 8 && g_taken[7].number == 8);  // the one in hand was finished, the two others dropped
    slow(0);
    usleep(100000);
    CHECK(taken() == afterDrop);
    CHECK(heldSince(delay, longest) == 3 && longest == 2000);
    CHECK(heldSince(delay, longest) == 0 && longest == 0);

    // A frame with no wait while the thread hands one over: behind it, never beside it (one thread at a time in the
    // decoder's feed), and on the thread.
    slow(150);
    put(delay, 20, 6000000, 1);
    CHECK(waitEntered(9, 2000));  // the thread is in the sink with it
    const uint32_t t3 = evo::monoMs();
    put(delay, 21, 6033000, 0);
    CHECK(evo::monoMs() - t3 < 100 && taken() == 8);  // queued: the call came back before the sink was free
    CHECK(waitTaken(10, 2000));
    slow(0);
    CHECK(g_taken[8].number == 20 && g_taken[9].number == 21 && !g_taken[9].onCaller);
    pthread_mutex_lock(&g_mu);
    CHECK(!g_overlap);
    pthread_mutex_unlock(&g_mu);

    // A held frame after frames that were told to go at once: the frames go on at their times (a wait of 0 for one
    // frame does not empty what waits once a wait is back).
    slow(120);
    put(delay, 30, 7000000, 1);
    CHECK(waitEntered(11, 2000));  // the thread is busy with it for 120 ms
    put(delay, 31, 7033000, 700);
    put(delay, 32, 7066000, 0);    // "at once": after 31
    put(delay, 33, 7100000, 700);  // a wait again
    slow(0);
    usleep(350000);
    CHECK(taken() == 11 && g_taken[10].number == 30);  // 31 still waits for its time, 32 and 33 behind it
    CHECK(waitTaken(14, 2000));
    CHECK(g_taken[11].number == 31 && g_taken[12].number == 32 && g_taken[13].number == 33);
    heldSince(delay, longest);

    // A due time already past is not held; one further than kLongestMs is held kLongestMs; one given with hold false
    // is not held, whatever its time.
    const size_t now0 = taken();
    uint8_t one[8] = {42};
    uint32_t t = evo::monoMs();
    delay.put(one, sizeof(one), 8000000, t, true, t - 500);
    CHECK(taken() == now0 + 1 && g_taken[now0].onCaller && heldSince(delay, longest) == 0);
    t = evo::monoMs();
    delay.put(one, sizeof(one), 8033000, t, false, t + 900);
    CHECK(taken() == now0 + 2 && g_taken[now0 + 1].onCaller && heldSince(delay, longest) == 0);
    t = evo::monoMs();
    delay.put(one, sizeof(one), 8066000, t, true, t + 60000);
    CHECK(heldSince(delay, longest) == 1 && longest == PictureDelay::kLongestMs);
    delay.drop();
    CHECK(taken() == now0 + 2);

    // More bytes than may wait: everything goes at once too.
    {
        std::vector<uint8_t> large(1u << 20, 50);
        const size_t first = taken();
        const unsigned frames = static_cast<unsigned>(PictureDelay::kMostBytes >> 20) + 2;
        for (unsigned i = 0; i < frames; ++i) {
            const uint32_t at = evo::monoMs();
            delay.put(large.data(), large.size(), 8600000 + i * 33000ull, at, true, at + 2500);
        }
        CHECK(waitTaken(first + frames, 1500));  // not the 2.5 s of their hold
    }

    // More than may wait: everything goes at once, kRushGapMs apart and in order, long before its time (the frames
    // are stamped 33 ms apart and held 2.5 s: the last one would go 9 s from now).
    const size_t before = taken();
    const unsigned many = PictureDelay::kMostFrames + 5;
    const uint32_t t2 = evo::monoMs();
    for (unsigned i = 0; i < many; ++i) {
        put(delay, 100 + i % 100, 5000000 + i * 33000ull, 2500);
    }
    const bool all = waitTaken(before + many, many * PictureDelay::kRushGapMs + 3000);
    CHECK(all && evo::monoMs() - t2 >= (many - 1) * PictureDelay::kRushGapMs);
    CHECK(all && g_taken[before].atMs - t2 < 1500);  // the first one at once, not after its 2.5 s
    bool ordered = all;
    for (unsigned i = 0; ordered && i < many; ++i) {
        ordered = g_taken[before + i].number == 100 + i % 100;
    }
    CHECK(ordered);

    // stop(): joined, what waits dropped; frames are then handed over on the caller's thread whatever their wait.
    put(delay, 11, 9000000, 2000);
    delay.stop();
    const size_t stopped = taken();
    put(delay, 12, 9033000, 2000);
    CHECK(taken() == stopped + 1 && g_taken[stopped].number == 12 && g_taken[stopped].onCaller);
    pthread_mutex_lock(&g_mu);
    CHECK(!g_overlap);
    pthread_mutex_unlock(&g_mu);
}

int main() {
    checkThread();
    if (failures) {
        fprintf(stderr, "test_picture_delay: %d failure(s)\n", failures);
        return 1;
    }
    puts("PASS picture delay");
    return 0;
}
