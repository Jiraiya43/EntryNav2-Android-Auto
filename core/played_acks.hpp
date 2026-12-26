// Copyright (c) 2026 Jiraiya43
// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Sound through Android Auto: the phone's music acked as the car plays it. Pure. tests/test_played_acks.cpp.
//
// The phone keeps at most a window of messages of its music without an ack (our setup answer for that channel). Acked
// as they arrive, its music runs on the phone's own clock: after a Wi-Fi stall it sends at once all it held back, and
// a phone whose clock runs fast fills the car's queue until its oldest sound is dropped. Here a message is acked once
// the sound the car's output has still to take, up to the end of that message, is no more than a lead: the phone
// keeps that lead and its window ahead of the car and no more, sends as fast as the car plays, and a lag of the link
// or a stall shorter than the lead is not heard. A message not acked kForceMs after it came is acked anyway: an
// output that plays nothing yet (its route not granted) slows the phone, never stops it.
//
// kWindow, the window asked of the phone for its music with these acks: the phone sends at most a window of messages
// per round trip of the link. Ten messages of 10 ms are 100 ms of music per round trip: with 300 ms round trips the
// phone falls behind the car whatever the acks (acked as they arrive too). 32 keeps it ahead up to 300 ms round trips.
// The lead leaves the phone free while its music waits here for the music clock's base latency (0.8 s after the
// quickest way through the unit's own Wi-Fi, 0.2 s over USB, platform/music_clock.hpp): it is that latency less
// kUnderLatencyMs (leadMs), so that a message is acked about a tenth of a second after it came. The car counts the
// latency above its base as taken (CarAudio::takenQuery), so that it stays so as the latency grows.
//
// Positions are the car output's count of the bytes it was given on the channel, wrapping at 2^32; the lead is in
// bytes of the output's format.
#ifndef ENTRY_AAD_CORE_PLAYED_ACKS_HPP
#define ENTRY_AAD_CORE_PLAYED_ACKS_HPP

#include <stddef.h>
#include <stdint.h>

#include <deque>

namespace aa {

class PlayedAcks {
public:
    static const uint32_t kUnderLatencyMs = 100;  // the lead, less than the music's base latency by this
    static const uint32_t kWindow = 32;           // the music's max_unacked, with these acks
    static const uint32_t kForceMs = 1000;        // a message not acked this long after it came is acked anyway
    static const size_t kMaxWaiting = 64;         // more than the window: beyond, the oldest is acked at once

    PlayedAcks() : forced_(0) {}

    // The sound the phone may keep ahead of what the car's output took, for music heard latencyMs after it came.
    static uint32_t leadMs(uint32_t latencyMs) { return latencyMs > kUnderLatencyMs ? latencyMs - kUnderLatencyMs : 0; }
    // A lead in bytes, for a stream of perSecond bytes a second.
    static uint32_t leadBytes(uint32_t perSecond, uint32_t leadMs) {
        return static_cast<uint32_t>(static_cast<uint64_t>(perSecond) * leadMs / 1000);
    }

    // A new session: nothing waits.
    void reset() {
        waiting_.clear();
        forced_ = 0;
    }
    bool empty() const { return waiting_.empty(); }
    size_t size() const { return waiting_.size(); }

    // A message of the stream, whose sound ends at `end` in the output's count, came at nowMs.
    void add(uint32_t end, uint32_t nowMs) {
        Waiting w = {end, nowMs};
        waiting_.push_back(w);
    }
    // The acks due now, oldest first, taken off the list: the messages whose end is no more than `lead` bytes past
    // what the output took (`taken`, its count), and those that waited kForceMs.
    unsigned due(uint32_t taken, uint32_t lead, uint32_t nowMs) {
        unsigned n = 0;
        while (!waiting_.empty()) {
            const Waiting& w = waiting_.front();
            const bool near = static_cast<int32_t>(w.end - taken) <= static_cast<int32_t>(lead);
            if (!near && nowMs - w.since < kForceMs && waiting_.size() <= kMaxWaiting) {
                break;
            }
            if (!near) {
                ++forced_;
            }
            waiting_.pop_front();
            ++n;
        }
        return n;
    }
    // Every message waiting acked now (its stream stopped or started again): how many.
    unsigned flush() {
        const unsigned n = static_cast<unsigned>(waiting_.size());
        waiting_.clear();
        return n;
    }
    // Messages acked before the car took them up to the lead, since reset().
    unsigned forced() const { return forced_; }

private:
    struct Waiting {
        uint32_t end;    // the output's count of bytes given, once this message's sound was given
        uint32_t since;  // when it came
    };
    std::deque<Waiting> waiting_;
    unsigned forced_;
};

}  // namespace aa

#endif  // ENTRY_AAD_CORE_PLAYED_ACKS_HPP
