// Copyright (c) 2026 Jiraiya43
// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Tests platform/kombi_client.cpp against a fake KOMBI on 127.0.0.1: sessions, reconnection, cookies, cancels, and the
// guidance instance asked for.
#include <sys/socket.h>
#include <unistd.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#include "kombi_client.hpp"
#include "kombi_fake_kombi.hpp"
#include "kombi_test_util.hpp"

namespace {

using namespace evo::kombi;
using kombitest::FakeKombi;
using kombitest::Seen;

std::vector<Request> someRequests(size_t n) {
    RouteGraph g;
    std::vector<Request> all;
    CHECK(g.routeStart(ClusterManeuver(kLeft, "TEST ST", "0.5", kClusterMiles), all));
    all.resize(n);
    return all;
}

void sharedConnection() {
    FakeKombi k;
    ClusterLink link("127.0.0.1", k.port());
    const std::vector<Request> requests = someRequests(5);
    CHECK(link.send(requests) == kSent && link.send(requests) == kSent);
    const std::vector<Seen> s = k.seen();
    CHECK(s.size() == 10);
    for (size_t i = 0; i < s.size(); ++i) {
        CHECK(s[i].connection == 1 && s[i].client == kOurClient && s[i].session == i + 1);  // one connection, 1, 2...
        CHECK(s[i].method == requests[i % 5].method && s[i].body == requests[i % 5].body);
    }
}

void reconnectOnce() {
    FakeKombi k;
    ClusterLink link("127.0.0.1", k.port());
    const std::vector<Request> requests = someRequests(3);
    k.hangUpAt(2);  // no answer to the second request: one new connection, the request again
    CHECK(link.send(requests) == kSent);
    std::vector<Seen> s = k.seen();
    CHECK(s.size() == 4 && s[1].connection == 1 && s[2].connection == 2 && s[2].body == s[1].body);
    CHECK(s[2].session == 3 && s[3].session == 4);
    k.hangUpAt(5);
    k.hangUpAt(6);  // twice in a row: the link is down
    std::string why;
    size_t failedAt = 9;
    CHECK(link.send(requests, &why, &failedAt) == kLinkDown && !why.empty() && failedAt == 1);
    // Closed while idle: the next send reconnects.
    CHECK(link.send(requests, nullptr, &failedAt) == kSent && failedAt == 0);
    k.hangUpAll();
    usleep(100000);
    CHECK(link.send(requests) == kSent);
}

void refusedNotRetried() {
    FakeKombi k;
    ClusterLink link("127.0.0.1", k.port());
    k.refuse(2);
    std::string why;
    size_t failedAt = 0;
    CHECK(link.send(someRequests(3), &why, &failedAt) == kRefused && why.find("return code 0x01") != std::string::npos);
    CHECK(k.count() == 2 && failedAt == 2);  // the refused request's number, from 1
    // A method outside the list is refused before it leaves.
    std::vector<Request> create(1);
    create[0].method = 0x0001;
    CHECK(link.send(create, &why) == kRefused && k.count() == 2);
}

// Hexadecimal digits, spaces between them allowed.
Bytes fromHex(const char* text) {
    Bytes out;
    int high = -1;
    for (; *text; ++text) {
        if (*text == ' ') {
            continue;
        }
        const int digit = *text <= '9' ? *text - '0' : *text - 'A' + 10;
        if (high >= 0) {
            out.push_back(static_cast<uint8_t>(high << 4 | digit));
        }
        high = high < 0 ? digit : -1;
    }
    return out;
}

// The create request, byte by byte, written by hand from the interface's description (never captured).
void createBytes() {
    const Bytes expected = fromHex(
        "B0060001 00000084 7E010005 01010000"  // service, method, length 8 + 124; our client, session 5, REQUEST, E_OK
        "00000022 FEFF"                        // 34 bytes: the mark, 15 characters, the terminator
        "0042004D0057 002E 00490043 002E 00470075006900640061006E00630065 0000"                  // BMW.IC.Guidance
        "0000002A FEFF"                                                                          // 42: 19 characters
        "00490043 0020 00470075006900640061006E00630065 0020 0043006F006E00740072006F006C 0000"  // IC Guidance Control
        "00000018 FEFF"                                                                          // 24: 10 characters
        "00450042 0020 004E006100760043006F00720065 0000"                                        // EB NavCore
        "00000003 00000003 00000001");                                                           // version 3, 3, 1
    CHECK(encodeRequest(kCreateMethod, createBody(), 5) == expected);
    // The same strings in the captured graph: a road name's length, mark and terminator.
    const std::vector<Request> captured = someRequests(97);
    bool found = false;
    for (size_t i = 0; i < captured.size(); ++i) {
        const Bytes& b = captured[i].body;
        for (size_t k = 4; captured[i].method == 0x0003 && k + 1 < b.size(); ++k) {
            if (b[k] == 0xFE && b[k + 1] == 0xFF) {
                const size_t length = readBE32(&b[k - 4]);
                CHECK(k + length <= b.size() && b[k + length - 2] == 0 && b[k + length - 1] == 0);
                found = true;
                break;
            }
        }
    }
    CHECK(found);
}

void instanceRead() {
    Instance made = Instance();
    Bytes body = kombitest::instanceBody(0x12C, 3);
    CHECK(readInstance(&body[0], body.size(), made) && made.handle == 0x12C && made.configurations == 3);
    CHECK(readInstance(&body[0], 4, made) && made.configurations == -1);  // the handle alone
    CHECK(readInstance(&body[0], body.size() - 1, made) && made.handle == 0x12C && made.configurations == -1);
    body[8] = 0xFF;  // an entry far longer than the answer
    CHECK(readInstance(&body[0], body.size(), made) && made.configurations == -1);
    CHECK(!readInstance(&body[0], 3, made));
    body = kombitest::instanceBody(0, 1);
    CHECK(!readInstance(&body[0], body.size(), made));
    body = kombitest::instanceBody(0xC8, 0);
    CHECK(readInstance(&body[0], body.size(), made) && made.handle == 0xC8 && made.configurations == 0);
}

// An F40's cluster (#305): the ric_create its owner sent, which it accepted, and its whole answer. The id and the name
// are written as the service writes them; the vendor and the version are the owner's.
void f40Instance() {
    const Bytes sent = fromHex(
        "B0060001000000767E0300010101000000000022FEFF0042004D0057002E0049"
        "0043002E00470075006900640061006E0063006500000000002AFEFF00490043"
        "002000470075006900640061006E0063006500200043006F006E00740072006F"
        "006C00000000000AFEFF0042004D00570000000000030000000200000010");
    const Bytes answer = fromHex(
        "000000C8000002120000000C0000002424030000000A0300000000280000000A"
        "0000002020070000000207000000000000120000002121010000000A01000000"
        "00960024000100000000001200000026260B000000020B00000001CC00ED0001"
        "00000000000A00000020200D000000050D0000000000000C00000003030E0000"
        "00050E00000000010000000C0000000202010000000501000000010000000018"
        "0000001313070000000507000000000001000000000000000000000000000010"
        "0000000E0E1B000002001B0000000007000300010000000A0000000101030000"
        "0005030000000000000A00000001010500000005050000000000000A00000001"
        "013100000005310000000000000A00000001010A000000050A0000000000000A"
        "00000001010D000000050D0000000000000C0000000404110000000111000000"
        "01010000000A00000001011E000000021E0000000000000A0000001515210000"
        "0001210000000000000C000000141420000000012000000005000000000A0000"
        "0001012200000005220000000000001100000011110F000000050F0000000005"
        "01000000000000000C00000012121D0000001E1D00000000040000000D000000"
        "1B1B250000001925000000000100000000140000001E1E280000000528000000"
        "000A000A000A00960096000000140000001E1E290000000529000000000A000A"
        "000A009600240000000C0000002D2D3900000001390000000A0A");
    const Bytes ours = createBody();
    const size_t names = 4 + 0x22 + 4 + 0x2A;
    CHECK(readBE32(&sent[4]) == sent.size() - 8 && sent.size() > kHeaderSize + names && ours.size() > names);
    CHECK(std::equal(ours.begin(), ours.begin() + static_cast<long>(names), sent.begin() + kHeaderSize));
    Instance made = Instance();
    CHECK(readInstance(&answer[0], answer.size(), made) && made.handle == 0xC8 && made.configurations == 25);
}

// Refused for want of an instance, then one asked for: one request, on the same connection.
void createsAnInstance() {
    FakeKombi k;
    k.loseInstance();
    k.answerCreate(0, kombitest::instanceBody(0x12C, 2));
    ClusterLink link("127.0.0.1", k.port());
    uint32_t handle = 0;
    std::string said;
    CHECK(!link.createInstance(&handle, &said) && k.count() == 0);  // no connection: nothing was refused on it
    CHECK(link.send(someRequests(2)) == kRefused && link.handleRefused() && k.count() == 1);
    CHECK(link.createInstance(&handle, &said) && handle == 0x12C);
    CHECK(said ==
          "instance created: handle 0x12C, 2 configuration(s), answer of 44 byte(s): "
          "0000012c000000240000000a000000010120000000c800000fa1"
          "0000000a000000010121000000c800000fa1");
    const std::vector<Seen> s = k.seen();
    CHECK(s.size() == 2 && s[1].method == 0x0001 && s[1].connection == 1 && s[1].session == 2 &&
          s[1].body == createBody());
    // One per connection, whatever came of it.
    CHECK(link.send(someRequests(1)) == kRefused && !link.createInstance(&handle, &said) && k.count() == 3);
    // Three in all.
    for (int i = 0; i < 4; ++i) {
        link.disconnect();
        CHECK(link.send(someRequests(1)) == kRefused);
        CHECK(link.createInstance(&handle, &said) == (i < 2));
    }
    CHECK(k.count() == 3 + 4 + 2);
    // Another refusal, or none, is not for want of an instance.
    FakeKombi other;
    ClusterLink there("127.0.0.1", other.port());
    other.refuse(1, 0x26);
    CHECK(there.send(someRequests(1)) == kRefused && !there.handleRefused());
    other.refuse(2, 0x21);
    CHECK(there.send(someRequests(1)) == kRefused && there.handleRefused());
    CHECK(there.send(someRequests(1)) == kSent && !there.handleRefused());
}

// A create that gives no handle: refused, no answer in time, an answer cut short or with a length out of bounds.
void createFails() {
    const Bytes good = kombitest::instanceBody(0x12C, 1);
    const Bytes cut(good.begin(), good.begin() + 3);
    struct {
        uint8_t code;
        Bytes body;
        uint32_t length;
        const char* said;
        bool stays;  // the connection is still good
    } const cases[] = {
        {0x22, Bytes(), 0,
         "instance refused: method 0x0001: reply type 0x81 return code 0x22 (not a matching E_OK), answer of 0 byte(s)",
         true},
        {0, cut, 0, "instance created without a handle, answer of 3 byte(s): 000001", true},
        {0, good, 400, "instance not created: no reply (", false},
        {0, good, 0x7FFFFFFF, "instance not created: invalid SOME/IP length", false},
        {0, good, 4, "instance not created: invalid SOME/IP length", false},
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        FakeKombi k;
        k.loseInstance();
        k.answerCreate(cases[i].code, cases[i].body, cases[i].length);
        ClusterLink link("127.0.0.1", k.port(), 300);
        uint32_t handle = 77;
        std::string said;
        CHECK(link.send(someRequests(1)) == kRefused);
        CHECK(!link.createInstance(&handle, &said) && handle == 77 && said.find(cases[i].said) == 0);
        CHECK(k.count() == 2);
        CHECK(link.send(someRequests(1)) == kRefused && link.handleRefused());
        CHECK(k.seen()[2].connection == (cases[i].stays ? 1 : 2));
    }
}

void cookies() {
    FakeKombi k;
    k.sendCookies(20);
    ClusterLink link("127.0.0.1", k.port());
    CHECK(link.send(someRequests(2)) == kSent);
    usleep(400000);  // cookies pile up while idle
    CHECK(link.send(someRequests(2)) == kSent);
    CHECK(k.count() == 4 && k.seen()[3].connection == 1);
}

void cancels() {
    const RouteGraph g;
    std::vector<Request> full, fallback;
    g.cancel(full);
    g.cancelGuidance(fallback);
    {
        FakeKombi k;
        ClusterLink link("127.0.0.1", k.port());
        CHECK(link.send(someRequests(1)) == kSent);
        CHECK(link.cancel(g));
        const std::vector<Seen> s = k.seen();
        CHECK(s.size() == 1 + full.size() && s[1].connection == 2 && s[1].session == 400);
        for (size_t i = 0; i < full.size(); ++i) {
            CHECK(s[1 + i].body == full[i].body && s[1 + i].session == 400 + i);
        }
    }
    {
        // The cancel refused: its guidance-state-0 requests alone, on another connection.
        FakeKombi k;
        ClusterLink link("127.0.0.1", k.port());
        k.refuse(3);
        CHECK(link.cancel(g));
        const std::vector<Seen> s = k.seen();
        CHECK(s.size() == 3 + fallback.size() && s[3].connection == 2 && s[3].session == 500);
        CHECK(s[3].body == fallback[0].body && s[4].body == fallback[1].body);
        k.refuse(6);
        k.refuse(7);
        CHECK(!link.cancel(g, 0.0, 0.2));
    }
    {
        // Through a blip: again until it goes.
        FakeKombi k;
        k.refuseUntil(kombitest::secondsNow() + 0.3);
        ClusterLink link("127.0.0.1", k.port());
        CHECK(link.cancel(g, 3.0, 0.2) && k.count() > full.size());
    }
    {
        // Nothing listening: unreachable, nothing written; not a refusal.
        const int closed = socket(AF_INET, SOCK_STREAM, 0);
        struct sockaddr_in a;
        memset(&a, 0, sizeof(a));
        a.sin_family = AF_INET;
        a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        socklen_t size = sizeof(a);
        CHECK(bind(closed, reinterpret_cast<struct sockaddr*>(&a), sizeof(a)) == 0 &&
              getsockname(closed, reinterpret_cast<struct sockaddr*>(&a), &size) == 0);
        ClusterLink link("127.0.0.1", ntohs(a.sin_port), 500);
        CHECK(link.send(someRequests(1)) == kUnreachable && !link.cancel(g));
        close(closed);
    }
}

void emergency() {
    const RouteGraph g;
    std::vector<Request> full;
    g.cancel(full);
    FakeKombi k;
    ClusterLink link("127.0.0.1", k.port());
    link.armEmergencyCancel(g);
    ClusterLink::emergencyCancel();
    const std::vector<Seen> s = k.seen();
    CHECK(s.size() == full.size());
    for (size_t i = 0; i < full.size(); ++i) {
        CHECK(s[i].body == full[i].body && s[i].session == 700 + i && s[i].connection == 1);
    }
    ClusterLink nowhere("not an address", 1);
    nowhere.armEmergencyCancel(g);  // disarms: nothing is sent
    ClusterLink::emergencyCancel();
    CHECK(k.count() == full.size());
}

}  // namespace

int main() {
    sharedConnection();
    reconnectOnce();
    refusedNotRetried();
    createBytes();
    instanceRead();
    f40Instance();
    createsAnInstance();
    createFails();
    cookies();
    cancels();
    emergency();
    puts(
        "PASS kombi client: sessions, one reconnection, refusals, the instance asked for once per connection and its "
        "answers, cookies, cancel and fallback, emergency cancel");
    return 0;
}
