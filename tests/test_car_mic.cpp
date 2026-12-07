// Copyright (c) 2026 Jiraiya43
// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The Assistant's processed microphone, its exchange with the car (platform/car_mic.cpp) on a fake vMOST port and a
// clock the test moves: the request and the stop byte by byte; nothing asked during a call or with CarPlay's routes;
// a refusal, a silence or a failure keeping mic1 until Android Auto restarts; the scenario always stopped (closed,
// taken back, a send vmostd refused, the service stopping); a call's scenario asked again after ours; the leftover of
// an earlier run; the copies vmostd refuses; no log line without the maintenance profile.
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include <initializer_list>
#include <string>
#include <vector>

#include "car_mic.hpp"
#include "evo_log.hpp"

#define CHECK(c)                                                 \
    do {                                                         \
        if (!(c)) {                                              \
            fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #c); \
            _exit(1);                                            \
        }                                                        \
    } while (0)

namespace {

namespace M = evo::carmic;

const uint8_t kTableBlock = 0x03, kTableInstance = 0x00;
const uint16_t kTableFkt = 0xC03;
const uint32_t kGet = 0x1, kStartResultAck = 0x6, kErrorAck = 0x9, kStatus = 0xC, kResultAck = 0xD;

struct Sent {
    uint16_t addr;
    uint8_t fblock, inst;
    uint16_t fkt;
    uint32_t op;
    std::vector<uint8_t> data;
};

class FakePort : public evo::VmostPort {
public:
    FakePort() : refuseSends(0), refuseShadowOf(-1), gone(false), pumps(0), askOnShadow(nullptr) {}
    int send(evo::VmostMsgOut& m) override {
        if (gone || refuseSends > 0) {
            refuseSends -= refuseSends > 0 ? 1 : 0;
            return -1;
        }
        Sent s;
        s.addr = m.addr;
        s.fblock = m.fblock;
        s.inst = m.inst;
        s.fkt = m.fkt;
        s.op = m.op;
        s.data.assign(m.data, m.data + m.len);
        sent.push_back(s);
        return 0;
    }
    int shadow(uint8_t fblock, uint8_t inst, bool on) override {
        if (askOnShadow) {
            askOnShadow->ask(500);  // the microphone's thread, in the middle of the reader's turn
            askOnShadow = nullptr;
        }
        shadows.push_back(static_cast<unsigned>(fblock << 16 | inst << 8 | (on ? 1 : 0)));
        return on && refuseShadowOf == (fblock << 8 | inst) ? -1 : 0;
    }
    void pump(int) override {
        ++pumps;
        usleep(1000);
    }
    bool linked() override { return !gone; }

    // The AUDIO_CTRL requests sent to micin, in order.
    std::vector<Sent> controls() const {
        std::vector<Sent> out;
        for (size_t i = 0; i < sent.size(); ++i) {
            if (sent[i].fblock == M::kBlock && sent[i].inst == M::kMicInstance) {
                out.push_back(sent[i]);
            }
        }
        return out;
    }
    bool shadowed(uint8_t fblock, uint8_t inst, bool on) const {
        const unsigned v = static_cast<unsigned>(fblock << 16 | inst << 8 | (on ? 1 : 0));
        for (size_t i = 0; i < shadows.size(); ++i) {
            if (shadows[i] == v) {
                return true;
            }
        }
        return false;
    }
    bool sentTo(uint8_t fblock) const {
        for (size_t i = 0; i < sent.size(); ++i) {
            if (sent[i].fblock == fblock) {
                return true;
            }
        }
        return false;
    }

    std::vector<Sent> sent;
    std::vector<unsigned> shadows;
    int refuseSends;     // so many sends vmostd refuses
    int refuseShadowOf;  // block << 8 | instance whose copy it refuses
    bool gone;
    int pumps;
    evo::CarMic* askOnShadow;  // asks for the processed microphone from within the turn
};

bool is(const Sent& s, uint8_t fblock, uint8_t inst, uint16_t fkt, uint32_t op, std::initializer_list<uint8_t> data) {
    return s.addr == 0xFFFF && s.fblock == fblock && s.inst == inst && s.fkt == fkt && s.op == op &&
           s.data == std::vector<uint8_t>(data);
}
// micin's AUDIO_CTRL request with that type and ctrl, and the format of a start (or nothing, a stop).
bool control(const Sent& s, uint8_t type, uint8_t ctrl) {
    const bool start = ctrl == M::kStart;
    return s.addr == 0xFFFF && s.fblock == M::kBlock && s.inst == M::kMicInstance && s.fkt == M::kAudioCtrlFkt &&
           s.op == kStartResultAck && s.data.size() == 7 && (s.data[0] << 8 | s.data[1]) >> 8 == 0xEB &&
           s.data[2] == type && s.data[3] == ctrl && s.data[4] == (start ? 0x10 : 0) && s.data[5] == (start ? 1 : 0) &&
           s.data[6] == (start ? 2 : 0);
}

void deliver(evo::CarMic& car, uint8_t fblock, uint8_t inst, uint16_t fkt, uint32_t op, std::vector<uint8_t> data) {
    evo::VmostMsgView v;
    v.addr = 0x100;
    v.fblock = fblock;
    v.inst = inst;
    v.fkt = fkt;
    v.op = op;
    v.len = static_cast<uint16_t>(data.size());
    v.data = data.data();
    CHECK(car.wants(v));
    car.onMessage(v);
}
// micin's ResultAck to a request: [handle][type][ctrl].
void answer(evo::CarMic& car, const Sent& request, uint8_t ctrl) {
    deliver(car, M::kBlock, M::kMicInstance, M::kAudioCtrlFkt, kResultAck,
            {request.data[0], request.data[1], request.data[2], ctrl});
}
// btmtel's DOWNLINK status: [id][on].
void downlink(evo::CarMic& car, uint8_t id, bool on) {
    deliver(car, M::kBlock, M::kPhoneInstance, M::kDownlinkFkt, kStatus, {id, static_cast<uint8_t>(on ? 1 : 0)});
}
// The ConnectionMaster's whole table.
void table(evo::CarMic& car, std::initializer_list<uint16_t> connections) {
    std::vector<uint8_t> t(2, 0);
    for (uint16_t c : connections) {
        t.push_back(static_cast<uint8_t>(c >> 8));
        t.push_back(static_cast<uint8_t>(c));
        t.push_back(1);
    }
    deliver(car, kTableBlock, kTableInstance, kTableFkt, kStatus, t);
}

// The reader's first turn: the copies, btmtel asked what it holds; its answer, no downlink.
void up(evo::CarMic& car, FakePort& port, uint32_t t, bool ownTable = true) {
    car.tick(t, port);
    CHECK(port.shadowed(M::kBlock, M::kMicInstance, true) && port.shadowed(M::kBlock, M::kPhoneInstance, true));
    CHECK(port.shadowed(kTableBlock, kTableInstance, true) == ownTable);
    CHECK(!port.sent.empty() && is(port.sent.back(), M::kBlock, M::kPhoneInstance, M::kDownlinkFkt, kGet, {}));
    downlink(car, 0, false);
}

// A request up to micin's yes, the car's table without CarPlay's routes: the start it sent.
Sent granted(evo::CarMic& car, FakePort& port, uint32_t t) {
    const char* why = nullptr;
    CHECK(car.mayAsk(why) && !why);
    const size_t before = port.controls().size();
    car.ask(t);
    car.tick(t, port);
    CHECK(is(port.sent.back(), kTableBlock, kTableInstance, kTableFkt, kGet, {0, 0}));
    table(car, {0x001, 0x0FD});
    car.tick(t + 20, port);
    CHECK(port.controls().size() == before + 1);
    const Sent start = port.controls().back();
    CHECK(control(start, M::kVoipType, M::kStart));
    CHECK(car.answer(why) == M::kWaiting);
    answer(car, start, M::kStart);
    CHECK(car.answer(why) == M::kGranted && !car.lost(why));
    return start;
}

evo::CarMic::Routes g_routes = evo::CarMic::kRoutesFree;
evo::CarMic::Routes routesQuery(void*) {
    return g_routes;
}

// The request and the stop, byte by byte: StartResultAck to micin (F9.09.200), [handle][02][01][10][01][02] then
// [handle][02][00][00][00][00]; the table read first, asked once, stopped once.
void requestAndStop() {
    evo::CarMic car;
    FakePort port;
    const char* why = nullptr;
    CHECK(!car.mayAsk(why) && why);  // the reader has not started
    up(car, port, 1000);
    CHECK(car.mayAsk(why));
    car.ask(1000);
    car.tick(1000, port);
    CHECK(port.controls().empty());
    CHECK(is(port.sent.back(), kTableBlock, kTableInstance, kTableFkt, kGet, {0, 0}));
    car.tick(1100, port);
    CHECK(port.controls().empty() && car.answer(why) == M::kWaiting);
    table(car, {0x001});
    car.tick(1120, port);
    CHECK(port.controls().size() == 1);
    CHECK(is(port.controls()[0], M::kBlock, M::kMicInstance, M::kAudioCtrlFkt, kStartResultAck,
             {0xEB, 0x00, 0x02, 0x01, 0x10, 0x01, 0x02}));
    car.tick(1200, port);
    CHECK(port.controls().size() == 1);
    answer(car, port.controls()[0], M::kStart);
    CHECK(car.answer(why) == M::kGranted && !car.lost(why));
    car.tick(5000, port);
    CHECK(port.controls().size() == 1);
    CHECK(!car.givingBack());
    car.release(nullptr, 6000);
    CHECK(car.givingBack());  // until micin answers the stop: its speech service may hold the capture
    car.tick(6000, port);
    CHECK(port.controls().size() == 2);
    CHECK(is(port.controls()[1], M::kBlock, M::kMicInstance, M::kAudioCtrlFkt, kStartResultAck,
             {0xEB, 0x01, 0x02, 0x00, 0x00, 0x00, 0x00}));
    CHECK(car.givingBack());
    answer(car, port.controls()[1], M::kStop);
    CHECK(!car.givingBack());
    car.tick(9000, port);
    CHECK(port.controls().size() == 2);
    CHECK(car.mayAsk(why));
    // A second request, the same way, its own handles.
    const Sent again = granted(car, port, 10000);
    CHECK(again.data[1] == 0x02);
    car.release(nullptr, 11000);
    car.tick(11000, port);
    CHECK(port.controls().size() == 4 && control(port.controls()[3], M::kVoipType, M::kStop));
    // The service stops: the copies given back, nothing else sent.
    car.finish(port);
    CHECK(port.controls().size() == 4);
    CHECK(port.shadowed(M::kBlock, M::kMicInstance, false) && port.shadowed(M::kBlock, M::kPhoneInstance, false));
    CHECK(port.shadowed(kTableBlock, kTableInstance, false));
    CHECK(!car.mayAsk(why));
    puts(
        "PASS car mic: start [handle 02 01 10 01 02] and stop [handle 02 00 00 00 00] to F9.09.200, the table read "
        "first, asked once, stopped once, copies given back at the end");
}

// Nothing started during a call (iDrive's status, btmtel's downlink) or with CarPlay's routes listed; a call or those
// routes coming while it is held take it back at once.
void neverDuringCallOrCarPlay() {
    const char* why = nullptr;
    {
        evo::CarMic car;
        FakePort port;
        up(car, port, 1000);
        car.callChanged(true);
        CHECK(!car.mayAsk(why) && why && strstr(why, "call"));
        car.callChanged(false);
        CHECK(car.mayAsk(why));
        car.ask(2000);  // a call that begins while the table is read
        car.tick(2000, port);
        car.callChanged(true);
        table(car, {0x001});
        car.tick(2020, port);
        CHECK(car.answer(why) == M::kRefused && strstr(why, "call"));
        car.release(nullptr, 2100);
        car.tick(2100, port);
        CHECK(port.controls().empty());
        car.callChanged(false);
        CHECK(car.mayAsk(why));  // for that request only
    }
    {
        evo::CarMic car;
        FakePort port;
        up(car, port, 1000);
        downlink(car, 1, true);  // a call on the car's Bluetooth
        CHECK(!car.mayAsk(why) && why && strstr(why, "holds"));
        downlink(car, 1, false);
        downlink(car, 2, true);  // the phone's voice control
        CHECK(!car.mayAsk(why));
        downlink(car, 2, false);
        CHECK(car.mayAsk(why));
        car.ask(2000);
        car.tick(2000, port);
        downlink(car, 1, true);
        table(car, {0x001});
        car.tick(2020, port);
        CHECK(car.answer(why) == M::kRefused && port.controls().empty());
    }
    for (uint16_t c : {0x315, 0x317, 0x318, 0x319, 0x31A}) {
        evo::CarMic car;
        FakePort port;
        up(car, port, 1000);
        car.ask(2000);
        car.tick(2000, port);
        table(car, {0x001, c});
        car.tick(2020, port);
        CHECK(car.answer(why) == M::kRefused && strstr(why, "CarPlay") && port.controls().empty());
        car.release(nullptr, 2100);
        CHECK(car.mayAsk(why));    // for that request only
        granted(car, port, 3000);  // gone from the table: asked
    }
    {
        evo::CarMic car;  // a table that never comes: refused after 500 ms
        FakePort port;
        up(car, port, 1000);
        car.ask(2000);
        car.tick(2000, port);
        car.tick(2499, port);
        CHECK(car.answer(why) == M::kWaiting);
        car.tick(2500, port);
        CHECK(car.answer(why) == M::kRefused && strstr(why, "table") && port.controls().empty());
    }
    {
        // With the sound box: its view of the car's table (its own routes aside), no reading of our own.
        g_routes = evo::CarMic::kRoutesCarPlay;
        evo::CarMic car;
        FakePort port;
        car.useRoutesOf(routesQuery, nullptr);
        up(car, port, 1000, false);
        car.ask(2000);
        car.tick(2000, port);
        CHECK(car.answer(why) == M::kRefused && strstr(why, "CarPlay") && port.controls().empty());
        car.release(nullptr, 2000);
        g_routes = evo::CarMic::kRoutesUnknown;
        car.ask(3000);
        car.tick(3000, port);
        CHECK(car.answer(why) == M::kRefused && port.controls().empty());
        car.release(nullptr, 3000);
        g_routes = evo::CarMic::kRoutesFree;
        car.ask(4000);
        car.tick(4000, port);
        CHECK(port.controls().size() == 1 && control(port.controls()[0], M::kVoipType, M::kStart));
        CHECK(!port.sentTo(kTableBlock));
        answer(car, port.controls()[0], M::kStart);
        CHECK(car.answer(why) == M::kGranted);
        g_routes = evo::CarMic::kRoutesCarPlay;  // an iPhone came
        car.tick(5000, port);
        CHECK(car.lost(why) && strstr(why, "CarPlay"));
        CHECK(port.controls().size() == 2 && control(port.controls()[1], M::kVoipType, M::kStop));
        g_routes = evo::CarMic::kRoutesFree;
    }
    {
        // A downlink, then iDrive's call status, that come between the microphone's thread's look (mayAsk) and its
        // request: refused at the reader's next turn, nothing read or started.
        evo::CarMic car;
        FakePort port;
        up(car, port, 1000);
        const size_t sent = port.sent.size();
        CHECK(car.mayAsk(why));
        downlink(car, 1, true);
        car.ask(2000);
        car.tick(2000, port);
        CHECK(car.answer(why) == M::kRefused && strstr(why, "holds") && port.sent.size() == sent);
        car.release(nullptr, 2000);
        downlink(car, 1, false);
        CHECK(car.mayAsk(why));
        car.callChanged(true);
        car.ask(3000);
        car.tick(3000, port);
        CHECK(car.answer(why) == M::kRefused && strstr(why, "call") && port.sent.size() == sent);
    }
    {
        // A request that comes during the reader's turn, after it looked at the sound box's table: decided at the
        // next turn, not refused for a table it did not look at.
        evo::CarMic car;
        FakePort port;
        car.useRoutesOf(routesQuery, nullptr);
        port.askOnShadow = &car;
        car.tick(1000, port);
        CHECK(car.answer(why) == M::kWaiting);
        downlink(car, 0, false);
        car.tick(1010, port);
        CHECK(port.controls().size() == 1 && control(port.controls()[0], M::kVoipType, M::kStart));
    }
    {
        evo::CarMic car;  // a call while held
        FakePort port;
        up(car, port, 1000);
        granted(car, port, 2000);
        car.callChanged(true);
        CHECK(car.lost(why) && strstr(why, "call"));
        car.tick(2100, port);
        CHECK(port.controls().size() == 2 && control(port.controls()[1], M::kVoipType, M::kStop));
        car.release(nullptr, 2200);
        car.tick(2200, port);
        CHECK(port.controls().size() == 2);  // stopped once
    }
    {
        evo::CarMic car;  // CarPlay's routes listed in a copy of the table while held
        FakePort port;
        up(car, port, 1000);
        granted(car, port, 2000);
        table(car, {0x001, 0x319});
        CHECK(car.lost(why) && strstr(why, "CarPlay"));
        car.tick(2100, port);
        CHECK(port.controls().size() == 2 && control(port.controls()[1], M::kVoipType, M::kStop));
    }
    puts(
        "PASS car mic: nothing asked during a call (iDrive or btmtel's downlink) or with CarPlay's routes (0x315, "
        "0x317 to 0x31A, the sound box's view), or without a table; taken back and stopped at once when they come");
}

// micin's refusal, its silence, or no sound: mic1, and nothing asked again until Android Auto restarts; stopped
// whenever micin may still hold it.
void fallbacks() {
    const char* why = nullptr;
    {
        evo::CarMic car;  // 0xFF: nothing opened, nothing to stop
        FakePort port;
        up(car, port, 1000);
        car.ask(2000);
        car.tick(2000, port);
        table(car, {});
        car.tick(2020, port);
        answer(car, port.controls()[0], M::kRefusedCtrl);
        CHECK(car.answer(why) == M::kRefused && strstr(why, "refused") && strstr(why, "restarts"));
        car.release(nullptr, 2100);
        car.tick(2100, port);
        car.tick(5000, port);
        CHECK(port.controls().size() == 1);
        CHECK(!car.mayAsk(why) && strstr(why, "refused"));
    }
    {
        evo::CarMic car;  // an ErrorAck: the same
        FakePort port;
        up(car, port, 1000);
        car.ask(2000);
        car.tick(2000, port);
        table(car, {});
        car.tick(2020, port);
        const Sent start = port.controls()[0];
        deliver(car, M::kBlock, M::kMicInstance, M::kAudioCtrlFkt, kErrorAck, {start.data[0], start.data[1], 0x41});
        CHECK(car.answer(why) == M::kRefused);
        car.release(nullptr, 2100);
        car.tick(2100, port);
        CHECK(port.controls().size() == 1 && !car.mayAsk(why));
    }
    {
        evo::CarMic car;  // no answer within 1 s: stopped, since micin may still open it
        FakePort port;
        up(car, port, 1000);
        car.ask(2000);
        car.tick(2000, port);
        table(car, {});
        car.tick(2010, port);
        const Sent start = port.controls()[0];
        car.tick(3009, port);
        CHECK(car.answer(why) == M::kWaiting && port.controls().size() == 1);
        car.tick(3010, port);
        CHECK(car.answer(why) == M::kRefused && strstr(why, "did not answer"));
        CHECK(port.controls().size() == 2 && control(port.controls()[1], M::kVoipType, M::kStop));
        answer(car, start, M::kStart);  // its late yes changes nothing
        car.release(nullptr, 3100);
        car.tick(3100, port);
        CHECK(port.controls().size() == 2 && !car.mayAsk(why) && strstr(why, "did not answer"));
    }
    {
        evo::CarMic car;  // granted, but no sound on the loopback (EvoMic's failure)
        FakePort port;
        up(car, port, 1000);
        granted(car, port, 2000);
        car.release("no sound", 3000);
        car.tick(3000, port);
        CHECK(port.controls().size() == 2 && control(port.controls()[1], M::kVoipType, M::kStop));
        CHECK(!car.mayAsk(why) && !strcmp(why, "no sound"));
    }
    puts(
        "PASS car mic: refused (0xFF, ErrorAck), silent past 1 s (then stopped) or without sound: mic1 until Android "
        "Auto restarts");
}

// The scenario is stopped whatever ends the request; a call's downlink seen while ours may have been open in micin
// is asked again, after our stop, as micin would have opened it.
void alwaysStopped() {
    const char* why = nullptr;
    {
        evo::CarMic car;  // the phone closes before micin answers
        FakePort port;
        up(car, port, 1000);
        car.ask(2000);
        car.tick(2000, port);
        table(car, {});
        car.tick(2010, port);
        const Sent start = port.controls()[0];
        car.release(nullptr, 2100);
        car.tick(2100, port);
        CHECK(port.controls().size() == 2 && control(port.controls()[1], M::kVoipType, M::kStop));
        answer(car, start, M::kStart);  // late: nothing changes
        car.tick(2200, port);
        CHECK(port.controls().size() == 2 && car.mayAsk(why));
    }
    {
        evo::CarMic car;  // vmostd refuses the stop: sent again 200 ms later
        FakePort port;
        up(car, port, 1000);
        granted(car, port, 2000);
        port.refuseSends = 1;
        car.release(nullptr, 3000);
        car.tick(3000, port);
        CHECK(port.controls().size() == 1);
        car.tick(3199, port);
        CHECK(port.controls().size() == 1);
        car.tick(3200, port);
        CHECK(port.controls().size() == 2 && control(port.controls()[1], M::kVoipType, M::kStop));
    }
    {
        evo::CarMic car;  // the service stops while it is held: the stop in finish(), refused sends tried again
        FakePort port;
        up(car, port, 1000);
        granted(car, port, 2000);
        port.refuseSends = 2;
        car.finish(port);
        CHECK(port.controls().size() == 2 && control(port.controls()[1], M::kVoipType, M::kStop));
        CHECK(port.pumps >= 2 && car.lost(why));
    }
    {
        evo::CarMic car;  // the link lost while held: nothing can be sent, nothing is
        FakePort port;
        up(car, port, 1000);
        granted(car, port, 2000);
        car.connectionLost();
        CHECK(car.lost(why) && strstr(why, "lost"));
        car.release(nullptr, 2100);
        car.tick(2100, port);
        CHECK(port.controls().size() == 1 && !car.mayAsk(why));
    }
    {
        // A call's downlink while ours is held: ours stopped, then its scenario (type id - 1, 0x10, mono, 16 bits).
        evo::CarMic car;
        FakePort port;
        up(car, port, 1000);
        granted(car, port, 2000);
        downlink(car, 1, true);
        CHECK(car.lost(why) && strstr(why, "took"));
        car.tick(2100, port);
        CHECK(port.controls().size() == 3 && control(port.controls()[1], M::kVoipType, M::kStop));
        CHECK(control(port.controls()[2], 0, M::kStart));
        car.release(nullptr, 2200);
        car.tick(2200, port);
        downlink(car, 1, false);
        car.tick(5000, port);
        CHECK(port.controls().size() == 3);
    }
    {
        evo::CarMic car;  // the phone's voice control (id 2): type 1
        FakePort port;
        up(car, port, 1000);
        granted(car, port, 2000);
        downlink(car, 2, true);
        car.tick(2100, port);
        CHECK(port.controls().size() == 3 && control(port.controls()[2], 1, M::kStart));
    }
    {
        evo::CarMic car;  // a downlink just after our stop, before its answer: asked again too
        FakePort port;
        up(car, port, 1000);
        granted(car, port, 2000);
        car.release(nullptr, 3000);
        car.tick(3000, port);
        downlink(car, 1, true);
        car.tick(3050, port);
        CHECK(port.controls().size() == 3 && control(port.controls()[2], 0, M::kStart));
    }
    {
        evo::CarMic car;  // after the stop's answer: micin opened the downlink's itself, nothing more
        FakePort port;
        up(car, port, 1000);
        granted(car, port, 2000);
        car.release(nullptr, 3000);
        car.tick(3000, port);
        answer(car, port.controls()[1], M::kStop);
        downlink(car, 1, true);
        car.tick(3050, port);
        CHECK(port.controls().size() == 2);
    }
    {
        evo::CarMic car;  // the stop never answered: 2 s later, nothing more either
        FakePort port;
        up(car, port, 1000);
        granted(car, port, 2000);
        car.release(nullptr, 3000);
        car.tick(3000, port);
        car.tick(5000, port);
        downlink(car, 1, true);
        car.tick(5050, port);
        CHECK(port.controls().size() == 2);
    }
    {
        evo::CarMic car;  // a downlink over before its scenario could be asked again: not asked
        FakePort port;
        up(car, port, 1000);
        granted(car, port, 2000);
        port.refuseSends = 1;
        downlink(car, 1, true);
        car.tick(2100, port);
        CHECK(port.controls().size() == 1);
        downlink(car, 1, false);
        car.tick(2300, port);
        CHECK(port.controls().size() == 2 && control(port.controls()[1], M::kVoipType, M::kStop));
        car.tick(2600, port);
        CHECK(port.controls().size() == 2);
        car.tick(9000, port);  // a later call, ours long given back: micin opens its scenario itself
        downlink(car, 1, true);
        car.tick(9010, port);
        CHECK(port.controls().size() == 2);
    }
    puts(
        "PASS car mic: stopped when the phone closes first, after a refused send, at the service's stop; nothing on a "
        "lost link; a call's downlink seen while ours may be open asked again after our stop, not once answered, "
        "past 2 s, or over");
}

// A scenario of ours an earlier run may have left (the service killed in a request): stopped once at the start, when
// the loopback was free, once btmtel says no downlink is on and no call is in progress; never otherwise.
void leftover() {
    {
        evo::CarMic car;
        FakePort port;
        car.leftoverCheck();
        car.tick(1000, port);
        CHECK(port.controls().empty());  // btmtel not answered yet
        downlink(car, 0, false);
        car.tick(1010, port);
        CHECK(port.controls().size() == 1 && control(port.controls()[0], M::kVoipType, M::kStop));
        car.tick(5000, port);
        CHECK(port.controls().size() == 1);
    }
    {
        evo::CarMic car;
        FakePort port;
        car.leftoverCheck();
        car.tick(1000, port);
        downlink(car, 1, true);
        car.tick(1010, port);
        CHECK(port.controls().empty());
        downlink(car, 1, false);
        car.callChanged(true);
        car.tick(1020, port);
        CHECK(port.controls().empty());
        car.callChanged(false);
        car.tick(1030, port);
        CHECK(port.controls().size() == 1 && control(port.controls()[0], M::kVoipType, M::kStop));
    }
    {
        evo::CarMic car;  // the loopback was busy: nothing
        FakePort port;
        up(car, port, 1000);
        car.tick(5000, port);
        CHECK(port.controls().empty());
    }
    {
        evo::CarMic car;  // a request before it: its own start and stop do instead
        FakePort port;
        car.leftoverCheck();
        car.tick(1000, port);
        car.ask(1000);
        car.tick(1001, port);
        table(car, {});
        downlink(car, 0, false);
        car.tick(1010, port);
        CHECK(port.controls().size() == 1 && control(port.controls()[0], M::kVoipType, M::kStart));
        answer(car, port.controls()[0], M::kStart);
        car.release(nullptr, 2000);
        car.tick(2000, port);
        answer(car, port.controls()[1], M::kStop);
        car.tick(5000, port);
        CHECK(port.controls().size() == 2);
    }
    puts(
        "PASS car mic: a leftover of an earlier run stopped once, with btmtel's downlink off and no call; never when "
        "the loopback was busy or a request came first");
}

// A copy vmostd refuses: off until Android Auto restarts, nothing sent.
void copiesRefused() {
    const int blocks[3] = {M::kBlock << 8 | M::kMicInstance, M::kBlock << 8 | M::kPhoneInstance,
                           kTableBlock << 8 | kTableInstance};
    const char* names[3] = {"micin", "btmtel", "ConnectionMaster"};
    for (int i = 0; i < 3; ++i) {
        evo::CarMic car;
        FakePort port;
        port.refuseShadowOf = blocks[i];
        car.tick(1000, port);
        const char* why = nullptr;
        CHECK(!car.mayAsk(why) && why && strstr(why, names[i]) && strstr(why, "restarts"));
        car.tick(2000, port);
        CHECK(port.sent.empty());
    }
    puts("PASS car mic: a copy vmostd refuses (micin, btmtel, the table) keeps it off, nothing sent");
}

// Without the maintenance profile, no line; with it, the exchange step by step.
void logs() {
    for (int keep = 0; keep < 2; ++keep) {
        char path[] = "/tmp/test-car-mic-XXXXXX";
        const int fd = mkstemp(path);
        CHECK(fd >= 0);
        fflush(stdout);
        const int console = dup(1);
        CHECK(console >= 0 && dup2(fd, 1) >= 0);
        {
            evo::CarMic car;
            FakePort port;
            car.keepLogs(keep != 0);
            up(car, port, 1000);
            granted(car, port, 2000);
            car.release(nullptr, 3000);
            car.tick(3000, port);
            car.finish(port);
        }
        fflush(stdout);
        dup2(console, 1);
        close(console);
        std::string all;
        char buf[512];
        lseek(fd, 0, SEEK_SET);
        for (ssize_t n; (n = read(fd, buf, sizeof(buf))) > 0;) {
            all.append(buf, static_cast<size_t>(n));
        }
        close(fd);
        unlink(path);
        if (keep) {
            CHECK(all.find("[CarMic] start sent") != std::string::npos);
            CHECK(all.find("micin started the scenario") != std::string::npos);
            CHECK(all.find("[CarMic] stop sent") != std::string::npos);
        } else {
            CHECK(all.empty());
        }
    }
    puts("PASS car mic: no line without the maintenance profile, the exchange with it");
}

}  // namespace

int main() {
    requestAndStop();
    neverDuringCallOrCarPlay();
    fallbacks();
    alwaysStopped();
    leftover();
    copiesRefused();
    logs();
    return 0;
}
