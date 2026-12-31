// Copyright (c) 2026 Jiraiya43
// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// A fake phone plays whole Android Auto sessions over a socketpair; what the head unit sends must match the golden.

// The phone side is written from the protocol, not from the code under test: it is the TLS server, as a real phone
// is, with a throwaway certificate, and it drives the session step by step. Recorded, in order: every frame each side
// sends (channel, flags, decrypted payload) and, separately, every session callback. Masked: the TLS handshake records
// and the head unit's clock (input and microphone timestamps); nothing else varies.
//   test-session-phone <golden>            compare (tests/fixtures/session_phone.golden)
//   test-session-phone --write <golden>    write the golden from the current code
#include <fcntl.h>
#include <openssl/err.h>
#include <openssl/pem.h>
#include <openssl/ssl.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <initializer_list>
#include <string>
#include <vector>

#include "aa_session.hpp"
#include "session_clock.hpp"

namespace {

typedef std::vector<uint8_t> Bytes;

// Throwaway identity of the fake phone (RSA 2048, self-signed). The head unit does not check it.
const char* const kPhoneCert =
    "-----BEGIN CERTIFICATE-----\n"
    "MIIDITCCAgmgAwIBAgIUKdxfXiryyn2X0r/ZqKwMFDYIqM8wDQYJKoZIhvcNAQEL\n"
    "BQAwHzEdMBsGA1UEAwwUZW50cnktYWFkIHRlc3QgcGhvbmUwIBcNMjYxMTA5MTg1\n"
    "ODM5WhgPMjEyNjEwMTYxODU4MzlaMB8xHTAbBgNVBAMMFGVudHJ5LWFhZCB0ZXN0\n"
    "IHBob25lMIIBIjANBgkqhkiG9w0BAQEFAAOCAQ8AMIIBCgKCAQEA9rY5pHLazMgQ\n"
    "jeA70hLgb1wBrscFVoPpfVA6SYBTNy09i2zDiJUxcp61Zlkk8CVX+SDjdHSAm8Lv\n"
    "oLraVtA1brRDwTKCAUmWYCPR/EWmfU8CXqfkfL/gG/6CTKtyMja/ST6i+0zkql3T\n"
    "Kv7ug85vs18HToTTOBqcPmu63UVl2Orm5Na9tZJVW7DhowkmB6nH58cOhKbxyyu2\n"
    "d9hJFcCTWzzLo/gX4K4DeWTCuR/S15r/k4cKOlEpZJGN/Rd1A3Ofo4IjIhQ9Ltmd\n"
    "5NsEJ4rN8Nuxhdh6x/Dwc+D9IFWM2OcwqXo8l1k0iFlrEogsX4ounVbD2CxcG1Lx\n"
    "c1VrNGmWvQIDAQABo1MwUTAdBgNVHQ4EFgQUhAcWWiujJiAssHYJ8GLUhIaPF6Iw\n"
    "HwYDVR0jBBgwFoAUhAcWWiujJiAssHYJ8GLUhIaPF6IwDwYDVR0TAQH/BAUwAwEB\n"
    "/zANBgkqhkiG9w0BAQsFAAOCAQEALRAjPIffrs7qO7PyVpAi7AASXu0j8xIyjZlR\n"
    "SvlH/Jy9SGesh71oh0uuDFriGBZHHLHzjooOw9jN9pj/c0Gm9n+0XgbexbrLZqk+\n"
    "v/N/h0IWVdIma6KFUcuCs7nk/eXNFZbNuyTHHDrMQr09QFFSRUTl/nEd/n01gYLu\n"
    "F4P3RMUCkxKukSu+dfI7b5U23qW0j834CSAeH91C5WYEhey+shV2YKGfvXg5S1px\n"
    "DMMx+xpIPY2shegIiVt7dExjlTsxa5kGiGNKU411rEz0Vbvi6KqY8YChcSuaurcq\n"
    "oC1T80dfox2MVesFx9Es5C3lqhLM4dRvHUJbH6sTmsIdcEWVDg==\n"
    "-----END CERTIFICATE-----\n";
const char* const kPhoneKey =
    "-----BEGIN PRIVATE KEY-----\n"
    "MIIEvQIBADANBgkqhkiG9w0BAQEFAASCBKcwggSjAgEAAoIBAQD2tjmkctrMyBCN\n"
    "4DvSEuBvXAGuxwVWg+l9UDpJgFM3LT2LbMOIlTFynrVmWSTwJVf5ION0dICbwu+g\n"
    "utpW0DVutEPBMoIBSZZgI9H8RaZ9TwJep+R8v+Ab/oJMq3IyNr9JPqL7TOSqXdMq\n"
    "/u6Dzm+zXwdOhNM4Gpw+a7rdRWXY6ubk1r21klVbsOGjCSYHqcfnxw6EpvHLK7Z3\n"
    "2EkVwJNbPMuj+BfgrgN5ZMK5H9LXmv+Thwo6USlkkY39F3UDc5+jgiMiFD0u2Z3k\n"
    "2wQnis3w27GF2HrH8PBz4P0gVYzY5zCpejyXWTSIWWsSiCxfii6dVsPYLFwbUvFz\n"
    "VWs0aZa9AgMBAAECggEAEIS670vRYoyyrw0odDRXWp1qb21b6iMC6yUIAgvZhoQ8\n"
    "7qzlmquCmA4QTz4AvyOA9GlDUXTLd6JhsP1RySY/rZ3cO39KPRPUQbOkR6PSNemo\n"
    "WvYa0k92jelIiCGij8IipKDRAMpxNQb7MJHJHoIf8H6YWqWCDuuZMoS8CjyvSQqv\n"
    "q2eM6TI/hc9DT+QeRZecOFeCxLuABshwUnfZsV/3UHbCdj/nWdOIbYvZgxs2aSCd\n"
    "siXFqHIIIPf1Li2YekRm2glAuXj7KWfuj3L8R6czWI6zIg/7Z6vHk5fUzgQuE3Jm\n"
    "Gv6LKoax4kxxG/b87k8Bj1zTBXPAC9F7QfMev0zSAQKBgQD9PVKDUZToC3IKI0bv\n"
    "se9vXOfCNJjNghNK4gFsKJ+T4GwRHsIh/OXiaqkrwH65OVtq2DD+fUNEFSet/PSy\n"
    "x4pgIJwLvOKokqkvENIwfE1VPfb62B8g3QfHsjEuwv2nTE1WAGLScxRY1mlhybVZ\n"
    "b5zhaCO2lTVDrqW/mu3+2Qh44QKBgQD5Zq/ZRIjvwqofqGWsjOzhS+E3h3ak+BdO\n"
    "PsjaDe+3z99CgzSzR7n+7GmAKZfpDwUTSXxUL2usqUDpNeF+zMdYVsl1v6OoikXn\n"
    "g28OUpebt6y5bzvzBkMMUqPhoELjeIEG6xh0lKRHrzwluyqEN86BV9Td/ULZ6IDo\n"
    "1e6ADTpNXQKBgQCwlIvuqXpNe32feA3Eoaw1WPD5yDcsRaEyO/mF86WiNYDlRy9T\n"
    "B8c8Y+dmbKlweoA2Nl2jdrDqzl2GwrXV27Gvac2lmaXqqaly+iW2TVaXM8f+DalW\n"
    "/winxKbq1miMuXXLnCVMXZY4g/mjiET+AgfAXR9Z9xzW/vbwbhW5+JghwQKBgD91\n"
    "5aD/U2jOu8M6ckSpx0y8ph4fFg18I1IBn9H8Ydb/yet+v1YvFiDLvzyhWMowzDXQ\n"
    "KRayyk8w8hdlYm+FY+QSkUio7tff91GlnAik83boEcdNio+YNE9aZ+Dtipee/hXo\n"
    "lFx1xieHa2KecX8bRCydUMj7vJr+Em8soHds5jzxAoGAZnJMe3l+haOLZR20lBeE\n"
    "7XEJqPpRH2ia5n2YuA+qg8ssW+q+2qMb/pDNdVzPXJRAXYV71VDYZPne5NRz+uHI\n"
    "dBv+uAju7y608gbvHWtZHGubPZZ+Tyj05jI522T2cYC/g+zGooq4sMUMlbsTcAMc\n"
    "N77cd+Eoqg8A2aUSmLO1few=\n"
    "-----END PRIVATE KEY-----\n";

// Frame flags and the Android key codes the steps use, written out here rather than taken from the code under test.
const uint8_t kPlain = 0x03;      // whole message, not encrypted
const uint8_t kSealed = 0x0b;     // whole message, encrypted
const uint8_t kSealedCtl = 0x0f;  // whole message, encrypted, control message on a service channel
const uint32_t kKeyHome = 3, kKeyBack = 4, kKeyUp = 19, kRotary = 65536;

const int kWaitMs = 4000;  // per frame; under the head unit's 5 s silence limit, ample under QEMU

long long monotonicMs() {
    timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return static_cast<long long>(t.tv_sec) * 1000 + t.tv_nsec / 1000000;
}

Bytes bytes(std::initializer_list<int> list) {
    Bytes out;
    for (int v : list) {
        out.push_back(static_cast<uint8_t>(v));
    }
    return out;
}

Bytes operator+(Bytes a, const Bytes& b) {
    a.insert(a.end(), b.begin(), b.end());
    return a;
}

Bytes text(const char* s) {
    return Bytes(s, s + strlen(s));
}

Bytes counting(size_t n, uint8_t first) {
    Bytes out(n);
    for (size_t i = 0; i < n; ++i) {
        out[i] = static_cast<uint8_t>(first + i);
    }
    return out;
}

std::string hex(const uint8_t* p, size_t n) {
    static const char digits[] = "0123456789abcdef";
    std::string s;
    for (size_t i = 0; i < n; ++i) {
        s += digits[p[i] >> 4];
        s += digits[p[i] & 15];
    }
    return s;
}

std::string hex(const Bytes& b) {
    return b.empty() ? std::string("-") : hex(&b[0], b.size());
}

std::string format(const char* fmt, ...) {
    char line[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(line, sizeof(line), fmt, ap);
    va_end(ap);
    return line;
}

// A message as the golden shows it: id, then body; TLS records and the head unit's clock replaced by a marker.
std::string describe(uint8_t channel, const Bytes& m, bool fromHeadUnit) {
    if (m.size() < 2) {
        return hex(m);
    }
    const unsigned id = (m[0] << 8) | m[1];
    std::string out = hex(&m[0], 2) + " ";
    size_t body = 2;
    if (channel == 0 && id == 0x0003) {
        return out + "<tls>";
    }
    if (fromHeadUnit && channel == 7 && id == 0x8001 && m.size() > 3 && m[2] == 0x08) {
        body = 3;
        while (body < m.size() && (m[body] & 0x80)) {
            ++body;
        }
        ++body;
        out += "08<time>";
    } else if (fromHeadUnit && channel == 14 && id == 0x0000 && m.size() >= 10) {
        body = 10;
        out += "<time>";
    }
    return body < m.size() ? out + hex(&m[body], m.size() - body) : out + "-";
}

// ---- what the session thread reports ------------------------------------------------------------------------------

pthread_mutex_t g_eventsMutex = PTHREAD_MUTEX_INITIALIZER;
std::vector<std::string> g_events;

void event(const std::string& line) {
    pthread_mutex_lock(&g_eventsMutex);
    g_events.push_back(line);
    pthread_mutex_unlock(&g_eventsMutex);
}

std::vector<std::string> takeEvents() {
    pthread_mutex_lock(&g_eventsMutex);
    std::vector<std::string> out;
    out.swap(g_events);
    pthread_mutex_unlock(&g_eventsMutex);
    return out;
}

// Holds the session thread inside the video callback, so that car input posted meanwhile is queued and sent together.
class Pause {
public:
    Pause() : armed_(false), inside_(false) {
        pthread_mutex_init(&mutex_, nullptr);
        pthread_cond_init(&cond_, nullptr);
    }
    void arm() { set(armed_, true); }
    // Session thread, from the video callback.
    void hold() {
        pthread_mutex_lock(&mutex_);
        if (armed_) {
            inside_ = true;
            pthread_cond_broadcast(&cond_);
            while (armed_) {
                pthread_cond_wait(&cond_, &mutex_);
            }
            inside_ = false;
        }
        pthread_mutex_unlock(&mutex_);
    }
    bool waitInside() {
        pthread_mutex_lock(&mutex_);
        timespec until;
        clock_gettime(CLOCK_REALTIME, &until);
        until.tv_sec += kWaitMs / 1000;
        int rc = 0;
        while (!inside_ && rc == 0) {
            rc = pthread_cond_timedwait(&cond_, &mutex_, &until);
        }
        const bool in = inside_;
        pthread_mutex_unlock(&mutex_);
        return in;
    }
    void release() { set(armed_, false); }

private:
    void set(bool& flag, bool value) {
        pthread_mutex_lock(&mutex_);
        flag = value;
        pthread_cond_broadcast(&cond_);
        pthread_mutex_unlock(&mutex_);
    }
    pthread_mutex_t mutex_;
    pthread_cond_t cond_;
    bool armed_, inside_;
};

Pause g_pause;

void onEnded(void*) {
    event("ended");
}
void onVideo(uint32_t frame, const uint8_t* data, size_t len, uint64_t pts, void*) {
    event(format("video frame=%u pts=%llu ", frame, static_cast<unsigned long long>(pts)) + hex(data, len));
    g_pause.hold();
}
void onCodec(const uint8_t* data, size_t len, void*) {
    event("codec " + hex(data, len));
}
void onFocus(bool projected, uint32_t reason, void*) {
    event(format("focus projected=%d reason=%u", projected ? 1 : 0, reason));
}
void onMic(bool open, void*) {
    event(format("mic open=%d", open ? 1 : 0));
}
void onNav(uint16_t id, const uint8_t* body, size_t len, void*) {
    event(format("nav %04x ", id) + (len ? hex(body, len) : std::string("-")));
}

void watch(aa::AASession& session, bool touch) {
    session.setTouchForwarding(touch);
    session.setSoftwareVersion("1.3.33");  // the version the golden was recorded with; the service announces its own
    session.setCodedModel("M340i");        // and the car it was recorded on, of 2019 (the default year)
    session.setDisconnectCallback(onEnded);
    session.setVideoFrameCallback(onVideo);
    session.setCodecConfigCallback(onCodec);
    session.setVideoFocusCallback(onFocus);
    session.setMicRequestCallback(onMic);
    session.setNavStatusCallback(onNav);
}

bool waitEnded(aa::AASession& session) {
    for (int i = 0; i < kWaitMs / 10 && session.isActive(); ++i) {
        usleep(10000);
    }
    return !session.isActive();
}

// ---- the phone ----------------------------------------------------------------------------------------------------

int acceptAnyCertificate(int, X509_STORE_CTX*) {
    return 1;
}

// TLS server side through memory buffers, as the head unit runs its client side.
class PhoneTls {
public:
    PhoneTls() : ctx_(SSL_CTX_new(SSLv23_server_method())), ssl_(nullptr), in_(nullptr), out_(nullptr) {
        BIO* certText = BIO_new_mem_buf(const_cast<char*>(kPhoneCert), -1);
        X509* cert = PEM_read_bio_X509(certText, nullptr, nullptr, nullptr);
        BIO_free(certText);
        BIO* keyText = BIO_new_mem_buf(const_cast<char*>(kPhoneKey), -1);
        EVP_PKEY* key = PEM_read_bio_PrivateKey(keyText, nullptr, nullptr, nullptr);
        BIO_free(keyText);
        if (!ctx_ || !cert || !key || SSL_CTX_use_certificate(ctx_, cert) != 1 ||
            SSL_CTX_use_PrivateKey(ctx_, key) != 1) {
            fprintf(stderr, "FAIL phone TLS identity\n");
            exit(1);
        }
        X509_free(cert);
        EVP_PKEY_free(key);
        SSL_CTX_set_verify(ctx_, SSL_VERIFY_PEER, acceptAnyCertificate);  // asks for the car's certificate, as a phone
        ssl_ = SSL_new(ctx_);
        in_ = BIO_new(BIO_s_mem());
        out_ = BIO_new(BIO_s_mem());
        SSL_set_bio(ssl_, in_, out_);
        SSL_set_accept_state(ssl_);
    }
    ~PhoneTls() {
        SSL_free(ssl_);
        SSL_CTX_free(ctx_);
    }
    Bytes step(const Bytes& records) {
        BIO_write(in_, &records[0], static_cast<int>(records.size()));
        SSL_do_handshake(ssl_);
        return pending();
    }
    Bytes seal(const Bytes& plain) {
        SSL_write(ssl_, &plain[0], static_cast<int>(plain.size()));
        return pending();
    }
    // The phone closing its TLS: the close_notify alert record.
    Bytes closeNotify() {
        SSL_shutdown(ssl_);
        return pending();
    }
    // Server-initiated TLS 1.2 renegotiation: sends a HelloRequest record.
    Bytes renegotiate() {
        SSL_renegotiate(ssl_);
        SSL_do_handshake(ssl_);
        return pending();
    }
    bool open(const Bytes& records, Bytes& plain) {
        BIO_write(in_, &records[0], static_cast<int>(records.size()));
        plain.clear();
        uint8_t buf[4096];
        int n;
        while ((n = SSL_read(ssl_, buf, sizeof(buf))) > 0) {
            plain.insert(plain.end(), buf, buf + n);
        }
        return !plain.empty();
    }

private:
    Bytes pending() {
        Bytes out;
        uint8_t buf[4096];
        int n;
        while ((n = BIO_read(out_, buf, sizeof(buf))) > 0) {
            out.insert(out.end(), buf, buf + n);
        }
        return out;
    }
    SSL_CTX* ctx_;
    SSL* ssl_;
    BIO* in_;
    BIO* out_;
};

class Phone {
public:
    Phone(int fd, std::vector<std::string>& log) : fd_(fd), log_(log), quiet_(false), pings_(0), lost_(false) {}

    // A whole message; a flag with 0x08 encrypts it.
    void send(uint8_t channel, uint8_t flags, const Bytes& message) {
        if (!quiet_) {
            log_.push_back(format("ph ch=%u fl=%02x ", channel, flags) + describe(channel, message, false));
        }
        frame(channel, flags, (flags & 0x08) ? tls_.seal(message) : message, nullptr);
    }
    // One frame of a fragmented message, as is: 0x01 FIRST (announcing total), 0x00 MIDDLE, 0x02 LAST, 0x08 encrypted.
    void piece(uint8_t channel, uint8_t flags, const Bytes& data, uint32_t total = 0) {
        if (!quiet_) {
            const std::string shown = data.size() <= 64 ? hex(data) : format("<%u bytes>", unsigned(data.size()));
            log_.push_back(format("ph ch=%u fl=%02x piece ", channel, flags) + shown);
        }
        const bool first = (flags & 0x03) == 0x01;
        frame(channel, flags, (flags & 0x08) ? tls_.seal(data) : data, first ? &total : nullptr);
    }
    // A MIDDLE (0x08) fragment whose TLS record is cut after its 5-byte header, over two frames: the head unit cannot
    // decrypt the first frame by itself, the second brings the rest of the record, and the stream stays readable.
    void cutRecord(uint8_t channel, uint8_t flags, const Bytes& data) {
        log_.push_back(format("ph ch=%u fl=%02x piece ", channel, flags) + hex(data) +
                       ", its record cut over 2 frames");
        const Bytes records = tls_.seal(data);
        frame(channel, flags, Bytes(records.begin(), records.begin() + 5), nullptr);
        frame(channel, flags, Bytes(records.begin() + 5, records.end()), nullptr);
    }
    void raw(const char* what, const Bytes& data) {
        log_.push_back(std::string("ph raw ") + what + " " + hex(data));
        writeAll(data);
    }
    // A whole encrypted message whose record fails its check: one bit flipped in its last byte (the MAC).
    void corrupted(uint8_t channel, const Bytes& message) {
        log_.push_back(format("ph ch=%u fl=%02x ", channel, kSealed) + hex(message) + ", its record corrupted");
        Bytes records = tls_.seal(message);
        records[records.size() - 1] ^= 0x01;
        frame(channel, kSealed, records, nullptr);
    }
    // A whole encrypted message whose frame also carries, after its record, the phone's close_notify.
    void sealedThenClosed(uint8_t channel, const Bytes& message) {
        log_.push_back(format("ph ch=%u fl=%02x ", channel, kSealed) + hex(message) + ", then close_notify");
        const Bytes records = tls_.seal(message);
        frame(channel, kSealed, records + tls_.closeNotify(), nullptr);
    }
    // A ping, then every head unit frame up to its answer: whatever was sent or posted before has been handled.
    void settle() {
        if (lost_) {
            return;
        }
        ++pings_;
        const Bytes ping = bytes({0x00, 0x0b, 0x08, 0x80 | (pings_ & 0x7f), 0x7f});
        send(0, kPlain, ping);
        const Bytes answer = bytes({0x00, 0x0c, 0x08, 0x80 | (pings_ & 0x7f), 0x7f});
        uint8_t channel = 0, flags = 0;
        Bytes message;
        do {
            if (receive(channel, flags, message) <= 0) {
                return;
            }
        } while (channel != 0 || message != answer);
    }
    // Version exchange, then TLS as the server, up to the head unit's AuthComplete.
    void handshake() {
        if (flights(Bytes())) {
            uint8_t channel = 0, flags = 0;
            Bytes message;
            receive(channel, flags, message);  // AuthComplete
        }
    }
    // Version exchange, then the phone's two TLS flights. `tail` follows the last one in the same message, sent in two
    // fragments when it no longer fits one frame. False when a flight of the head unit was missing or too short.
    bool flights(const Bytes& tail) {
        uint8_t channel = 0, flags = 0;
        Bytes message;
        receive(channel, flags, message);  // VersionRequest
        send(0, kPlain, bytes({0x00, 0x02, 0x00, 0x01, 0x00, 0x06, 0x00, 0x00}));
        for (int flight = 0; flight < 2 && !lost_; ++flight) {
            if (receive(channel, flags, message) <= 0 || message.size() < 3) {
                return false;
            }
            const Bytes answer = bytes({0x00, 0x03}) + tls_.step(Bytes(message.begin() + 2, message.end())) +
                                 (flight == 1 ? tail : Bytes());
            if (answer.size() <= 0xffff) {
                send(0, kPlain, answer);
            } else {
                piece(0, 0x01, Bytes(answer.begin(), answer.begin() + 0xffff), static_cast<uint32_t>(answer.size()));
                piece(0, 0x02, Bytes(answer.begin() + 0xffff, answer.end()));
            }
        }
        return true;
    }
    // Version exchange, then `records` as the phone's answer to the head unit's ClientHello.
    void answerHello(const Bytes& records) {
        uint8_t channel = 0, flags = 0;
        Bytes message;
        receive(channel, flags, message);  // VersionRequest
        send(0, kPlain, bytes({0x00, 0x02, 0x00, 0x01, 0x00, 0x06, 0x00, 0x00}));
        if (receive(channel, flags, message) > 0) {  // ClientHello
            send(0, kPlain, bytes({0x00, 0x03}) + records);
        }
    }
    void discover() {
        send(0, kSealed, bytes({0x00, 0x05, 0x22, 0x05}) + text("Phone"));
        settle();
    }
    // The phone shuts its side, then records what the head unit still sends until it closes.
    void leave() {
        log_.push_back("ph shutdown");
        shutdown(fd_, SHUT_WR);
        untilClosed();
    }
    // Records what the head unit still sends until it closes the link.
    void untilClosed() {
        uint8_t channel = 0, flags = 0;
        Bytes message;
        while (!lost_ && receive(channel, flags, message) > 0) {
        }
    }
    void setQuiet(bool quiet) { quiet_ = quiet; }
    // The phone says nothing of its own for ms milliseconds of the session's clock, moved 500 ms at a time, and counts
    // the head unit's encrypted pings, answering each with the same timestamp when asked to: the session takes the
    // answer in before the clock moves on. Stops early when the head unit closes.
    int headUnitPings(fake::SessionClock& clock, const aa::AASession& session, int ms, bool answer) {
        const int kStepMs = 500;
        int asked = 0;
        for (int passed = 0; passed < ms && !lost_; passed += kStepMs) {
            clock.advance(kStepMs);
            clock.seen(session);
            bool answered = false;
            pollfd pfd = {fd_, POLLIN, 0};
            // What the head unit sent at that time is in the socket; once it ended, the socket closes right after.
            while (!lost_ && poll(&pfd, 1, session.isActive() ? 0 : kWaitMs) > 0) {
                uint8_t channel = 0, flags = 0;
                Bytes message;
                if (receive(channel, flags, message) <= 0) {
                    break;
                }
                if (channel == 0 && flags == kSealed && message.size() > 2 && message[0] == 0x00 &&
                    message[1] == 0x0b) {
                    ++asked;
                    if (answer) {
                        send(0, kSealed, bytes({0x00, 0x0c}) + Bytes(message.begin() + 2, message.end()));
                        answered = true;
                    }
                }
            }
            if (answered) {
                clock.seen(session);
            }
        }
        return asked;
    }
    bool lost() const { return lost_; }

private:
    void frame(uint8_t channel, uint8_t flags, const Bytes& payload, const uint32_t* total) {
        Bytes f =
            bytes({channel, flags, static_cast<int>(payload.size() >> 8), static_cast<int>(payload.size() & 255)});
        if (total) {
            f = f + bytes({static_cast<int>(*total >> 24), static_cast<int>((*total >> 16) & 255),
                           static_cast<int>((*total >> 8) & 255), static_cast<int>(*total & 255)});
        }
        writeAll(f + payload);
    }
    void writeAll(const Bytes& data) {
        size_t done = 0;
        while (done < data.size()) {
            const ssize_t n = write(fd_, &data[done], data.size() - done);
            if (n <= 0) {
                // The head unit already closed the link: the next read says so ("hu <closed>"). Which of the two the
                // phone meets first is only timing (a slower run, under ASan, writes after the close).
                if (n < 0 && (errno == EPIPE || errno == ECONNRESET)) {
                    return;
                }
                log_.push_back("ph <write failed>");
                return;
            }
            done += static_cast<size_t>(n);
        }
    }
    // 1 complete, 0 the head unit closed, -1 nothing within kWaitMs.
    int readExact(uint8_t* p, size_t n) {
        size_t done = 0;
        while (done < n) {
            pollfd pfd = {fd_, POLLIN, 0};
            if (poll(&pfd, 1, kWaitMs) <= 0) {
                return -1;
            }
            const ssize_t got = read(fd_, p + done, n - done);
            if (got <= 0) {
                return 0;
            }
            done += static_cast<size_t>(got);
        }
        return 1;
    }
    int receive(uint8_t& channel, uint8_t& flags, Bytes& message) {
        uint8_t header[8];
        int r = readExact(header, 4);
        if (r > 0) {
            channel = header[0];
            flags = header[1];
            if ((flags & 0x03) == 0x01) {
                r = readExact(header + 4, 4);
            }
        }
        Bytes payload(r > 0 ? (header[2] << 8) | header[3] : 0);
        if (r > 0 && !payload.empty()) {
            r = readExact(&payload[0], payload.size());
        }
        if (r <= 0) {
            log_.push_back(r == 0 ? "hu <closed>" : "hu <silent>");
            lost_ = true;
            return r;
        }
        message = payload;
        if ((flags & 0x08) && !tls_.open(payload, message)) {
            log_.push_back(format("hu ch=%u fl=%02x <undecryptable>", channel, flags));
            return 1;
        }
        log_.push_back(format("hu ch=%u fl=%02x ", channel, flags) + describe(channel, message, true));
        return 1;
    }

    int fd_;
    std::vector<std::string>& log_;
    PhoneTls tls_;
    bool quiet_;
    int pings_;
    bool lost_;  // the head unit closed or went silent: later steps record nothing more
};

// One session on a fresh socketpair, the phone end for the test; on the test's clock when one is given.
struct Link {
    aa::AASession session;
    int phoneFd;
    explicit Link(bool touch = true, fake::SessionClock* clock = nullptr) : phoneFd(-1) {
        int fds[2];
        if (socketpair(AF_UNIX, SOCK_STREAM, 0, fds) != 0) {
            fprintf(stderr, "FAIL socketpair\n");
            exit(1);
        }
        watch(session, touch);
        if (clock) {
            clock->attach(session);
        }
        phoneFd = fds[1];
        if (!session.start(fds[0])) {
            fprintf(stderr, "FAIL session start\n");
            exit(1);
        }
    }
    ~Link() {
        session.stop();
        close(phoneFd);
    }
};

void ended(Link& link, std::vector<std::string>& log) {
    log.push_back(format("session ended=%d", waitEnded(link.session) ? 1 : 0));
}

aa::TouchEventOut touch(int action, int index, std::initializer_list<int> points) {
    aa::TouchEventOut e;
    memset(&e, 0, sizeof(e));
    e.action = action;
    e.index = index;
    e.n = 0;
    for (size_t i = 0; i + 2 < points.size(); i += 3) {
        const int* point = points.begin() + i;
        e.p[e.n].x = point[0];
        e.p[e.n].y = point[1];
        e.p[e.n].id = point[2];
        ++e.n;
    }
    return e;
}

// A video message on channel 6 whose callback holds the session thread while the car posts input.
void pauseOnVideo(Phone& phone, std::vector<std::string>& log, const char* what) {
    log.push_back(std::string("-- held: ") + what);
    g_pause.arm();
    phone.send(6, kSealed, bytes({0x00, 0x00, 0, 0, 0, 0, 0, 0, 0x10, 0x00, 0x00, 0x00, 0x00, 0x01, 0x41}));
    if (!g_pause.waitInside()) {
        fprintf(stderr, "FAIL the session thread never reached the video callback\n");
        exit(1);
    }
}

void resume(Phone& phone) {
    g_pause.release();
    phone.settle();
}

// ---- scenarios ----------------------------------------------------------------------------------------------------

// What a phone does in a normal drive, then ByeBye.
void fullSession(std::vector<std::string>& log) {
    Link link;
    aa::AASession& s = link.session;
    Phone phone(link.phoneFd, log);
    phone.handshake();
    phone.discover();

    log.push_back("-- car key before the input channel is bound, car focus before the video setup");
    s.postKeyEvent(kKeyHome, true);
    s.postVideoFocus(false);
    phone.settle();

    for (int channel = 1; channel <= 14; ++channel) {
        phone.send(static_cast<uint8_t>(channel), kSealedCtl, bytes({0x00, 0x07, 0x08, 0x00, 0x10, channel}));
    }
    phone.settle();

    log.push_back("-- audio and video setup, start indications");
    phone.send(6, kSealed, bytes({0x80, 0x00, 0x08, 0x03}));
    phone.send(8, kSealed, bytes({0x80, 0x00, 0x08, 0x01}));
    phone.send(2, kSealed, bytes({0x80, 0x00, 0x08, 0x03}));
    phone.send(3, kSealed, bytes({0x80, 0x00}));
    phone.send(14, kSealed, bytes({0x80, 0x00, 0x08, 0x01}));
    phone.send(6, kSealed, bytes({0x80, 0x01, 0x08, 0x05, 0x10, 0x00}));
    phone.send(8, kSealed, bytes({0x80, 0x01, 0x08, 0x07}));
    phone.send(2, kSealed, bytes({0x80, 0x01, 0x10, 0x00}));
    phone.send(4, kSealed, bytes({0x80, 0x01, 0x08, 0xa1, 0x02}));
    phone.settle();

    log.push_back("-- media: codec, video, fragmented video, cut-short video, audio");
    phone.send(6, kSealed, bytes({0x00, 0x01, 0x00, 0x00, 0x00, 0x01, 0x67, 0x42, 0x00, 0x00, 0x00, 0x01, 0x68}));
    phone.send(6, kSealed, bytes({0x00, 0x00, 0x00, 0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06}) + counting(24, 0x10));
    const Bytes big = bytes({0x00, 0x00, 0, 0, 0, 0, 0, 0, 0x77, 0x77}) + counting(300, 0x20);
    const Bytes a(big.begin(), big.begin() + 100), b(big.begin() + 100, big.begin() + 200),
        c(big.begin() + 200, big.end());
    phone.piece(6, 0x09, a, static_cast<uint32_t>(big.size()));
    phone.piece(6, 0x08, b);
    phone.piece(6, 0x0a, c);
    phone.send(6, kSealed, bytes({0x00, 0x00, 0x01, 0x02}));
    phone.send(6, kSealed, bytes({0x00, 0x01}));
    phone.send(8, kSealed, bytes({0x00, 0x00, 0, 0, 0, 0, 0, 0, 0x30, 0x39}) + counting(32, 0x40));
    phone.send(8, kSealed, bytes({0x00, 0x00, 0x01}));
    phone.send(9, kSealed, bytes({0x00, 0x00, 0, 0, 0, 0, 0, 0, 0, 1}) + counting(4, 0));
    phone.send(4, kSealed, bytes({0x00, 0x00, 0, 0, 0, 0, 0, 0, 0, 1, 0x65}));
    phone.send(1, kSealed, bytes({0x00, 0x01, 0x02}));
    phone.send(8, kSealed, bytes({0x80, 0x02}));
    phone.send(9, kSealed, bytes({0x80, 0x02}));
    phone.send(2, kSealed, bytes({0x80, 0x02}));
    phone.settle();

    log.push_back("-- video focus asked by the phone");
    phone.send(6, kSealed, bytes({0x80, 0x07, 0x08, 0x00, 0x10, 0x02, 0x18, 0x01}));
    phone.send(6, kSealed, bytes({0x80, 0x07, 0x10, 0x01, 0x18, 0x02}));
    phone.send(6, kSealed, bytes({0x80, 0x07}));
    phone.send(6, kSealed, bytes({0x80, 0x08, 0x08, 0x01}));
    phone.send(2, kSealed, bytes({0x80, 0x07, 0x10, 0x02}));
    phone.settle();

    log.push_back("-- input bindings");
    phone.send(3, kSealed, bytes({0x80, 0x02, 0x0a, 0x01, 0x03}));
    phone.send(5, kSealed, bytes({0x80, 0x02}));
    phone.send(7, kSealed, bytes({0x80, 0x02, 0x0a, 0x03, 0x03, 0x04, 0x13}));
    phone.settle();
    s.postKeyEvent(kKeyHome, true);
    phone.settle();
    s.postKeyEvent(kKeyHome, false);
    s.postRelativeEvent(kRotary, -1);
    phone.settle();
    s.postTouchEvent(touch(0, 0, {100, 200, 0}));
    phone.settle();

    pauseOnVideo(phone, log, "keys, rotary steps, touches, focus");
    s.postRelativeEvent(kRotary, 1);
    s.postRelativeEvent(kRotary, 2);
    s.postKeyEvent(kKeyBack, true);
    s.postRelativeEvent(kRotary, 1);
    s.postRelativeEvent(kRotary + 1, 1);
    s.postTouchEvent(touch(2, 0, {110, 200, 0}));
    s.postTouchEvent(touch(2, 0, {120, 210, 0}));
    s.postTouchEvent(touch(5, 1, {120, 210, 0, 600, 300, 1}));
    s.postTouchEvent(touch(2, 1, {121, 211, 0, 601, 301, 1}));
    s.postTouchEvent(touch(6, 1, {121, 211, 0, -5, 470, 1}));
    s.postTouchEvent(touch(1, 0, {121, 211, 0}));
    s.postTouchEvent(touch(1, 0, {}));
    s.postVideoFocus(true);
    s.postVideoFocus(false);
    resume(phone);

    pauseOnVideo(phone, log, "70 keys: 64 kept");
    for (int i = 0; i < 70; ++i) {
        s.postKeyEvent(kKeyUp, true);
    }
    resume(phone);

    pauseOnVideo(phone, log, "300 touches: 256 kept");
    for (int i = 0; i < 300; ++i) {
        s.postTouchEvent(touch(0, 0, {3, 7, 0}));
    }
    resume(phone);

    log.push_back("-- sensors: driving status, night mode, unknown and malformed requests");
    s.postNightMode(true);
    phone.send(1, kSealed, bytes({0x80, 0x01, 0x08, 0x0d, 0x10, 0x00}));
    phone.send(1, kSealed, bytes({0x80, 0x01, 0x08, 0x0a}));
    phone.settle();
    s.postNightMode(false);
    phone.settle();
    s.postNightMode(false);
    phone.send(1, kSealed, bytes({0x80, 0x01, 0x08, 0x63}));
    phone.send(1, kSealed, bytes({0x80, 0x01, 0x10, 0x05}));
    phone.send(1, kSealed, bytes({0x80, 0x01, 0x08}));
    phone.send(1, kSealed, bytes({0x80, 0x01, 0x08, 0x8a, 0x80, 0x80, 0x80, 0x10}));  // 10 past 32 bits
    phone.send(1, kSealed, bytes({0x80, 0x01, 0x08, 0x0a}));
    phone.send(1, kSealed, bytes({0x80, 0x02, 0x08, 0x00}));
    phone.settle();
    pauseOnVideo(phone, log, "night, day, night");
    s.postNightMode(true);
    s.postNightMode(false);
    s.postNightMode(true);
    resume(phone);

    log.push_back("-- control channel");
    phone.send(0, kSealed, bytes({0x00, 0x12, 0x08, 0x01}));
    phone.send(0, kSealed, bytes({0x00, 0x12, 0x08, 0x04}));
    phone.send(0, kSealed, bytes({0x00, 0x12, 0x08, 0x03}));
    phone.send(0, kSealed, bytes({0x00, 0x12, 0x08, 0x02}));
    phone.send(0, kSealed, bytes({0x00, 0x12}));
    phone.send(0, kSealed, bytes({0x00, 0x0d, 0x08, 0x02}));
    phone.send(0, kSealed, bytes({0x00, 0x0d}));
    phone.send(0, kSealed, bytes({0x00, 0x11, 0x08, 0x01}));
    phone.send(0, kSealed, bytes({0x00, 0x11, 0x08, 0x02}));
    phone.send(0, kSealed, bytes({0x00, 0x99, 0x08, 0x01}));
    phone.send(0, kSealed, bytes({0x00, 0x0b, 0x08, 0x96, 0x01, 0x10, 0x00}));
    phone.send(0, kSealed, bytes({0x00, 0x0b, 0x10, 0x01}));
    phone.send(0, kSealed, bytes({0x00, 0x0b, 0x08}));
    phone.send(0, kSealed, bytes({0x00, 0x0b, 0x08, 0x80, 0x00}));
    phone.send(0, kSealed, bytes({0x00, 0x0b, 0x08}) + Bytes(15, 0xff));
    phone.send(0, kSealed, bytes({0x00, 0x0b, 0x08, 0xff, 0xff}));
    phone.send(0, kSealed, bytes({0x00, 0x0c, 0x08, 0x01}));
    phone.send(200, kSealed, bytes({0x12, 0x34}));
    phone.send(0, kSealed, bytes({0x00, 0x07, 0x08, 0x00}));
    phone.settle();

    log.push_back("-- microphone");
    s.postMicData(&counting(32, 0)[0], 32);
    phone.send(14, kSealed, bytes({0x80, 0x05, 0x08, 0x01, 0x20, 0x05}));
    phone.settle();
    s.postMicData(&counting(160, 0x50)[0], 160);
    phone.settle();
    pauseOnVideo(phone, log, "microphone chunks, empty and oversized ones refused");
    s.postMicData(&counting(16, 1)[0], 16);
    s.postMicData(&counting(16, 2)[0], 16);
    s.postMicData(nullptr, 16);
    s.postMicData(&counting(16, 3)[0], 0);
    s.postMicData(&Bytes(8193, 7)[0], 8193);
    s.postMicData(&Bytes(8192, 8)[0], 8192);
    s.postMicData(&counting(16, 4)[0], 16);
    resume(phone);
    pauseOnVideo(phone, log, "70 microphone chunks: 64 kept");
    for (int i = 0; i < 70; ++i) {
        s.postMicData(&counting(2, 0x11)[0], 2);
    }
    resume(phone);
    phone.send(14, kSealed, bytes({0x80, 0x04, 0x08, 0x00, 0x10, 0x01}));
    phone.send(14, kSealed, bytes({0x80, 0x05, 0x08, 0x00}));
    phone.settle();
    s.postMicData(&counting(16, 5)[0], 16);
    phone.send(14, kSealed, bytes({0x80, 0x05, 0x08, 0x01}));
    phone.settle();

    pauseOnVideo(phone, log, "one of everything the car queues");
    s.postTouchEvent(touch(0, 0, {5, 6, 2}));
    s.postKeyEvent(kKeyBack, false);
    s.postVideoFocus(true);
    s.postNightMode(false);
    s.postMicData(&counting(8, 9)[0], 8);
    resume(phone);
    phone.send(14, kSealed, bytes({0x80, 0x05, 0x08, 0x00}));
    phone.settle();

    log.push_back("-- navigation and media status");
    phone.send(10, kSealed, bytes({0x80, 0x03, 0x08, 0x01}));
    phone.send(10, kSealed, bytes({0x80, 0x06, 0x0a, 0x02, 0x08, 0x05}));
    phone.send(10, kSealed, bytes({0x80, 0x07, 0x08, 0x02}));
    phone.send(10, kSealed, bytes({0x80, 0x00}));
    phone.send(10, kSealed, bytes({0x80, 0x02}));
    phone.send(10, kSealed, bytes({0x80, 0x03, 0x08, 0x02}));
    phone.send(10, kSealed, bytes({0x00, 0x00, 0, 0, 0, 0, 0, 0, 0, 1}));
    phone.send(12, kSealed, bytes({0x80, 0x01, 0x08, 0x02}));
    phone.send(12, kSealed, bytes({0x80, 0x01, 0x08, 0x02}));
    phone.send(12, kSealed, bytes({0x80, 0x01, 0x08, 0x01}));
    phone.send(12, kSealed, bytes({0x80, 0x03, 0x0a, 0x00}));
    phone.send(12, kSealed, bytes({0x80, 0x00}));
    phone.settle();

    log.push_back("-- the car takes the screen back and gives it again");
    s.postVideoFocus(false);
    phone.settle();
    s.postVideoFocus(true);
    phone.settle();

    log.push_back("-- location last: a fix stays fresh 5 s");
    phone.send(1, kSealed, bytes({0x80, 0x01, 0x08, 0x01, 0x10, 0xe0, 0xd4, 0x03}));
    phone.settle();
    aa::CarLocation fix;
    fix.valid = true;
    fix.latitudeE6 = 48123456;
    fix.longitudeE6 = -2123456;
    fix.sampledMs = aa::locationClockMs();
    fix.hasSpeed = fix.hasBearing = fix.hasAltitude = fix.hasAccuracy = true;
    fix.speedMps = 13.5;
    fix.bearingDeg = 271.25;
    fix.altitudeM = -12.3;
    fix.accuracyM = 4.5;
    fix.utcSeconds = 1793750000;
    s.postCarLocation(fix);
    phone.settle();
    s.postCarLocation(fix);
    phone.settle();

    log.push_back("-- ByeBye");
    phone.send(0, kSealed, bytes({0x00, 0x0f, 0x08, 0x01}));
    phone.untilClosed();
    ended(link, log);
    // The service tells a lost session (which closes the phone's Bluetooth link to start again) from this one.
    if (!s.phoneSaidGoodbye()) {
        fprintf(stderr, "FAIL the session forgot the phone's ByeBye\n");
        exit(1);
    }
}

// Fragments in odd orders, short messages, a frame that does not decrypt, then the phone leaves.
void fragmentEdges(std::vector<std::string>& log) {
    Link link;
    Phone phone(link.phoneFd, log);
    phone.handshake();
    phone.send(6, kSealed, bytes({0x80, 0x00}));
    phone.send(6, kSealed, bytes({0x80, 0x01, 0x08, 0x03}));
    phone.settle();
    const Bytes video = bytes({0x00, 0x00, 0, 0, 0, 0, 0, 0, 0, 0x2a}) + counting(20, 0x60);
    const Bytes head(video.begin(), video.begin() + 12), tail(video.begin() + 12, video.end());
    log.push_back("-- LAST without FIRST");
    phone.piece(6, 0x0a, video);
    phone.settle();
    log.push_back("-- MIDDLE then LAST without FIRST");
    phone.piece(6, 0x08, head);
    phone.piece(6, 0x0a, tail);
    phone.settle();
    log.push_back("-- FIRST announcing more than came");
    phone.piece(6, 0x09, head, 10000);
    phone.piece(6, 0x0a, tail);
    phone.settle();
    log.push_back("-- FIRST announcing 0");
    phone.piece(6, 0x09, head, 0);
    phone.piece(6, 0x0a, tail);
    phone.settle();
    log.push_back("-- a whole message between FIRST and LAST");
    phone.piece(6, 0x09, head, static_cast<uint32_t>(video.size()));
    phone.send(6, kSealed, bytes({0x00, 0x00, 0, 0, 0, 0, 0, 0, 0, 0x01, 0x99}));
    phone.piece(6, 0x0a, tail);
    phone.settle();
    log.push_back("-- a new FIRST replaces an unfinished one; fragments of two channels interleaved");
    phone.piece(6, 0x09, bytes({0x01, 0x02, 0x03}), 3);
    phone.piece(6, 0x09, head, static_cast<uint32_t>(video.size()));
    phone.piece(8, 0x09, bytes({0x00, 0x00, 0, 0, 0}), 12);
    phone.piece(6, 0x0a, tail);
    phone.piece(8, 0x0a, bytes({0, 0, 0, 0, 0, 0x55, 0x66}));
    phone.settle();
    log.push_back("-- empty frames are skipped");
    phone.raw("FIRST of 0 bytes", bytes({0x06, 0x09, 0x00, 0x00, 0x00, 0x00, 0x00, 0x10}));
    phone.raw("whole of 0 bytes", bytes({0x00, 0x03, 0x00, 0x00}));
    phone.settle();
    log.push_back("-- messages shorter than an id");
    phone.send(0, kSealed, bytes({0x05}));
    phone.send(6, kSealed, bytes({0x05}));
    phone.send(8, kSealed, bytes({0x05}));
    phone.settle();
    log.push_back("-- channel 38: no media there, and its start indication leaves channel 6's session alone");
    phone.send(38, kSealed, bytes({0x80, 0x01, 0x08, 0x09}));
    phone.send(38, kSealed, bytes({0x00, 0x00, 0, 0, 0, 0, 0, 0, 0, 0x03, 0x97}));
    phone.send(6, kSealed, bytes({0x00, 0x00, 0, 0, 0, 0, 0, 0, 0, 0x04, 0x96}));
    phone.settle();
    log.push_back("-- a fragment that does not decrypt: the rest of its message skipped, a whole one passes, one ack");
    phone.piece(6, 0x09, head, static_cast<uint32_t>(video.size()));
    phone.cutRecord(6, 0x08, counting(6, 0x6c));
    phone.send(6, kSealed, bytes({0x00, 0x00, 0, 0, 0, 0, 0, 0, 0, 0x02, 0x98}));
    phone.piece(6, 0x08, counting(6, 0x72));
    phone.piece(6, 0x0a, tail);
    phone.settle();
    log.push_back("-- a second version response is ignored: TLS goes on");
    phone.send(0, kPlain, bytes({0x00, 0x02, 0x00, 0x01, 0x00, 0x06, 0x00, 0x00}));
    phone.send(6, kSealed, bytes({0x00, 0x00, 0, 0, 0, 0, 0, 0, 0, 0x03, 0x97}));
    phone.settle();
    log.push_back("-- garbage where an encrypted frame should be breaks TLS: the session ends");
    phone.raw("sealed garbage", bytes({0x06, 0x0b, 0x00, 0x08, 1, 2, 3, 4, 5, 6, 7, 8}));
    phone.settle();
    phone.leave();
    ended(link, log);
    if (link.session.phoneSaidGoodbye()) {
        fprintf(stderr, "FAIL a phone that left without ByeBye counted as a goodbye\n");
        exit(1);
    }
}

// Without TLS: what still works, an overflowing reassembly, a frame cut short.
void plainEdges(std::vector<std::string>& log) {
    {
        Link link;
        Phone phone(link.phoneFd, log);
        phone.settle();
        phone.send(0, kPlain, bytes({0x00, 0x02, 0x00, 0x01}));
        phone.send(0, kPlain, bytes({0x00, 0x03}));
        phone.send(0, kPlain, bytes({0x00, 0x03, 0x16}));
        phone.send(0, kPlain, bytes({0x00, 0x05}));
        phone.send(0, kPlain, bytes({0x00, 0x12, 0x08, 0x01}));
        phone.send(1, kPlain, bytes({0x80, 0x01, 0x08, 0x0d}));
        phone.send(6, kPlain, bytes({0x80, 0x00}));
        phone.send(6, kPlain, bytes({0x80, 0x07, 0x10, 0x02}));
        phone.send(7, kPlain, bytes({0x80, 0x02}));
        phone.send(14, kPlain, bytes({0x80, 0x05, 0x08, 0x01}));
        phone.send(6, kPlain, bytes({0x00, 0x01, 0x00, 0x00, 0x00, 0x01, 0x67}));
        phone.send(6, kPlain, bytes({0x00, 0x00, 0, 0, 0, 0, 0, 0, 0, 0x07, 0x65}));
        phone.send(10, kPlain, bytes({0x80, 0x03, 0x08, 0x01}));
        phone.settle();
        link.session.postKeyEvent(kKeyHome, true);
        link.session.postVideoFocus(true);
        link.session.postMicData(&counting(4, 0)[0], 4);
        phone.settle();
        phone.send(0, kPlain, bytes({0x00, 0x0f}));
        phone.untilClosed();
        ended(link, log);
    }
    log.push_back("-- reassembly past 8 MiB");
    Link link;
    Phone phone(link.phoneFd, log);
    phone.settle();
    const Bytes chunk(65535, 0);
    phone.piece(6, 0x01, chunk, 9000000);
    log.push_back("ph 128 MIDDLE pieces of 65535 bytes");
    phone.setQuiet(true);
    for (int i = 0; i < 128; ++i) {
        phone.piece(6, 0x00, chunk);
    }
    phone.setQuiet(false);
    phone.piece(6, 0x02, bytes({0x00, 0x00, 0, 0, 0, 0, 0, 0, 0, 0, 0x01}));
    phone.settle();
    log.push_back("-- a payload cut short");
    phone.raw("header of 100 bytes, 10 sent", bytes({0x06, 0x03, 0x00, 0x64}) + Bytes(10, 0));
    phone.leave();
    ended(link, log);
}

void cutHeaders(std::vector<std::string>& log) {
    {
        Link link;
        Phone phone(link.phoneFd, log);
        phone.settle();
        phone.raw("half a header", bytes({0x00, 0x0b}));
        phone.leave();
        ended(link, log);
    }
    Link link;
    Phone phone(link.phoneFd, log);
    phone.settle();
    phone.raw("FIRST header without its total", bytes({0x06, 0x09, 0x00, 0x10, 0x00, 0x00}));
    phone.leave();
    ended(link, log);
}

// The car side: a second start while a session runs, stop(), a phone already gone, touch forwarding off.
void lifecycle(std::vector<std::string>& log) {
    int a[2], b[2];
    if (socketpair(AF_UNIX, SOCK_STREAM, 0, a) != 0 || socketpair(AF_UNIX, SOCK_STREAM, 0, b) != 0) {
        fprintf(stderr, "FAIL socketpair\n");
        exit(1);
    }
    {
        aa::AASession session;
        watch(session, true);
        session.start(a[0]);
        Phone first(a[1], log);
        first.handshake();
        log.push_back("-- start again while the session runs");
        session.start(b[0]);
        first.untilClosed();
        Phone second(b[1], log);
        second.handshake();
        second.settle();
        log.push_back("-- stop by the car");
        session.stop();
        second.untilClosed();
        log.push_back(format("session active=%d", session.isActive() ? 1 : 0));
    }
    close(a[1]);
    close(b[1]);
    log.push_back("-- the phone is gone before the first frame");
    if (socketpair(AF_UNIX, SOCK_STREAM, 0, a) != 0) {
        fprintf(stderr, "FAIL socketpair\n");
        exit(1);
    }
    close(a[1]);
    {
        aa::AASession session;
        watch(session, true);
        session.start(a[0]);
        log.push_back(format("session ended=%d", waitEnded(session) ? 1 : 0));
    }
    log.push_back("-- touch forwarding off: keys still go");
    Link link(false);
    Phone phone(link.phoneFd, log);
    phone.handshake();
    phone.send(7, kSealed, bytes({0x80, 0x02}));
    phone.settle();
    link.session.postTouchEvent(touch(0, 0, {1, 2, 0}));
    link.session.postKeyEvent(kKeyHome, true);
    phone.settle();
    phone.leave();
    ended(link, log);
}

// AudioFocusRequest must decode protobuf field 1 rather than reading message[3]: an earlier field, an absent field 1
// whose sibling byte happens to be 4, or a multi-byte varint must still produce GAIN or LOSS accordingly.
std::string audioFocusProtobuf() {
    std::vector<std::string> log;
    Link link;
    Phone phone(link.phoneFd, log);
    phone.handshake();
    phone.discover();
    struct Case {
        const char* name;
        Bytes payload;
        const char* expected;
    };
    const Case cases[] = {
        {"field 2 before RELEASE", bytes({0x00, 0x12, 0x10, 0x00, 0x08, 0x04}), "hu ch=0 fl=0b 0013 0803"},
        {"field 2=4 before GAIN", bytes({0x00, 0x12, 0x10, 0x04, 0x08, 0x01}), "hu ch=0 fl=0b 0013 0801"},
        {"only field 2=4", bytes({0x00, 0x12, 0x10, 0x04}), "hu ch=0 fl=0b 0013 0801"},
        {"multi-byte varint RELEASE", bytes({0x00, 0x12, 0x08, 0x84, 0x00}), "hu ch=0 fl=0b 0013 0803"},
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        log.clear();
        phone.send(0, kSealed, cases[i].payload);
        phone.settle();
        bool matched = false;
        for (size_t k = 0; k < log.size(); ++k) {
            if (log[k] == cases[i].expected) {
                matched = true;
                break;
            }
        }
        if (!matched) {
            std::string got = log.empty() ? std::string("<none>") : log[0];
            for (size_t k = 0; k < log.size(); ++k) {
                if (log[k].find("0013 ") != std::string::npos) {
                    got = log[k];
                    break;
                }
            }
            phone.leave();
            waitEnded(link.session);
            return format("%s: got '%s', want '%s'", cases[i].name, got.c_str(), cases[i].expected);
        }
    }
    phone.leave();
    if (!waitEnded(link.session)) {
        return "session did not end cleanly";
    }
    return std::string();
}

// A phone that stops speaking by itself (iDrive has the screen, no music) keeps its session as long as it answers the
// head unit's pings; one that answers nothing loses it within the 5 s silence limit, pings or not. Run on the session's
// clock, which the test moves, so it is checked here and kept out of the golden. An empty verdict: passed.
std::string quietPhone() {
    std::vector<std::string> log;
    fake::SessionClock clock;
    Link link(true, &clock);
    Phone phone(link.phoneFd, log);
    phone.handshake();
    phone.discover();
    // Without pings, the session would end after 5 s.
    const int answered = phone.headUnitPings(clock, link.session, 8000, true);
    if (!link.session.isActive() || phone.lost() || answered < 3) {
        return format("answering phone: session active=%d, %d pings in 8 s", link.session.isActive() ? 1 : 0, answered);
    }
    const long long since = static_cast<long long>(clock.nowMs());
    const int ignored = phone.headUnitPings(clock, link.session, 9000, false);
    const long long lasted = static_cast<long long>(clock.nowMs()) - since;
    // The last answer came up to 2 s before; the clock moves 500 ms at a time.
    if (!phone.lost() || !waitEnded(link.session) || ignored < 2 || lasted < 2500 || lasted > 7500) {
        return format("silent phone: closed=%d, %d pings, ended after %lld ms", phone.lost() ? 1 : 0, ignored, lasted);
    }
    return std::string();
}

// Encrypted frames that never give a whole record: the first one announces an application record of 16 KB, the next
// ones bring a few bytes of it each. TLS waits for the rest, it does not fail.
void unreadable(Phone& phone, bool first) {
    phone.raw("unreadable", first ? bytes({0x00, kSealed, 0x00, 0x05, 0x17, 0x03, 0x03, 0x40, 0x00})
                                  : bytes({0x00, kSealed, 0x00, 0x04, 0x01, 0x02, 0x03, 0x04}));
}

// A record that never completes: 15 frames in a row that give nothing are survived, the 16th ends the session.
std::string brokenStream() {
    std::vector<std::string> log;
    Link link;
    Phone phone(link.phoneFd, log);
    phone.handshake();
    phone.discover();
    for (int i = 0; i < 15; ++i) {
        unreadable(phone, i == 0);
    }
    phone.settle();  // a plain ping, still answered
    if (!link.session.isActive() || phone.lost()) {
        return "15 unreadable frames ended the session";
    }
    unreadable(phone, false);
    if (!waitEnded(link.session)) {
        return "the 16th unreadable frame in a row did not end the session";
    }
    return std::string();
}

// A record that fails its check is fatal to TLS: no later record decrypts, the good ones neither. The session ends at
// that frame, and sends nothing more: the dropped video was acked with whatever OpenSSL left behind, its alert.
std::string corruptedRecord() {
    std::vector<std::string> log;
    Link link;
    Phone phone(link.phoneFd, log);
    phone.handshake();
    phone.discover();
    log.clear();
    phone.corrupted(6, bytes({0x00, 0x00, 0, 0, 0, 0, 0, 0, 0, 0x2a, 0x60, 0x61}));
    if (!waitEnded(link.session)) {
        return "a corrupted record did not end the session";
    }
    phone.untilClosed();
    for (size_t i = 0; i < log.size(); ++i) {
        if (log[i].compare(0, 3, "hu ") == 0 && log[i] != "hu <closed>") {
            return "the head unit still sent \"" + log[i] + "\" after a corrupted record";
        }
    }
    return std::string();
}

size_t linesStarting(const std::vector<std::string>& log, const std::string& head) {
    size_t count = 0;
    for (size_t i = 0; i < log.size(); ++i) {
        count += log[i].compare(0, head.size(), head) == 0 ? 1 : 0;
    }
    return count;
}

// A phone's handshake answer that OpenSSL cannot take ends the session at once, rather than when the phone goes
// silent; a handshake message once TLS is established is ignored, and TLS stays whole; a last flight followed by more
// than 64 KiB is no handshake. An empty verdict: passed.
std::string handshakeFailures() {
    struct Refusal {
        const char* name;
        Bytes records;
    };
    const Refusal refusals[] = {
        {"garbage for a handshake", bytes({1, 2, 3, 4, 5, 6, 7, 8})},
        {"the phone's fatal alert", bytes({0x15, 0x03, 0x03, 0x00, 0x02, 0x02, 0x28})},  // handshake_failure
    };
    for (size_t i = 0; i < sizeof(refusals) / sizeof(refusals[0]); ++i) {
        std::vector<std::string> log;
        Link link;
        Phone phone(link.phoneFd, log);
        phone.answerHello(refusals[i].records);
        phone.settle();  // a plain ping: answered only by a session still running
        if (linesStarting(log, "hu ch=0 fl=03 000c") != 0 || !waitEnded(link.session)) {
            return format("%s: the session carried on (ping answered=%u, active=%d)", refusals[i].name,
                          static_cast<unsigned>(linesStarting(log, "hu ch=0 fl=03 000c")),
                          link.session.isActive() ? 1 : 0);
        }
    }
    {
        std::vector<std::string> log;
        Link link;
        Phone phone(link.phoneFd, log);
        phone.handshake();
        phone.send(0, kPlain, bytes({0x00, 0x03, 0x16, 0x03, 0x03, 0x00, 0x05, 1, 2, 3, 4, 5}));
        phone.discover();  // encrypted: answered only while TLS is whole
        const size_t authCompletes = linesStarting(log, "hu ch=0 fl=03 0004");
        const size_t discoveries = linesStarting(log, "hu ch=0 fl=0b 0006");
        phone.leave();
        if (authCompletes != 1 || discoveries != 1 || !waitEnded(link.session)) {
            return format("handshake after TLS: %u AuthComplete, %u discovery answers", unsigned(authCompletes),
                          unsigned(discoveries));
        }
    }
    {
        // Nothing more comes from the phone: the session's silence limit ends it, on its clock, which the test moves.
        std::vector<std::string> log;
        fake::SessionClock clock;
        Link link(true, &clock);
        Phone phone(link.phoneFd, log);
        phone.flights(Bytes(70 * 1024, 0));
        phone.headUnitPings(clock, link.session, 9000, false);  // what the head unit sends, until it closes
        if (linesStarting(log, "hu ch=0 fl=03 0004") != 0 || !waitEnded(link.session)) {
            return format("70 KiB after the last flight: AuthComplete sent=%u, active=%d",
                          static_cast<unsigned>(linesStarting(log, "hu ch=0 fl=03 0004")),
                          link.session.isActive() ? 1 : 0);
        }
    }
    return std::string();
}

// A frame whose first record decrypts and whose next one ends TLS (the phone's close_notify): TLS is broken all the
// same, so the session ends at that frame, and the message before is not answered (here an encrypted ping, whose
// answer would go in clear).
std::string closedAfterMessage() {
    std::vector<std::string> log;
    Link link;
    Phone phone(link.phoneFd, log);
    phone.handshake();
    phone.discover();
    log.clear();
    phone.sealedThenClosed(0, bytes({0x00, 0x0b, 0x08, 0x81, 0x7f}));
    if (!waitEnded(link.session)) {
        return "TLS closed by the phone after a message did not end the session";
    }
    phone.untilClosed();
    for (size_t i = 0; i < log.size(); ++i) {
        if (log[i].compare(0, 3, "hu ") == 0 && log[i] != "hu <closed>") {
            return "the head unit still sent \"" + log[i] + "\" after TLS was closed";
        }
    }
    return std::string();
}

// A peer that keeps the head unit's only connection busy with an empty frame every second, never doing TLS, loses it
// 10 s after it connected; the silence limit alone would never end it. Here on a session object that ran a whole
// handshake with a phone before, as the service's one session does from phone to phone: that phone's TLS must not
// count for this connection. Run on the session's clock, which the test moves, kept out of the golden. An empty
// verdict: passed.
std::string tlsDeadline() {
    int first[2], second[2];
    if (socketpair(AF_UNIX, SOCK_STREAM, 0, first) != 0 || socketpair(AF_UNIX, SOCK_STREAM, 0, second) != 0) {
        return "socketpair";
    }
    aa::AASession session;
    watch(session, true);
    fake::SessionClock clock;
    clock.attach(session);
    std::string verdict;
    if (!session.start(first[0])) {
        verdict = "first session start";
    } else {
        std::vector<std::string> log;
        Phone phone(first[1], log);
        phone.handshake();
        phone.settle();
        if (phone.lost() || std::find(log.begin(), log.end(), "hu ch=0 fl=03 0004 0800") == log.end()) {
            verdict = "the first phone did not get through TLS";
        }
    }
    long long lasted = -1;
    if (verdict.empty() && !session.start(second[0])) {
        verdict = "second session start";
    } else if (verdict.empty()) {
        const uint8_t empty[] = {0x00, 0x03, 0x00, 0x00};  // a whole frame of no bytes on the control channel
        clock.seen(session);                               // the connection came at this time
        const long long since = static_cast<long long>(clock.nowMs());
        while (session.isActive() && static_cast<long long>(clock.nowMs()) - since < 14000) {
            if (write(second[1], empty, sizeof(empty)) != static_cast<ssize_t>(sizeof(empty))) {
                break;
            }
            clock.advance(1000);
            clock.seen(session);
        }
        lasted = static_cast<long long>(clock.nowMs()) - since;
        if (session.isActive() || lasted < 9500 || lasted > 12500) {
            verdict = format("a peer without TLS kept the connection for %lld ms (active=%d), want about 10 s", lasted,
                             session.isActive() ? 1 : 0);
        }
    }
    session.stop();
    close(first[1]);
    close(second[1]);
    takeEvents();
    return verdict;
}

// The head unit's TLS client on its own: its ClientHello offers no compression (null only, whatever the libssl
// finds), and one call of open() never gives more than a whole message may hold: 9 MiB of records in one go break TLS
// instead. An empty verdict: passed.
std::string tlsBounds() {
    aa::TlsClient car;
    PhoneTls phone;
    std::vector<uint8_t> hello, answer;
    if (!car.start() || !car.hello(hello)) {
        return "no ClientHello";
    }
    // Record header 5, handshake header 4, version 2, random 32, then the session id, the cipher suites and the
    // compression methods, each after its length.
    size_t at = 5 + 4 + 2 + 32;
    at += at < hello.size() ? 1 + hello[at] : 0;
    at += at + 1 < hello.size() ? 2 + ((hello[at] << 8) | hello[at + 1]) : 0;
    if (at + 1 >= hello.size() || hello[at] != 1 || hello[at + 1] != 0) {
        return format("the ClientHello offers %d compression method(s), the first %d",
                      at < hello.size() ? hello[at] : -1, at + 1 < hello.size() ? hello[at + 1] : -1);
    }
    Bytes flight = phone.step(Bytes(hello.begin(), hello.end()));
    car.handshake(&flight[0], flight.size(), answer);
    flight = phone.step(Bytes(answer.begin(), answer.end()));
    car.handshake(&flight[0], flight.size(), answer);
    if (!car.established()) {
        return "no TLS between the two";
    }
    const Bytes small = phone.seal(bytes({0x00, 0x0b, 0x08, 0x01}));
    std::vector<uint8_t> plain;
    if (!car.open(&small[0], small.size(), plain) || plain.size() != 4) {
        return "a small record did not open";
    }
    const Bytes records = phone.seal(Bytes(9 * 1024 * 1024, 0x42));
    const bool opened = car.open(&records[0], records.size(), plain);
    if (opened || !car.broken() || !plain.empty()) {
        return format("9 MiB from one call: opened=%d broken=%d, %u bytes out", opened ? 1 : 0, car.broken() ? 1 : 0,
                      static_cast<unsigned>(plain.size()));
    }
    // Server-initiated renegotiation (HelloRequest) must break TLS instead of queuing ClientHello into toPhone_.
    aa::TlsClient car2;
    PhoneTls phone2;
    if (!car2.start() || !car2.hello(hello)) {
        return "renegotiation: no ClientHello";
    }
    flight = phone2.step(Bytes(hello.begin(), hello.end()));
    car2.handshake(&flight[0], flight.size(), answer);
    flight = phone2.step(Bytes(answer.begin(), answer.end()));
    car2.handshake(&flight[0], flight.size(), answer);
    if (!car2.established()) {
        return "renegotiation: no TLS";
    }
    const Bytes helloReq = phone2.renegotiate();
    if (helloReq.empty()) {
        return "renegotiation: phone produced no HelloRequest";
    }
    const bool renegOpened = car2.open(&helloReq[0], helloReq.size(), plain);
    if (renegOpened || !car2.broken()) {
        return format("renegotiation accepted: opened=%d broken=%d", renegOpened ? 1 : 0, car2.broken() ? 1 : 0);
    }
    return std::string();
}

// A phone whose Wi-Fi stalls takes nothing in while it still speaks: the head unit's send gives up partway through a
// frame, and whatever followed would be garbage to the phone. The session must end there, as lost and not as a
// goodbye. The head unit gives a stuck send 5 s (set by start()); to stay fast, the test shortens that on the head
// unit's end of its own socketpair when the phone stops reading, and shrinks that end's send buffer so that a few
// microphone chunks fill it.
std::string stalledSend() {
    const int kSendBuffer = 4096;            // the kernel doubles it: about two 4 KiB pieces fit
    const timeval kSendLimit = {0, 300000};  // instead of the head unit's 5 s
    const long long kEndWithinMs = 3000;     // a session that carries on is still there after this
    int fds[2];
    if (socketpair(AF_UNIX, SOCK_STREAM, 0, fds) != 0) {
        return "socketpair";
    }
    aa::AASession session;
    watch(session, true);
    if (!session.start(fds[0])) {
        close(fds[1]);
        return "session start";
    }
    std::vector<std::string> log;
    Phone phone(fds[1], log);
    phone.handshake();
    phone.discover();
    phone.send(14, kSealed, bytes({0x80, 0x05, 0x08, 0x01}));  // the phone opens the car microphone
    phone.settle();
    takeEvents();
    std::string verdict;
    if (!session.isActive() || phone.lost()) {
        verdict = "the session did not get as far as the microphone";
    } else {
        // From here the phone reads nothing, but it keeps sending microphone acks: silence cannot end the session.
        // The head unit's end is still open: the session is active.
        setsockopt(fds[0], SOL_SOCKET, SO_SNDBUF, &kSendBuffer, sizeof(kSendBuffer));
        setsockopt(fds[0], SOL_SOCKET, SO_SNDTIMEO, &kSendLimit, sizeof(kSendLimit));
        const Bytes chunk(8192, 0x5a);
        for (int i = 0; i < 8; ++i) {
            session.postMicData(&chunk[0], chunk.size());
        }
        const long long since = monotonicMs();
        while (session.isActive() && monotonicMs() - since < kEndWithinMs) {
            phone.send(14, kSealed, bytes({0x80, 0x04, 0x08, 0x00, 0x10, 0x01}));
            usleep(100000);
        }
        // The session thread clears its running flag before it calls the ended callback: joined first, so that the
        // callback has run (on a slow machine the flag can be read in between).
        const bool active = session.isActive();
        session.stop();
        const std::vector<std::string> events = takeEvents();
        bool endedCallback = false;
        for (size_t i = 0; i < events.size(); ++i) {
            endedCallback = endedCallback || events[i] == "ended";
        }
        if (active) {
            verdict = format("still running %lld ms after its send to the phone stalled", kEndWithinMs);
        } else if (!endedCallback || session.phoneSaidGoodbye()) {
            verdict = format("ended without its callback (%d) or as a goodbye (%d)", endedCallback ? 1 : 0,
                             session.phoneSaidGoodbye() ? 1 : 0);
        }
    }
    session.stop();
    close(fds[1]);
    takeEvents();
    return verdict;
}

void onVoiceSession(bool on, void* user) {
    *static_cast<std::string*>(user) += on ? '1' : '0';
}

// The phone's Assistant: its start and its end reach the callback, what is neither does not.
std::string voiceSessions() {
    std::string told;
    std::vector<std::string> log;
    Link link(true);
    link.session.setVoiceSessionCallback(onVoiceSession, &told);
    Phone phone(link.phoneFd, log);
    phone.handshake();
    phone.discover();
    const Bytes said[] = {bytes({0x00, 0x11, 0x08, 0x01}), bytes({0x00, 0x11, 0x08, 0x02}),
                          bytes({0x00, 0x11, 0x08, 0x03}), bytes({0x00, 0x11}), bytes({0x00, 0x11, 0x08, 0x01})};
    for (const Bytes& message : said) {
        phone.send(0, kSealed, message);
    }
    phone.settle();
    const bool alive = link.session.isActive();
    link.session.stop();
    takeEvents();
    return alive && told == "101" ? std::string() : format("told %s, session %d", told.c_str(), alive ? 1 : 0);
}

// The video focus indications the head unit sent, in order: "1" FOCUSED, "2" UNFOCUSED, each followed by 'u' when
// unrequested.
std::string focusTrail(const std::vector<std::string>& log, size_t from) {
    std::string trail;
    for (size_t i = from; i < log.size(); ++i) {
        const size_t at = log[i].find("hu ch=6 fl=0b 8008 08");
        if (at != std::string::npos && log[i].size() >= at + 27) {
            trail += log[i][at + 22];
            trail += log[i].compare(at + 23, 4, "1001") == 0 ? "u" : "";
        }
    }
    return trail;
}

// A frame the decoder lost: no request during the video's first 5 s, then the focus off and on, once in 10 s. On the
// session's clock, which the test moves.
std::string keyframeAfterLoss() {
    std::vector<std::string> log;
    fake::SessionClock clock;
    Link link(true, &clock);
    Phone phone(link.phoneFd, log);
    phone.handshake();
    phone.discover();
    phone.send(6, kSealedCtl, bytes({0x00, 0x07, 0x08, 0x00, 0x10, 0x06}));
    phone.send(6, kSealed, bytes({0x80, 0x00, 0x08, 0x03}));  // video setup: FOCUSED at once
    phone.settle();
    size_t from = log.size();
    link.session.postKeyframeRequest();
    phone.settle();
    if (!focusTrail(log, from).empty()) {
        return "a keyframe was asked during the video's first seconds: " + focusTrail(log, from);
    }
    for (int i = 0; i < 13; ++i) {  // 5.2 s go by, the phone speaking: its pings keep the session
        clock.advance(400);
        phone.settle();
    }
    from = log.size();
    link.session.postKeyframeRequest();
    phone.settle();
    if (focusTrail(log, from) != "2u1u") {
        return "after 5 s, focus trail '" + focusTrail(log, from) + "' instead of off then on";
    }
    from = log.size();
    link.session.postKeyframeRequest();
    phone.settle();
    if (!focusTrail(log, from).empty() || !link.session.isActive()) {
        return "a second request within 10 s was not held back";
    }
    link.session.postKeyframeRequest(true);  // a decoder just started: nothing shows before a keyframe
    phone.settle();
    if (focusTrail(log, from) != "2u1u") {
        return "for a new decoder, focus trail '" + focusTrail(log, from) + "' instead of off then on at once";
    }
    return std::string();
}

// Once TLS is up, a message in clear other than a ping is still handled, and the session's log names it once per
// channel and id, then counts them at the end; pings in clear are not logged. Read from the session's own output,
// caught in a file for the time of the session. An empty verdict: passed.
std::string plainAfterTls() {
    char path[] = "/tmp/entry-session-plain-XXXXXX";
    const int file = mkstemp(path);
    if (file < 0) {
        return "mkstemp";
    }
    fflush(stdout);
    const int saved = dup(1);
    dup2(file, 1);
    std::vector<std::string> log;
    {
        Link link;
        Phone phone(link.phoneFd, log);
        phone.handshake();
        phone.discover();
        phone.settle();
        phone.send(0, kPlain, bytes({0x00, 0x12, 0x08, 0x01}));  // audio focus request
        phone.send(0, kPlain, bytes({0x00, 0x12, 0x08, 0x01}));
        phone.send(6, kPlain, bytes({0x80, 0x00, 0x08, 0x03}));  // video setup
        phone.settle();
        phone.leave();
        waitEnded(link.session);
    }
    fflush(stdout);
    dup2(saved, 1);
    close(saved);
    std::string text;
    char buf[4096];
    ssize_t n;
    lseek(file, 0, SEEK_SET);
    while ((n = read(file, buf, sizeof(buf))) > 0) {
        text.append(buf, static_cast<size_t>(n));
    }
    close(file);
    unlink(path);
    size_t named = 0;
    for (size_t at = text.find("came in clear after TLS: handled"); at != std::string::npos;
         at = text.find("came in clear after TLS: handled", at + 1)) {
        ++named;
    }
    const size_t answers = std::count(log.begin(), log.end(), std::string("hu ch=0 fl=0b 0013 0801"));
    const bool setup = std::find(log.begin(), log.end(), "hu ch=6 fl=0b 8003 0802100a1800") != log.end();
    if (named != 2 || text.find("channel 0 message 0x0012 (4 bytes) came in clear after TLS") == std::string::npos ||
        text.find("channel 6 message 0x8000 (4 bytes) came in clear after TLS") == std::string::npos ||
        text.find("3 message(s) other than pings came in clear after TLS") == std::string::npos) {
        return format("%u kinds named in the log, want the audio focus request and the video setup, then 3 counted",
                      static_cast<unsigned>(named));
    }
    if (answers != 2 || !setup) {
        return format("messages in clear no longer handled: %u audio focus answers, video setup answered=%d",
                      static_cast<unsigned>(answers), setup ? 1 : 0);
    }
    return std::string();
}

void giveUpOnVideo(uint32_t, const uint8_t*, size_t, uint64_t, void* user) {
    static_cast<aa::AASession*>(user)->giveUp();
}

// The car gives the session up from its video callback (a stalled decoder): the session closes the phone's
// connection at once, long before its silence limit would, and ends as when the phone is gone, its ended callback
// included, not as a goodbye.
std::string carGivesUp() {
    aa::AASession session;
    watch(session, true);
    session.setVideoFrameCallback(giveUpOnVideo, &session);
    int fds[2];
    if (socketpair(AF_UNIX, SOCK_STREAM, 0, fds) != 0) {
        return "socketpair";
    }
    if (!session.start(fds[0])) {
        close(fds[1]);
        return "session start";
    }
    std::vector<std::string> log;
    Phone phone(fds[1], log);
    phone.handshake();
    phone.discover();
    phone.send(6, kSealed, bytes({0x80, 0x00}));
    phone.send(6, kSealed, bytes({0x80, 0x01, 0x08, 0x03}));
    phone.settle();
    takeEvents();
    const bool before = session.isActive();
    const long long since = monotonicMs();
    phone.send(6, kSealed, bytes({0x00, 0x00, 0, 0, 0, 0, 0, 0, 0, 0x01, 0x65}));
    phone.untilClosed();
    const long long closedAfter = monotonicMs() - since;
    const bool ended = waitEnded(session);
    const bool goodbye = session.phoneSaidGoodbye();
    session.stop();  // joins the thread: its ended callback has run
    close(fds[1]);
    const std::vector<std::string> events = takeEvents();
    const bool endedCallback = std::find(events.begin(), events.end(), "ended") != events.end();
    // Under the 2 s after which a silent phone gets pings, and far under the 5 s that would end the session anyway.
    if (!before || !ended || log.empty() || log.back() != "hu <closed>" || closedAfter >= 1500) {
        return format("active before=%d, ended=%d, connection closed=%d after %lld ms", before ? 1 : 0, ended ? 1 : 0,
                      !log.empty() && log.back() == "hu <closed>" ? 1 : 0, closedAfter);
    }
    if (!endedCallback || goodbye) {
        return format("ended callback=%d, counted as a goodbye=%d", endedCallback ? 1 : 0, goodbye ? 1 : 0);
    }
    return std::string();
}

struct Scenario {
    const char* name;
    void (*run)(std::vector<std::string>&);
};

const Scenario kScenarios[] = {{"full session", fullSession},
                               {"fragment edges", fragmentEdges},
                               {"plain edges", plainEdges},
                               {"cut headers", cutHeaders},
                               {"lifecycle", lifecycle}};

struct StreamFrames {
    size_t received = 0;
    bool valid = true;
};

void checkStreamFrame(uint32_t, const uint8_t* data, size_t len, uint64_t pts, void* user) {
    auto& frames = *static_cast<StreamFrames*>(user);
    frames.valid = frames.valid && len == pts && len != 0 && data[0] == 0x65 && data[len - 1] == 0x65;
    ++frames.received;
}

void streamFrame(Phone& phone, size_t size, bool fragmented, const Bytes& chunk) {
    const Bytes header =
        bytes({0, 0, 0, 0, 0, 0, static_cast<int>((size >> 24) & 0xff), static_cast<int>((size >> 16) & 0xff),
               static_cast<int>((size >> 8) & 0xff), static_cast<int>(size & 0xff)});
    if (!fragmented) {
        phone.send(6, kSealed, header + chunk);
        return;
    }
    phone.piece(6, 0x09, header + chunk, static_cast<uint32_t>(header.size() + size));
    for (size_t left = size - chunk.size(); left > chunk.size(); left -= chunk.size()) {
        phone.piece(6, 0x08, chunk);
    }
    phone.piece(6, 0x0a, chunk);
}

bool streamVideo(long count) {
    StreamFrames frames;
    aa::AASession session;
    watch(session, true);
    session.setVideoFrameCallback(checkStreamFrame, &frames);
    int fds[2];
    if (socketpair(AF_UNIX, SOCK_STREAM, 0, fds) != 0) {
        perror("oversized video socketpair");
        return false;
    }
    if (!session.start(fds[0])) {
        close(fds[1]);
        return false;
    }
    std::vector<std::string> log;
    Phone phone(fds[1], log);
    phone.handshake();
    phone.discover();
    phone.send(6, kSealed, bytes({0x80, 0x00}));
    phone.send(6, kSealed, bytes({0x80, 0x01, 0x08, 0x03}));
    phone.settle();
    phone.setQuiet(true);
    const Bytes chunk(8192, 0x65);
    for (long i = 0; i < count && !phone.lost(); ++i) {
        const bool fragmented = i % 4 == 0;
        const size_t size = fragmented ? 129 * chunk.size() : chunk.size();
        streamFrame(phone, size, fragmented, chunk);
        if (i == 0) {
            phone.piece(6, 0x09, chunk, 3 * chunk.size());
            phone.piece(6, 0x0a, chunk);  // Too short: the announced size is larger than these two TLS records.
        }
        phone.settle();
        log.clear();
    }
    const bool exchanged = !phone.lost();
    phone.leave();
    const bool ended = waitEnded(session);
    session.stop();
    close(fds[1]);
    takeEvents();
    return exchanged && !log.empty() && log.back() == "hu <closed>" && ended && frames.valid &&
           frames.received == static_cast<size_t>(count);
}

// A video focus posted before the phone sets up channel 6 must be flushed right after video setup without waiting for
// an unrelated car input to wake the inbox, and must not linger to overwrite a later focus state.
std::string deferredFocusOnSetup() {
    {
        std::vector<std::string> log;
        Link link;
        Phone phone(link.phoneFd, log);
        phone.handshake();
        phone.discover();
        link.session.postVideoFocus(false);
        phone.settle();
        log.clear();
        phone.send(6, kSealed, bytes({0x80, 0x00, 0x08, 0x03}));
        phone.settle();
        const std::string trail = focusTrail(log, 0);
        phone.leave();
        if (!waitEnded(link.session)) {
            return "deferred UNFOCUSED: session did not end cleanly";
        }
        if (trail != "12u") {
            return format("deferred UNFOCUSED: focus trail='%s', want '12u'", trail.c_str());
        }
    }
    {
        std::vector<std::string> log;
        Link link;
        Phone phone(link.phoneFd, log);
        phone.handshake();
        phone.discover();
        link.session.postVideoFocus(false);
        link.session.postVideoFocus(true);
        phone.settle();
        log.clear();
        phone.send(6, kSealed, bytes({0x80, 0x00, 0x08, 0x03}));
        phone.settle();
        const std::string setupTrail = focusTrail(log, 0);
        // Bind input and send a key afterwards: no stale focus may surface on the next inbox drain.
        phone.send(7, kSealed, bytes({0x80, 0x02, 0x0a, 0x01, 0x03}));
        phone.settle();
        log.clear();
        link.session.postKeyEvent(kKeyHome, true);
        phone.settle();
        const std::string laterTrail = focusTrail(log, 0);
        phone.leave();
        if (!waitEnded(link.session)) {
            return "deferred FOCUSED: session did not end cleanly";
        }
        if (setupTrail != "1" || !laterTrail.empty()) {
            return format("deferred FOCUSED: setup='%s' later='%s', want '1' and ''", setupTrail.c_str(),
                          laterTrail.c_str());
        }
    }
    return std::string();
}

// Sound through Android Auto (platform/car_audio.cpp): the car's answer at the discovery decides what the phone is
// told. With its yes, channel 9 is declared and the prompts stay GUIDANCE; the two streams reach the callback (START
// with the configuration the phone took, the PCM without its timestamp, STOP), and a loss posted by the car reaches the
// phone as an unsolicited AudioFocusNotification LOSS. With its no, or without the box (no query): the description of
// before, nothing reaches the callback, a posted loss sends nothing. Kept out of the golden. An empty verdict: passed.
bool g_carTakesSound;
bool carTakesSound(void*) {
    return g_carTakesSound;
}
void onSound(uint8_t channel, aa::AudioEvent ev, uint32_t config, const uint8_t* pcm, size_t len, void*) {
    const char* what = ev == aa::AudioEvent::kStart ? "start" : ev == aa::AudioEvent::kStop ? "stop" : "data";
    event(format("sound ch=%u %s config=%u ", channel, what, config) + (len ? hex(pcm, len) : std::string("-")));
}

// The channels a description declares, the audio type of each one's media sink (0 without one), the key codes of the
// input channel (7) and the rates the music's sink (9) offers, in order, when asked.
bool declared(const std::string& line, std::vector<unsigned>& channels, std::vector<unsigned>& audioTypes,
              std::vector<unsigned>* inputKeys = nullptr, std::vector<unsigned>* mediaRates = nullptr) {
    const size_t at = line.find(" 0006 ");
    if (line.compare(0, 14, "hu ch=0 fl=0b ") != 0 || at == std::string::npos) {
        return false;
    }
    Bytes b;
    for (size_t i = at + 6; i + 1 < line.size(); i += 2) {
        b.push_back(static_cast<uint8_t>(strtoul(line.substr(i, 2).c_str(), nullptr, 16)));
    }
    // Varint and length-delimited fields only, as Google's template holds.
    struct Reader {
        const Bytes& b;
        size_t i, end;
        bool varint(uint64_t& v) {
            v = 0;
            for (int shift = 0; i < end && shift < 64; shift += 7) {
                const uint8_t c = b[i++];
                v |= static_cast<uint64_t>(c & 0x7f) << shift;
                if (!(c & 0x80)) {
                    return true;
                }
            }
            return false;
        }
        // The next field: its number, and its value or its bytes [from, to).
        bool next(unsigned& number, uint64_t& value, size_t& from, size_t& to) {
            uint64_t key = 0;
            if (i >= end || !varint(key) || ((key & 7) != 0 && (key & 7) != 2)) {
                return false;
            }
            number = static_cast<unsigned>(key >> 3);
            if ((key & 7) == 0) {
                return varint(value);
            }
            uint64_t len = 0;
            if (!varint(len) || len > end - i) {
                return false;
            }
            from = i;
            to = i + static_cast<size_t>(len);
            i = to;
            return true;
        }
    };
    channels.clear();
    audioTypes.clear();
    if (mediaRates) {
        mediaRates->clear();
    }
    Reader top = {b, 0, b.size()};
    unsigned number = 0;
    uint64_t value = 0;
    size_t from = 0, to = 0;
    while (top.next(number, value, from, to)) {
        if (number != 1) {
            continue;
        }
        Reader service = {b, from, to};
        unsigned id = 0, type = 0;
        std::vector<unsigned> keys;
        while (service.next(number, value, from, to)) {
            if (number == 1) {
                id = static_cast<unsigned>(value);
            } else if (number == 3) {
                Reader sink = {b, from, to};
                size_t configFrom = 0, configTo = 0;
                while (sink.next(number, value, configFrom, configTo)) {
                    type = number == 2 ? static_cast<unsigned>(value) : type;
                    if (number == 3 && mediaRates && id == 9) {  // an audio configuration: its rate, field 1
                        Reader config = {b, configFrom, configTo};
                        uint64_t rate = 0;
                        size_t unused = 0;
                        while (config.next(number, rate, unused, unused) && number != 1) {
                        }
                        mediaRates->push_back(number == 1 ? static_cast<unsigned>(rate) : 0);
                    }
                }
            } else if (number == 4) {  // an input source: its key codes, field 1, packed
                Reader source = {b, from, to};
                size_t keyFrom = 0, keyTo = 0;
                while (source.next(number, value, keyFrom, keyTo)) {
                    if (number != 1) {
                        continue;
                    }
                    Reader packed = {b, keyFrom, keyTo};
                    uint64_t key = 0;
                    while (packed.i < packed.end && packed.varint(key)) {
                        keys.push_back(static_cast<unsigned>(key));
                    }
                }
            }
        }
        if (inputKeys && id == 7) {
            *inputKeys = keys;
        }
        channels.push_back(id);
        audioTypes.push_back(type);
    }
    return !channels.empty();
}

unsigned audioTypeOf(const std::vector<unsigned>& channels, const std::vector<unsigned>& types, unsigned channel) {
    for (size_t i = 0; i < channels.size(); ++i) {
        if (channels[i] == channel) {
            return types[i];
        }
    }
    return ~0u;  // not declared
}

std::string phoneSound() {
    std::string description[3];  // without the box, the car's no, its yes
    std::vector<std::string> sounds[3];
    bool lossSent[3] = {false, false, false};
    for (int run = 0; run < 3; ++run) {
        g_carTakesSound = run == 2;
        std::vector<std::string> log;
        Link link;
        if (run > 0) {
            link.session.setAudioPath(carTakesSound, onSound, nullptr);
        }
        Phone phone(link.phoneFd, log);
        phone.handshake();
        phone.discover();
        for (size_t i = 0; i < log.size(); ++i) {
            description[run] = log[i].find(" 0006 ") != std::string::npos ? log[i] : description[run];
        }
        takeEvents();
        phone.send(8, kSealedCtl, bytes({0x00, 0x07, 0x08, 0x00, 0x10, 0x08}));
        phone.send(9, kSealedCtl, bytes({0x00, 0x07, 0x08, 0x00, 0x10, 0x09}));
        phone.send(8, kSealed, bytes({0x80, 0x00, 0x08, 0x01}));
        phone.send(9, kSealed, bytes({0x80, 0x00, 0x08, 0x03}));
        phone.send(8, kSealed, bytes({0x80, 0x01, 0x08, 0x07, 0x10, 0x01}));  // a prompt at configuration 1
        phone.send(8, kSealed, bytes({0x00, 0x00, 0, 0, 0, 0, 0, 0, 0x30, 0x39, 0x11, 0x22, 0x33, 0x44}));
        phone.send(8, kSealed, bytes({0x80, 0x02}));
        phone.send(9, kSealed, bytes({0x80, 0x01, 0x08, 0x08}));  // the music, no configuration given
        phone.send(9, kSealed, bytes({0x00, 0x00, 0, 0, 0, 0, 0, 0, 0, 1}) + counting(8, 0));
        phone.send(9, kSealed, bytes({0x80, 0x02}));
        phone.settle();
        const std::vector<std::string> events = takeEvents();
        for (size_t i = 0; i < events.size(); ++i) {
            if (events[i].compare(0, 6, "sound ") == 0) {
                sounds[run].push_back(events[i]);
            }
        }
        const size_t from = log.size();
        link.session.postAudioLoss();
        phone.settle();
        for (size_t i = from; i < log.size(); ++i) {
            lossSent[run] = lossSent[run] || log[i] == "hu ch=0 fl=0b 0013 08031001";
        }
        phone.leave();
        if (!waitEnded(link.session)) {
            return format("run %d: the session did not end", run);
        }
    }
    std::vector<unsigned> channels, types, keys[3];
    if (description[0].empty() || description[1] != description[0]) {
        return "the car's no changed the description of a session without the box";
    }
    // The wheel's track rocker and thumbwheel reach the phone as next and previous track, pause or play (EvoKnob, with
    // the box): the key codes are on the input channel of every description, with the box or without, as the template
    // has them.
    for (int run = 0; run < 3; run += 2) {
        if (!declared(description[run], channels, types, &keys[run]) ||
            std::count(keys[run].begin(), keys[run].end(), aa::AAK_MEDIA_NEXT) != 1 ||
            std::count(keys[run].begin(), keys[run].end(), aa::AAK_MEDIA_PREVIOUS) != 1 ||
            std::count(keys[run].begin(), keys[run].end(), aa::AAK_MEDIA_PLAY_PAUSE) != 1) {
            return format("run %d: next, previous track or pause not declared on the input channel", run);
        }
    }
    if (keys[0] != keys[2]) {
        return "the box changed the input channel's key codes";
    }
    if (!declared(description[0], channels, types) || audioTypeOf(channels, types, 9) != ~0u ||
        audioTypeOf(channels, types, 8) != 2) {
        return "without the box: channel 9 declared or the prompts not system sound: " + description[0];
    }
    if (!declared(description[2], channels, types) || audioTypeOf(channels, types, 9) != 3 ||
        audioTypeOf(channels, types, 8) != 1) {
        return "with the car's yes: channel 9 missing or the prompts not GUIDANCE: " + description[2];
    }
    // The music offers one configuration, 48 kHz: a phone offered 44.1 kHz first closed every session before setting
    // its sound up.
    std::vector<unsigned> rates;
    if (!declared(description[2], channels, types, nullptr, &rates) ||
        rates != std::vector<unsigned>(1, aa::kMediaRate) || aa::kMediaRate != 48000) {
        return "with the car's yes: the music does not offer 48 kHz alone: " + description[2];
    }
    if (!declared(description[0], channels, types, nullptr, &rates) || !rates.empty()) {
        return "without the box: a music sink offered";
    }
    if (!sounds[0].empty() || !sounds[1].empty() || lossSent[0] || lossSent[1]) {
        return "a session on Bluetooth reached the sound callback or told the phone of a loss";
    }
    // A data message comes with its stamp in ms (0x3039 us: 12 ms) as its configuration.
    const std::vector<std::string> want = {
        "sound ch=8 start config=1 -", "sound ch=8 data config=12 11223344",        "sound ch=8 stop config=0 -",
        "sound ch=9 start config=0 -", "sound ch=9 data config=0 0001020304050607", "sound ch=9 stop config=0 -",
    };
    if (sounds[2] != want) {
        std::string got;
        for (size_t i = 0; i < sounds[2].size(); ++i) {
            got += (i ? " | " : "") + sounds[2][i];
        }
        return "with the car's yes, the callback got: " + got;
    }
    if (!lossSent[2]) {
        return "with the car's yes, a posted loss did not reach the phone as AudioFocusNotification LOSS";
    }
    return std::string();
}

// The phone's track details (channel 12, 0x8003: title 1, artist 2, album 3; core/media_metadata.hpp): handed to the
// callback when they change and only then; nothing for a message without them or a malformed one; the playback state
// beside them changes nothing; each session starts from none, so the same details reach the callback again in the
// next one. Kept out of the golden. An empty verdict: passed.
std::vector<std::string> g_tracks;
pthread_mutex_t g_tracksMutex = PTHREAD_MUTEX_INITIALIZER;
void onTrack(const aa::MediaMetadata& m, void*) {
    pthread_mutex_lock(&g_tracksMutex);
    g_tracks.push_back(m.title + "|" + m.artist + "|" + m.album);
    pthread_mutex_unlock(&g_tracksMutex);
}
Bytes trackMessage(const char* title, const char* artist, const char* album) {
    Bytes body;
    aa::pb::appendString(body, 1, title);
    aa::pb::appendString(body, 2, artist);
    aa::pb::appendString(body, 3, album);
    aa::pb::appendUint(body, 6, 215);  // the duration: not kept
    return bytes({0x80, 0x03}) + body;
}
std::string trackDetailsSession() {
    int first[2], second[2];
    if (socketpair(AF_UNIX, SOCK_STREAM, 0, first) != 0 || socketpair(AF_UNIX, SOCK_STREAM, 0, second) != 0) {
        return "socketpair";
    }
    pthread_mutex_lock(&g_tracksMutex);
    g_tracks.clear();
    pthread_mutex_unlock(&g_tracksMutex);
    aa::AASession session;
    watch(session, true);
    session.setMediaMetadataCallback(onTrack, nullptr);
    for (int run = 0; run < 2; ++run) {
        int* fds = run ? second : first;
        if (!session.start(fds[0])) {
            return format("session %d start", run + 1);
        }
        std::vector<std::string> log;
        Phone phone(fds[1], log);
        phone.handshake();
        phone.discover();
        phone.send(12, kSealedCtl, bytes({0x00, 0x07, 0x08, 0x00, 0x10, 12}));
        phone.send(12, kSealed, trackMessage("T1", "A1", "B1"));
        if (run == 0) {
            phone.send(12, kSealed, trackMessage("T1", "A1", "B1"));         // the same again: nothing
            phone.send(12, kSealed, bytes({0x80, 0x01, 0x08, 0x02}));        // the playback state
            phone.send(12, kSealed, bytes({0x80, 0x03, 0x30, 0x05}));        // no title, artist or album: nothing
            phone.send(12, kSealed, bytes({0x80, 0x03, 0x0a, 0x09, 0x41}));  // cut: nothing
            phone.send(12, kSealed, bytes({0x80, 0x03, 0x08, 0x01}));        // a varint for the title: nothing
            phone.send(12, kSealed, trackMessage("T2", "A1", "B1"));
            phone.send(12, kSealed, trackMessage("T1", "A1", "B1"));
        }
        phone.settle();
        phone.leave();
        if (!waitEnded(session)) {
            return format("session %d did not end", run + 1);
        }
    }
    session.stop();
    close(first[1]);
    close(second[1]);
    pthread_mutex_lock(&g_tracksMutex);
    const std::vector<std::string> got = g_tracks;
    pthread_mutex_unlock(&g_tracksMutex);
    const char* want[] = {"T1|A1|B1", "T2|A1|B1", "T1|A1|B1", "T1|A1|B1"};
    std::string seen;
    for (size_t i = 0; i < got.size(); ++i) {
        seen += (i ? ", " : "") + got[i];
    }
    if (got.size() != 4) {
        return "the callback had " + seen;
    }
    for (size_t i = 0; i < 4; ++i) {
        if (got[i] != want[i]) {
            return "the callback had " + seen;
        }
    }
    return std::string();
}

// The fuel the car says it runs on (platform/car_vehicle.cpp, CarVehicle::fuelQuery): asked once at each discovery,
// and what it answers is the fuel declared; a query that says nothing leaves the description of before. Kept out of
// the golden. An empty verdict: passed.
unsigned g_fuelAsked;
bool g_fuelKnown;
bool carFuel(aa::FuelType* fuel, void*) {
    ++g_fuelAsked;
    if (g_fuelKnown) {
        *fuel = aa::FuelType::kDiesel;
    }
    return g_fuelKnown;
}
std::string carFuelAsked() {
    std::string description[3];  // no query, a query that says nothing, a query that says diesel
    for (int run = 0; run < 3; ++run) {
        g_fuelAsked = 0;
        g_fuelKnown = run == 2;
        std::vector<std::string> log;
        Link link;
        if (run > 0) {
            link.session.setCarFuel(carFuel, nullptr);
        }
        Phone phone(link.phoneFd, log);
        phone.handshake();
        phone.discover();
        for (size_t i = 0; i < log.size(); ++i) {
            description[run] = log[i].find(" 0006 ") != std::string::npos ? log[i] : description[run];
        }
        phone.leave();
        if (!waitEnded(link.session)) {
            return format("run %d: the session did not end", run);
        }
        if (g_fuelAsked != (run > 0 ? 1u : 0u)) {
            return format("run %d: the fuel asked %u times at one discovery", run, g_fuelAsked);
        }
    }
    if (description[0].empty() || description[1] != description[0]) {
        return "a fuel query that says nothing changed the description";
    }
    // Unleaded (1) becomes diesel (4): the same length, one hex digit apart.
    size_t differing = 0;
    for (size_t i = 0; i < description[0].size() && i < description[2].size(); ++i) {
        differing += description[0][i] != description[2][i] ? 1 : 0;
    }
    if (description[2].size() != description[0].size() || differing != 1 ||
        description[2].find("1804") == std::string::npos) {
        return "the car's diesel not declared alone in place of unleaded: " + description[2];
    }
    return std::string();
}

// The car's other readings (core/car_sensors.hpp), out of the golden: each discovery hands the platform's trim the
// sensors the car gave a value for since the program started (none before the first, kept for the next phone of the
// same session object); a sensor the phone starts gets its value at once, or a transient error while the car gives
// none, then each change and only a change, and OK before the value once it is back. An empty verdict: passed.
int g_trims = 0;
uint32_t g_trimSensors = 0;
int recordTrim(std::vector<uint8_t>&, uint32_t carSensors) {
    ++g_trims;
    g_trimSensors = carSensors;
    return 0;
}
// The head unit's messages on the sensor channel since `from`, as "id body", joined with '|'.
std::string sensorTrail(const std::vector<std::string>& log, size_t from) {
    const std::string head = "hu ch=1 fl=0b ";
    std::string trail;
    for (size_t i = from; i < log.size(); ++i) {
        if (log[i].compare(0, head.size(), head) == 0) {
            trail += (trail.empty() ? "" : "|") + log[i].substr(head.size());
        }
    }
    return trail;
}
std::string carReadingsTold(Link& link, std::vector<std::string>& log) {
    Phone phone(link.phoneFd, log);
    phone.handshake();
    phone.discover();
    if (g_trims != 1 || g_trimSensors != 0) {
        return format("first discovery: the trim called %d times, with 0x%x", g_trims, g_trimSensors);
    }
    // GEAR started while the car gave nothing: the start response, then a transient error.
    size_t from = log.size();
    phone.send(1, kSealed, bytes({0x80, 0x01, 0x08, 0x08}));
    phone.settle();
    std::string trail = sensorTrail(log, from);
    if (trail != "8002 0800|8004 08081002") {
        return "gear started without a value: " + trail;
    }
    // Then the car's values, as they change.
    struct Step {
        const char* what;
        bool hasGear;
        int32_t gear;
        bool hasOdometer;
        const char* expected;
    };
    const Step steps[] = {
        {"park", true, aa::kGearPark, false, "8004 08081001|8003 42020865"},
        {"park again", true, aa::kGearPark, false, ""},
        {"reverse", true, aa::kGearReverse, false, "8003 42020866"},
        {"an odometer the phone did not start", true, aa::kGearReverse, true, ""},
        {"no gear", false, 0, true, "8004 08081002"},
        {"no gear again", false, 0, true, ""},
        {"drive", true, aa::kGearDrive, true, "8004 08081001|8003 42020864"},
    };
    for (size_t i = 0; i < sizeof(steps) / sizeof(steps[0]); ++i) {
        aa::CarReadings r;
        r.hasGear = steps[i].hasGear;
        r.gear = steps[i].gear;
        r.hasOdometer = steps[i].hasOdometer;
        r.odometerKm = 12345;
        from = log.size();
        link.session.postCarReadings(r);
        phone.settle();
        trail = sensorTrail(log, from);
        if (trail != steps[i].expected) {
            return std::string(steps[i].what) + ": '" + trail + "' instead of '" + steps[i].expected + "'";
        }
    }
    // Everything the car reads, before the phone leaves.
    aa::CarReadings all;
    all.hasGear = all.hasParkingBrake = all.hasTemperature = all.hasOdometer = all.hasFuelRange = all.hasLowFuel = true;
    all.gear = aa::kGearDrive;
    all.parkingBrake = false;
    all.temperatureE3 = -5500;
    all.odometerKm = 12345;
    all.fuelRangeKm = 523;
    all.lowFuel = false;
    link.session.postCarReadings(all);
    phone.leave();
    if (!waitEnded(link.session)) {
        return "the first phone's session did not end";
    }
    // The next phone, on the same session: the five sensors declared, each started gets the latest value.
    int fds[2];
    if (socketpair(AF_UNIX, SOCK_STREAM, 0, fds) != 0 || !link.session.start(fds[0])) {
        return "second connection";
    }
    Phone next(fds[1], log);
    next.handshake();
    next.discover();
    std::string verdict;
    if (g_trims != 2 || g_trimSensors != ((1u << 5) | (1u << 6) | (1u << 7) | (1u << 8) | (1u << 11))) {
        verdict = format("second discovery: the trim called %d times, with 0x%x", g_trims, g_trimSensors);
    }
    from = log.size();
    next.send(1, kSealed, bytes({0x80, 0x01, 0x08, 0x0b}));  // ENVIRONMENT
    next.send(1, kSealed, bytes({0x80, 0x01, 0x08, 0x06}));  // FUEL
    next.send(1, kSealed, bytes({0x80, 0x01, 0x08, 0x05}));  // ODOMETER
    next.send(1, kSealed, bytes({0x80, 0x01, 0x08, 0x07}));  // PARKING_BRAKE
    next.settle();
    trail = sensorTrail(log, from);
    if (verdict.empty() && trail !=
                               "8002 0800|8003 5a0b0884d5ffffffffffffff01|8002 0800|8003 320610f8f51f1800|"
                               "8002 0800|8003 2a0408bac407|8002 0800|8003 3a020800") {
        verdict = "the next phone's sensors: " + trail;
    }
    next.leave();
    if (!waitEnded(link.session) && verdict.empty()) {
        verdict = "the second phone's session did not end";
    }
    close(fds[1]);
    return verdict;
}
std::string carReadings() {
    g_trims = 0;
    g_trimSensors = 0;
    aa::setDiscoveryTrim(recordTrim);
    std::vector<std::string> log;
    std::string verdict;
    {
        Link link;
        verdict = carReadingsTold(link, log);
    }
    aa::setDiscoveryTrim(nullptr);
    return verdict;
}

// The car's heading as COMPASS (core/car_heading.hpp), out of the golden: started before any heading, a transient
// error; then OK and the heading, again at each new fix even unchanged, never twice for one fix; a transient error once
// it is forgotten; handed to the platform's trim at the next discovery (which declares the compass with the car's GNSS
// ring, heading or not: platform/evo_sdr_sensors.cpp). An empty verdict: passed.
std::string carCompassTold(Link& link, std::vector<std::string>& log) {
    Phone phone(link.phoneFd, log);
    phone.handshake();
    phone.discover();
    size_t from = log.size();
    phone.send(1, kSealed, bytes({0x80, 0x01, 0x08, 0x02}));  // COMPASS
    phone.settle();
    std::string trail = sensorTrail(log, from);
    if (trail != "8002 0800|8004 08021002") {
        return "compass started without a heading: " + trail;
    }
    struct Step {
        const char* what;
        bool hasHeading;
        uint64_t fixMs;
        const char* expected;
    };
    const Step steps[] = {
        {"a heading", true, 1000, "8004 08021001|8003 120608d0e4ab8101"},
        {"the same fix", true, 1000, ""},
        {"the next fix, unchanged", true, 2000, "8003 120608d0e4ab8101"},
        {"forgotten", false, 3000, "8004 08021002"},
        {"still none", false, 4000, ""},
    };
    for (size_t i = 0; i < sizeof(steps) / sizeof(steps[0]); ++i) {
        aa::CarReadings r;
        r.hasHeading = steps[i].hasHeading;
        r.headingDeg = 271.25;
        r.headingFixMs = steps[i].fixMs;
        from = log.size();
        link.session.postCarReadings(r);
        phone.settle();
        trail = sensorTrail(log, from);
        if (trail != steps[i].expected) {
            return std::string(steps[i].what) + ": '" + trail + "' instead of '" + steps[i].expected + "'";
        }
    }
    phone.leave();
    if (!waitEnded(link.session)) {
        return "the first phone's session did not end";
    }
    int fds[2];
    if (socketpair(AF_UNIX, SOCK_STREAM, 0, fds) != 0 || !link.session.start(fds[0])) {
        return "second connection";
    }
    Phone next(fds[1], log);
    next.handshake();
    next.discover();
    std::string verdict;
    if (g_trims != 2 || g_trimSensors != (1u << aa::sensor::kCompass)) {
        verdict = format("second discovery: the trim called %d times, with 0x%x", g_trims, g_trimSensors);
    }
    next.leave();
    if (!waitEnded(link.session) && verdict.empty()) {
        verdict = "the second phone's session did not end";
    }
    close(fds[1]);
    return verdict;
}
std::string carCompass() {
    g_trims = 0;
    g_trimSensors = 0;
    aa::setDiscoveryTrim(recordTrim);
    std::vector<std::string> log;
    std::string verdict;
    {
        Link link;
        verdict = carCompassTold(link, log);
    }
    aa::setDiscoveryTrim(nullptr);
    return verdict;
}

// Sound through Android Auto, the music acked as the car plays it (core/played_acks.hpp). With the output's counts
// (CarAudio::takenQuery), the music's setup gives the phone the wider window; a message of channel 9 is acked once its
// end is within the lead of what the output took (here 16 bytes: 100 ms of 160 bytes a second), or a second after it
// came; what still waits when the stream stops, or starts again with another session id, is acked at once with the id
// it came with; a prompt as it comes. Without the counts, the music as it comes in the usual window. On the test's
// clock. An empty verdict: passed.
std::atomic<uint32_t> g_given, g_taken;  // the car output's counts
void onCountedSound(uint8_t channel, aa::AudioEvent ev, uint32_t, const uint8_t*, size_t len, void*) {
    if (channel == aa::channel::kMediaAudio && ev == aa::AudioEvent::kData) {
        g_given += static_cast<uint32_t>(len);
    }
}
// A lead of 16 bytes, two messages of 8.
const uint32_t kCountedPerSecond = 160, kCountedLeadMs = 100;
bool carCounts(uint8_t channel, uint32_t* given, uint32_t* taken, uint32_t* perSecond, void*) {
    if (channel != aa::channel::kMediaAudio) {
        return false;
    }
    *given = g_given.load();
    *taken = g_taken.load();
    *perSecond = kCountedPerSecond;
    return true;
}
unsigned acksOn(const std::vector<std::string>& log, unsigned channel) {
    const std::string ack = format("hu ch=%u fl=0b 8004 ", channel);
    unsigned n = 0;
    for (size_t i = 0; i < log.size(); ++i) {
        n += log[i].compare(0, ack.size(), ack) == 0 ? 1 : 0;
    }
    return n;
}
// The last music acks of the log, from the newest: the session ids they carry.
std::string lastAckIds(const std::vector<std::string>& log, unsigned count) {
    const std::string ack = "hu ch=9 fl=0b 8004 ";
    std::string ids;
    for (size_t i = log.size(); i-- > 0 && count > 0;) {
        if (log[i].compare(0, ack.size(), ack) == 0) {
            ids += log[i].substr(ack.size(), 4) + " ";
            --count;
        }
    }
    return ids;
}

// The video's window: what setVideoWindow() says (the wireless window, 3) in the video's setup answer only, 10 by
// default. An empty verdict: passed.
std::string videoWindow() {
    for (int set = 0; set < 2; ++set) {
        fake::SessionClock clock;
        std::vector<std::string> log;
        Link link(true, &clock);
        if (set) {
            link.session.setVideoWindow(3);
        }
        Phone phone(link.phoneFd, log);
        phone.handshake();
        phone.discover();
        phone.send(6, kSealedCtl, bytes({0x00, 0x07, 0x08, 0x00, 0x10, 0x06}));
        phone.send(8, kSealedCtl, bytes({0x00, 0x07, 0x08, 0x00, 0x10, 0x08}));
        phone.send(6, kSealed, bytes({0x80, 0x00, 0x08, 0x00}));
        phone.send(8, kSealed, bytes({0x80, 0x00, 0x08, 0x01}));
        phone.settle();
        const std::string video = set ? "hu ch=6 fl=0b 8003 080210031800" : "hu ch=6 fl=0b 8003 0802100a1800";
        const std::string prompt = "hu ch=8 fl=0b 8003 0802100a1800";
        if (std::find(log.begin(), log.end(), video) == log.end() ||
            std::find(log.begin(), log.end(), prompt) == log.end()) {
            return format("%s a window set: the video's setup answer is not %s, or the prompts' not 0a",
                          set ? "with" : "without", video.substr(19).c_str());
        }
        phone.leave();
        if (!waitEnded(link.session)) {
            return "the session did not end";
        }
    }
    return std::string();
}

std::string musicAckedAsPlayed() {
    for (int counted = 0; counted < 2; ++counted) {
        g_carTakesSound = true;
        g_given = g_taken = 0;
        fake::SessionClock clock;
        std::vector<std::string> log;
        Link link(true, &clock);
        link.session.setAudioPath(carTakesSound, onCountedSound, nullptr, counted ? carCounts : nullptr,
                                  kCountedLeadMs);
        Phone phone(link.phoneFd, log);
        phone.handshake();
        phone.discover();
        phone.send(8, kSealedCtl, bytes({0x00, 0x07, 0x08, 0x00, 0x10, 0x08}));
        phone.send(9, kSealedCtl, bytes({0x00, 0x07, 0x08, 0x00, 0x10, 0x09}));
        phone.send(8, kSealed, bytes({0x80, 0x00, 0x08, 0x01}));
        phone.send(9, kSealed, bytes({0x80, 0x00, 0x08, 0x03}));
        phone.send(8, kSealed, bytes({0x80, 0x01, 0x08, 0x02}));
        phone.send(9, kSealed, bytes({0x80, 0x01, 0x08, 0x05}));  // the music, its stream's session 5
        const Bytes music = bytes({0x00, 0x00, 0, 0, 0, 0, 0, 0, 0, 1}) + counting(8, 0);
        for (int i = 0; i < 3; ++i) {
            phone.send(9, kSealed, music);
        }
        phone.send(8, kSealed, bytes({0x00, 0x00, 0, 0, 0, 0, 0, 0, 0x30, 0x39, 0x11, 0x22, 0x33, 0x44}));
        phone.settle();
        const std::string who = counted ? "with the car's counts" : "without them";
        const std::string setup = counted ? "hu ch=9 fl=0b 8003 080210201800" : "hu ch=9 fl=0b 8003 0802100a1800";
        if (std::find(log.begin(), log.end(), setup) == log.end()) {
            return who + ": the music's setup answer is not " + setup.substr(19);
        }
        if (!counted) {
            if (acksOn(log, 9) != 3 || acksOn(log, 8) != 1) {
                return format("without the car's counts: %u music and %u prompt acks, want 3 and 1", acksOn(log, 9),
                              acksOn(log, 8));
            }
            phone.leave();
            if (!waitEnded(link.session)) {
                return "without the car's counts: the session did not end";
            }
            continue;
        }
        // Nothing taken: the first two end within the lead and are acked as they come; the third waits.
        if (acksOn(log, 9) != 2 || acksOn(log, 8) != 1) {
            return format("%s: %u music and %u prompt acks before any sound was taken, want 2 and 1", who.c_str(),
                          acksOn(log, 9), acksOn(log, 8));
        }
        g_taken = 8;  // the first message's sound taken: the third is within the lead
        phone.settle();
        if (acksOn(log, 9) != 3 || lastAckIds(log, 1) != "0805 ") {
            return format("%s: %u music acks once the first sound was taken, want 3 with session 5", who.c_str(),
                          acksOn(log, 9));
        }
        // Two more, past the lead: acked a second after they came, not before.
        phone.send(9, kSealed, music);
        phone.send(9, kSealed, music);
        phone.settle();
        clock.advance(999);
        clock.seen(link.session);
        phone.settle();
        if (acksOn(log, 9) != 3) {
            return format("%s: %u music acks 999 ms later, want 3", who.c_str(), acksOn(log, 9));
        }
        clock.advance(1);
        clock.seen(link.session);
        phone.settle();
        if (acksOn(log, 9) != 5 || link.session.takeForcedAcks() != 2) {
            return format("%s: %u music acks a second later, want 5, two of them forced", who.c_str(), acksOn(log, 9));
        }
        // Two more waiting, then the stream starts again as session 6: acked at once, with session 5.
        phone.send(9, kSealed, music);
        phone.send(9, kSealed, music);
        phone.settle();
        if (acksOn(log, 9) != 5) {
            return format("%s: %u music acks for sound past the lead, want 5", who.c_str(), acksOn(log, 9));
        }
        phone.send(9, kSealed, bytes({0x80, 0x01, 0x08, 0x06}));
        phone.settle();
        if (acksOn(log, 9) != 7 || lastAckIds(log, 2) != "0805 0805 ") {
            return format("%s: %u music acks at the new start, ids %s, want 7 with session 5", who.c_str(),
                          acksOn(log, 9), lastAckIds(log, 2).c_str());
        }
        // One more, then the stream stops: acked at once, with session 6.
        phone.send(9, kSealed, music);
        phone.settle();
        phone.send(9, kSealed, bytes({0x80, 0x02}));
        phone.settle();
        if (acksOn(log, 9) != 8 || lastAckIds(log, 1) != "0806 ") {
            return format("%s: %u music acks once the stream stopped, ids %s, want 8 with session 6", who.c_str(),
                          acksOn(log, 9), lastAckIds(log, 1).c_str());
        }
        phone.leave();
        if (!waitEnded(link.session)) {
            return who + ": the session did not end";
        }
    }
    return std::string();
}

// One guidance at a time (postCarGuidance, the car's own navigation), with three phones in turn on one session object,
// as the service's. Never posted, or posted as not guiding: every request answered PROJECTED, whatever it asks, nothing
// unrequested, as the golden. While the car guides: a phone given the focus is told NATIVE once, unrequested, and its
// requests are answered NATIVE; when it stops nothing is sent, the next request is answered PROJECTED. The car's state
// outlives a session; a new phone never given the focus is told nothing when it changes. One line of the session's log
// when the phone's focus changes for it, however often the car posts its state. Kept out of the golden. An empty
// verdict: passed.
unsigned focusTold(const std::vector<std::string>& log, bool native) {
    return static_cast<unsigned>(linesStarting(log, native ? "hu ch=0 fl=0b 000e 0801" : "hu ch=0 fl=0b 000e 0802"));
}

// What the session prints (its log, on stdout) from construction to text(), caught in a temporary file.
class PrintedLines {
public:
    PrintedLines() : file_(tmpfile()), saved_(-1) {
        fflush(stdout);
        saved_ = file_ ? dup(1) : -1;
        if (saved_ >= 0 && dup2(fileno(file_), 1) < 0) {
            close(saved_);
            saved_ = -1;
        }
    }
    ~PrintedLines() {
        text();
        if (file_) {
            fclose(file_);
        }
    }
    // Everything printed so far; stdout goes back where it went before.
    std::string text() {
        fflush(stdout);
        if (saved_ >= 0) {
            dup2(saved_, 1);
            close(saved_);
            saved_ = -1;
        }
        std::string out;
        if (file_) {
            rewind(file_);
            char buf[4096];
            size_t n;
            while ((n = fread(buf, 1, sizeof(buf), file_)) > 0) {
                out.append(buf, n);
            }
        }
        return out;
    }
    bool caught() const { return saved_ >= 0; }

private:
    FILE* file_;
    int saved_;
};

unsigned occurrences(const std::string& text, const char* what) {
    unsigned n = 0;
    for (size_t at = text.find(what); at != std::string::npos; at = text.find(what, at + 1)) {
        ++n;
    }
    return n;
}

// #298 as the session sees it: the controller's centre push sent to the phone (key 23, down then up 140 ms later),
// then the phone's music back to the track before and back from 95 s to 0 s, 380 ms after the press. The session's log
// tells both with that key (core/track_jump.hpp); a track change with no key before it, or one more than 3 s after
// the press, is not told. On the test's clock. Kept out of the golden. An empty verdict: passed.
Bytes playbackMessage(uint32_t state, uint32_t seconds) {
    Bytes body;
    aa::pb::appendUint(body, 1, state);
    aa::pb::appendString(body, 2, "Player");
    aa::pb::appendUint(body, 3, seconds);
    return bytes({0x80, 0x01}) + body;
}
std::string trackJumpAfterKey() {
    const uint32_t kCenter = 23;  // KEYCODE_DPAD_CENTER, the controller's push
    std::vector<std::string> log;
    fake::SessionClock clock;
    Link link(true, &clock);
    Phone phone(link.phoneFd, log);
    phone.handshake();
    phone.discover();
    phone.send(7, kSealed, bytes({0x80, 0x02}));                            // the input bound
    phone.send(12, kSealedCtl, bytes({0x00, 0x07, 0x08, 0x00, 0x10, 12}));  // the media status channel opened
    PrintedLines printed;
    phone.send(12, kSealed, trackMessage("T1", "A1", "B1"));
    phone.send(12, kSealed, playbackMessage(2, 94));
    phone.send(12, kSealed, trackMessage("T2", "A1", "B1"));  // the next track by itself, no key: not told
    phone.send(12, kSealed, playbackMessage(2, 95));
    phone.settle();
    link.session.postKeyEvent(kCenter, true);
    phone.settle();
    clock.advance(140);
    link.session.postKeyEvent(kCenter, false);
    phone.settle();
    clock.advance(240);
    phone.send(12, kSealed, trackMessage("T1", "A1", "B1"));
    phone.send(12, kSealed, playbackMessage(2, 0));
    phone.settle();
    for (int i = 0; i < 3; ++i) {  // past 3 s, a second at a time so that the phone is never silent for long
        clock.advance(1000);
        phone.settle();
    }
    phone.send(12, kSealed, trackMessage("T3", "A1", "B1"));
    phone.send(12, kSealed, playbackMessage(2, 0));
    phone.settle();
    const std::string text = printed.text();
    phone.leave();
    if (!waitEnded(link.session)) {
        return "the session did not end";
    }
    const char* const want[] = {
        "[AASession] media status ch12: the phone's music went back to the track before, 380 ms after the car pressed "
        "key 23 for it (released after 140 ms)\n",
        "[AASession] media status ch12: the phone's music went back in its track from 95 s to 0 s, 380 ms after the "
        "car pressed key 23 for it (released after 140 ms)\n"};
    for (size_t i = 0; i < 2; ++i) {
        if (occurrences(text, want[i]) != 1) {
            return std::string("not told once: ") + want[i];
        }
    }
    if (occurrences(text, "the phone's music") != 2) {
        return format("%u lines about the phone's music, want 2", occurrences(text, "the phone's music"));
    }
    return std::string();
}

// The phone's playback state (platform/music_resume.hpp): handed to the callback when it changes and only then, not
// for a message without it; each session starts from none. And the key that plays the music on, as the phone gets it:
// 126, pressed then released. Kept out of the golden. An empty verdict: passed.
std::vector<uint32_t> g_states;
void onState(uint32_t state, void*) {
    pthread_mutex_lock(&g_tracksMutex);
    g_states.push_back(state);
    pthread_mutex_unlock(&g_tracksMutex);
}
std::string playbackStates() {
    aa::AASession session;
    watch(session, true);
    session.setPlaybackStateCallback(onState, nullptr);
    std::string keys;
    for (int run = 0; run < 2; ++run) {
        int pair[2];
        if (socketpair(AF_UNIX, SOCK_STREAM, 0, pair) != 0 || !session.start(pair[0])) {
            return format("session %d start", run + 1);
        }
        std::vector<std::string> log;
        Phone phone(pair[1], log);
        phone.handshake();
        phone.discover();
        phone.send(7, kSealed, bytes({0x80, 0x02}));                            // the input bound
        phone.send(12, kSealedCtl, bytes({0x00, 0x07, 0x08, 0x00, 0x10, 12}));  // the media status channel opened
        phone.send(12, kSealed, playbackMessage(2, 94));
        if (run == 0) {
            phone.send(12, kSealed, playbackMessage(2, 95));  // the position only: nothing
            phone.send(12, kSealed, playbackMessage(3, 95));
            phone.send(12, kSealed, bytes({0x80, 0x01, 0x18, 0x05}));  // a position without a state: nothing
            phone.send(12, kSealed, playbackMessage(1, 0));
            phone.settle();
            log.clear();
            session.postKeyEvent(aa::AAK_MEDIA_PLAY, true);
            session.postKeyEvent(aa::AAK_MEDIA_PLAY, false);
        }
        phone.settle();
        for (size_t i = 0; run == 0 && i < log.size(); ++i) {
            const size_t at = log[i].find("<time>");
            if (log[i].compare(0, 7, "hu ch=7") == 0 && at != std::string::npos) {
                keys += log[i].substr(at + 6) + " ";
            }
        }
        phone.leave();
        if (!waitEnded(session)) {
            return format("session %d did not end", run + 1);
        }
        close(pair[1]);
    }
    session.stop();
    if (keys != "220a0a08087e100118002000 220a0a08087e100018002000 ") {
        return "the phone got the keys " + keys;
    }
    pthread_mutex_lock(&g_tracksMutex);
    const std::vector<uint32_t> got = g_states;
    pthread_mutex_unlock(&g_tracksMutex);
    std::string seen;
    for (size_t i = 0; i < got.size(); ++i) {
        seen += format("%s%u", i ? ", " : "", got[i]);
    }
    return seen == "2, 3, 1, 2" ? std::string() : "the callback had " + seen;
}

std::string carGuidance() {
    const Bytes asks = bytes({0x00, 0x0d, 0x08, 0x02}), releases = bytes({0x00, 0x0d, 0x08, 0x01});
    aa::AASession session;
    watch(session, true);
    std::string verdict;
    for (int run = 0; run < 3 && verdict.empty(); ++run) {
        int pair[2];
        if (socketpair(AF_UNIX, SOCK_STREAM, 0, pair) != 0 || !session.start(pair[0])) {
            return format("phone %d: no session", run + 1);
        }
        std::vector<std::string> log;
        Phone phone(pair[1], log);
        phone.handshake();
        phone.discover();
        if (run == 0) {
            session.postCarGuidance(false);  // as the service posts it every 100 ms while the car does not guide
            phone.send(0, kSealed, asks);
            phone.send(0, kSealed, releases);
            session.postCarGuidance(false);
            phone.settle();
            if (focusTold(log, false) != 2 || focusTold(log, true) != 0) {
                verdict = format("without the car's guidance: %u PROJECTED and %u NATIVE, want 2 and 0",
                                 focusTold(log, false), focusTold(log, true));
            }
            PrintedLines printed;
            session.postCarGuidance(true);  // the phone holds the focus: told once
            phone.settle();
            session.postCarGuidance(true);
            session.postAudioLoss();  // another turn of car input (nothing sent without the sound box)
            phone.settle();
            if (verdict.empty() && (focusTold(log, true) != 1 || focusTold(log, false) != 2)) {
                verdict = format("the car's guidance started: %u NATIVE told, want 1", focusTold(log, true));
            }
            phone.send(0, kSealed, asks);
            phone.send(0, kSealed, releases);
            phone.settle();
            if (verdict.empty() && (focusTold(log, true) != 3 || focusTold(log, false) != 2)) {
                verdict = format("requests while the car guides: %u NATIVE and %u PROJECTED, want 3 and 2",
                                 focusTold(log, true), focusTold(log, false));
            }
            session.postCarGuidance(false);
            phone.settle();
            session.postCarGuidance(false);
            session.postAudioLoss();
            phone.settle();
            if (verdict.empty() && (focusTold(log, true) != 3 || focusTold(log, false) != 2)) {
                verdict = "the end of the car's guidance told the phone a navigation focus";
            }
            phone.send(0, kSealed, asks);
            phone.settle();
            if (verdict.empty() && focusTold(log, false) != 3) {
                verdict = "the request after the car's guidance was not answered PROJECTED";
            }
            const bool caught = printed.caught();
            const std::string text = printed.text();
            const unsigned started = occurrences(text, "navigation focus NATIVE, told to the phone unrequested");
            const unsigned ended = occurrences(text, "navigation focus PROJECTED again at the phone's next request");
            if (verdict.empty() && (!caught || started != 1 || ended != 1)) {
                verdict =
                    format("the session's log: %u line(s) for the start, %u for the end, want 1 and 1", started, ended);
            }
        } else if (run == 1) {
            phone.settle();
            const unsigned told = focusTold(log, true) + focusTold(log, false);
            phone.send(0, kSealed, asks);
            phone.settle();
            if (told != 0) {
                verdict = "a change of the car's guidance before this phone came was told to it";
            } else if (focusTold(log, true) != 1 || focusTold(log, false) != 0) {
                verdict = "the car's guidance did not outlive the session: the next phone's request got PROJECTED";
            }
            session.postCarGuidance(false);
            phone.send(0, kSealed, asks);  // this phone leaves holding the focus
            phone.settle();
        } else {
            session.postCarGuidance(true);
            phone.settle();
            if (focusTold(log, true) + focusTold(log, false) != 0) {
                verdict = "a new phone never given the focus was told NATIVE: the last phone's focus was kept";
            }
        }
        phone.leave();
        if (verdict.empty() && !waitEnded(session)) {
            verdict = format("phone %d: the session did not end", run + 1);
        }
        close(pair[1]);
        if (run == 0) {
            session.postCarGuidance(true);  // between this phone and the next
        }
    }
    session.stop();
    return verdict;
}

// The car's answer when the phone's guidance stops its own (setCarGuidanceStop), and how often it was asked.
std::atomic<int> g_carStops(0);
std::atomic<bool> g_carStopsIts(true);
bool carStopsItsGuidance(void*) {
    ++g_carStops;
    return g_carStopsIts;
}

// The phone's guidance stops the car's (setCarGuidanceStop), with one phone through the steps below, then a second. The
// car is asked once per start of the phone's guidance while it guides: the phone's PROJECTED request, or its guidance
// state turning active; never for a repeat in the same guidance (rerouting included), never without the car's
// guidance. With the car's yes the phone gets PROJECTED, a phone told NATIVE before gets it back unrequested; with its
// no, or once the car kept guiding through its stops, NATIVE as before. A car's guidance started after the stop took is
// the user's: NATIVE, as before. A new phone starts afresh. Kept out of the golden. An empty verdict: passed.
std::string carGuidanceStopped() {
    const Bytes asks = bytes({0x00, 0x0d, 0x08, 0x02}), releases = bytes({0x00, 0x0d, 0x08, 0x01});
    const Bytes active = bytes({0x80, 0x03, 0x08, 0x01}), inactive = bytes({0x80, 0x03, 0x08, 0x02});
    const Bytes rerouting = bytes({0x80, 0x03, 0x08, 0x03});
    g_carStops = 0;
    g_carStopsIts = true;
    aa::AASession session;
    watch(session, true);
    session.setCarGuidanceStop(carStopsItsGuidance, nullptr);
    int pair[2];
    if (socketpair(AF_UNIX, SOCK_STREAM, 0, pair) != 0 || !session.start(pair[0])) {
        return "no session";
    }
    std::vector<std::string> log;
    Phone phone(pair[1], log);
    phone.handshake();
    phone.discover();
    std::string verdict;
    // Each step: what the phone was told so far (PROJECTED, NATIVE) and how often the car was asked.
    struct Want {
        const char* step;
        unsigned projected, native;
        int stops;
    };
    const auto check = [&](const Want& want) {
        if (verdict.empty() && (focusTold(log, false) != want.projected || focusTold(log, true) != want.native ||
                                g_carStops != want.stops)) {
            verdict = format("%s: %u PROJECTED, %u NATIVE, %d stop(s) asked; want %u, %u, %d", want.step,
                             focusTold(log, false), focusTold(log, true), static_cast<int>(g_carStops), want.projected,
                             want.native, want.stops);
        }
    };
    PrintedLines printed;
    session.postCarGuidance(true);
    phone.settle();
    phone.send(10, kSealed, active);  // started by its state: asked, nothing to tell a phone never given a focus
    phone.settle();
    session.postCarKeptGuidance();
    phone.settle();
    check({"started by its state, then kept", 0, 0, 1});
    phone.send(0, kSealed, asks);  // the same guidance, after the car kept its own: NATIVE
    phone.send(10, kSealed, inactive);
    phone.send(0, kSealed, releases);
    phone.settle();
    check({"kept, then the phone's guidance ends", 0, 2, 1});
    phone.send(0, kSealed, asks);  // a start: asked, PROJECTED
    phone.send(10, kSealed, active);
    phone.send(10, kSealed, rerouting);
    phone.send(10, kSealed, active);
    phone.send(0, kSealed, asks);  // the same guidance: not asked again, still PROJECTED
    phone.settle();
    check({"started by its request", 2, 2, 2});
    session.postCarGuidance(false);  // the stop took: nothing to tell
    phone.settle();
    session.postCarGuidance(true);  // the user starts a car's route over the phone's: NATIVE, as before
    phone.settle();
    phone.send(0, kSealed, asks);
    phone.settle();
    check({"a car's guidance started after the stop", 2, 4, 2});
    phone.send(10, kSealed, inactive);
    phone.send(10, kSealed, active);  // a new start, by its state: asked, PROJECTED back unrequested
    phone.settle();
    check({"a phone told NATIVE starts again", 3, 4, 3});
    session.postCarKeptGuidance();  // kept through the stops: NATIVE once, unrequested
    phone.settle();
    session.postCarKeptGuidance();
    phone.settle();
    phone.send(0, kSealed, asks);
    phone.settle();
    check({"kept", 3, 6, 3});
    g_carStopsIts = false;  // the car's no (its keep file): NATIVE, as before
    phone.send(0, kSealed, releases);
    phone.send(0, kSealed, asks);
    phone.settle();
    check({"the car's no", 3, 8, 4});
    g_carStopsIts = true;
    session.postCarGuidance(false);  // no car's guidance: never asked
    phone.send(0, kSealed, releases);
    phone.send(0, kSealed, asks);
    phone.send(10, kSealed, inactive);
    phone.send(10, kSealed, active);
    phone.settle();
    check({"without the car's guidance", 5, 8, 4});
    session.postCarGuidance(true);  // the phone holds PROJECTED: NATIVE, as before
    phone.send(10, kSealed, inactive);
    phone.send(10, kSealed, active);  // a start: asked, PROJECTED back; the phone leaves with the stop under way
    phone.settle();
    check({"leaving while the car stops its guidance", 6, 9, 5});
    const bool caught = printed.caught();
    const std::string text = printed.text();
    const unsigned asked = occurrences(text, "NavigationFocusResponse(PROJECTED, the car's navigation stops guiding");
    const unsigned back = occurrences(text, "the car's navigation stops guiding for it: navigation focus PROJECTED");
    const unsigned kept = occurrences(text, "the car's navigation kept guiding: navigation focus NATIVE, told");
    if (verdict.empty() && (!caught || asked != 2 || back != 2 || kept != 1)) {
        verdict = format(
            "the session's log: %u, %u and %u line(s) for the answers, the focus back and the car kept; "
            "want 2, 2 and 1",
            asked, back, kept);
    }
    phone.leave();
    if (verdict.empty() && !waitEnded(session)) {
        verdict = "the session did not end";
    }
    close(pair[1]);
    // A new phone starts afresh: nothing of the last one's guidance or of the stop for it, nor of what the car posted
    // between the two phones (a change of its guidance, a guidance kept).
    session.postCarGuidance(false);
    session.postCarGuidance(true);
    session.postCarKeptGuidance();
    int next[2];
    if (verdict.empty() && (socketpair(AF_UNIX, SOCK_STREAM, 0, next) != 0 || !session.start(next[0]))) {
        verdict = "second phone: no session";
    } else if (verdict.empty()) {
        std::vector<std::string> secondLog;
        Phone second(next[1], secondLog);
        second.handshake();
        second.discover();
        second.send(0, kSealed, bytes({0x00, 0x0d}));  // no type: no start, no stop under way: NATIVE
        second.send(0, kSealed, asks);                 // its first start: asked, PROJECTED
        second.settle();
        session.postAudioLoss();  // another turn of car input
        second.settle();
        if (focusTold(secondLog, false) != 1 || focusTold(secondLog, true) != 1 || g_carStops != 6) {
            verdict = format("second phone: %u PROJECTED, %u NATIVE, %d stop(s) asked; want 1, 1, 6",
                             focusTold(secondLog, false), focusTold(secondLog, true), static_cast<int>(g_carStops));
        }
        second.leave();
        if (verdict.empty() && !waitEnded(session)) {
            verdict = "second phone: the session did not end";
        }
        close(next[1]);
    }
    session.stop();
    return verdict;
}

void timedOut(int) {
    static const char msg[] = "FAIL test-session-phone: no progress\n";
    ssize_t w = write(2, msg, sizeof(msg) - 1);
    (void)w;
    _exit(1);
}

// Identical consecutive lines as one, followed by their count.
std::vector<std::string> collapse(const std::vector<std::string>& lines) {
    std::vector<std::string> out;
    for (size_t i = 0; i < lines.size();) {
        size_t same = 1;
        while (i + same < lines.size() && lines[i + same] == lines[i]) {
            ++same;
        }
        out.push_back(same > 1 ? lines[i] + format(" (x%u)", static_cast<unsigned>(same)) : lines[i]);
        i += same;
    }
    return out;
}

bool readLines(const char* path, std::vector<std::string>& lines) {
    FILE* f = fopen(path, "r");
    if (!f) {
        return false;
    }
    std::string line;
    int c;
    while ((c = fgetc(f)) != EOF) {
        if (c == '\n') {
            lines.push_back(line);
            line.clear();
        } else {
            line += static_cast<char>(c);
        }
    }
    fclose(f);
    return true;
}

}  // namespace

int main(int argc, char** argv) {
    const bool writing = argc == 3 && !strcmp(argv[1], "--write");
    const char* golden = writing ? argv[2] : (argc == 2 ? argv[1] : "tests/fixtures/session_phone.golden");
    signal(SIGPIPE, SIG_IGN);
    signal(SIGALRM, timedOut);
    alarm(300);
    SSL_library_init();
    SSL_load_error_strings();
    // The session's own log would bury the verdict: it goes to /dev/null while the scenarios run.
    fflush(stdout);
    const int console = dup(1);
    const int sink = open("/dev/null", O_WRONLY);
    if (console < 0 || sink < 0 || dup2(sink, 1) < 0) {
        return 1;
    }
    std::vector<std::string> out;
    for (size_t i = 0; i < sizeof(kScenarios) / sizeof(kScenarios[0]); ++i) {
        out.push_back(std::string("== ") + kScenarios[i].name);
        kScenarios[i].run(out);
        const std::vector<std::string> events = takeEvents();
        for (size_t k = 0; k < events.size(); ++k) {
            out.push_back("cb " + events[k]);
        }
    }
    const std::string audioFocus = writing ? std::string() : audioFocusProtobuf();
    takeEvents();
    const std::string quiet = writing ? std::string() : quietPhone();
    takeEvents();
    const std::string broken = writing ? std::string() : brokenStream();
    takeEvents();
    const std::string corrupted = writing ? std::string() : corruptedRecord();
    takeEvents();
    const std::string handshake = writing ? std::string() : handshakeFailures();
    const std::string closedTls = writing ? std::string() : closedAfterMessage();
    const std::string deadline = writing ? std::string() : tlsDeadline();
    const std::string tlsLimits = writing ? std::string() : tlsBounds();
    takeEvents();
    const std::string stalled = writing ? std::string() : stalledSend();
    const std::string keyframe = writing ? std::string() : keyframeAfterLoss();
    takeEvents();
    const std::string givenUp = writing ? std::string() : carGivesUp();
    takeEvents();
    const std::string plainLogged = writing ? std::string() : plainAfterTls();
    takeEvents();
    const std::string deferredFocus = writing ? std::string() : deferredFocusOnSetup();
    takeEvents();
    const std::string sound = writing ? std::string() : phoneSound();
    takeEvents();
    const std::string musicAcks = writing ? std::string() : musicAckedAsPlayed();
    takeEvents();
    const std::string window = writing ? std::string() : videoWindow();
    takeEvents();
    const std::string guidance = writing ? std::string() : carGuidance();
    takeEvents();
    const std::string guidanceStopped = writing ? std::string() : carGuidanceStopped();
    const std::string voices = writing ? std::string() : voiceSessions();
    takeEvents();
    const std::string fuel = writing ? std::string() : carFuelAsked();
    takeEvents();
    const std::string tracks = writing ? std::string() : trackDetailsSession();
    takeEvents();
    const std::string jumps = writing ? std::string() : trackJumpAfterKey();
    takeEvents();
    const std::string states = writing ? std::string() : playbackStates();
    takeEvents();
    const std::string readings = writing ? std::string() : carReadings();
    takeEvents();
    const std::string compass = writing ? std::string() : carCompass();
    takeEvents();
    const bool oversized = writing || streamVideo(2);
    fflush(stdout);
    dup2(console, 1);
    close(sink);
    out = collapse(out);
    if (writing) {
        FILE* f = fopen(golden, "w");
        for (size_t i = 0; f && i < out.size(); ++i) {
            fprintf(f, "%s\n", out[i].c_str());
        }
        if (!f || fclose(f) != 0) {
            printf("FAIL cannot write %s\n", golden);
            return 1;
        }
        printf("WROTE %s (%u lines)\n", golden, static_cast<unsigned>(out.size()));
        return 0;
    }
    std::vector<std::string> want;
    if (!readLines(golden, want)) {
        printf("FAIL cannot read %s\n", golden);
        return 1;
    }
    for (size_t i = 0; i < out.size() || i < want.size(); ++i) {
        const std::string got = i < out.size() ? out[i] : "<missing>";
        const std::string expected = i < want.size() ? want[i] : "<missing>";
        if (got != expected) {
            printf("FAIL session, golden line %u\n  got:  %s\n  want: %s\n", static_cast<unsigned>(i + 1), got.c_str(),
                   expected.c_str());
            return 1;
        }
    }
    printf(
        "PASS session with a fake phone: %u lines as the golden (TLS handshake, discovery, every channel, car input "
        "queues, odd fragments, cut frames, start/stop)\n",
        static_cast<unsigned>(out.size()));
    if (!audioFocus.empty()) {
        printf("FAIL session, audio focus protobuf: %s\n", audioFocus.c_str());
        return 1;
    }
    puts("PASS session, audio focus protobuf: decodes field 1 across field order and varint width");
    if (!quiet.empty()) {
        printf("FAIL session, quiet phone: %s\n", quiet.c_str());
        return 1;
    }
    puts("PASS session, quiet phone: answered pings keep it, unanswered ones end it within the silence limit");
    if (!broken.empty()) {
        printf("FAIL session, broken stream: %s\n", broken.c_str());
        return 1;
    }
    puts("PASS session, broken stream: 16 encrypted frames in a row that give no record end it, 15 do not");
    if (!corrupted.empty()) {
        printf("FAIL session, corrupted record: %s\n", corrupted.c_str());
        return 1;
    }
    puts("PASS session, corrupted record: it ends the session at once, nothing more is sent");
    if (!handshake.empty()) {
        printf("FAIL session, TLS handshake: %s\n", handshake.c_str());
        return 1;
    }
    puts("PASS session, TLS handshake: a failed one ends it at once, one after TLS is ignored, 64 KiB at most");
    if (!closedTls.empty()) {
        printf("FAIL session, TLS closed after a message: %s\n", closedTls.c_str());
        return 1;
    }
    puts("PASS session, TLS closed after a message in the same frame: it ends there, the message is not answered");
    if (!deadline.empty()) {
        printf("FAIL session, TLS deadline: %s\n", deadline.c_str());
        return 1;
    }
    puts("PASS session, TLS deadline: a peer that never does TLS loses the connection 10 s after it came");
    if (!tlsLimits.empty()) {
        printf("FAIL session, TLS bounds: %s\n", tlsLimits.c_str());
        return 1;
    }
    puts("PASS session, TLS bounds: no compression offered, one frame never opens into more than a message");
    if (!stalled.empty()) {
        printf("FAIL session, stalled send: %s\n", stalled.c_str());
        return 1;
    }
    puts("PASS session, stalled send: a send that gives up partway through a frame ends it as lost");
    if (!keyframe.empty()) {
        printf("FAIL session, keyframe after a lost frame: %s\n", keyframe.c_str());
        return 1;
    }
    puts("PASS session, keyframe after a lost frame: focus off and on, not in the first 5 s, once in 10 s");
    if (!givenUp.empty()) {
        printf("FAIL session, given up by the car: %s\n", givenUp.c_str());
        return 1;
    }
    puts("PASS session, given up by the car from its video callback: connection closed, ended, not a goodbye");
    if (!plainLogged.empty()) {
        printf("FAIL session, messages in clear after TLS: %s\n", plainLogged.c_str());
        return 1;
    }
    puts("PASS session, messages in clear after TLS: still handled, logged once per kind, pings not logged");
    if (!oversized) {
        fprintf(stderr, "FAIL session, oversized fragmented video followed by small video\n");
        return 1;
    }
    puts("PASS session, oversized fragmented video followed by small video");
    if (!deferredFocus.empty()) {
        printf("FAIL session, deferred video focus: %s\n", deferredFocus.c_str());
        return 1;
    }
    puts("PASS session, deferred video focus: flushed on video setup without needing a later wake");
    if (!sound.empty()) {
        printf("FAIL session, sound through Android Auto: %s\n", sound.c_str());
        return 1;
    }
    puts("PASS session, sound through Android Auto: declared and played only with the car's yes, the loss told");
    if (!fuel.empty()) {
        printf("FAIL session, the car's fuel: %s\n", fuel.c_str());
        return 1;
    }
    puts("PASS session, the car's fuel: asked once at each discovery, declared when the car says it");
    if (!tracks.empty()) {
        printf("FAIL session, the track's details: %s\n", tracks.c_str());
        return 1;
    }
    puts(
        "PASS session, the track's details: handed over when they change, none from a bad message, again each session");
    if (!states.empty()) {
        printf("FAIL session, the phone's playback state: %s\n", states.c_str());
        return 1;
    }
    puts(
        "PASS session, the phone's playback state: to the callback when it changes, each session from none; the "
        "\"play\" key pressed and released");
    if (!jumps.empty()) {
        printf("FAIL session, the music's jump after a key: %s\n", jumps.c_str());
        return 1;
    }
    puts(
        "PASS session, the music's jump after a key (#298): back to the track before and back in its track told with "
        "the centre push, nothing without a key or past 3 s");
    if (!readings.empty()) {
        printf("FAIL session, the car's readings: %s\n", readings.c_str());
        return 1;
    }
    puts(
        "PASS session, the car's readings: declared once given, each started sensor its value at once, a change only, "
        "a transient error while none, OK once back, the latest to the next phone");
    if (!compass.empty()) {
        printf("FAIL session, the car's heading: %s\n", compass.c_str());
        return 1;
    }
    puts(
        "PASS session, the car's heading: a transient error before any, OK then the heading at each new fix, never "
        "twice for one fix, a transient error once forgotten, handed to the next discovery");
    if (!musicAcks.empty()) {
        printf("FAIL session, music acked as played: %s\n", musicAcks.c_str());
        return 1;
    }
    puts(
        "PASS session, music acked as played: within the lead or a second later, flushed with its own id, wider "
        "window");
    if (!window.empty()) {
        printf("FAIL session, the video's window: %s\n", window.c_str());
        return 1;
    }
    puts(
        "PASS session, the video's window: 3 frames in flight when set (wireless), 10 otherwise, the other streams 10");
    if (!guidance.empty()) {
        printf("FAIL session, the car's own guidance: %s\n", guidance.c_str());
        return 1;
    }
    puts(
        "PASS session, the car's own guidance: navigation focus NATIVE while it guides, told once to a phone holding "
        "it, PROJECTED otherwise and after");
    if (!guidanceStopped.empty()) {
        printf("FAIL session, the car's guidance stopped for the phone's: %s\n", guidanceStopped.c_str());
        return 1;
    }
    puts(
        "PASS session, the car's guidance stopped for the phone's: asked once per start of the phone's guidance while "
        "it guides, PROJECTED with its yes, NATIVE with its no or once it kept guiding");
    if (!voices.empty()) {
        printf("FAIL session, the phone's voice session: %s\n", voices.c_str());
        return 1;
    }
    puts("PASS session, the phone's voice session: its start and its end told, nothing else");
    return 0;
}
