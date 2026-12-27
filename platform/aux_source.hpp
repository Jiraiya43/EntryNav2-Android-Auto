// Copyright (c) 2026 Jiraiya43
// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// CarPlay's source, AuxiliaryInput 0x24/0x70, served by the service itself in a car where BMW's CARPLAY does not serve
// it: the car connects CarPlay's sound routes (audio_routes.hpp) only to a source that answers. When it is taken, and
// that it never is CARPLAY's: carplay_source.hpp.
//
// Registered with vmostd as the block's owner, the service gets the requests made to it, and answers them as a 2018 F20
// without CarPlay showed they are made (oguzkarcan, #454):
//   0xCE5 RequestConnection  StartResultAck [handle][two bytes][connection][...]: ResultAck, the first four bytes back
//                            and a yes.
//   0x101 Allocate           StartResult [source]: its channels on the ring, [source][0][channels]. They are asked of
//                            the audio stream manager (0xF3/0x08, StreamAllocate 0x200) with the source's width, and
//                            kept until they are given back.
//   0x102 DeAllocate         StartResult [source]: the channels go back to the stream manager (0x201), then [source].
//   0x103 SourceActivity     StartResult [source][activity]: the same two bytes.
// One exchange with the stream manager at a time for a source: meanwhile another request for it is answered "busy".
// Channels that come once nobody waits for them any more go back at once. Any other request gets the error the MOST
// protocol has for it. The stream manager's answers come through a copy of its messages: without it the source is of no
// use, and not registered. A message vmostd refuses to send is tried again, kSendTries times.
//
// At the stop, giveBack(): the channels still held go back, the requests that come meanwhile are answered, then the
// block is given back. (Killed, the service keeps nothing: vmostd frees the block of a client that is gone, but the
// channels it held stay with the stream manager.)
#ifndef ENTRY_AAD_PLATFORM_AUX_SOURCE_HPP
#define ENTRY_AAD_PLATFORM_AUX_SOURCE_HPP

#include <stddef.h>
#include <stdint.h>

#include <vector>

#include "vmost_client.hpp"

namespace evo {

class AuxSource {
public:
    static const uint8_t kFblock = 0x24, kInstance = 0x70;
    static const uint8_t kSources = 9;              // numbered from 1
    static const uint32_t kManagerAnswerMs = 3000;  // the stream manager's answer, awaited this long
    static const uint32_t kGiveBackMs = 1000;       // at the stop, all of its answers
    static const uint32_t kSendAgainMs = 100;       // after a refused send
    static const unsigned kSendTries = 10;

    AuxSource();
    // Registers the block. False when it could not be: nothing is kept, and why says it (a name and vmostd's code).
    bool take(uint32_t nowMs, VmostPort& port, char* why, size_t whySize);
    bool ours() const { return ours_; }
    bool wants(const VmostMsgView& m) const;
    void onMessage(const VmostMsgView& m);
    // Something is to be sent, in dueInMs().
    bool owes() const { return !out_.empty(); }
    int dueInMs() const { return refusals_ ? static_cast<int>(kSendAgainMs) : 0; }
    void answer(uint32_t nowMs, VmostPort& port);
    void giveBack(VmostPort& port);
    // The connection is gone: nothing can be given back.
    void lost();

private:
    enum Stage { kFree, kAsked, kHeld, kReturning };
    struct Source {
        Source() : stage(kFree), asker(0), sinceMs(0) {}
        Stage stage;
        uint16_t asker;                 // who is told when the stream manager answers; 0: nobody
        uint32_t sinceMs;               // when it was asked
        std::vector<uint8_t> channels;  // held, until they are given back
    };
    struct Message {
        uint16_t addr;
        uint8_t fblock, inst;
        uint16_t fkt;
        uint32_t op;
        std::vector<uint8_t> data;
    };

    void reply(uint16_t to, uint16_t fkt, uint32_t op, const std::vector<uint8_t>& data);
    void askManager(uint16_t fkt, const std::vector<uint8_t>& data);
    void busy(uint16_t to, uint16_t fkt);
    void refuse(const VmostMsgView& m, uint8_t error);
    void onRequest(const VmostMsgView& m);
    void onManager(const VmostMsgView& m);
    void allocate(uint8_t number, uint16_t asker);
    void deallocate(uint8_t number, uint16_t asker);
    void tellAllocated(uint8_t number, uint16_t to);
    void returnChannels(uint8_t number, uint16_t asker);
    void askReturn(uint8_t number, const std::vector<uint8_t>& channels);
    void unanswered(bool all);
    void flush(VmostPort& port);

    Source& source(uint8_t number) { return sources_[number - 1]; }

    bool ours_;
    bool closing_;  // no channels taken any more
    uint32_t nowMs_;
    Source sources_[kSources];
    std::vector<Message> out_;
    unsigned refusals_;  // of the first message of out_, by vmostd, the last one at refusedAtMs_
    uint32_t refusedAtMs_;
};

}  // namespace evo

#endif
