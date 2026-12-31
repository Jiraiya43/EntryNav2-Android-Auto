// Copyright (c) 2026 Jiraiya43
// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Test builds only (#79): what an F-series cluster answers at all, when it takes our size reads without a word.

// Reads only, nothing is drawn: the list of its HUD_Terminal's functions (0x000, FktIDs), then the size (0xC04) of
// every handle from 1 to 32, as single calls, then in packets. Run by the drawing code (kombi_most.cpp) once after the
// cluster was told of a guidance in vain, and once while the BMW navigation guides, whose own fields it then shows.
// About 12 s, and three or four log lines each time; no text of the cluster's is ever read.
#ifndef ENTRY_AAD_PLATFORM_KOMBI_MOST_PROBE_HPP
#define ENTRY_AAD_PLATFORM_KOMBI_MOST_PROBE_HPP

#include <stdint.h>
#include <string.h>

#include <cstdio>
#include <string>
#include <utility>
#include <vector>

#include "evo_log.hpp"
#include "kombi_most.hpp"

namespace evo {
namespace kombi {

class ClusterProbe {
public:
    ClusterProbe() : step_(kDone), at_(0), sent_(false), handle_(0), refused_(0), error_(0) {}

    bool running() const { return step_ != kDone; }
    void start(const char* when, uint32_t now) {
        when_ = when;
        next(kFunctions, now);
    }

    // One call per turn at most, 50 ms apart.
    void tick(uint32_t now, uint16_t address, bool packets, VmostPort& port) {
        switch (step_) {
            case kDone:
                return;
            case kFunctions:
                if (!sent_) {
                    send(port, address, 0x000, kMostOpGet, std::vector<uint8_t>(), false);
                    sent_ = true;
                    at_ = now;
                } else if (!functions_.empty() || refused_ || now - at_ >= kWaitMs) {
                    sayFunctions();
                    next(kSingles, now);
                }
                return;
            case kSingles:
            case kPackets:
                if (handle_ < kHandles) {
                    if (now - at_ >= kEveryMs) {
                        ++handle_;
                        send(port, address, hudSize(handle_, true).fkt, kMostOpStartResultAck,
                             hudSize(handle_, true).data, step_ == kPackets);
                        at_ = now;
                    }
                } else if (now - at_ >= kWaitMs) {
                    saySizes();
                    next(step_ == kSingles && packets ? kPackets : kDone, now);
                }
                return;
        }
    }

    // True: an answer to the probe alone, nothing for the drawing code (which takes the sizes too).
    bool onMessage(const VmostMsgView& m) {
        if (step_ == kDone || m.fblock != kHudFblock || m.inst != kHudInstance) {
            return false;
        }
        const bool error = m.op == kMostOpErrorAck || m.op == kMostOpError;
        if (m.fkt == 0x000 && step_ == kFunctions) {
            if (error) {
                refuse(m);
            } else {
                functions_.assign(m.data, m.data + m.len);
            }
            return true;
        }
        if (m.fkt != hudSize(1).fkt || step_ == kFunctions) {
            return false;
        }
        if (error) {
            refuse(m);
            return true;
        }
        uint16_t field;
        FieldSize size;
        if (fieldSize(m.data, m.len, &field, &size)) {
            sizes_.push_back(std::make_pair(field, size));
        }
        return false;
    }

private:
    enum Step { kDone, kFunctions, kSingles, kPackets };
    static const uint32_t kEveryMs = 50, kWaitMs = 3000;
    static const uint16_t kHandles = 32;

    void next(Step step, uint32_t now) {
        step_ = step;
        at_ = now - kEveryMs;
        sent_ = false;
        handle_ = 0;
        refused_ = 0;
        error_ = 0;
        functions_.clear();
        sizes_.clear();
    }

    void refuse(const VmostMsgView& m) {
        ++refused_;
        error_ = m.len >= 3 ? m.data[2] : m.len >= 1 ? m.data[0] : 0;
    }

    static void send(VmostPort& port, uint16_t address, uint16_t fkt, uint32_t op, const std::vector<uint8_t>& data,
                     bool packet) {
        VmostMsgOut m;
        memset(&m, 0, sizeof(m));
        m.addr = address;
        m.fblock = kHudFblock;
        m.inst = kHudInstance;
        m.fkt = fkt;
        m.op = op;
        m.len = static_cast<uint16_t>(data.size());
        m.data = data.empty() ? nullptr : data.data();
        m.channel = packet ? kMostPacketChannel : 0;
        if (port.send(m) == 0 && packet) {
            port.flush(address, kHudFblock, kHudInstance, 0x300);
        }
    }

    void sayFunctions() const {
        std::string text;
        for (size_t i = 0; i < functions_.size() && i < 160; ++i) {
            char byte[4];
            snprintf(byte, sizeof(byte), "%02x", functions_[i]);
            text += byte;
        }
        if (functions_.empty()) {
            text = refused_ ? "refused" : "no answer";
        }
        ELOG("KombiMost", "trial, %s: the functions of the cluster's HUD_Terminal: %u byte(s): %s", when_.c_str(),
             static_cast<unsigned>(functions_.size()), text.c_str());
    }

    void saySizes() const {
        std::string text;
        for (size_t i = 0; i < sizes_.size(); ++i) {
            char one[40];
            snprintf(one, sizeof(one), "%s%u: %ux%u", i ? ", " : " (", sizes_[i].first, sizes_[i].second.w,
                     sizes_[i].second.h);
            text += one;
        }
        text += sizes_.empty() ? "" : ")";
        char refused[48] = "none refused";
        if (refused_) {
            snprintf(refused, sizeof(refused), "%u refused (the last with error %02x)", refused_, error_);
        }
        ELOG("KombiMost", "trial, %s: sizes of the handles 1 to %u asked %s: %u given%s, %s", when_.c_str(),
             static_cast<unsigned>(kHandles), step_ == kSingles ? "as single calls" : "in packets",
             static_cast<unsigned>(sizes_.size()), text.c_str(), refused);
    }

    Step step_;
    std::string when_;
    uint32_t at_;
    bool sent_;
    uint16_t handle_;
    std::vector<uint8_t> functions_;
    std::vector<std::pair<uint16_t, FieldSize>> sizes_;
    unsigned refused_;
    uint8_t error_;
};

}  // namespace kombi
}  // namespace evo

#endif
