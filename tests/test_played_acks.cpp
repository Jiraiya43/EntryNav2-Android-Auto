// Copyright (c) 2026 Jiraiya43
// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The phone's music acked as the car plays it (core/played_acks.hpp): acked once its end is within the lead of what
// the car took, oldest first; one that waited a second anyway; everything at once when the stream stops; the counts
// wrapping at 2^32. Then a phone, a laggy link and the car's output simulated millisecond by millisecond: with the
// lead of the unit's Wi-Fi, round trips of 100, 200 and 300 ms and a stall of 400 ms, and with USB's, round trips up to
// 100 ms and a stall of 150 ms, the music never runs dry, nothing is dropped and the phone's
// lead stays bounded.
#include <stdio.h>
#include <stdlib.h>

#include <deque>
#include <utility>
#include <vector>

#include "played_acks.hpp"

#define CHECK(x)                                                 \
    do {                                                         \
        if (!(x)) {                                              \
            fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #x); \
            exit(1);                                             \
        }                                                        \
    } while (0)

namespace {

using aa::PlayedAcks;

const uint32_t kPerSecond = 48000 * 2 * 2;  // the music: 48 kHz stereo, 16 bits
const uint32_t kPerMs = kPerSecond / 1000;

// Messages of 7680 bytes (40 ms) from `base` in the output's count, at `t`.
void acked(uint32_t base, uint32_t t) {
    PlayedAcks acks;
    CHECK(acks.empty());
    for (uint32_t i = 1; i <= 3; ++i) {
        acks.add(base + 7680 * i, t + i);
    }
    CHECK(acks.size() == 3);
    // No lead: acked once taken whole. Part of the first: still waiting; all of it: one ack.
    CHECK(acks.due(base, 0, t + 10) == 0);
    CHECK(acks.due(base + 7679, 0, t + 20) == 0);
    CHECK(acks.due(base + 7680, 0, t + 30) == 1 && acks.size() == 2);
    // A lead of a message and a bit: the next one is near enough, the last is not yet.
    CHECK(acks.due(base + 7680, 7680 + 100, t + 35) == 1 && acks.size() == 1);
    CHECK(acks.due(base + 7680, 2 * 7680 - 1, t + 36) == 0);
    CHECK(acks.due(base + 7680, 2 * 7680, t + 37) == 1 && acks.empty());
    CHECK(acks.forced() == 0);
}

void forced() {
    PlayedAcks acks;
    acks.add(7680, 1000);
    acks.add(2 * 7680, 1500);
    // The output took nothing: the first acked once it waited a second, the second half a second later.
    CHECK(acks.due(0, 0, 1999) == 0);
    CHECK(acks.due(0, 0, 2000) == 1 && acks.forced() == 1);
    CHECK(acks.due(0, 0, 2499) == 0);
    CHECK(acks.due(0, 0, 2500) == 1 && acks.forced() == 2 && acks.empty());
    // One near enough is not counted as forced, even late.
    acks.add(3 * 7680, 3000);
    CHECK(acks.due(2 * 7680, 7680, 9000) == 1 && acks.forced() == 2);
    acks.reset();
    CHECK(acks.forced() == 0);
}

void flushed() {
    PlayedAcks acks;
    for (uint32_t i = 1; i <= 4; ++i) {
        acks.add(100 * i, 0);
    }
    CHECK(acks.flush() == 4 && acks.empty() && acks.due(0, 0, 5000) == 0);
}

// A phone past any window: the list stays bounded, its oldest acked at once. The lead in bytes of the format.
void bounded() {
    PlayedAcks acks;
    for (uint32_t i = 1; i <= PlayedAcks::kMaxWaiting + 3; ++i) {
        acks.add(i, 0);
    }
    CHECK(acks.due(0, 0, 1) == 3 && acks.size() == PlayedAcks::kMaxWaiting);
    // A tenth of a second less than the music's latency: 0.8 s over the unit's Wi-Fi, 0.2 s over USB.
    CHECK(PlayedAcks::leadMs(800) == 700 && PlayedAcks::leadMs(200) == 100 && PlayedAcks::leadMs(50) == 0);
    CHECK(PlayedAcks::leadBytes(kPerSecond, 700) == 700 * kPerMs);
    CHECK(PlayedAcks::leadBytes(16000 * 2, 100) == 100 * 32);  // 16 kHz mono: its own bytes
}

// What the simulation saw.
struct Played {
    unsigned underruns;   // the car's output ran dry after it started
    uint32_t mostQueued;  // the most waiting in the output's queue, bytes
    uint32_t mostAhead;   // the most the phone was ahead of what the car played, bytes
    unsigned forced;
};

// A phone that always has music and sends a 10 ms message whenever its window allows; a link that takes half a round
// trip each way and holds everything for stallMs from stallAt; the car's output: what came waits in its queue, goes
// to ALSA's 200 ms buffer 20 ms at a time as room frees, ALSA starting once its buffer is full and playing 1 ms a
// millisecond; the acks as AASession sends them. 20 s.
Played simulate(uint32_t leadMs, uint32_t roundTripMs, uint32_t stallAt, uint32_t stallMs) {
    const uint32_t message = 10 * kPerMs, chunk = 20 * kPerMs, buffer = 200 * kPerMs;
    const uint32_t lead = PlayedAcks::leadBytes(kPerSecond, leadMs);
    std::deque<std::pair<uint32_t, uint32_t>> toCar;  // a message: when it arrives, the count at its end
    std::deque<uint32_t> toPhone;                     // an ack: when it arrives
    PlayedAcks acks;
    unsigned unacked = 0;  // as the phone counts them
    uint32_t sent = 0, given = 0, taken = 0, inAlsa = 0, played = 0;
    bool running = false, started = false;
    Played p = {0, 0, 0, 0};
    // Half a round trip later, or the end of the stall when it falls in it or is sent during it.
    const auto arrival = [&](uint32_t t) {
        const uint32_t at = t + roundTripMs / 2;
        const bool stalled = (at >= stallAt && at < stallAt + stallMs) || (t >= stallAt && t < stallAt + stallMs);
        return stalled && at < stallAt + stallMs ? stallAt + stallMs : at;
    };
    for (uint32_t t = 0; t < 20000; ++t) {
        while (!toPhone.empty() && toPhone.front() <= t) {
            toPhone.pop_front();
            --unacked;
        }
        while (unacked < PlayedAcks::kWindow) {
            sent += message;
            ++unacked;
            toCar.push_back(std::make_pair(arrival(t), sent));
        }
        while (!toCar.empty() && toCar.front().first <= t) {
            given = toCar.front().second;
            toCar.pop_front();
            acks.add(given, t);
        }
        while (given != taken) {
            const uint32_t take = given - taken < chunk ? given - taken : chunk;
            if (buffer - inAlsa < take) {
                break;
            }
            taken += take;
            inAlsa += take;
            if (!running && inAlsa >= buffer) {
                running = started = true;
            }
        }
        for (unsigned n = acks.due(taken, lead, t); n > 0; --n) {
            toPhone.push_back(arrival(t));
        }
        if (running) {
            const uint32_t now = inAlsa < kPerMs ? inAlsa : kPerMs;
            inAlsa -= now;
            played += now;
            if (now < kPerMs) {
                running = false;  // ran dry: it starts again once its buffer is full
                ++p.underruns;
            }
        }
        p.mostQueued = given - taken > p.mostQueued ? given - taken : p.mostQueued;
        p.mostAhead = started && given - played > p.mostAhead ? given - played : p.mostAhead;
    }
    p.forced = acks.forced();
    return p;
}

void laggyLink(uint32_t leadMs, const std::vector<uint32_t>& roundTrips, uint32_t stallMs) {
    const uint32_t message = 10 * kPerMs;
    const uint32_t lead = PlayedAcks::leadBytes(kPerSecond, leadMs);
    // The car's queue keeps room for the lead and one more message than the window (EvoAudioOut::roomFor).
    const uint32_t room = lead + (PlayedAcks::kWindow + 1) * message;
    for (size_t i = 0; i < roundTrips.size(); ++i) {
        const Played p = simulate(leadMs, roundTrips[i], 8000, stallMs);
        if (p.underruns || p.mostQueued > room) {
            fprintf(stderr, "round trip %u ms: %u underruns, %u ms queued at most\n", roundTrips[i], p.underruns,
                    p.mostQueued / kPerMs);
        }
        CHECK(p.underruns == 0);
        CHECK(p.mostQueued <= room);                                                              // nothing dropped
        CHECK(p.mostAhead <= lead + PlayedAcks::kWindow * message + 200 * kPerMs + 20 * kPerMs);  // bounded
        CHECK(p.forced == 0);
    }
}

}  // namespace

int main() {
    acked(0, 5000);
    acked(0xFFFFF000u, 0xFFFFFF00u);  // both counts and the clock wrap
    forced();
    flushed();
    bounded();
    puts("PASS played acks: acked once near what the car took, oldest first; anyway after a second; all at a stop");
    laggyLink(PlayedAcks::leadMs(800), {100, 200, 300}, 400);
    laggyLink(PlayedAcks::leadMs(200), {2, 20, 100}, 150);
    puts(
        "PASS played acks, laggy link: the unit's Wi-Fi with 100, 200 and 300 ms round trips and a 400 ms stall, USB "
        "with 2, 20 and 100 ms and a 150 ms stall, never dry, nothing dropped");
    return 0;
}
