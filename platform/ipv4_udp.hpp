// Copyright (c) 2026 Jiraiya43
// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The datagrams of the read-only AF_PACKET copies (touchscreen, cluster offers): IPv4/UDP view, Wi-Fi interfaces.
#ifndef ENTRY_AAD_PLATFORM_IPV4_UDP_HPP
#define ENTRY_AAD_PLATFORM_IPV4_UDP_HPP

#include <stddef.h>
#include <stdint.h>
#include <string.h>

namespace evo {

// IPv4 packet starting at the network header (AF_PACKET SOCK_DGRAM). Fragments are refused.
struct UdpView {
    uint32_t src;
    uint16_t sport;
    uint16_t dport;
    const uint8_t* data;
    size_t len;
};

inline bool parseIpv4Udp(const uint8_t* p, size_t n, UdpView& out) {
    if (!p || n < 20 || (p[0] >> 4) != 4) {
        return false;
    }
    const size_t ihl = static_cast<size_t>(p[0] & 0x0f) * 4;
    const size_t total = (static_cast<size_t>(p[2]) << 8) | p[3];
    if (ihl < 20 || total < ihl + 8 || total > n || p[9] != 17) {
        return false;
    }
    if (((static_cast<unsigned>(p[6]) << 8) | p[7]) & 0x3fff) {
        return false;  // MF flag or fragment offset
    }
    const uint8_t* u = p + ihl;
    const size_t ulen = (static_cast<size_t>(u[4]) << 8) | u[5];
    if (ulen < 8 || ihl + ulen > total) {
        return false;
    }
    out.src = (static_cast<uint32_t>(p[12]) << 24) | (static_cast<uint32_t>(p[13]) << 16) |
              (static_cast<uint32_t>(p[14]) << 8) | p[15];
    out.sport = static_cast<uint16_t>((u[0] << 8) | u[1]);
    out.dport = static_cast<uint16_t>((u[2] << 8) | u[3]);
    out.data = u + 8;
    out.len = ulen - 8;
    return true;
}

// A Wi-Fi interface by its name: the car's access point (wlan0), its Wi-Fi Direct group (wlan1, p2p-*). Neither the
// touchscreen nor the cluster is ever behind one.
inline bool isWifiInterface(const char* name) {
    return name && (strncmp(name, "wlan", 4) == 0 || strncmp(name, "p2p", 3) == 0);
}

}  // namespace evo

#endif
