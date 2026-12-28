// Copyright (c) 2026 Jiraiya43
// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// TCP ports for a test's listeners. Below 32768: from there on Linux gives ports to outgoing connections, the test's
// own included, and a listener on one of them then fails to start (seen twice on GitHub's CI).
#ifndef ENTRY_AAD_TESTS_FREE_PORTS_HPP
#define ENTRY_AAD_TESTS_FREE_PORTS_HPP

#include <netinet/in.h>
#include <stdint.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

namespace tests {

inline bool portIsFree(uint16_t port) {
    const int fd = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
    struct sockaddr_in a;
    memset(&a, 0, sizeof(a));
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl(INADDR_ANY);
    a.sin_port = htons(port);
    const bool free = fd >= 0 && bind(fd, reinterpret_cast<struct sockaddr*>(&a), sizeof(a)) == 0 && listen(fd, 1) == 0;
    if (fd >= 0) {
        close(fd);
    }
    return free;
}

// The first of count free ports in a row; 0 without any. By process, so that tests run at the same time look elsewhere.
inline uint16_t freePorts(unsigned count) {
    const unsigned first = 12000, last = 32000;
    unsigned port = first + static_cast<unsigned>(getpid()) * 16 % (last - first), run = 0;
    for (unsigned tried = 0; tried < last - first; ++tried) {
        if (port + run >= last) {
            port = first;
            run = 0;
        }
        if (!portIsFree(static_cast<uint16_t>(port + run))) {
            port += run + 1;
            run = 0;
        } else if (++run == count) {
            return static_cast<uint16_t>(port);
        }
    }
    return 0;
}

}  // namespace tests

#endif
