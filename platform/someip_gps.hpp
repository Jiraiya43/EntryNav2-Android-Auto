// Copyright (c) 2026 Jiraiya43
// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Read the existing incoming GNSS stream without subscribing or transmitting.
#ifndef ENTRY_AAD_PLATFORM_SOMEIP_GPS_HPP
#define ENTRY_AAD_PLATFORM_SOMEIP_GPS_HPP

#include <arpa/inet.h>
#include <errno.h>
#include <linux/filter.h>
#include <linux/if_ether.h>
#include <linux/if_packet.h>
#include <net/if.h>
#include <stddef.h>
#include <sys/socket.h>
#include <unistd.h>

#include <mutex>

#include "someip_gnss.hpp"

namespace evo {
// Linux may return only offsetof(sll_addr) + sll_halen bytes (18 for Ethernet), not all 20 bytes of sockaddr_ll.
// We use only the fixed metadata preceding the link address.
inline bool someipIncomingPacket(const struct sockaddr_ll& source, size_t length) {
    return length >= offsetof(struct sockaddr_ll, sll_addr) && source.sll_family == AF_PACKET &&
           source.sll_pkttype != PACKET_OUTGOING;
}
class SomeipGps {
    int fd_;
    uint64_t retryMs_;
    uint64_t interfaceCheckMs_;
    unsigned interfaceIndex_;
    aa::SatellitePositioning decoder_;
    std::mutex mutex_;
    SomeipGps(const SomeipGps&);
    SomeipGps& operator=(const SomeipGps&);

    void closeUnlocked() {
        if (fd_ >= 0) {
            close(fd_);
        }
        fd_ = -1;
        decoder_.invalidate();
    }
    bool availableUnlocked(uint64_t now) {
        if (fd_ >= 0) {
            if (now < interfaceCheckMs_) {
                return true;
            }
            interfaceCheckMs_ = now + 5000;
            if (if_nametoindex("vbr0.73") == interfaceIndex_) {
                return true;
            }
            closeUnlocked();
            retryMs_ = 0;
        }
        if (now < retryMs_) {
            return false;
        }
        retryMs_ = now + 5000;
        const unsigned index = if_nametoindex("vbr0.73");
        if (!index) {
            return false;
        }
        interfaceIndex_ = index;
        interfaceCheckMs_ = now + 5000;
        // Protocol zero until bound: do not briefly collect traffic from all interfaces.
        fd_ = socket(AF_PACKET, SOCK_DGRAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
        if (fd_ < 0) {
            return false;
        }
        const int buffer = 65536, on = 1;
        struct sock_filter instructions[] = {
            BPF_STMT(BPF_LD | BPF_B | BPF_ABS, 9),
            BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, 6, 0, 6),
            BPF_STMT(BPF_LD | BPF_H | BPF_ABS, 6),
            BPF_JUMP(BPF_JMP | BPF_JSET | BPF_K, 0x3fff, 4, 0),
            BPF_STMT(BPF_LDX | BPF_B | BPF_MSH, 0),
            BPF_STMT(BPF_LD | BPF_H | BPF_IND, 0),
            BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, 30503, 0, 1),
            BPF_STMT(BPF_RET | BPF_K, 8192),
            BPF_STMT(BPF_RET | BPF_K, 0),
        };
        struct sock_fprog filter;
        filter.len = sizeof(instructions) / sizeof(instructions[0]);
        filter.filter = instructions;
        struct sockaddr_ll address;
        memset(&address, 0, sizeof(address));
        address.sll_family = AF_PACKET;
        address.sll_protocol = htons(ETH_P_IP);
        address.sll_ifindex = static_cast<int>(index);
        if (setsockopt(fd_, SOL_SOCKET, SO_RCVBUF, &buffer, sizeof(buffer)) != 0 ||
            setsockopt(fd_, SOL_SOCKET, SO_TIMESTAMPNS, &on, sizeof(on)) != 0 ||
            setsockopt(fd_, SOL_SOCKET, SO_ATTACH_FILTER, &filter, sizeof(filter)) != 0 ||
            bind(fd_, reinterpret_cast<struct sockaddr*>(&address), sizeof(address)) != 0) {
            closeUnlocked();
            return false;
        }
        return true;
    }

public:
    SomeipGps() : fd_(-1), retryMs_(0), interfaceCheckMs_(0), interfaceIndex_(0) {}
    ~SomeipGps() { stop(); }
    void stop() {
        std::lock_guard<std::mutex> lock(mutex_);
        closeUnlocked();
    }
    bool available(uint64_t now) {
        std::lock_guard<std::mutex> lock(mutex_);
        return availableUnlocked(now);
    }
    aa::CarLocation poll(uint64_t now) {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!availableUnlocked(now)) {
            return aa::CarLocation();
        }
        for (unsigned budget = 0; budget < 64; ++budget) {
            uint8_t bytes[8192];
            // CMSG_DATA must have the alignment required by timespec.
            union Control {
                struct cmsghdr alignment;
                char bytes[CMSG_SPACE(sizeof(struct timespec))];
            } control;
            struct sockaddr_ll address;
            struct iovec part = {bytes, sizeof(bytes)};
            struct msghdr message;
            memset(&message, 0, sizeof(message));
            message.msg_name = &address;
            message.msg_namelen = sizeof(address);
            message.msg_iov = &part;
            message.msg_iovlen = 1;
            message.msg_control = control.bytes;
            message.msg_controllen = sizeof(control.bytes);
            const ssize_t count = recvmsg(fd_, &message, MSG_DONTWAIT);
            if (count < 0) {
                if (errno == EAGAIN || errno == EWOULDBLOCK) {
                    return decoder_.latest(now);
                }
                if (errno == EINTR) {
                    continue;
                }
                closeUnlocked();
                retryMs_ = now + 5000;
                return aa::CarLocation();
            }
            if (!someipIncomingPacket(address, message.msg_namelen)) {
                continue;
            }
            struct timespec stamped = {0, 0}, wall;
            bool timestamp = false;
            for (struct cmsghdr* c = CMSG_FIRSTHDR(&message); c; c = CMSG_NXTHDR(&message, c)) {
                if (c->cmsg_level == SOL_SOCKET && c->cmsg_type == SCM_TIMESTAMPNS &&
                    c->cmsg_len >= CMSG_LEN(sizeof(stamped))) {
                    memcpy(&stamped, CMSG_DATA(c), sizeof(stamped));
                    timestamp = true;
                }
            }
            // Compare two LOCAL wall-clock readings only, to reject queued packets. GNSS UTC is never compared
            // with the HU clock. Clock jumps, missing timestamps and truncated datagrams fail closed.
            if (clock_gettime(CLOCK_REALTIME, &wall) != 0) {
                timestamp = false;
            }
            const int64_t age = timestamp ? (static_cast<int64_t>(wall.tv_sec) - stamped.tv_sec) * 1000 +
                                                (wall.tv_nsec - stamped.tv_nsec) / 1000000
                                          : -1;
            if ((message.msg_flags & (MSG_TRUNC | MSG_CTRUNC)) || age < 0 || age > 1000 ||
                static_cast<uint64_t>(age) > now) {
                decoder_.invalidate();
                continue;
            }
            decoder_.packet(bytes, static_cast<size_t>(count), now - static_cast<uint64_t>(age));
        }
        // Never let an overloaded capture queue acquire fresh timestamps on a later main-loop iteration.
        closeUnlocked();
        retryMs_ = now + 1000;
        return aa::CarLocation();
    }
};
// Shared by discovery and the main-loop reader: discovery checks actual bind/filter capability, not a fix.
inline SomeipGps& someipGps() {
    static SomeipGps source;
    return source;
}
inline bool& someipGpsEnabled() {
    static bool enabled = true;
    return enabled;
}
}  // namespace evo
#endif  // ENTRY_AAD_PLATFORM_SOMEIP_GPS_HPP
