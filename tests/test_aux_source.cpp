// Copyright (c) 2026 Jiraiya43
// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// CarPlay's source served by the service (platform/aux_source.cpp) on a fake vMOST port and a fake stream manager: the
// block registered, given back when it is of no use; the car's requests answered as a 2018 F20 without CarPlay makes
// them (#454); one exchange with the stream manager at a time, its silence, its refusal; at the stop, every channel
// back before the block, the requests that come meanwhile answered; channels that come too late given back; a send
// vmostd refuses tried again; nothing sent once the link is lost.
#include <stdio.h>
#include <unistd.h>

#include <functional>
#include <string>
#include <vector>

#include "aux_source.hpp"
#include "evo_log.hpp"

#define CHECK(c)                                                 \
    do {                                                         \
        if (!(c)) {                                              \
            fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #c); \
            _exit(1);                                            \
        }                                                        \
    } while (0)

namespace {

typedef std::vector<uint8_t> Bytes;

std::string hex(const Bytes& d) {
    std::string s;
    char b[4];
    for (uint8_t v : d) {
        snprintf(b, sizeof(b), "%02x", v);
        s += b;
    }
    return s;
}

// What the service did, one text per call: "24.70 101 op c to 0100: 0200..." for a message.
class FakePort : public evo::VmostPort {
public:
    FakePort() : registerResult(0), shadowResult(0), refusedSends(0), gone(false), pumps(0) {}
    int send(evo::VmostMsgOut& m) override {
        if (refusedSends) {
            --refusedSends;
            return 11;
        }
        char head[64];
        snprintf(head, sizeof(head), "%02x.%02x %03x op %x to %04x: ", m.fblock, m.inst, m.fkt, m.op, m.addr);
        done.push_back(head + hex(m.len ? Bytes(m.data, m.data + m.len) : Bytes()));
        return gone ? -1 : 0;
    }
    int shadow(uint8_t fblock, uint8_t inst, bool on) override { return note("copy", fblock, inst, on, shadowResult); }
    int registerBlock(uint8_t fblock, uint8_t inst, bool on) override {
        return note("block", fblock, inst, on, registerResult);
    }
    void pump(int) override {
        ++pumps;
        if (onPump) {
            onPump(pumps);
        } else {
            usleep(20000);
        }
    }
    bool linked() override { return !gone; }
    // What was done since the last call.
    std::vector<std::string> take() {
        std::vector<std::string> d;
        d.swap(done);
        return d;
    }

    int registerResult, shadowResult;
    unsigned refusedSends;
    bool gone;
    unsigned pumps;
    std::function<void(unsigned)> onPump;
    std::vector<std::string> done;

private:
    int note(const char* what, uint8_t fblock, uint8_t inst, bool on, int result) {
        char line[48];
        snprintf(line, sizeof(line), "%s %02x.%02x %s", what, fblock, inst, on ? "on" : "off");
        done.push_back(line);
        return on ? result : 0;
    }
};

typedef std::vector<std::string> Done;

struct Rig {
    explicit Rig(uint32_t takenAtMs = 900) {
        char why[64] = "";
        CHECK(source.take(takenAtMs, port, why, sizeof(why)) && source.ours() && !why[0]);
        CHECK(port.take() == Done({"copy f3.08 on", "block 24.70 on"}));
    }
    void message(uint8_t fblock, uint8_t inst, uint16_t fkt, uint32_t op, const Bytes& d, uint16_t from = 0x0100) {
        evo::VmostMsgView m;
        m.addr = from;
        m.fblock = fblock;
        m.inst = inst;
        m.fkt = fkt;
        m.op = op;
        m.len = static_cast<uint16_t>(d.size());
        m.data = d.empty() ? nullptr : d.data();
        CHECK(source.wants(m));
        source.onMessage(m);
    }
    // The car asks something of the source; the stream manager answers.
    void ask(uint16_t fkt, uint32_t op, const Bytes& d) { message(0x24, 0x70, fkt, op, d); }
    void manager(uint16_t fkt, uint32_t op, const Bytes& d) { message(0xF3, 0x08, fkt, op, d); }
    Done sent(uint32_t atMs) {
        source.answer(atMs, port);
        CHECK(!source.owes());
        return port.take();
    }
    // Source 2 with its four channels.
    void allocated(uint32_t atMs) {
        ask(0x101, 2, {2});
        CHECK(sent(atMs) == Done({"f3.08 200 op 2 to ffff: 24700204"}));
        manager(0x200, 0xC, {0x24, 0x70, 2, 4, 0x3c, 0x3d, 0x3e, 0x3f});
        CHECK(sent(atMs) == Done({"24.70 101 op c to 0100: 02003c3d3e3f"}));
    }

    FakePort port;
    evo::AuxSource source;
};

void registration() {
    char why[64] = "";
    FakePort owned;
    owned.registerResult = 13;  // vmostd's answer when a program owns the block
    evo::AuxSource a;
    CHECK(!a.take(0, owned, why, sizeof(why)) && !a.ours() && std::string(why) == "registration refused (13)");
    CHECK(owned.take() == Done({"copy f3.08 on", "block 24.70 on", "copy f3.08 off"}));
    FakePort noCopy;
    noCopy.shadowResult = 7;
    evo::AuxSource b;
    CHECK(!b.take(0, noCopy, why, sizeof(why)) && !b.ours() && std::string(why) == "copy of f3.08 refused (7)");
    CHECK(noCopy.take() == Done({"copy f3.08 on"}));
    b.giveBack(noCopy);
    CHECK(noCopy.take().empty());

    // Requests to the block and the stream manager's reports, nothing else; nothing at all when it is not ours.
    Rig r;
    evo::VmostMsgView m = evo::VmostMsgView();
    const struct {
        uint8_t fblock, inst;
        uint16_t fkt;
        uint32_t op;
        bool wanted;
    } cases[] = {{0x24, 0x70, 0x101, 2, true},  {0x24, 0x70, 0x777, 8, true},    {0x24, 0x70, 0x101, 0xC, false},
                 {0x24, 0x71, 0x101, 2, false}, {0xF3, 0x08, 0x200, 0xC, true},  {0xF3, 0x08, 0x201, 0xF, true},
                 {0xF3, 0x08, 0x200, 2, false}, {0xF3, 0x08, 0x202, 0xC, false}, {0xF3, 0x09, 0x200, 0xC, false}};
    for (const auto& c : cases) {
        m.fblock = c.fblock;
        m.inst = c.inst;
        m.fkt = c.fkt;
        m.op = c.op;
        CHECK(r.source.wants(m) == c.wanted && !a.wants(m));
    }
    puts("PASS own source: registered with a copy of the stream manager's messages, given back without it");
}

void requests() {
    Rig r;
    // The connection of 0x315, as the car asks it: yes, with its handle.
    r.ask(0xCE5, 6, {0xa6, 0x01, 0xa5, 0xc1, 0x03, 0x15, 0x00});
    CHECK(r.source.owes());
    CHECK(r.sent(1000) == Done({"24.70 ce5 op d to 0100: a601a5c101"}));
    r.allocated(1100);
    // Asked again: the same channels, the stream manager left alone.
    r.ask(0x101, 2, {2});
    CHECK(r.sent(1200) == Done({"24.70 101 op c to 0100: 02003c3d3e3f"}));
    r.ask(0x103, 2, {2, 2});
    CHECK(r.sent(1300) == Done({"24.70 103 op c to 0100: 0202"}));
    r.ask(0x102, 2, {2});
    CHECK(r.sent(1400) == Done({"f3.08 201 op 2 to ffff: 2470023c3d3e3f"}));
    r.manager(0x201, 0xC, {0x24, 0x70, 2});
    CHECK(r.sent(1500) == Done({"24.70 102 op c to 0100: 02"}));
    r.ask(0x102, 2, {2});  // nothing held: done already
    CHECK(r.sent(1600) == Done({"24.70 102 op c to 0100: 02"}));
    // Each source's width, as CARPLAY asks them.
    const uint8_t widths[] = {4, 4, 4, 2, 2, 4, 2, 4, 4};
    for (uint8_t n = 1; n <= 9; ++n) {
        r.ask(0x101, 2, {n});
        char want[64];
        snprintf(want, sizeof(want), "f3.08 200 op 2 to ffff: 2470%02x%02x", n, widths[n - 1]);
        CHECK(r.sent(1700) == Done({want}));
    }
    // What is not served, in the MOST protocol's words; a handle goes back with the error.
    const struct {
        uint16_t fkt;
        uint32_t op;
        Bytes data;
        const char* answer;
    } wrong[] = {
        {0x101, 2, {}, "24.70 101 op f to 0100: 05"},
        {0x103, 2, {2}, "24.70 103 op f to 0100: 05"},
        {0x101, 2, {0}, "24.70 101 op f to 0100: 0600"},
        {0x102, 2, {10}, "24.70 102 op f to 0100: 060a"},
        {0x101, 1, {2}, "24.70 101 op f to 0100: 04"},
        {0x101, 6, {0xa6, 0x01, 2}, "24.70 101 op 9 to 0100: a60104"},
        {0x777, 1, {}, "24.70 777 op f to 0100: 03"},
        {0x777, 6, {0xa6, 0x02}, "24.70 777 op 9 to 0100: a60203"},
        {0xCE5, 6, {0xa6, 0x03, 0xa5}, "24.70 ce5 op 9 to 0100: a60303"},
    };
    for (const auto& w : wrong) {
        r.ask(w.fkt, w.op, w.data);
        CHECK(r.sent(1800) == Done({w.answer}));
    }
    puts("PASS own source, requests: connection, channels, activity; the MOST protocol's errors for the rest");
}

void managerBusy() {
    Rig r;
    // Waiting for the stream manager: every other request for that source is told busy, another source is not.
    r.ask(0x101, 2, {2});
    r.ask(0x101, 2, {2});
    r.ask(0x102, 2, {2});
    r.ask(0x101, 2, {4});
    CHECK(r.sent(1000) == Done({"f3.08 200 op 2 to ffff: 24700204", "24.70 101 op f to 0100: 4000",
                                "24.70 102 op f to 0100: 4000", "f3.08 200 op 2 to ffff: 24700402"}));
    // Not its last word, or not ours: still waited for.
    r.manager(0x200, 0xB, {0x24, 0x70, 2});
    r.manager(0x200, 0xC, {0x24, 0x10, 2, 4, 1, 2, 3, 4});
    r.manager(0x200, 0xC, {0x24, 0x70, 12, 4, 1, 2, 3, 4});
    r.manager(0x201, 0xC, {0x24, 0x70, 2});
    CHECK(r.sent(1100).empty());
    // A refusal, or a status without channels: busy, and it may be asked again.
    r.manager(0x200, 0xF, {0x24, 0x70, 2});
    r.manager(0x200, 0xC, {0x24, 0x70, 4, 2});
    CHECK(r.sent(1200) == Done({"24.70 101 op f to 0100: 4000", "24.70 101 op f to 0100: 4000"}));
    r.allocated(1300);
    // Silent for 3 s: who asked is told, and the source may be asked again.
    r.ask(0x102, 2, {2});
    CHECK(r.sent(2000).size() == 1);
    r.ask(0x102, 2, {2});
    CHECK(r.sent(2100) == Done({"24.70 102 op f to 0100: 4000"}));
    CHECK(r.sent(4299).empty());  // counted from the last answer() before the request, 1300
    CHECK(r.sent(4300) == Done({"24.70 102 op c to 0100: 02"}));
    r.ask(0x101, 2, {2});
    CHECK(r.sent(5000).size() == 1);
    CHECK(r.sent(7299).empty());
    CHECK(r.sent(7300) == Done({"24.70 101 op f to 0100: 4000"}));
    // Channels that come too late go back, busy until then; the same ones told twice are kept.
    r.manager(0x200, 0xC, {0x24, 0x70, 2, 4, 1, 2, 3, 4});
    r.ask(0x101, 2, {2});
    CHECK(r.sent(7400) == Done({"f3.08 201 op 2 to ffff: 24700201020304", "24.70 101 op f to 0100: 4000"}));
    r.manager(0x201, 0xC, {0x24, 0x70, 2});
    CHECK(r.sent(7450).empty());
    r.allocated(7500);
    r.manager(0x200, 0xC, {0x24, 0x70, 2, 4, 0x3c, 0x3d, 0x3e, 0x3f});
    CHECK(r.sent(7600).empty());
    r.manager(0x200, 0xC, {0x24, 0x70, 2, 4, 1, 2, 3, 4});  // of a request before the one that was answered
    CHECK(r.sent(7700) == Done({"f3.08 201 op 2 to ffff: 24700201020304"}));
    r.ask(0x101, 2, {2});
    CHECK(r.sent(7800) == Done({"24.70 101 op c to 0100: 02003c3d3e3f"}));
    // Its refusal with the error's code first.
    r.ask(0x101, 2, {4});
    CHECK(r.sent(8000).size() == 1);
    r.manager(0x200, 0xF, {0x20, 0x24, 0x70, 4, 2});
    CHECK(r.sent(8100) == Done({"24.70 101 op f to 0100: 4000"}));
    puts("PASS own source, the stream manager: one exchange at a time, its refusal and its silence told, asked again");
}

// The car's first request comes before the reader's next turn: its time counts from there.
void firstRequest() {
    Rig r(23000);
    r.ask(0x101, 2, {2});
    CHECK(r.sent(23005) == Done({"f3.08 200 op 2 to ffff: 24700204"}));
    r.manager(0x200, 0xC, {0x24, 0x70, 2, 4, 1, 2, 3, 4});
    CHECK(r.sent(23100) == Done({"24.70 101 op c to 0100: 020001020304"}));
    // vmostd refuses a send: tried again 100 ms later, before what came after it, ten times in all.
    r.port.refusedSends = 2;
    r.ask(0x103, 2, {2, 2});
    r.ask(0x103, 2, {2, 0});
    CHECK(r.source.dueInMs() == 0);
    for (const uint32_t at : {23200u, 23250u, 23300u, 23399u}) {
        r.source.answer(at, r.port);
        CHECK(r.port.take().empty() && r.source.owes() && r.source.dueInMs() == 100);
    }
    CHECK(r.port.refusedSends == 0);
    CHECK(r.sent(23400) == Done({"24.70 103 op c to 0100: 0202", "24.70 103 op c to 0100: 0200"}));
    r.port.refusedSends = 10;
    r.ask(0x103, 2, {2, 2});
    r.ask(0x103, 2, {2, 0});
    for (uint32_t at = 24000; at < 24900; at += 100) {
        r.source.answer(at, r.port);
        CHECK(r.port.take().empty() && r.source.owes());
    }
    CHECK(r.sent(24900) == Done({"24.70 103 op c to 0100: 0200"}) && r.source.dueInMs() == 0);
    puts("PASS own source, the first request answered; a send vmostd refuses tried again in order, given up after ten");
}

void stop() {
    {
        // A source held, a request queued, others arriving: the channels first, then the block.
        Rig r;
        r.allocated(1000);
        r.ask(0x103, 2, {2, 0});
        r.port.onPump = [&](unsigned n) {
            if (n == 1) {
                CHECK(r.port.take() ==
                      Done({"24.70 103 op c to 0100: 0200", "f3.08 201 op 2 to ffff: 2470023c3d3e3f"}));
                r.ask(0x102, 2, {2});  // told once the stream manager answered
                r.ask(0x101, 2, {4});  // no channels taken any more
            } else {
                CHECK(n == 2 && r.port.take() == Done({"24.70 101 op f to 0100: 4000"}));
                r.manager(0x201, 0xC, {0x24, 0x70, 2});
            }
        };
        r.source.giveBack(r.port);
        CHECK(r.port.take() == Done({"24.70 102 op c to 0100: 02", "block 24.70 off", "copy f3.08 off"}));
        CHECK(r.port.pumps == 2 && !r.source.ours());
        r.source.giveBack(r.port);
        CHECK(r.port.take().empty());
    }
    {
        // Channels on their way at the stop: they go back once they are there.
        Rig r;
        r.ask(0x101, 2, {2});
        r.port.onPump = [&](unsigned n) {
            if (n == 1) {
                r.port.take();
                r.manager(0x200, 0xC, {0x24, 0x70, 2, 4, 1, 2, 3, 4});
                r.ask(0x101, 2, {2});  // not given out any more: they are about to go back
            } else {
                CHECK(r.port.take() == Done({"24.70 101 op c to 0100: 020001020304", "24.70 101 op f to 0100: 4000",
                                             "f3.08 201 op 2 to ffff: 24700201020304"}));
                r.manager(0x201, 0xC, {0x24, 0x70, 2});
            }
        };
        r.source.giveBack(r.port);
        CHECK(r.port.take() == Done({"block 24.70 off", "copy f3.08 off"}) && r.port.pumps == 2);
    }
    {
        // Nothing held: one look at what arrived.
        Rig r;
        r.port.onPump = [&](unsigned) { r.ask(0x103, 2, {2, 0}); };
        r.source.giveBack(r.port);
        CHECK(r.port.pumps == 1 &&
              r.port.take() == Done({"24.70 103 op c to 0100: 0200", "block 24.70 off", "copy f3.08 off"}));
    }
    {
        // A silent stream manager holds the stop a second, no more; who waits is told.
        Rig r;
        r.allocated(1000);
        r.ask(0x102, 2, {2});
        const uint32_t start = evo::monoMs();
        r.source.giveBack(r.port);
        const uint32_t took = evo::monoMs() - start;
        CHECK(took >= 1000 && took < 2000);
        CHECK(r.port.take() == Done({"f3.08 201 op 2 to ffff: 2470023c3d3e3f", "24.70 102 op c to 0100: 02",
                                     "block 24.70 off", "copy f3.08 off"}));
    }
    {
        // The link lost, before the stop or while it waits: nothing more is sent.
        Rig r;
        r.allocated(1000);
        r.source.lost();
        CHECK(!r.source.ours());
        r.source.giveBack(r.port);
        CHECK(r.port.take().empty());
        Rig s;
        s.allocated(1000);
        s.port.onPump = [&](unsigned) { s.port.gone = true; };
        s.source.giveBack(s.port);
        CHECK(s.port.take().size() == 1 && s.port.pumps == 1 && !s.source.ours());
    }
    puts("PASS own source, at the stop: every channel back, then the block; a second at most; nothing on a lost link");
}

}  // namespace

int main() {
    registration();
    requests();
    managerBusy();
    firstRequest();
    stop();
    return 0;
}
