// Copyright (c) 2026 Jiraiya43
// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Packet-socket metadata lengths observed on EntryEvo; no capture or network access.
#include <assert.h>
#include <stdio.h>

#include "someip_gps.hpp"

int main() {
    struct sockaddr_ll source;
    memset(&source, 0, sizeof(source));
    source.sll_family = AF_PACKET;
    source.sll_halen = 6;
    source.sll_pkttype = PACKET_HOST;
    const size_t fixed = offsetof(struct sockaddr_ll, sll_addr);
    const size_t ethernet = fixed + source.sll_halen;
    assert(ethernet == 18 && sizeof(source) == 20);
    assert(evo::someipIncomingPacket(source, ethernet));
    assert(evo::someipIncomingPacket(source, sizeof(source)));
    for (size_t length = 0; length < fixed; ++length) {
        assert(!evo::someipIncomingPacket(source, length));
    }
    source.sll_pkttype = PACKET_OUTGOING;
    assert(!evo::someipIncomingPacket(source, ethernet));
    source.sll_pkttype = PACKET_HOST;
    source.sll_family = AF_INET;
    assert(!evo::someipIncomingPacket(source, ethernet));
    puts("PASS SOME/IP socket: 18-byte Ethernet address accepted, truncated metadata and outgoing packets rejected");
    return 0;
}
