// Copyright (c) 2026 Jiraiya43
// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// CarPlay's source served by the service in a car without BMW's CarPlay (aux_source.hpp).
#include "aux_source.hpp"

#include <stddef.h>
#include <stdio.h>

#include "evo_log.hpp"

namespace evo {

namespace {

const uint8_t kManagerFblock = 0xF3, kManagerInstance = 0x08;  // the audio stream manager
const uint16_t kStreamAllocate = 0x200, kStreamDeAllocate = 0x201;

const uint16_t kAllocate = 0x101, kDeAllocate = 0x102, kSourceActivity = 0x103, kRequestConnection = 0xCE5;

const uint32_t kOpStartResult = 0x2, kOpErrorAck = 0x9, kOpResultAck = 0xD, kOpError = 0xF;
const uint32_t kLastRequestOp = 0x8;  // the operations above it are reports

// The MOST protocol's error codes.
const uint8_t kNoSuchFunction = 0x03, kNoSuchOperation = 0x04, kWrongLength = 0x05, kWrongParameter = 0x06,
              kBusy = 0x40;

// Each source's channels on the ring, as CARPLAY's own table has them.
const uint8_t kWidths[AuxSource::kSources] = {4, 4, 4, 2, 2, 4, 2, 4, 4};
const size_t kChannelsMax = 8;
// The stream manager's status: [fblock][instance][source][width][channels].
const size_t kManagerHeader = 4;

std::vector<uint8_t> bytes(uint8_t a) {
    return std::vector<uint8_t>(1, a);
}

std::vector<uint8_t> bytes(uint8_t a, uint8_t b) {
    const uint8_t d[] = {a, b};
    return std::vector<uint8_t>(d, d + sizeof(d));
}

}  // namespace

AuxSource::AuxSource() : ours_(false), closing_(false), nowMs_(0), refusals_(0), refusedAtMs_(0) {}

// The block last: the car's first request may come as soon as it is there.
bool AuxSource::take(uint32_t nowMs, VmostPort& port, char* why, size_t whySize) {
    int rc = port.shadow(kManagerFblock, kManagerInstance, true);
    if (rc != 0) {
        snprintf(why, whySize, "copy of f3.08 refused (%d)", rc);
        return false;
    }
    rc = port.registerBlock(kFblock, kInstance, true);
    if (rc != 0) {
        port.shadow(kManagerFblock, kManagerInstance, false);
        snprintf(why, whySize, "registration refused (%d)", rc);
        return false;
    }
    nowMs_ = nowMs;
    ours_ = true;
    return true;
}

bool AuxSource::wants(const VmostMsgView& m) const {
    if (!ours_) {
        return false;
    }
    if (m.fblock == kFblock && m.inst == kInstance) {
        return m.op <= kLastRequestOp;
    }
    return m.fblock == kManagerFblock && m.inst == kManagerInstance && m.op > kLastRequestOp &&
           (m.fkt == kStreamAllocate || m.fkt == kStreamDeAllocate);
}

void AuxSource::onMessage(const VmostMsgView& m) {
    if (m.fblock == kFblock) {
        onRequest(m);
    } else {
        onManager(m);
    }
}

void AuxSource::onRequest(const VmostMsgView& m) {
    if (m.fkt == kRequestConnection && m.op == kMostOpStartResultAck && m.len >= 7) {
        std::vector<uint8_t> yes(m.data, m.data + 4);
        yes.push_back(1);
        reply(m.addr, m.fkt, kOpResultAck, yes);
        return;
    }
    if (m.fkt != kAllocate && m.fkt != kDeAllocate && m.fkt != kSourceActivity) {
        refuse(m, kNoSuchFunction);
        return;
    }
    if (m.op != kOpStartResult) {
        refuse(m, kNoSuchOperation);
        return;
    }
    if (m.len < (m.fkt == kSourceActivity ? 2 : 1)) {
        reply(m.addr, m.fkt, kOpError, bytes(kWrongLength));
        return;
    }
    const uint8_t number = m.data[0];
    if (number < 1 || number > kSources) {
        reply(m.addr, m.fkt, kOpError, bytes(kWrongParameter, number));
    } else if (m.fkt == kAllocate) {
        allocate(number, m.addr);
    } else if (m.fkt == kDeAllocate) {
        deallocate(number, m.addr);
    } else {
        reply(m.addr, m.fkt, kMostOpStatus, bytes(number, m.data[1]));
    }
}

void AuxSource::allocate(uint8_t number, uint16_t asker) {
    Source& s = source(number);
    if (s.stage == kHeld && !closing_) {
        tellAllocated(number, asker);
    } else if (s.stage != kFree || closing_) {
        busy(asker, kAllocate);
    } else {
        s.stage = kAsked;
        s.asker = asker;
        s.sinceMs = nowMs_;
        std::vector<uint8_t> d = bytes(kFblock, kInstance);
        d.push_back(number);
        d.push_back(kWidths[number - 1]);
        askManager(kStreamAllocate, d);
    }
}

void AuxSource::deallocate(uint8_t number, uint16_t asker) {
    Source& s = source(number);
    if (s.stage == kFree) {
        reply(asker, kDeAllocate, kMostOpStatus, bytes(number));
    } else if (s.stage == kHeld) {
        returnChannels(number, asker);
    } else if (s.stage == kReturning && s.asker == 0) {
        s.asker = asker;  // going back already, at the stop
    } else {
        busy(asker, kDeAllocate);
    }
}

void AuxSource::tellAllocated(uint8_t number, uint16_t to) {
    const std::vector<uint8_t>& channels = source(number).channels;
    std::vector<uint8_t> d = bytes(number, 0);
    d.insert(d.end(), channels.begin(), channels.end());
    reply(to, kAllocate, kMostOpStatus, d);
}

void AuxSource::returnChannels(uint8_t number, uint16_t asker) {
    Source& s = source(number);
    s.stage = kReturning;
    s.asker = asker;
    s.sinceMs = nowMs_;
    askReturn(number, s.channels);
    s.channels.clear();
}

void AuxSource::askReturn(uint8_t number, const std::vector<uint8_t>& channels) {
    std::vector<uint8_t> d = bytes(kFblock, kInstance);
    d.push_back(number);
    d.insert(d.end(), channels.begin(), channels.end());
    askManager(kStreamDeAllocate, d);
}

void AuxSource::onManager(const VmostMsgView& m) {
    const bool ends = m.op == kMostOpStatus || m.op == kOpError;  // anything else: it works on it
    const uint8_t* d = m.data;
    size_t len = m.len;
    if (m.op == kOpError && len > 0 && d[0] != kFblock) {  // the error's code, as the MOST protocol puts it, first
        ++d;
        --len;
    }
    if (!ends || len < 3 || d[0] != kFblock || d[1] != kInstance || d[2] < 1 || d[2] > kSources) {
        return;
    }
    const uint8_t number = d[2];
    Source& s = source(number);
    if (m.fkt == kStreamAllocate) {
        std::vector<uint8_t> channels;
        if (m.op == kMostOpStatus && len > kManagerHeader) {
            channels.assign(d + kManagerHeader,
                            d + (len < kManagerHeader + kChannelsMax ? len : kManagerHeader + kChannelsMax));
        }
        if (s.stage == kAsked) {
            s.channels = channels;
            s.stage = channels.empty() ? kFree : kHeld;
            if (channels.empty()) {
                busy(s.asker, kAllocate);
            } else {
                tellAllocated(number, s.asker);
            }
        } else if (!channels.empty() && s.stage == kFree) {  // too late: nobody waits for them any more
            s.channels = channels;
            returnChannels(number, 0);
        } else if (!channels.empty() && channels != s.channels) {  // too late, and it was asked again since
            askReturn(number, channels);
        }
    } else if (m.fkt == kStreamDeAllocate && s.stage == kReturning) {
        s.stage = kFree;
        if (s.asker) {
            reply(s.asker, kDeAllocate, kMostOpStatus, bytes(number));
        }
    }
}

// The stream manager did not answer in time (all: is waited for no longer): who asked is told, and may ask again.
void AuxSource::unanswered(bool all) {
    for (uint8_t number = 1; number <= kSources; ++number) {
        Source& s = source(number);
        if ((s.stage != kAsked && s.stage != kReturning) || (!all && nowMs_ - s.sinceMs < kManagerAnswerMs)) {
            continue;
        }
        if (s.stage == kAsked) {
            busy(s.asker, kAllocate);
        } else if (s.asker) {
            reply(s.asker, kDeAllocate, kMostOpStatus, bytes(number));
        }
        s.stage = kFree;
    }
}

void AuxSource::answer(uint32_t nowMs, VmostPort& port) {
    nowMs_ = nowMs;
    unanswered(false);
    flush(port);
}

void AuxSource::giveBack(VmostPort& port) {
    if (!ours_) {
        return;
    }
    closing_ = true;
    const uint32_t start = monoMs();
    for (bool read = false; port.linked(); read = true) {
        nowMs_ = monoMs();
        bool waiting = false;
        for (uint8_t number = 1; number <= kSources; ++number) {
            if (source(number).stage == kHeld) {
                returnChannels(number, 0);
            }
            waiting |= source(number).stage != kFree;
        }
        flush(port);
        waiting |= owes();
        // What already arrived is read once at least: the car may just have asked something.
        if ((read && !waiting) || monoMs() - start >= kGiveBackMs) {
            break;
        }
        port.pump(20);
    }
    if (port.linked()) {
        unanswered(true);
        flush(port);
        port.registerBlock(kFblock, kInstance, false);
        port.shadow(kManagerFblock, kManagerInstance, false);
    }
    lost();
}

void AuxSource::lost() {
    ours_ = false;
    out_.clear();
    refusals_ = 0;
    for (Source& s : sources_) {
        s = Source();
    }
}

void AuxSource::reply(uint16_t to, uint16_t fkt, uint32_t op, const std::vector<uint8_t>& data) {
    const Message m = {to, kFblock, kInstance, fkt, op, data};
    out_.push_back(m);
}

void AuxSource::askManager(uint16_t fkt, const std::vector<uint8_t>& data) {
    const Message m = {0xFFFF, kManagerFblock, kManagerInstance, fkt, kOpStartResult, data};
    out_.push_back(m);
}

void AuxSource::busy(uint16_t to, uint16_t fkt) {
    reply(to, fkt, kOpError, bytes(kBusy, 0));
}

// A request that carries a handle gets it back with the error.
void AuxSource::refuse(const VmostMsgView& m, uint8_t error) {
    if (m.op >= kMostOpStartResultAck && m.len >= 2) {
        std::vector<uint8_t> d = bytes(m.data[0], m.data[1]);
        d.push_back(error);
        reply(m.addr, m.fkt, kOpErrorAck, d);
    } else {
        reply(m.addr, m.fkt, kOpError, bytes(error));
    }
}

// In order: what vmostd refused goes again before the rest, until it is given up.
void AuxSource::flush(VmostPort& port) {
    if (refusals_ && nowMs_ - refusedAtMs_ < kSendAgainMs) {
        return;
    }
    size_t done = 0;
    while (done < out_.size()) {
        const Message& q = out_[done];
        VmostMsgOut m;
        buildVmostGet(m, q.fblock, q.inst, q.fkt, q.data.data(), static_cast<uint16_t>(q.data.size()));
        m.addr = q.addr;
        m.op = q.op;
        if (port.send(m) != 0 && ++refusals_ < kSendTries) {
            refusedAtMs_ = nowMs_;
            break;
        }
        refusals_ = 0;
        ++done;
    }
    out_.erase(out_.begin(), out_.begin() + static_cast<ptrdiff_t>(done));
}

}  // namespace evo
