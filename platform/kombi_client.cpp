// Copyright (c) 2026 Jiraiya43
// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// TCP client of the cluster's route-guidance service: the shared connection, the cancel, the emergency cancel.
#include "kombi_client.hpp"

#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

#include <cerrno>
#include <cstdio>
#include <cstring>

#include "evo_log.hpp"

namespace evo {
namespace kombi {

namespace {

const int kMaxCookies = 4;                // skipped while waiting for one answer
const int kEmergencyTimeoutMs = 1000;     // to connect, and per answer
const uint16_t kCancelSession = 400;      // first session number of the cancel
const uint16_t kFallbackSession = 500;    // of its guidance-state-0 fallback
const uint16_t kEmergencySession = 700;   // of the cancel from a fatal signal
const useconds_t kPauseStepUs = 100000;   // the pause between cancels, checking giveUp at this pace
const uint32_t kMaxCreateLength = 65536;  // the length field of the answer that lists what an instance may hold
const size_t kShownBytes = 256;           // of that answer in the log: a line holds 1000 characters
const int kClosed = -1;                   // readExactly(), readMessage(): the cluster closed the connection
const int kBadLength = -2;                // readMessage(): a length field out of bounds

void explain(std::string* why, const char* what, int err = 0) {
    if (!why) {
        return;
    }
    char text[160];
    if (err) {
        snprintf(text, sizeof(text), "%s (%s)", what, strerror(err));
    } else {
        snprintf(text, sizeof(text), "%s", what);
    }
    *why = text;
}

// Blocking, with the socket's timeouts: 0, kClosed, or an errno value. Async-signal-safe.
int readExactly(int fd, uint8_t* p, size_t n) {
    while (n) {
        const ssize_t got = recv(fd, p, n, 0);
        if (got == 0) {
            return kClosed;
        }
        if (got < 0) {
            if (errno == EINTR) {
                continue;
            }
            return errno ? errno : EIO;
        }
        p += got;
        n -= static_cast<size_t>(got);
    }
    return 0;
}

int writeAll(int fd, const uint8_t* p, size_t n) {
    while (n) {
        const ssize_t put = send(fd, p, n, 0);
        if (put < 0) {
            if (errno == EINTR) {
                continue;
            }
            return errno ? errno : EIO;
        }
        p += put;
        n -= static_cast<size_t>(put);
    }
    return 0;
}

void setTimeouts(int fd, int ms) {
    struct timeval limit;
    limit.tv_sec = ms / 1000;
    limit.tv_usec = (ms % 1000) * 1000;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &limit, sizeof(limit));
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &limit, sizeof(limit));
}

// One message from the cluster, header and body: 0, kClosed, kBadLength or an errno value.
int readMessage(int fd, Bytes& message, uint32_t maxLength = kMaxLength) {
    message.resize(kHeaderSize);
    const int e = readExactly(fd, &message[0], kHeaderSize);
    if (e) {
        return e;
    }
    const uint32_t length = readBE32(&message[4]);
    if (length < 8 || length > maxLength) {
        return kBadLength;
    }
    message.resize(8 + length);
    return length > 8 ? readExactly(fd, &message[kHeaderSize], length - 8) : 0;
}

// The answer to one emergency request, whatever it says: false when the connection failed. After four magic cookies
// the fifth counts as the answer. Async-signal-safe.
bool skipAnswer(int fd) {
    for (int cookies = 0;;) {
        uint8_t header[kHeaderSize];
        if (readExactly(fd, header, sizeof(header))) {
            return false;
        }
        const uint32_t length = readBE32(header + 4);
        if (length < 8 || length > kMaxLength) {
            return false;
        }
        uint8_t chunk[64];
        for (size_t left = length - 8; left;) {
            const size_t n = left < sizeof(chunk) ? left : sizeof(chunk);
            if (readExactly(fd, chunk, n)) {
                return false;
            }
            left -= n;
        }
        if (!isMagicCookie(decodeHeader(header)) || ++cookies > kMaxCookies) {
            return true;
        }
    }
}

// The cancel a fatal-signal handler sends: its requests, encoded beforehand, and the cluster's address.
struct Emergency {
    uint8_t bytes[2048];
    size_t sizes[8];
    size_t count;
    struct sockaddr_in to;
};
Emergency g_emergency;
volatile int g_emergencyArmed = 0;

}  // namespace

ClusterLink::ClusterLink(const std::string& address, uint16_t port, int timeoutMs)
    : address_(address),
      port_(port),
      timeoutMs_(timeoutMs),
      fd_(-1),
      session_(0),
      handleRefused_(false),
      createdHere_(false),
      creates_(0) {}

ClusterLink::~ClusterLink() {
    disconnect();
}

void ClusterLink::setPort(uint16_t port) {
    if (port != port_) {
        disconnect();
        port_ = port;
    }
}

void ClusterLink::disconnect() {
    if (fd_ >= 0) {
        ::close(fd_);
    }
    fd_ = -1;
    createdHere_ = false;
}

// A connection to the cluster, connected within timeoutMs_, or -1 with errno set.
int ClusterLink::open() const {
    struct sockaddr_in to;
    memset(&to, 0, sizeof(to));
    to.sin_family = AF_INET;
    to.sin_port = htons(port_);
    if (inet_pton(AF_INET, address_.c_str(), &to.sin_addr) != 1) {
        errno = EINVAL;
        return -1;
    }
    const int fd = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0) {
        return -1;
    }
    const int flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);
    int err = 0;
    if (connect(fd, reinterpret_cast<const struct sockaddr*>(&to), sizeof(to)) < 0) {
        err = errno;
        if (err == EINPROGRESS) {
            struct pollfd p;
            p.fd = fd;
            p.events = POLLOUT;
            p.revents = 0;
            int ready;
            do {
                ready = poll(&p, 1, timeoutMs_);
            } while (ready < 0 && errno == EINTR);
            socklen_t size = sizeof(err);
            err = 0;
            if (ready <= 0) {
                err = ready == 0 ? ETIMEDOUT : errno;
            } else if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &size) < 0) {
                err = errno;
            }
        }
    }
    if (err) {
        ::close(fd);
        errno = err;
        return -1;
    }
    fcntl(fd, F_SETFL, flags & ~O_NONBLOCK);
    setTimeouts(fd, timeoutMs_);
    const int one = 1;
    setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));
    return fd;
}

// One request of a graph or a cancel and its answer: see transact().
bool ClusterLink::exchange(int fd, const Request& request, uint16_t session, std::string* why, bool* refused) {
    if (!isAllowedMethod(request.method)) {
        *refused = true;
        handleRefused_ = false;
        explain(why, "method not allowed");
        return false;
    }
    Bytes answer;
    return transact(fd, request, session, kMaxLength, answer, why, refused);
}

// One request and its answer, magic cookies skipped. False with *refused: the cluster answered something other than
// an acknowledgement; false alone: the connection failed.
bool ClusterLink::transact(int fd, const Request& request, uint16_t session, uint32_t maxLength, Bytes& answer,
                           std::string* why, bool* refused) {
    *refused = false;
    handleRefused_ = false;
    const Bytes bytes = encodeRequest(request.method, request.body, session);
    int e = writeAll(fd, &bytes[0], bytes.size());
    if (e) {
        explain(why, "send failed", e);
        return false;
    }
    Header reply = Header();
    for (int cookies = 0;; ++cookies) {
        e = readMessage(fd, answer, maxLength);
        if (e == kClosed) {
            explain(why, "connection closed by the KOMBI");
            return false;
        }
        if (e == kBadLength) {
            explain(why, "invalid SOME/IP length");
            return false;
        }
        if (e) {
            explain(why, "no reply", e);
            return false;
        }
        reply = decodeHeader(&answer[0]);
        if (!isMagicCookie(reply)) {
            break;
        }
        if (cookies >= kMaxCookies) {
            explain(why, "only magic cookies received");
            return false;
        }
    }
    if (!acknowledges(reply, request.method, session)) {
        *refused = true;
        handleRefused_ = refusesHandle(reply, request.method, session);
        if (why) {
            char text[120];
            snprintf(text, sizeof(text), "method 0x%04X: reply type 0x%02X return code 0x%02X (not a matching E_OK)",
                     request.method, reply.type, reply.code);
            *why = text;
        }
        return false;
    }
    return true;
}

// Reads away what the cluster sent while we were idle. False: the connection is lost.
bool ClusterLink::readQueued(std::string* why) {
    for (;;) {
        struct pollfd p;
        p.fd = fd_;
        p.events = POLLIN;
        p.revents = 0;
        if (poll(&p, 1, 0) <= 0) {
            return true;
        }
        Bytes message;
        const int e = readMessage(fd_, message);
        if (e) {
            explain(why, e == kClosed ? "connection closed by the KOMBI" : "drain failed");
            return false;
        }
    }
}

uint16_t ClusterLink::nextSession() {
    session_ = static_cast<uint16_t>(session_ % 0xFFFE + 1);
    return session_;
}

SendOutcome ClusterLink::send(const std::vector<Request>& requests, std::string* why, size_t* failedAt) {
    bool wrote = false;  // a request went out on a connection, in this call
    for (size_t i = 0; i < requests.size(); ++i) {
        if (failedAt) {
            *failedAt = i + 1;  // until it is acknowledged
        }
        for (int attempt = 1;; ++attempt) {
            if (fd_ < 0) {
                fd_ = open();
                if (fd_ < 0) {
                    explain(why, "connect failed", errno);
                    if (attempt == 2) {
                        return wrote ? kLinkDown : kUnreachable;
                    }
                    continue;
                }
            }
            bool refused = false;
            if (readQueued(why)) {
                wrote = true;  // even when the write fails half-way: the cluster may have read some of it
                if (exchange(fd_, requests[i], nextSession(), why, &refused)) {
                    break;
                }
            }
            if (refused) {
                return kRefused;
            }
            disconnect();
            if (attempt == 2) {
                return wrote ? kLinkDown : kUnreachable;
            }
        }
    }
    if (failedAt) {
        *failedAt = 0;
    }
    return kSent;
}

bool ClusterLink::createInstance(uint32_t* handle, std::string* said) {
    if (fd_ < 0 || createdHere_ || creates_ >= kMaxCreates) {
        *said = "no other instance asked for";
        return false;
    }
    createdHere_ = true;
    ++creates_;
    Request create;
    create.method = kCreateMethod;
    create.body = createBody();
    Bytes answer;
    std::string why;
    bool refused = false;
    const bool answered = transact(fd_, create, nextSession(), kMaxCreateLength, answer, &why, &refused);
    if (!answered && !refused) {
        disconnect();  // an answer that comes late must not pass for the next request's
        *said = "instance not created: " + why;
        return false;
    }
    const size_t size = answer.size() - kHeaderSize;
    Instance made = Instance();
    const bool created = answered && readInstance(answer.data() + kHeaderSize, size, made);
    char text[120];
    if (created) {
        snprintf(text, sizeof(text), "instance created: handle 0x%X, %d configuration(s)%s", made.handle,
                 made.configurations, made.configurations < 0 ? " (list not understood)" : "");
        *handle = made.handle;
    } else {
        snprintf(text, sizeof(text), "instance %s", refused ? "refused: " : "created without a handle");
    }
    *said = text + why;
    snprintf(text, sizeof(text), ", answer of %u byte(s)%s", static_cast<unsigned>(size), size ? ": " : "");
    *said += text;
    for (size_t i = 0; i < size && i < kShownBytes; ++i) {
        snprintf(text, sizeof(text), "%02x", answer[kHeaderSize + i]);
        *said += text;
    }
    return created;
}

// The requests on a connection of their own, numbered from firstSession.
bool ClusterLink::sendAll(const std::vector<Request>& requests, uint16_t firstSession, std::string* why) {
    const int fd = open();
    if (fd < 0) {
        explain(why, "connect failed", errno);
        return false;
    }
    bool ok = true;
    for (size_t i = 0; i < requests.size() && ok; ++i) {
        bool refused = false;
        ok = exchange(fd, requests[i], static_cast<uint16_t>(firstSession + i), why, &refused);
    }
    ::close(fd);
    return ok;
}

bool ClusterLink::cancel(const RouteGraph& graph, double retryForS, double pauseS, GiveUp giveUp, void* user,
                         std::string* why) {
    std::vector<Request> full, fallback;
    graph.cancel(full);
    graph.cancelGuidance(fallback);
    const double until = upSec() + retryForS;
    for (;;) {
        disconnect();
        if (sendAll(full, kCancelSession, why) || sendAll(fallback, kFallbackSession, why)) {
            return true;
        }
        if (upSec() + pauseS > until || (giveUp && giveUp(user))) {
            return false;
        }
        for (double waited = 0; waited < pauseS && !(giveUp && giveUp(user)); waited += kPauseStepUs / 1e6) {
            usleep(kPauseStepUs);
        }
        if (giveUp && giveUp(user)) {
            return false;
        }
    }
}

void ClusterLink::armEmergencyCancel(const RouteGraph& graph) {
    g_emergencyArmed = 0;
    std::vector<Request> requests;
    graph.cancel(requests);
    Emergency& e = g_emergency;
    const size_t slots = sizeof(e.sizes) / sizeof(e.sizes[0]);
    size_t used = 0, n = 0;
    for (size_t i = 0; i < requests.size() && n < slots; ++i) {
        const Bytes bytes =
            encodeRequest(requests[i].method, requests[i].body, static_cast<uint16_t>(kEmergencySession + i));
        if (used + bytes.size() > sizeof(e.bytes)) {
            return;
        }
        memcpy(e.bytes + used, &bytes[0], bytes.size());
        used += bytes.size();
        e.sizes[n++] = bytes.size();
    }
    memset(&e.to, 0, sizeof(e.to));
    e.to.sin_family = AF_INET;
    e.to.sin_port = htons(port_);
    if (inet_pton(AF_INET, address_.c_str(), &e.to.sin_addr) != 1) {
        return;
    }
    e.count = n;
    g_emergencyArmed = 1;
}

// System calls only (socket, fcntl, connect, poll, getsockopt, setsockopt, send, recv, close), no allocation.
void ClusterLink::emergencyCancel() {
    if (!g_emergencyArmed) {
        return;
    }
    const Emergency& e = g_emergency;
    const int fd = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0) {
        return;
    }
    const int flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);
    if (connect(fd, reinterpret_cast<const struct sockaddr*>(&e.to), sizeof(e.to)) < 0) {
        if (errno != EINPROGRESS) {
            ::close(fd);
            return;
        }
        struct pollfd p;
        p.fd = fd;
        p.events = POLLOUT;
        p.revents = 0;
        int err = 0;
        socklen_t size = sizeof(err);
        if (poll(&p, 1, kEmergencyTimeoutMs) <= 0 || getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &size) < 0 || err) {
            ::close(fd);
            return;
        }
    }
    fcntl(fd, F_SETFL, flags & ~O_NONBLOCK);
    setTimeouts(fd, kEmergencyTimeoutMs);
    size_t at = 0;
    for (size_t i = 0; i < e.count; ++i) {
        if (writeAll(fd, e.bytes + at, e.sizes[i])) {
            break;
        }
        at += e.sizes[i];
        if (!skipAnswer(fd)) {
            break;
        }
    }
    ::close(fd);
}

}  // namespace kombi
}  // namespace evo
