// Copyright (c) 2026 Jiraiya43
// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// A fake vmostd connection and an F52's MOST cluster for the cluster guidance tests: what MostHud sends, and the
// answers.
#ifndef ENTRY_AAD_TESTS_KOMBI_MOST_FAKE_HPP
#define ENTRY_AAD_TESTS_KOMBI_MOST_FAKE_HPP

#include <stddef.h>
#include <stdint.h>

#include <functional>
#include <utility>
#include <vector>

#include "kombi_most.hpp"
#include "kombi_test_util.hpp"
#include "vmost_client.hpp"

namespace kombitest {

struct Message {
    evo::VmostMsgOut out;
    Bytes data;
};

class FakePort : public evo::VmostPort {
public:
    FakePort() : refuseSends(false), refuseFblock(false), flushable(false), now(0), ackTarget(nullptr), ackSent(0) {}
    int send(evo::VmostMsgOut& m) override {
        if (refuseSends) {
            return -1;
        }
        Message copy;
        copy.out = m;
        copy.data.assign(m.data, m.data + m.len);
        sent.push_back(copy);
        at.push_back(now);
        return 0;
    }
    bool canFlush() override { return flushable; }
    // As the BMW navigation's: the cluster's guidance fields, function 0x300. Each flush takes what was sent before it.
    int flush(uint16_t addr, uint8_t fblock, uint8_t inst, uint16_t fkt) override {
        if (refuseSends || addr != 0x0101 || fblock != 0x82 || inst != 0 || fkt != 0x300) {
            return -1;
        }
        flushes.push_back(std::make_pair(addr, static_cast<int>((fblock << 8) | inst)));
        flushedAt.push_back(sent.size());
        return 0;
    }
    int shadow(uint8_t fblock, uint8_t inst, bool on) override {
        shadows.push_back((on ? 0x10000 : 0) | (fblock << 8) | inst);
        return 0;
    }
    int registerBlock(uint8_t fblock, uint8_t inst, bool on) override {
        fblocks.push_back((on ? 0x10000 : 0) | (fblock << 8) | inst);
        return refuseFblock ? -1 : 0;
    }
    void pump(int ms) override {
        if (onPump) {
            onPump(ms);
            return;
        }
        if (!ackTarget) {
            return;
        }
        while (ackSent < sent.size()) {
            const Message& m = sent[ackSent++];
            evo::VmostMsgView v;
            v.addr = m.out.addr;
            v.fblock = m.out.fblock;
            v.inst = m.out.inst;
            v.fkt = m.out.fkt;
            v.op = evo::kombi::kMostOpResultAck;
            v.len = 0;
            v.data = nullptr;
            ackTarget->onMessage(v);
        }
    }
    std::vector<Message> sent;
    std::vector<uint32_t> at;  // when each was sent
    std::vector<int> shadows;
    std::vector<int> fblocks;                       // FBlocks of our own: 0x10000 | fblock << 8 | inst on, without off
    std::vector<std::pair<uint16_t, int>> flushes;  // packetizer flushes: address, fblock << 8 | inst
    std::vector<size_t> flushedAt;                  // how many messages were sent at each flush
    std::function<void(int)> onPump;                // set: what arrives while the port is pumped
    bool refuseSends;
    bool refuseFblock;
    bool flushable;  // the car's library has the packetizer's flush
    uint32_t now;
    evo::kombi::MostHud* ackTarget;
    size_t ackSent;
};

inline evo::VmostMsgView answer(uint8_t fblock, uint16_t fkt, uint32_t op, const Bytes& data, uint16_t addr = 0x0101) {
    evo::VmostMsgView v;
    v.addr = addr;
    v.fblock = fblock;
    v.inst = 0;
    v.fkt = fkt;
    v.op = op;
    v.len = static_cast<uint16_t>(data.size());
    v.data = data.empty() ? nullptr : data.data();
    return v;
}

// An answer the car sends later.
struct Later {
    uint32_t at;
    uint16_t fkt;
    Bytes data;
};

// The cluster of the F52: registry with 82/00 at 0x0101, the 6WA fields; every call acknowledged unless refuseFkt.
struct Car {
    bool hud;
    bool silent;     // the registry does not answer
    bool hudSilent;  // the cluster does not answer
    uint16_t refuseFkt;
    uint16_t pictureW, pictureH;
    uint32_t sizeDelayMs;    // a cold cluster answers the size reads this late
    uint32_t answerDelayMs;  // and the drawing calls this late, each answer with its call's parameters
    bool drawSilent;         // the drawing calls are never answered
    bool onlyListed;         // another cluster: only the fields in `listed` answer a size read
    bool refuseSizes;        // and the others refuse it
    uint8_t refusal;         // with this error
    bool packetsOnly;        // a MINI's cluster: every single message refused with 0x41, those in packets answered
    bool strict;             // takes the BMW navigation's calls only: a size read with the handle alone (any other
                             // refused for its length, the error alone), a colour as a StartAck, never answered, and
                             // a polygon whose index is 0
    bool muteSingles;        // single messages, unless refused for their length, get no word: only those in packets
    bool asleep;      // no call of the right form gets a word until a guidance was announced (52/00 0x276) for wakeMs,
    uint32_t wakeMs;  // nor once it is over
    bool told;
    uint32_t toldAt;
    std::vector<std::pair<uint16_t, evo::kombi::FieldSize>> listed;
    std::vector<Later> later;
    // A car without the BMW navigation (#370): the 6WA's fields answer no size read until objects are created.
    bool fieldsMissing;
    bool guidanceInRegistry;  // the registry lists a navigation's 52/00
    bool infoInRegistry;      // and its CD/01
    bool offer;               // the cluster offers its guidance display (0xCFF) once 52/00 is registered
    uint32_t offerDelayMs;
    uint16_t offerFrom;      // the offer's sender
    uint16_t refuseCreate;   // the CreateInstance of this handle is refused
    bool createSilent;       // CreateInstance never answered
    uint32_t createDelayMs;  // CreateInstance answered this late
    bool refuseAdd;          // FrameAddItem refused
    bool objects;            // objects were created
    bool keepObjects;        // like the F20: 0x203 returns ResultAck yet the objects stay
    size_t fblocksSeen;
    std::vector<uint32_t> offersAt;
    Car()
        : hud(true),
          silent(false),
          hudSilent(false),
          refuseFkt(0),
          pictureW(176),
          pictureH(126),
          sizeDelayMs(0),
          answerDelayMs(0),
          drawSilent(false),
          onlyListed(false),
          refuseSizes(false),
          refusal(0x01),
          packetsOnly(false),
          strict(false),
          muteSingles(false),
          asleep(false),
          wakeMs(500),
          told(false),
          toldAt(0),
          fieldsMissing(false),
          guidanceInRegistry(false),
          infoInRegistry(false),
          offer(true),
          offerDelayMs(0),
          offerFrom(0x0101),
          refuseCreate(0),
          createSilent(false),
          createDelayMs(0),
          refuseAdd(false),
          objects(false),
          keepObjects(false),
          fblocksSeen(0) {}
    static Car withoutNavigation() {
        Car c;
        c.fieldsMissing = true;
        return c;
    }
    // An F34's (#79): its reads refused for their length, those of the right one without a word.
    static Car f34() {
        Car c;
        c.strict = true;
        c.asleep = true;
        return c;
    }
    // The F15's fields as another project saw them: the picture buffers answer no size read.
    static Car f15() {
        Car c;
        c.onlyListed = true;
        return c;
    }
};

inline Bytes sizeAnswerOf(uint16_t field, uint16_t width, uint16_t height) {
    return Bytes({static_cast<uint8_t>(field >> 8), static_cast<uint8_t>(field & 0xFF), 0x01,
                  static_cast<uint8_t>(width >> 8), static_cast<uint8_t>(width & 0xFF),
                  static_cast<uint8_t>(height >> 8), static_cast<uint8_t>(height & 0xFF)});
}

// Ticks the hud for `ms`, answering each new call as the car would.
inline void run(evo::kombi::MostHud& hud, FakePort& port, Car& car, uint32_t& now, uint32_t ms) {
    using namespace evo;
    using namespace evo::kombi;
    size_t answered = port.sent.size();
    for (uint32_t end = now + ms; now < end; now += 5) {
        port.now = now;
        for (size_t i = 0; i < car.later.size();) {
            if (now >= car.later[i].at) {
                const Later l = car.later[i];
                car.later.erase(car.later.begin() + static_cast<long>(i));
                if (l.fkt == 0x200) {
                    car.objects = true;
                }
                hud.onMessage(answer(kHudFblock, l.fkt, kMostOpResultAck, l.data));
            } else {
                ++i;
            }
        }
        for (; car.fblocksSeen < port.fblocks.size(); ++car.fblocksSeen) {
            if (port.fblocks[car.fblocksSeen] == (0x10000 | 0x5200) && car.offer && !port.refuseFblock) {
                car.offersAt.push_back(now + car.offerDelayMs);
            }
        }
        for (size_t i = 0; i < car.offersAt.size();) {
            if (now >= car.offersAt[i]) {
                car.offersAt.erase(car.offersAt.begin() + static_cast<long>(i));
                const Bytes offer({0x01, 0x00, 0xa0, 0x00, 0xe2, 0x02});  // the F20's
                hud.onMessage(answer(kGuidanceFblock, kGuidanceMovedFkt, 0x2, offer, car.offerFrom));
            } else {
                ++i;
            }
        }
        hud.tick(now, port);
        while (answered < port.sent.size()) {
            const Message& m = port.sent[answered];
            if (m.out.channel == 2 && (port.flushedAt.empty() || port.flushedAt.back() <= answered)) {
                break;  // in the packetizer: out with the next flush
            }
            ++answered;
            Bytes keep;
            if (m.out.fblock == kRegistryFblock ? car.silent : car.hudSilent) {
                continue;
            }
            if (m.out.fblock == kGuidanceFblock && m.out.fkt == kGuidanceActiveFkt) {
                car.told = m.data[0] != 0;
                car.toldAt = now;
            }
            if (m.out.fblock != kRegistryFblock && m.out.fblock != kHudFblock) {
                continue;  // our answers to the cluster (0x52) and the packet connection (F1): nothing comes back here
            }
            if (m.out.fblock == kHudFblock && m.out.fkt == 0x200 && m.data.size() >= 2) {
                // CreateInstance: the cluster gives the IDs of the 6WA's own fields, by the sender handle
                const uint8_t handle = m.data[1];
                if (car.createSilent) {
                    continue;
                }
                if (((m.data[0] << 8) | handle) == car.refuseCreate) {
                    keep = Bytes({m.data[0], handle, 0x02, 0x01});
                    hud.onMessage(answer(kHudFblock, 0x200, kMostOpErrorAck, keep));
                    continue;
                }
                keep = Bytes({m.data[0], handle, 0x00, static_cast<uint8_t>(handle == 0x00 ? 1 : handle)});
                if (car.createDelayMs) {
                    Later l = {now + car.createDelayMs, 0x200, keep};
                    car.later.push_back(l);
                    continue;
                }
                car.objects = true;
                hud.onMessage(answer(kHudFblock, 0x200, kMostOpResultAck, keep));
                continue;
            }
            if (m.out.fblock == kHudFblock && (m.out.fkt == 0x22B || m.out.fkt == 0x203)) {
                // FrameAddItem and ReleaseInstance: their parameters echoed
                const bool refused = m.out.fkt == 0x22B && car.refuseAdd;
                if (m.out.fkt == 0x203 && !car.keepObjects) {
                    car.objects = false;
                }
                hud.onMessage(answer(kHudFblock, m.out.fkt, refused ? kMostOpErrorAck : kMostOpResultAck,
                                     refused ? Bytes({0x02, 0x01}) : m.data));
                continue;
            }
            if (car.strict && m.out.fblock == kHudFblock && m.out.fkt == kHudSize && m.data.size() != 2) {
                hud.onMessage(answer(kHudFblock, kHudSize, kMostOpErrorAck, Bytes({0x05})));  // as in the log of #79
                continue;
            }
            if (m.out.fblock == kHudFblock && ((car.muteSingles && m.out.channel != kMostPacketChannel) ||
                                               (car.asleep && !(car.told && now - car.toldAt >= car.wakeMs)))) {
                continue;
            }
            if (car.strict && m.out.fblock == kHudFblock && m.out.fkt == kHudColour) {
                if (m.out.op != kMostOpStartAck) {
                    keep = Bytes({m.data[0], m.data[1], 0x04, static_cast<uint8_t>(m.out.op)});
                    hud.onMessage(answer(kHudFblock, kHudColour, kMostOpErrorAck, keep));
                }
                continue;
            }
            if (car.strict && m.out.fblock == kHudFblock && m.out.fkt == kHudPolygon && (m.data[2] || m.data[3])) {
                hud.onMessage(answer(kHudFblock, kHudPolygon, kMostOpErrorAck, Bytes({0x06, 0x02})));
                continue;
            }
            if (m.out.fblock == kHudFblock && m.out.fkt == kHudSize && car.fieldsMissing && !car.objects) {
                continue;  // no such field yet: unanswered, as on the F20
            }
            if (m.out.fblock == kRegistryFblock) {
                const uint8_t entries[] = {0x01, 0x00, 0x02, 0x00, 0x01, 0x01, 0x82, 0x00, 0x01, 0x02, 0x52, 0x00};
                keep.assign(entries, entries + (car.hud ? 8 : 4));
                if (car.guidanceInRegistry) {
                    keep.insert(keep.end(), entries + 8, entries + 12);
                }
                if (car.infoInRegistry) {
                    const uint8_t info[] = {0x01, 0x00, 0xCD, 0x01};
                    keep.insert(keep.end(), info, info + 4);
                }
                hud.onMessage(answer(kRegistryFblock, kRegistryFkt, kMostOpStatus, keep, 0x0100));
            } else if (car.packetsOnly && m.out.channel != kMostPacketChannel) {
                keep = Bytes({m.data[0], m.data[1], 0x41});  // as in the log of #431: 00 01 41
                hud.onMessage(answer(kHudFblock, m.out.fkt, kMostOpError, keep));
            } else if (m.out.fkt == car.refuseFkt) {
                keep = Bytes({0x41, 0x02});
                hud.onMessage(answer(kHudFblock, m.out.fkt, kMostOpErrorAck, keep));
            } else if (m.out.fkt == kHudSize && car.onlyListed) {
                const uint16_t field = static_cast<uint16_t>((m.data[0] << 8) | m.data[1]);
                bool found = false;
                for (size_t k = 0; k < car.listed.size(); ++k) {
                    if (car.listed[k].first == field) {
                        found = true;
                        keep = sizeAnswerOf(field, car.listed[k].second.w, car.listed[k].second.h);
                        hud.onMessage(answer(kHudFblock, kHudSize, kMostOpResultAck, keep));
                    }
                }
                if (!found && car.refuseSizes) {
                    keep = Bytes({m.data[0], m.data[1], car.refusal});
                    hud.onMessage(answer(kHudFblock, kHudSize, kMostOpErrorAck, keep));
                }
            } else if (m.out.fkt == kHudSize) {
                static const uint16_t w[] = {396, 272, 80, 44, 176, 176}, h[] = {68, 33, 28, 28, 126, 126};
                const unsigned field = m.data[1];
                const uint16_t width = field >= 5 ? car.pictureW : w[field - 1];
                const uint16_t height = field >= 5 ? car.pictureH : h[field - 1];
                keep = Bytes({0x00, static_cast<uint8_t>(field), 0x01, static_cast<uint8_t>(width >> 8),
                              static_cast<uint8_t>(width & 0xFF), static_cast<uint8_t>(height >> 8),
                              static_cast<uint8_t>(height & 0xFF)});
                if (car.sizeDelayMs) {
                    Later l = {now + car.sizeDelayMs, kHudSize, keep};
                    car.later.push_back(l);
                } else {
                    hud.onMessage(answer(kHudFblock, kHudSize, kMostOpResultAck, keep));
                }
            } else if (car.drawSilent) {
                continue;
            } else if (car.answerDelayMs) {
                Later l = {now + car.answerDelayMs, m.out.fkt, m.data};
                car.later.push_back(l);
            } else {
                hud.onMessage(answer(kHudFblock, m.out.fkt, kMostOpResultAck, Bytes()));
            }
        }
    }
}

}  // namespace kombitest

#endif
