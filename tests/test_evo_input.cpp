// Copyright (c) 2026 Jiraiya43
// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Inputs: IPv4/UDP tap parsing, touch state machine, vMOST messages to the controller decoder, keys and volume.
// With the stand-in vMOST library (tests/fake_vmostclient.c) as argument: the controller reader when vmostd leaves.
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <unistd.h>

#include <atomic>
#include <string>

#include "evo_knob.hpp"
#include "evo_touch.hpp"
#include "media_recall.hpp"
#include "touch_fixture.hpp"
#define CHECK(x)                                                 \
    do {                                                         \
        if (!(x)) {                                              \
            fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #x); \
            exit(1);                                             \
        }                                                        \
    } while (0)

static size_t ipUdp(uint8_t* p, const uint8_t* payload, size_t n, uint16_t sport, uint16_t dport) {
    memset(p, 0, 28);
    const size_t total = 28 + n;
    p[0] = 0x45;
    p[2] = (uint8_t)(total >> 8);
    p[3] = (uint8_t)total;
    p[6] = 0x40;
    p[8] = 64;
    p[9] = 17;
    p[12] = 160;
    p[13] = 48;
    p[14] = 199;
    p[15] = 115;  // source = touch controller
    p[16] = 160;
    p[17] = 48;
    p[18] = 199;
    p[19] = 119;
    p[20] = (uint8_t)(sport >> 8);
    p[21] = (uint8_t)sport;
    p[22] = (uint8_t)(dport >> 8);
    p[23] = (uint8_t)dport;
    p[24] = (uint8_t)((n + 8) >> 8);
    p[25] = (uint8_t)(n + 8);
    memcpy(p + 28, payload, n);
    return total;
}

// The datagram comes from a phone on the car's Wi-Fi (192.168.1.20) instead of the touch controller.
static size_t fromPhone(uint8_t* p, size_t n) {
    p[12] = 192;
    p[13] = 168;
    p[14] = 1;
    p[15] = 20;
    return n;
}

static size_t touchDatagram(const unsigned char* frame, size_t first, size_t records, unsigned char* out) {
    namespace pdu = aa::touchpdu;
    const size_t bytes = pdu::kRecord * records;
    const size_t size = pdu::kHeader + bytes;
    memcpy(out, frame, pdu::kHeader);
    out[7] = static_cast<unsigned char>(size - 8);
    memcpy(out + pdu::kHeader, frame + pdu::kHeader + pdu::kRecord * first, bytes);
    return size;
}

static int frame(evo::TouchTracker& t, int x, int y, int state, unsigned char seq, aa::TouchEventOut* ev) {
    unsigned char f[touch_fixture::kFrameBytes];
    aa::TouchContact c;
    c.id = 0;
    c.state = state;
    c.x = x;
    c.y = y;
    c.size = 10;
    touch_fixture::buildTouchFrame(f, c, seq);
    return t.feed(f, sizeof(f), ev, 16);
}

// ---- the controller reader when vmostd leaves, on the stand-in library ----

static std::string readText(const std::string& path) {
    std::string s;
    FILE* f = fopen(path.c_str(), "r");
    if (!f) {
        return s;
    }
    char b[512];
    size_t n;
    while ((n = fread(b, 1, sizeof(b), f)) > 0) {
        s.append(b, n);
    }
    fclose(f);
    return s;
}

static size_t countOf(const std::string& s, const char* part) {
    size_t n = 0;
    for (size_t at = s.find(part); at != std::string::npos; at = s.find(part, at + 1)) {
        ++n;
    }
    return n;
}

// What the F-series cluster's guidance fields do on the reader's connection (kombi_most.cpp): three copies asked in a
// row at its first tick (MostHud::shadowAll), given back at the end (MostHud::unshadow). Told when the connection is
// lost instead, as the car's sound routes are (car_audio.cpp): it says so on the child's output.
class CopyingPeer : public evo::VmostPeer {
public:
    CopyingPeer() : ticks_(0) {}
    bool wants(const evo::VmostMsgView&) const override { return false; }
    void onMessage(const evo::VmostMsgView&) override {}
    int dueInMs(uint32_t) const override { return 20; }
    void tick(uint32_t, evo::VmostPort& port) override {
        if (ticks_++ == 0) {
            port.shadow(0x02, 0x00, true);
            port.shadow(0x82, 0x00, true);
            port.shadow(0x52, 0x00, true);
        }
    }
    void finish(evo::VmostPort& port) override {
        port.shadow(0x52, 0x00, false);
        port.shadow(0x82, 0x00, false);
        port.shadow(0x02, 0x00, false);
    }
    void connectionLost() override {
        printf("peer: connection lost\n");
        fflush(stdout);
    }

private:
    unsigned ticks_;
};

static void ignoreKey(const aa::CcsEvent&, void*) {}

// At the stop, a peer waits in its finish() (the car's sound routes given back) while the car asks something of another
// one (CarPlay's source): VmostPeer::answer lets it reply before the first is done, though no tick comes any more.
class WaitingPeer : public evo::VmostPeer {
public:
    bool wants(const evo::VmostMsgView&) const override { return false; }
    void onMessage(const evo::VmostMsgView&) override {}
    int dueInMs(uint32_t) const override { return 20; }
    void tick(uint32_t, evo::VmostPort&) override {}
    void finish(evo::VmostPort& port) override {
        static const uint8_t none[1] = {0};
        evo::VmostMsgOut m;
        evo::buildVmostGet(m, 0xA0, 0x01, 0xC10, none);  // the stand-in library answers this one with a status
        port.send(m);
        port.pump(200);
        port.shadow(0x52, 0x00, false);  // done
    }
};
class AskedPeer : public evo::VmostPeer {
public:
    AskedPeer() : owed_(false) {}
    bool wants(const evo::VmostMsgView& m) const override { return m.fblock == 0xA0; }
    void onMessage(const evo::VmostMsgView&) override { owed_ = true; }
    int dueInMs(uint32_t) const override { return 20; }
    void tick(uint32_t, evo::VmostPort&) override {}
    void answer(uint32_t, evo::VmostPort& port) override {
        if (owed_) {
            owed_ = false;
            static const uint8_t none[1] = {0};
            evo::VmostMsgOut m;
            evo::buildVmostGet(m, 0x24, 0x70, 0x103, none);
            port.send(m);
        }
    }
    void finish(evo::VmostPort&) override {}

private:
    bool owed_;
};

static void answeredAtTheStop(const char* lib) {
    char dir[] = "/tmp/entry-knob-stop-XXXXXX";
    CHECK(mkdtemp(dir));
    const std::string sock = std::string(dir) + "/vmost_sockstream", log = std::string(dir) + "/vmost.log";
    const int s = socket(AF_UNIX, SOCK_STREAM, 0);
    CHECK(s >= 0);
    sockaddr_un a;
    memset(&a, 0, sizeof(a));
    a.sun_family = AF_UNIX;
    strncpy(a.sun_path, sock.c_str(), sizeof(a.sun_path) - 1);
    CHECK(bind(s, reinterpret_cast<sockaddr*>(&a), sizeof(a)) == 0);
    fflush(stdout);
    fflush(stderr);
    const pid_t pid = fork();
    if (pid == 0) {
        const int fd = open("/dev/null", O_WRONLY);
        if (fd >= 0) {
            dup2(fd, STDOUT_FILENO);
            close(fd);
        }
        setenv("FAKE_VMOST_LOG", log.c_str(), 1);
        evo::setVmostForTest(sock.c_str(), lib);
        WaitingPeer waiting;
        AskedPeer asked;
        int code = 3;
        {
            evo::EvoKnob knob;
            knob.addPeer(&waiting);
            knob.addPeer(&asked);
            if (knob.start(evo::INPUT_OBSERVE, &ignoreKey, nullptr)) {
                for (int i = 0; i < 500 && readText(log).find("20.00.001") == std::string::npos; ++i) {
                    usleep(10000);
                }
                knob.stop();
                code = 0;
            }
        }
        _exit(code);
    }
    int status = -1;
    while (pid > 0 && waitpid(pid, &status, 0) < 0 && errno == EINTR) {
    }
    const std::string l = readText(log);
    CHECK(WIFEXITED(status) && WEXITSTATUS(status) == 0);
    const size_t ask = l.find("send addr=ffff a0.01.c10"), told = l.find("send addr=ffff 24.70.103"),
                 done = l.find("deregister 52.00");
    CHECK(ask != std::string::npos && told != std::string::npos && done != std::string::npos);
    CHECK(ask < told && told < done);
    close(s);
    unlink(sock.c_str());
    unlink(log.c_str());
    rmdir(dir);
    puts("PASS controller reader, at the stop: what the car asks while a peer waits is answered before it is done");
}

struct LinkCase {
    const char* name;
    const char* how;    // how vmostd leaves (FAKE_VMOST_GONE_HOW)
    bool peer;          // with the cluster's fields on the connection
    const char* until;  // the stand-in library's line the child waits for, then stops the reader
    const char* shows;  // what the stand-in library's log must show
};

// One reader in a child process: vmostd leaves after the reader's first eight messages, its reads at the start (E5.03
// C46/C47/C4F, the console's volume and its button, the wheel's volume and its phone button, the volume level). The
// child stops the reader once `until` is logged: stop() joins its thread, so whatever it did after is done. Returns
// the child's wait status: the stand-in library aborts, as glibc on the car, on a second disconnection.
static int runReader(const LinkCase& c, const char* lib, const std::string& sock, const std::string& log,
                     const std::string& out) {
    unlink(log.c_str());
    fflush(stdout);
    fflush(stderr);
    const pid_t pid = fork();
    if (pid == 0) {
        const int fd = open(out.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0600);
        if (fd >= 0) {
            dup2(fd, STDOUT_FILENO);
            dup2(fd, STDERR_FILENO);
            close(fd);
        }
        setenv("FAKE_VMOST_LOG", log.c_str(), 1);
        setenv("FAKE_VMOST_GONE_AFTER", "8", 1);
        setenv("FAKE_VMOST_GONE_HOW", c.how, 1);
        evo::setVmostForTest(sock.c_str(), lib);
        CopyingPeer peer;
        int code = 0;
        {
            evo::EvoKnob knob;
            if (c.peer) {
                knob.addPeer(&peer);
            }
            if (!knob.start(evo::INPUT_OBSERVE, &ignoreKey, nullptr)) {
                code = 3;
            } else {
                // 10 s at most: the older protocol's reads go 2 s after the start.
                for (int i = 0; i < 1000 && readText(log).find(c.until) == std::string::npos; ++i) {
                    usleep(10000);
                }
                code = readText(log).find(c.until) == std::string::npos ? 4 : 0;
                knob.stop();
            }
        }
        fflush(stdout);
        _exit(code);
    }
    int status = -1;
    while (pid > 0 && waitpid(pid, &status, 0) < 0 && errno == EINTR) {
    }
    return status;
}

static void vmostLinkLost(const char* lib) {
    char dir[] = "/tmp/entry-knob-test-XXXXXX";
    CHECK(mkdtemp(dir));
    const std::string sock = std::string(dir) + "/vmost_sockstream", log = std::string(dir) + "/vmost.log",
                      out = std::string(dir) + "/reader.out";
    const int s = socket(AF_UNIX, SOCK_STREAM, 0);  // vmostd's socket, so that the reader loads the library
    CHECK(s >= 0);
    sockaddr_un a;
    memset(&a, 0, sizeof(a));
    a.sun_family = AF_UNIX;
    strncpy(a.sun_path, sock.c_str(), sizeof(a.sun_path) - 1);
    CHECK(bind(s, reinterpret_cast<sockaddr*>(&a), sizeof(a)) == 0);

    // Each time the connection is let go exactly once, and nothing is deregistered once vmostd has left.
    const LinkCase cases[] = {
        // Hung up: the library still holds its side, the reader lets it go.
        {"vmostd hangs up", "hangup", false, "disconnect\n", "vmostd leaves (hangup)\ndisconnect\n"},
        // A broken read: the library disconnects itself ("vMOST reading interrupted"); the reader must not again.
        {"the read breaks", "broken", false, "disconnects itself",
         "vmostd leaves (broken)\nthe library disconnects itself (a read failed)\ndisconnect\n"},
        // A write that fails before the descriptor says anything: the older controller's read, 2 s after the start.
        {"the older protocol's read is not written", "deaf", false, "disconnects itself",
         "send addr=ffff e5.01.c10 op=1 len=0 :\nthe library disconnects itself (a write failed)\ndisconnect\n"},
        // The cluster's fields ask their copies on the reader's connection (F series): the first one fails.
        {"the cluster's copies are not asked", "deaf", true, "disconnects itself",
         "register 02.00\nthe library disconnects itself (a registration failed)\ndisconnect\n"},
    };
    int failed = 0;
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        const LinkCase& c = cases[i];
        const int status = runReader(c, lib, sock, log, out);
        const std::string l = readText(log);
        const size_t left = l.find("vmostd leaves");
        const bool ok = WIFEXITED(status) && WEXITSTATUS(status) == 0 && left != std::string::npos &&
                        countOf(l.substr(0, left), "send ") == 8 && l.find(c.shows) != std::string::npos &&
                        (!c.peer || countOf(readText(out), "peer: connection lost\n") == 1) &&
                        countOf(l, "disconnect\n") == 1 && countOf(l.substr(left), "deregister") == 0 &&
                        countOf(l.substr(left), "register 82.00") == 0;
        if (!ok) {
            char why[64];
            if (WIFSIGNALED(status)) {
                snprintf(why, sizeof(why), "the reader died (signal %d)", WTERMSIG(status));
            } else {
                snprintf(why, sizeof(why), "exit %d", WIFEXITED(status) ? WEXITSTATUS(status) : -1);
            }
            fprintf(stderr, "FAIL controller reader, %s: %s\n--- stand-in library ---\n%s--- reader ---\n%s", c.name,
                    why, l.c_str(), readText(out).c_str());
            ++failed;
        }
    }
    CHECK(failed == 0);
    close(s);
    unlink(sock.c_str());
    unlink(log.c_str());
    unlink(out.c_str());
    rmdir(dir);
}

// The packetizer's flush (VmostClient::packetizerFlush, for a MINI's cluster) reaches the library with the BMW
// navigation's arguments, and says so without a connection.
static void packetizerFlush(const char* lib) {
    char dir[] = "/tmp/entry-flush-test-XXXXXX";
    CHECK(mkdtemp(dir));
    const std::string daemon = std::string(dir) + "/vmost_sockstream", log = std::string(dir) + "/vmost.log";
    const int s = socket(AF_UNIX, SOCK_STREAM, 0);  // vmostd's socket, looked for only
    CHECK(s >= 0);
    sockaddr_un a;
    memset(&a, 0, sizeof(a));
    a.sun_family = AF_UNIX;
    strncpy(a.sun_path, daemon.c_str(), sizeof(a.sun_path) - 1);
    CHECK(bind(s, reinterpret_cast<sockaddr*>(&a), sizeof(a)) == 0);
    setenv("FAKE_VMOST_LOG", log.c_str(), 1);
    evo::setVmostForTest(daemon.c_str(), lib);
    {
        evo::VmostClient client;
        CHECK(!client.canFlush() && client.packetizerFlush(0x0101, 0x82, 0x00, 0x300) == evo::VmostClient::kNoFunction);
        CHECK(client.load() == evo::VmostClient::kLoaded && client.canFlush());
        CHECK(client.packetizerFlush(0x0101, 0x82, 0x00, 0x300) == evo::VmostClient::kNotConnected);
        CHECK(client.connect([](void*, void*) {}, nullptr, 0) == 0);
        CHECK(client.packetizerFlush(0x0101, 0x82, 0x00, 0x300) == 0);
        client.disconnect();
        client.unload();
        CHECK(!client.canFlush());
    }
    CHECK(countOf(readText(log), "flush addr=0101 82.00.300 op=0\n") == 2);
    unsetenv("FAKE_VMOST_LOG");
    close(s);
    unlink(daemon.c_str());
    unlink(log.c_str());
    rmdir(dir);
}

// The track rocker's filter: its Get (15.02.511) goes with the phone button's only when the knob has track keys
// (sound through Android Auto); without them, the reads of before, nothing more.
static bool g_musicPlays;
static bool musicPlays(void*) {
    return g_musicPlays;
}
static void trackRockerRead(const char* lib) {
    char dir[] = "/tmp/entry-knob-track-XXXXXX";
    CHECK(mkdtemp(dir));
    const std::string sock = std::string(dir) + "/vmost_sockstream", log = std::string(dir) + "/vmost.log";
    const int s = socket(AF_UNIX, SOCK_STREAM, 0);
    CHECK(s >= 0);
    sockaddr_un a;
    memset(&a, 0, sizeof(a));
    a.sun_family = AF_UNIX;
    strncpy(a.sun_path, sock.c_str(), sizeof(a.sun_path) - 1);
    CHECK(bind(s, reinterpret_cast<sockaddr*>(&a), sizeof(a)) == 0);
    for (int withKeys = 0; withKeys < 2; ++withKeys) {
        unlink(log.c_str());
        fflush(stdout);
        fflush(stderr);
        const pid_t pid = fork();
        if (pid == 0) {
            const int fd = open("/dev/null", O_WRONLY);
            if (fd >= 0) {
                dup2(fd, STDOUT_FILENO);
                close(fd);
            }
            setenv("FAKE_VMOST_LOG", log.c_str(), 1);
            evo::setVmostForTest(sock.c_str(), lib);
            int code = 3;
            {
                evo::EvoKnob knob;
                if (withKeys) {
                    knob.setTrackKeys(&musicPlays, nullptr);
                }
                if (knob.start(evo::INPUT_OBSERVE, &ignoreKey, nullptr)) {
                    // The volume level's Notification.Set comes last among the requests at the start.
                    for (int i = 0; i < 500 && readText(log).find("20.00.001") == std::string::npos; ++i) {
                        usleep(10000);
                    }
                    code = readText(log).find("20.00.001") == std::string::npos ? 4 : 0;
                    knob.stop();
                }
            }
            _exit(code);
        }
        int status = -1;
        while (pid > 0 && waitpid(pid, &status, 0) < 0 && errno == EINTR) {
        }
        const std::string l = readText(log);
        CHECK(WIFEXITED(status) && WEXITSTATUS(status) == 0);
        CHECK(countOf(l, "send addr=ffff 15.02.400 op=1") == 1);
        CHECK(countOf(l, "send addr=ffff 15.02.511 op=1") == (withKeys ? 1u : 0u));
        // The other skip inputs, read once each with the track keys only: the wheel's and the centre console's.
        static const char* const others[] = {"15.02.512", "15.02.513", "15.02.c30", "15.02.c31", "15.0c.c07"};
        for (size_t i = 0; i < sizeof(others) / sizeof(others[0]); ++i) {
            CHECK(countOf(l, (std::string("send addr=ffff ") + others[i] + " op=1 len=0").c_str()) ==
                  (withKeys ? 1u : 0u));
        }
    }
    close(s);
    unlink(sock.c_str());
    unlink(log.c_str());
    rmdir(dir);
    puts(
        "PASS controller reader: the track rocker's read and the other skip inputs' only with track keys (sound "
        "through Android Auto)");
}

// The volume level at the start (#288), the stand-in library answering as the car's AudioMaster: a read (Get) of
// 20.00.C08 with error 0x03 three times, Notification.Set for 0xC08 with this unit's address with the level's Status.
static std::atomic<unsigned> g_levels(0), g_lastLevel(0);
static void onLevel(const evo::VolumeLevel& l, void*) {
    g_lastLevel = l.value;
    ++g_levels;
}
static void volumeLevelAtStart(const char* lib) {
    char dir[] = "/tmp/entry-knob-level-XXXXXX";
    CHECK(mkdtemp(dir));
    const std::string sock = std::string(dir) + "/vmost_sockstream", log = std::string(dir) + "/vmost.log",
                      out = std::string(dir) + "/reader.out";
    const int s = socket(AF_UNIX, SOCK_STREAM, 0);
    CHECK(s >= 0);
    sockaddr_un a;
    memset(&a, 0, sizeof(a));
    a.sun_family = AF_UNIX;
    strncpy(a.sun_path, sock.c_str(), sizeof(a.sun_path) - 1);
    CHECK(bind(s, reinterpret_cast<sockaddr*>(&a), sizeof(a)) == 0);
    // 0: as before, without this unit's address: the read only. 1: the Notification.Set, as iDrive.
    for (int subscribe = 0; subscribe < 2; ++subscribe) {
        unlink(log.c_str());
        fflush(stdout);
        fflush(stderr);
        const pid_t pid = fork();
        if (pid == 0) {
            const int fd = open(out.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0600);
            if (fd >= 0) {
                dup2(fd, STDOUT_FILENO);
                close(fd);
            }
            setenv("FAKE_VMOST_LOG", log.c_str(), 1);
            if (subscribe) {
                unsetenv("FAKE_VMOST_OWN_ADDR");
            } else {
                setenv("FAKE_VMOST_OWN_ADDR", "none", 1);
            }
            evo::setVmostForTest(sock.c_str(), lib);
            int code = 3;
            {
                evo::EvoKnob knob;
                knob.setVolumeLevelCallback(&onLevel, nullptr);
                if (knob.start(evo::INPUT_OBSERVE, &ignoreKey, nullptr)) {
                    // Up to 5 s for the level; without the subscription, for the read's error, then 300 ms more for a
                    // level that must not come.
                    const char* error = "AudioMaster answered";
                    for (int i = 0;
                         i < 500 && (subscribe ? g_levels == 0 : readText(out).find(error) == std::string::npos); ++i) {
                        usleep(10000);
                    }
                    if (!subscribe) {
                        usleep(300000);
                    }
                    code = subscribe ? (g_levels == 1 && g_lastLevel == 30 ? 0 : 4) : (g_levels == 0 ? 0 : 5);
                    knob.stop();
                }
            }
            fflush(stdout);
            _exit(code);
        }
        int status = -1;
        while (pid > 0 && waitpid(pid, &status, 0) < 0 && errno == EINTR) {
        }
        const std::string l = readText(log), o = readText(out);
        if (!WIFEXITED(status) || WEXITSTATUS(status) != 0) {
            fprintf(
                stderr, "FAIL volume level at the start (%s): exit %d\n--- stand-in library ---\n%s--- reader ---\n%s",
                subscribe ? "subscribed" : "read", WIFEXITED(status) ? WEXITSTATUS(status) : -1, l.c_str(), o.c_str());
        }
        CHECK(WIFEXITED(status) && WEXITSTATUS(status) == 0);
        // The copy of 20.00 taken at the start and given back at the stop; this unit's address asked once.
        CHECK(countOf(l, "\nregister 20.00\n") == 1 && countOf(l, "deregister 20.00\n") == 1);
        CHECK(countOf(l, "own address\n") == 1);
        if (subscribe) {
            // Asked once as iDrive asks, with this unit's address; never read; the level came with no key.
            CHECK(countOf(l, "send addr=ffff 20.00.001 op=0 len=5 : 01 01 00 0c 08\n") == 1);
            CHECK(countOf(l, "20.00.c08") == 0);
            CHECK(countOf(o, "Notification.Set for this unit (0x0100), as iDrive asks for it: sent (0)\n") == 1);
            CHECK(countOf(o, "[Knob] volume level: 30 (0 to 100)\n") == 1 && countOf(o, "AudioMaster answered") == 0);
        } else {
            // The read of before, answered as the car answers it: the error, logged once, and no level.
            CHECK(countOf(l, "send addr=ffff 20.00.c08 op=1 len=2 : 01 00\n") == 1 && countOf(l, "20.00.001") == 0);
            CHECK(countOf(o,
                          "this unit's address not given (3, 0x0000): read (Get) sent (0), the level comes at its "
                          "first change\n") == 1);
            CHECK(countOf(o, "volume level: the AudioMaster answered function 0xc08 with error 0x03 (1 byte(s))\n") ==
                  1);
            CHECK(countOf(o, "[Knob] volume level: 30") == 0);
        }
    }
    close(s);
    unlink(sock.c_str());
    unlink(log.c_str());
    unlink(out.c_str());
    rmdir(dir);
    puts(
        "PASS controller reader: the volume level, refused to a read as on every car (error 0x03), known at the start "
        "once asked as iDrive asks for it (Notification.Set with this unit's address) (#288)");
}

int main(int argc, char** argv) {
    if (argc > 1) {
        vmostLinkLost(argv[1]);
        packetizerFlush(argv[1]);
        answeredAtTheStop(argv[1]);
        trackRockerRead(argv[1]);
        volumeLevelAtStart(argv[1]);
    }
    evo::InputMode mode;
    CHECK(evo::parseInputMode(nullptr, mode) && mode == evo::INPUT_OFF);
    CHECK(evo::parseInputMode("off", mode) && mode == evo::INPUT_OFF);
    CHECK(evo::parseInputMode("forward", mode) && mode == evo::INPUT_FORWARD);
    CHECK(evo::parseInputMode("observe", mode) && mode == evo::INPUT_OBSERVE);
    CHECK(!evo::parseInputMode("Forward", mode));

    // IPv4/UDP view as delivered by AF_PACKET SOCK_DGRAM (network header first).
    uint8_t pdu[touch_fixture::kFrameBytes];
    aa::TouchContact c0;
    c0.id = 0;
    c0.state = 1;
    c0.x = 640;
    c0.y = 240;
    c0.size = 9;
    touch_fixture::buildTouchFrame(pdu, c0, 0);
    uint8_t pkt[256];
    evo::UdpView u;
    size_t n = ipUdp(pkt, pdu, sizeof(pdu), 30501, 30567);
    CHECK(evo::parseIpv4Udp(pkt, n, u) && u.dport == 30567 && u.sport == 30501 && u.len == 112);
    CHECK(u.src == ((160u << 24) | (48u << 16) | (199u << 8) | 115u) && evo::isTouchPdu(u.data, u.len));
    CHECK(!evo::parseIpv4Udp(pkt, n - 1, u));  // truncated
    pkt[6] = 0x20;                             // more fragments
    CHECK(!evo::parseIpv4Udp(pkt, n, u));
    pkt[6] = 0x40;
    pkt[7] = 0x01;  // fragment offset
    CHECK(!evo::parseIpv4Udp(pkt, n, u));
    pkt[7] = 0x00;
    pkt[9] = 6;  // TCP
    CHECK(!evo::parseIpv4Udp(pkt, n, u));
    pkt[9] = 17;
    pkt[0] = 0x65;  // not IPv4
    CHECK(!evo::parseIpv4Udp(pkt, n, u));
    pkt[0] = 0x45;
    CHECK(evo::parseIpv4Udp(pkt, n, u));

    // The touchscreen is the sender of the first touch frame on a wired interface; nothing else fixes it.
    {
        typedef evo::TouchSource S;
        const int kVbr = 7, kTwin = 3, kWlan = 5;
        uint8_t other[8] = {0x12, 0x34, 0x56, 0x78, 1, 2, 3, 4};
        uint8_t wifiPkt[256], wifiTouchPkt[256], otherPkt[256], touchPkt[256], twinPkt[256];
        evo::UdpView wifiOther, wifiTouch, otherPdu, touch, twin;
        // From a phone on the car's Wi-Fi: first a datagram that is no touch frame, then a touch frame.
        CHECK(evo::parseIpv4Udp(wifiPkt, fromPhone(wifiPkt, ipUdp(wifiPkt, other, sizeof(other), 40000, 30567)),
                                wifiOther));
        CHECK(evo::parseIpv4Udp(
            wifiTouchPkt, fromPhone(wifiTouchPkt, ipUdp(wifiTouchPkt, pdu, sizeof(pdu), 40000, 30567)), wifiTouch));
        CHECK(evo::parseIpv4Udp(otherPkt, ipUdp(otherPkt, other, sizeof(other), 30501, 30567), otherPdu));
        CHECK(evo::parseIpv4Udp(touchPkt, ipUdp(touchPkt, pdu, sizeof(pdu), 30501, 30567), touch));
        CHECK(evo::parseIpv4Udp(twinPkt, ipUdp(twinPkt, pdu, sizeof(pdu), 30502, 30567), twin));
        S source;
        CHECK(source.judge(kWlan, false, wifiOther) == S::kOther && !source.known());
        CHECK(source.judge(kWlan, false, wifiTouch) == S::kUntrusted && !source.known());
        CHECK(source.judge(kTwin, true, otherPdu) == S::kOther && !source.known());  // another PDU, on a twin
        CHECK(source.judge(0, true, touch) == S::kUntrusted && !source.known());     // no interface
        // The touchscreen's first frame: its interface and sender from now on.
        CHECK(source.judge(kVbr, true, touch) == S::kTouch && source.known() && source.ifindex() == kVbr);
        CHECK(source.ip() == ((160u << 24) | (48u << 16) | (199u << 8) | 115u) && source.port() == 30501);
        CHECK(source.judge(kVbr, true, touch) == S::kTouch);
        CHECK(source.judge(kTwin, true, touch) == S::kTwin && source.judge(kWlan, false, wifiTouch) == S::kTwin);
        CHECK(source.judge(kVbr, true, twin) == S::kOtherSender && source.judge(kVbr, true, otherPdu) == S::kOther);
        CHECK(source.ifindex() == kVbr && source.port() == 30501);
        CHECK(evo::isWifiInterface("wlan0") && evo::isWifiInterface("wlan1") && evo::isWifiInterface("p2p-wlan0-0"));
        CHECK(!evo::isWifiInterface("vbr0.73") && !evo::isWifiInterface("eth0") && !evo::isWifiInterface("lo"));
        CHECK(!evo::isWifiInterface(nullptr));
    }

    // Touch state machine: one tap = PRESS, DRAG, RELEASE; a duplicate is never a second tap.
    evo::TouchTracker t;
    aa::TouchEventOut ev[16];
    CHECK(frame(t, 100, 200, 1, 0, ev) == 1 && ev[0].action == 0 && ev[0].n == 1 && ev[0].p[0].x == 100 &&
          ev[0].p[0].y == 200);
    CHECK(frame(t, 100, 200, 1, 0, ev) == 0);  // same message again
    CHECK(frame(t, 110, 210, 2, 12, ev) == 1 && ev[0].action == 2 && ev[0].p[0].x == 110 && ev[0].p[0].y == 210);
    CHECK(frame(t, 112, 212, 1, 24, ev) == 1 && ev[0].action == 2);  // repeated down, nothing lost: a move
    CHECK(frame(t, 112, 212, 3, 36, ev) == 1 && ev[0].action == 1 && t.activeCount() == 0);
    CHECK(frame(t, 1279, 479, 1, 48, ev) == 1 && ev[0].action == 0 && ev[0].p[0].x == 1279 && ev[0].p[0].y == 479);
    CHECK(t.releaseAll(ev, 16) == 1 && ev[0].action == 1 && t.activeCount() == 0);  // lost "up"
    CHECK(t.feed(pkt, 20, ev, 16) == -1);                                           // not a touch PDU
    // A panel that sets bits 6-7 of the state byte (iDrive keeps them apart, bits 4-5 are the state): its drag is a
    // press, moves and a release, not a tap. Before: states 5, 6, 7 were dropped and the finger looked lifted (#30).
    evo::TouchTracker f45;
    CHECK(frame(f45, 300, 200, 0x5, 0, ev) == 1 && ev[0].action == 0 && ev[0].p[0].x == 300);      // 01 01: down
    CHECK(frame(f45, 340, 200, 0x6, 12, ev) == 1 && ev[0].action == 2 && ev[0].p[0].x == 340);     // 01 10: move
    CHECK(frame(f45, 380, 205, 0xA, 24, ev) == 1 && ev[0].action == 2 && ev[0].p[0].x == 380);     // 10 10: move
    CHECK(f45.activeCount() == 1);                                                                 // still down
    CHECK(frame(f45, 380, 205, 0x7, 36, ev) == 1 && ev[0].action == 1 && f45.activeCount() == 0);  // 01 11: up
    {
        unsigned char raw[touch_fixture::kFrameBytes];
        aa::TouchContact c = {2, 0xE, 640, 240, 9};  // id 2, bits 6-7 = 11, state 2
        touch_fixture::buildTouchFrame(raw, c, 0);
        aa::TouchReassembler r;
        aa::TouchMsg msg[aa::kTouchMaxMsgs];
        aa::TouchContact got[2];
        int declared = 0;
        CHECK(r.feed(raw, sizeof(raw), msg, aa::kTouchMaxMsgs) == 1 &&
              aa::parseTouchStream(msg[0], got, 2, &declared) == 1 && declared == 1 && got[0].state == 2 &&
              got[0].id == 2 && got[0].x == 640 && got[0].y == 240);
    }
    // An F45 (202402191339, #266), frames from its log: 1 ms after a press, a message without touch data as iDrive
    // reads it (byte 2 of record 1's data, byte 0 of record 2's), which leaves iDrive's fingers as they were. Read as a
    // touch frame it had no finger: the finger was lifted at once, and every swipe reached the phone as a tap.
    {
        static const unsigned char press[112] = {
            0xb0, 0x04, 0x80, 0x02, 0x00, 0x00, 0x00, 0x68, 0x00, 0x00, 0x00, 0x00, 0x01, 0x01, 0x02, 0x00,
            0x00, 0xc5, 0x40, 0xe0, 0x00, 0x00, 0x00, 0x00, 0x00, 0xc1, 0x40, 0xe1, 0x00, 0x00, 0x00, 0x00,
            0x00, 0xc1, 0x40, 0xe2, 0x00, 0x00, 0x00, 0x00, 0x00, 0xc1, 0x40, 0xe3, 0x00, 0x00, 0x40, 0x0d,
            0x00, 0xc1, 0x40, 0xe4, 0x80, 0x01, 0x02, 0x6b, 0x00, 0xc1, 0x40, 0xe5, 0x00, 0x60, 0x26, 0x10,
            0x00, 0xc1, 0x40, 0xe6, 0x00, 0xfa, 0x00, 0x04, 0x00, 0xc1, 0x40, 0xe7, 0xfe, 0xfe, 0x03, 0xfd,
            0x00, 0xc1, 0x40, 0xe8, 0x00, 0xfe, 0x04, 0x00, 0x00, 0xc1, 0x40, 0xe9, 0xfa, 0xf8, 0xf6, 0xfa,
            0x00, 0xc1, 0x40, 0xea, 0xf6, 0xf8, 0xfa, 0x00, 0x00, 0xc3, 0x40, 0xeb, 0xfb, 0xfb, 0xf9, 0x01,
        };
        static const unsigned char other[112] = {
            0xb0, 0x04, 0x80, 0x02, 0x00, 0x00, 0x00, 0x68, 0x00, 0x00, 0x00, 0x00, 0x01, 0x01, 0x02, 0x00,
            0x00, 0xc5, 0x40, 0xec, 0x00, 0x00, 0x00, 0x00, 0x00, 0xc1, 0x40, 0xed, 0x00, 0x00, 0x2a, 0x00,
            0x00, 0xc1, 0x40, 0xee, 0x4f, 0xc0, 0x00, 0x00, 0x00, 0xc1, 0x40, 0xef, 0x00, 0x00, 0x00, 0x00,
            0x00, 0xc1, 0x40, 0xf0, 0x00, 0x00, 0x00, 0x00, 0x00, 0xc1, 0x40, 0xf1, 0x00, 0x00, 0x00, 0x00,
            0x00, 0xc1, 0x40, 0xf2, 0x00, 0x00, 0x00, 0x00, 0x00, 0xc1, 0x40, 0xf3, 0x00, 0x00, 0x00, 0x00,
            0x00, 0xc1, 0x40, 0xf4, 0x00, 0x00, 0x00, 0x00, 0x00, 0xc1, 0x40, 0xf5, 0x00, 0x00, 0x00, 0x00,
            0x00, 0xc1, 0x40, 0xf6, 0x00, 0x00, 0x00, 0x00, 0x00, 0xc3, 0x40, 0xf7, 0x00, 0x00, 0x00, 0x00,
        };
        evo::TouchTracker swipe;
        CHECK(swipe.feed(press, sizeof(press), ev, 16) == 1 && ev[0].action == 0 && ev[0].p[0].x == 619 &&
              ev[0].p[0].y == 96);
        CHECK(swipe.feed(other, sizeof(other), ev, 16) == 0 && swipe.activeCount() == 1 && swipe.skipped() == 1);
        CHECK(frame(swipe, 640, 90, 2, 0xf8, ev) == 1 && ev[0].action == 2 && ev[0].p[0].x == 640);
        CHECK(frame(swipe, 700, 80, 2, 0x04, ev) == 1 && ev[0].action == 2 && ev[0].p[0].x == 700);
        CHECK(frame(swipe, 700, 80, 3, 0x10, ev) == 1 && ev[0].action == 1 && swipe.activeCount() == 0);
        // Two fingers, the second down 36 ms after the first with such a message in between: a pinch, where the second
        // finger used to start a gesture of its own.
        static const unsigned char twoFingers[112] = {
            0xb0, 0x04, 0x80, 0x02, 0x00, 0x00, 0x00, 0x68, 0x00, 0x00, 0x00, 0x00, 0x01, 0x01, 0x02, 0x00,
            0x00, 0xc5, 0x40, 0x68, 0x00, 0x00, 0x00, 0x00, 0x00, 0xc1, 0x40, 0x69, 0x00, 0x00, 0x00, 0x00,
            0x00, 0xc1, 0x40, 0x6a, 0x00, 0x00, 0x00, 0x00, 0x00, 0xc1, 0x40, 0x6b, 0x00, 0x00, 0x40, 0x17,
            0x00, 0xc1, 0x40, 0x6c, 0x40, 0x02, 0x02, 0x3d, 0x00, 0xc1, 0x40, 0x6d, 0x00, 0xfb, 0x25, 0x20,
            0x00, 0xc1, 0x40, 0x6e, 0x01, 0xf1, 0x01, 0x43, 0x00, 0xc1, 0x40, 0x6f, 0x2a, 0x11, 0x01, 0xfc,
            0x00, 0xc1, 0x40, 0x70, 0xff, 0xfd, 0x03, 0xff, 0x00, 0xc1, 0x40, 0x71, 0xfb, 0xf9, 0xf7, 0xfb,
            0x00, 0xc1, 0x40, 0x72, 0xf7, 0xf8, 0xf9, 0xff, 0x00, 0xc3, 0x40, 0x73, 0xfa, 0xfb, 0xf8, 0xff,
        };
        evo::TouchTracker pinch;
        CHECK(frame(pinch, 574, 251, 1, 0xe0, ev) == 1 && ev[0].action == 0);  // the first finger
        CHECK(pinch.feed(other, sizeof(other), ev, 16) == 0 && pinch.activeCount() == 1 && pinch.skipped() == 1);
        CHECK(pinch.feed(twoFingers, sizeof(twoFingers), ev, 16) == 2 && ev[0].action == 5 && ev[0].n == 2 &&
              ev[0].p[ev[0].index].x == 497 && ev[1].action == 2 && pinch.activeCount() == 2);
    }
    // A MINI: the phone's display starts 40 columns into the panel (its left margin) and is 1200x480. A finger is sent
    // in the phone's pixels: 40 less, kept inside its display. Before, it landed 40 pixels right of it (#78, #88).
    evo::TouchTracker mini;
    mini.setOffset(-40, 0);
    mini.setLimits(1199, 479);
    CHECK(frame(mini, 100, 200, 1, 0, ev) == 1 && ev[0].action == 0 && ev[0].p[0].x == 60 && ev[0].p[0].y == 200);
    CHECK(frame(mini, 20, 210, 2, 12, ev) == 1 && ev[0].p[0].x == 0);  // under the surround: the edge
    CHECK(frame(mini, 1270, 479, 2, 24, ev) == 1 && ev[0].p[0].x == 1199 && ev[0].p[0].y == 479);
    CHECK(frame(mini, 1270, 479, 3, 36, ev) == 1 && ev[0].action == 1 && mini.activeCount() == 0);
    // A 1440x540 panel showing a 1280x480 picture stretched to it (wireless, #180): a finger is sent in the picture's
    // pixels, the panel's last pixel is the picture's last one.
    evo::TouchTracker stretched;
    stretched.setScale(1280.0 / 1440.0, 1280.0 / 1440.0);
    stretched.setLimits(1279, 479);
    CHECK(frame(stretched, 720, 270, 1, 0, ev) == 1 && ev[0].action == 0 && ev[0].p[0].x == 640 && ev[0].p[0].y == 240);
    CHECK(frame(stretched, 1439, 539, 2, 12, ev) == 1 && ev[0].p[0].x == 1279 && ev[0].p[0].y == 479);
    CHECK(frame(stretched, 1439, 539, 3, 24, ev) == 1 && ev[0].action == 1 && stretched.activeCount() == 0);
    // Before the picture: a finger that touches down is ignored until it lifts, even once the picture is up.
    evo::TouchTracker early;
    early.setPictureStarted(false);
    CHECK(frame(early, 100, 300, 1, 0, ev) == 0);  // no press without a picture
    CHECK(frame(early, 110, 300, 2, 12, ev) == 0);
    early.setPictureStarted(true);
    CHECK(frame(early, 120, 300, 2, 24, ev) == 0);  // the picture starting cannot turn this finger into a tap
    CHECK(frame(early, 120, 300, 3, 36, ev) == 0);
    CHECK(frame(early, 100, 400, 1, 48, ev) == 1 && ev[0].action == 0);  // the next touch goes through
    early.setPictureStarted(false);  // picture gone mid-gesture: released where it was
    CHECK(frame(early, 100, 410, 2, 60, ev) == 1 && ev[0].action == 1 && ev[0].p[0].y == 400 &&
          early.activeCount() == 0);
    // The picture steps aside (volume, popup, reverse, MENU) with a finger down on the phone, and its lift is decoded
    // before the touch thread's next turn: the lift still goes to the phone, which would otherwise keep the finger
    // down. Nothing else goes once the picture has left: no new touch, no drag, no lift of a finger it never saw.
    {
        evo::TouchTracker tr;
        evo::PhoneFingers phone;
        CHECK(frame(tr, 200, 100, 1, 0, ev) == 1 && phone.admit(ev[0], true) && phone.any());
        CHECK(frame(tr, 210, 100, 2, 12, ev) == 1 && phone.admit(ev[0], true));
        CHECK(frame(tr, 210, 100, 3, 24, ev) == 1 && ev[0].action == 1);
        CHECK(phone.admit(ev[0], false) && !phone.any());  // the picture has gone: this lift goes all the same
        CHECK(frame(tr, 300, 100, 1, 36, ev) == 1 && !phone.admit(ev[0], false));  // a new touch is iDrive's
        CHECK(frame(tr, 300, 100, 3, 48, ev) == 1 && !phone.admit(ev[0], false) && !phone.any());  // so is its lift
        CHECK(frame(tr, 400, 100, 1, 60, ev) == 1 && phone.admit(ev[0], true));  // the picture is back
        CHECK(frame(tr, 420, 100, 2, 72, ev) == 1 && ev[0].action == 2 && !phone.admit(ev[0], false));
        // Two fingers: the phone saw the first one go down, not the second one, which came after the picture left.
        aa::TouchContact two[2] = {{0, 2, 420, 100, 9}, {1, 1, 600, 300, 9}};
        unsigned char f2[touch_fixture::kFrameBytes];
        touch_fixture::buildTouchFrame(f2, two, 2, 84);
        CHECK(tr.feed(f2, sizeof(f2), ev, 16) == 1 && ev[0].action == 5 && !phone.admit(ev[0], false));
        touch_fixture::buildTouchFrame(f2, two, 1, 96);  // the second finger lifts
        CHECK(tr.feed(f2, sizeof(f2), ev, 16) == 1 && ev[0].action == 6 && !phone.admit(ev[0], false));
        two[0].state = 3;  // then the first one
        touch_fixture::buildTouchFrame(f2, two, 1, 108);
        CHECK(tr.feed(f2, sizeof(f2), ev, 16) == 1 && ev[0].action == 1 && phone.admit(ev[0], false) && !phone.any());
    }
    // The picture leaves (a popup, the reverse camera) during a pinch: the phone saw the first finger go down, the
    // second came in the last instant, and the touch thread's next turn releases both. Both lifts go to the phone,
    // the last one a RELEASE that ends the gesture; sorted finger by finger, the phone would get only a POINTER_UP and
    // keep a pointer down.
    {
        evo::TouchTracker tr;
        evo::PhoneFingers phone;
        CHECK(frame(tr, 200, 100, 1, 0, ev) == 1 && phone.admit(ev[0], true));
        aa::TouchContact two[2] = {{0, 2, 200, 100, 9}, {1, 1, 600, 300, 9}};
        unsigned char f2[touch_fixture::kFrameBytes];
        touch_fixture::buildTouchFrame(f2, two, 2, 12);
        CHECK(tr.feed(f2, sizeof(f2), ev, 16) == 1 && !phone.admit(ev[0], false));  // the picture has just left
        const int n = tr.releaseAll(ev, 16);
        CHECK(n == 2 && ev[0].action == 6 && ev[1].action == 1);
        CHECK(evo::phoneLifts(phone, n) == 2 && !phone.any());
        // The phone saw no finger at all: no lift for it.
        CHECK(frame(tr, 300, 100, 1, 24, ev) == 1 && !phone.admit(ev[0], false));
        CHECK(tr.releaseAll(ev, 16) == 1 && evo::phoneLifts(phone, 1) == 0);
    }
    // The same message split over three datagrams.
    evo::TouchTracker s;
    unsigned char whole[touch_fixture::kFrameBytes], part[touch_fixture::kFrameBytes];
    aa::TouchContact c1;
    c1.id = 1;
    c1.state = 1;
    c1.x = 300;
    c1.y = 100;
    c1.size = 5;
    touch_fixture::buildTouchFrame(whole, c1, 0);
    CHECK(s.feed(part, touchDatagram(whole, 0, 2, part), ev, 16) == 0);
    CHECK(s.feed(part, touchDatagram(whole, 2, 5, part), ev, 16) == 0);
    CHECK(s.feed(part, touchDatagram(whole, 7, 5, part), ev, 16) == 1 && ev[0].action == 0 && ev[0].p[0].id == 1 &&
          ev[0].p[0].x == 300);
    aa::TouchContact last[5];
    CHECK(s.lastContacts(last, 5) == 1 && last[0].y == 100 && s.messages() == 1);

    // vMOST message as handed to the client callback, then the CCS35up decoder (instance 03).
    uint8_t d1[8] = {1, 0x00, 100, 0, 0, 0, 0, 0xff}, d2[8] = {2, 0x00, 102, 1, 0, 0, 0, 0xff};
    unsigned char msg[64];
    memset(msg, 0, sizeof(msg));
    uint16_t addr = 0x0123, fkt = 0x0C46, len = 8;
    uint32_t op = 0xC;
    const uint8_t* dp = d1;
    memcpy(msg, &addr, 2);
    msg[2] = 0xE5;
    msg[3] = 0x03;
    memcpy(msg + 4, &fkt, 2);
    memcpy(msg + 8, &op, 4);
    memcpy(msg + 12, &len, 2);
    memcpy(msg + 16, &dp, sizeof(dp));
    evo::VmostMsgView v;
    CHECK(evo::parseVmostMsg(msg, v) && v.addr == 0x0123 && v.fblock == 0xE5 && v.inst == 3 && v.fkt == 0xC46 &&
          v.op == 0xC && v.len == 8 && v.data == d1);
    aa::CcsDecoder dec;
    aa::CcsEvent ce[8];
    CHECK(dec.feed(v.fblock, v.inst, v.fkt, (uint8_t)v.op, v.data, v.len, ce, 8) == 0);  // first position: baseline
    dp = d2;
    memcpy(msg + 16, &dp, sizeof(dp));
    CHECK(evo::parseVmostMsg(msg, v));
    int k = dec.feed(v.fblock, v.inst, v.fkt, (uint8_t)v.op, v.data, v.len, ce, 8);
    CHECK(k == 2 && ce[0].kind == 2 && ce[0].keycode == aa::AAK_ROTARY_CONTROLLER && ce[0].delta == 2);
    CHECK(ce[1].kind == 1 && ce[1].keycode == aa::AAK_DPAD_CENTER && ce[1].down == 1);
    CHECK(!evo::parseVmostMsg(0, v));
    op = 0x10;
    memcpy(msg + 8, &op, 4);
    CHECK(!evo::parseVmostMsg(msg, v));
    op = 0xC;
    memcpy(msg + 8, &op, 4);
    len = 5000;
    memcpy(msg + 12, &len, 2);
    CHECK(!evo::parseVmostMsg(msg, v));
    len = 8;
    memcpy(msg + 12, &len, 2);
    dp = 0;
    memcpy(msg + 16, &dp, sizeof(dp));
    CHECK(!evo::parseVmostMsg(msg, v));
    evo::VmostMsgOut g;
    evo::buildVmostGet(g, 0xE5, 0x03, 0xC4F, d1);
    CHECK(g.addr == 0xFFFF && g.fblock == 0xE5 && g.inst == 3 && g.fkt == 0xC4F && g.op == 1 && g.len == 0 &&
          g.data == d1 && g.channel == 0 && g.reserved == 0);
    CHECK(evo::parseVmostMsg(&g, v) && v.op == 1 && v.fkt == 0xC4F);
    // Controller keys as with CarPlay. PushButtonsState 0xC47, one byte per slot: MENU BACK OPTIONS COM MEDIA NAV MAP.
    {
        aa::CcsDecoder hk;
        evo::configureHardKeys(hk);
        CHECK(hk.slotKey(aa::CcsDecoder::slotByName("MENU")) == 0 &&
              hk.slotKey(aa::CcsDecoder::slotByName("OPTIONS")) == 0);               // iDrive's
        CHECK(hk.slotKey(aa::CcsDecoder::slotByName("MAP")) == aa::AAK_NAVIGATION);  // as CarPlay's "maps:" (#1)
        CHECK(hk.slotKey(aa::CcsDecoder::slotByName("COM")) == aa::AAK_TEL);  // not KEYCODE_CALL (phone redialled)
        CHECK(hk.slotKey(aa::CcsDecoder::slotByName("NAV")) == aa::AAK_NAVIGATION);
        CHECK(hk.slotKey(aa::CcsDecoder::slotByName("MEDIA")) == aa::AAK_MEDIA);
        CHECK(hk.slotKey(aa::CcsDecoder::slotByName("BACK")) == aa::AAK_BACK);
        CHECK(evo::isAppKey(aa::AAK_TEL) && evo::isAppKey(aa::AAK_NAVIGATION) && evo::isAppKey(aa::AAK_MEDIA) &&
              !evo::isAppKey(aa::AAK_BACK) && !evo::isAppKey(0) && !evo::isAppKey(aa::AAK_CALL));
        // BACK and tilt left also make iDrive move underneath (#43): Android Auto keeps the screen for them too.
        CHECK(evo::keepsAndroidAuto(aa::AAK_TEL) && evo::keepsAndroidAuto(aa::AAK_NAVIGATION) &&
              evo::keepsAndroidAuto(aa::AAK_MEDIA) && evo::keepsAndroidAuto(aa::AAK_BACK) &&
              evo::keepsAndroidAuto(aa::AAK_DPAD_LEFT));
        CHECK(!evo::keepsAndroidAuto(0) && !evo::keepsAndroidAuto(aa::AAK_DPAD_RIGHT) &&
              !evo::keepsAndroidAuto(aa::AAK_DPAD_UP) && !evo::keepsAndroidAuto(aa::AAK_DPAD_DOWN) &&
              !evo::keepsAndroidAuto(aa::AAK_DPAD_CENTER) && !evo::keepsAndroidAuto(aa::AAK_CALL));
        setenv("EVO_KEY_COM", "0", 1);  // the environment is never read
        aa::CcsDecoder ov;
        evo::configureHardKeys(ov);
        CHECK(ov.slotKey(aa::CcsDecoder::slotByName("COM")) == aa::AAK_TEL);
        unsetenv("EVO_KEY_COM");
        // Touch-sensitive keys (observed on the car: merely touching OPTION left Android Auto): 4 = finger resting =
        // not pressed, 7 = no information (state kept), 1/2/3 = pressed.
        uint8_t prev[8] = {0}, out[8];
        const uint8_t touch[7] = {0, 0, 4, 0, 0, 0, 0}, press[7] = {0, 0, 1, 0, 0, 0, 0},
                      noinf[7] = {7, 7, 7, 7, 7, 7, 7};
        const uint8_t hold[7] = {0, 0, 2, 0, 0, 0, 0}, rel[7] = {0, 0, 4, 0, 0, 0, 0};
        evo::normalizePushButtons(touch, 7, prev, out);
        CHECK(out[2] == 0);
        evo::normalizePushButtons(press, 7, prev, out);
        CHECK(out[2] == 1);
        evo::normalizePushButtons(noinf, 7, prev, out);
        CHECK(out[2] == 1 && out[0] == 0);
        evo::normalizePushButtons(hold, 7, prev, out);
        CHECK(out[2] == 1);
        evo::normalizePushButtons(rel, 7, prev, out);
        CHECK(out[2] == 0);  // finger still on it after the press
        // Through EvoKnob (Android Auto on screen): touches never act, presses do; app keys reach Android Auto.
        struct Rec {
            static void ev(const aa::CcsEvent& e, void* u) {
                Rec* r = static_cast<Rec*>(u);
                if (r->n < 16) {
                    r->e[r->n++] = e;
                }
            }
            static void local(const char* name, void* u) {
                Rec* r = static_cast<Rec*>(u);
                snprintf(r->localKey, sizeof(r->localKey), "%s", name);
                ++r->locals;
            }
            static void app(const char* name, void* u) {
                Rec* r = static_cast<Rec*>(u);
                snprintf(r->appKey, sizeof(r->appKey), "%s", name);
                ++r->apps;
            }
            static void idrive(void* u) { ++static_cast<Rec*>(u)->idrives; }
            aa::CcsEvent e[16];
            int n, locals, apps, idrives;
            char localKey[16], appKey[24];
        } rec;
        memset(&rec, 0, sizeof(rec));
        evo::EvoKnob kk;
        kk.attachForTest(evo::INPUT_FORWARD, &Rec::ev, &rec);
        kk.setOwned(true);
        kk.setHardKeyCallback(&Rec::local, &rec);
        kk.setAppKeyCallback(&Rec::app, &rec);
        // What iDrive's own menus take is reported too (a source the driver picks there is theirs): a key left to
        // iDrive, and any press or turn while Android Auto is not on screen; never a release, nor what the phone gets.
        kk.setIdriveInputCallback(&Rec::idrive, &rec);
        evo::VmostMsgView pv;
        pv.addr = 0x0100;
        pv.fblock = 0xE5;
        pv.inst = 0x03;
        pv.fkt = 0xC47;
        pv.op = 0xC;
        pv.len = 7;
        uint8_t k0[7] = {0}, kOptTouch[7] = {0, 0, 4, 0, 0, 0, 0}, kOpt[7] = {0, 0, 1, 0, 0, 0, 0};
        uint8_t kNavTouch[7] = {0, 0, 0, 0, 0, 4, 0}, kNav[7] = {0, 0, 0, 0, 0, 1, 0}, kCom[7] = {0, 0, 0, 1, 0, 0, 0};
        pv.data = k0;
        kk.onMessage(pv);
        pv.data = kOptTouch;
        kk.onMessage(pv);
        CHECK(rec.locals == 0 && rec.n == 0);  // touch: nothing
        pv.data = kOpt;
        kk.onMessage(pv);
        CHECK(rec.locals == 1 && !strcmp(rec.localKey, "OPTIONS") && rec.idrives == 1);
        pv.data = kOptTouch;
        kk.onMessage(pv);
        pv.data = k0;
        kk.onMessage(pv);
        pv.data = kNavTouch;
        kk.onMessage(pv);
        CHECK(rec.n == 0 && rec.apps == 0);
        pv.data = kNav;
        kk.onMessage(pv);
        CHECK(rec.n == 1 && rec.e[0].keycode == aa::AAK_NAVIGATION && rec.e[0].down == 1 && rec.apps == 1 &&
              !strcmp(rec.appKey, "NAV"));
        pv.data = k0;
        kk.onMessage(pv);
        CHECK(rec.n == 2 && rec.e[1].down == 0 && rec.idrives == 1);  // NAV went to the phone
        kk.setPhoneToIdrive(true);                                    // call: COM is iDrive's call screen
        pv.data = kCom;
        kk.onMessage(pv);
        CHECK(rec.n == 2 && rec.locals == 2 && !strcmp(rec.localKey, "COM") && rec.idrives == 2);
        pv.data = k0;
        kk.onMessage(pv);
        kk.setPhoneToIdrive(false);
        pv.data = kCom;
        kk.onMessage(pv);
        CHECK(rec.n == 3 && rec.e[2].keycode == aa::AAK_TEL && rec.apps == 2);
        pv.data = k0;
        kk.onMessage(pv);
        // BACK goes to Android Auto and is reported too: iDrive may walk back to the screen NAV opened.
        uint8_t kBack[7] = {0, 1, 0, 0, 0, 0, 0};
        pv.data = kBack;
        kk.onMessage(pv);
        CHECK(rec.n == 5 && rec.e[4].keycode == aa::AAK_BACK && rec.e[4].down == 1 && rec.apps == 3 &&
              !strcmp(rec.appKey, "BACK"));
        pv.data = k0;
        kk.onMessage(pv);
        CHECK(rec.n == 6 && rec.e[5].down == 0 && rec.apps == 3);  // the release is not reported
        // A press that reached Android Auto gets its release, once, even if the picture left meanwhile.
        {
            const int beforeHold = rec.n, appsBefore = rec.apps, idrivesBefore = rec.idrives;
            pv.data = kNav;
            kk.onMessage(pv);
            CHECK(rec.n == beforeHold + 1 && rec.e[beforeHold].down == 1);
            kk.setOwned(false);  // camera, popup or menu takes the screen while NAV is held
            kk.pollTurnForTest();
            CHECK(rec.n == beforeHold + 2 && rec.e[beforeHold + 1].down == 0 &&
                  rec.e[beforeHold + 1].keycode == aa::AAK_NAVIGATION);
            kk.pollTurnForTest();
            pv.data = k0;
            kk.onMessage(pv);  // the real release: already sent
            CHECK(rec.n == beforeHold + 2 && rec.idrives == idrivesBefore);
            pv.data = kNav;
            kk.onMessage(pv);  // a press while iDrive owns the screen: its release does not go to AA either
            CHECK(rec.idrives == idrivesBefore + 1);  // iDrive's menus took it
            pv.data = k0;
            kk.onMessage(pv);
            CHECK(rec.n == beforeHold + 2 && rec.idrives == idrivesBefore + 1);
            kk.setOwned(true);
            rec.n = beforeHold;  // the recorder keeps 16 events
            rec.apps = appsBefore;
        }
        {
            const int beforeHold = rec.n, appsBefore = rec.apps;
            pv.data = kNav;
            kk.onMessage(pv);
            CHECK(rec.n == beforeHold + 1);
            kk.attachForTest(evo::INPUT_FORWARD, nullptr, nullptr);
            pv.data = k0;
            kk.onMessage(pv);  // the callback is gone when the held key is released
            kk.attachForTest(evo::INPUT_FORWARD, &Rec::ev, &rec);
            kk.setOwned(false);
            kk.pollTurnForTest();
            CHECK(rec.n == beforeHold + 1);  // no stale release after reattaching
            kk.setOwned(true);
            rec.n = beforeHold;
            rec.apps = appsBefore;
        }
        // COM held when a call starts: its press went to Android Auto, so its release goes there too instead of
        // iDrive's call screen, or the phone keeps the key down. A COM pressed during the call stays iDrive's.
        {
            const int beforeCall = rec.n, appsBefore = rec.apps, localsBefore = rec.locals;
            pv.data = kCom;
            kk.onMessage(pv);
            CHECK(rec.n == beforeCall + 1 && rec.e[beforeCall].keycode == aa::AAK_TEL && rec.e[beforeCall].down == 1);
            kk.setPhoneToIdrive(true);  // the call starts while COM is held
            pv.data = k0;
            kk.onMessage(pv);
            CHECK(rec.n == beforeCall + 2 && rec.e[beforeCall + 1].keycode == aa::AAK_TEL &&
                  rec.e[beforeCall + 1].down == 0 && rec.locals == localsBefore);
            kk.setOwned(false);
            kk.pollTurnForTest();  // nothing is left held: no second release when the picture goes
            CHECK(rec.n == beforeCall + 2);
            kk.setOwned(true);
            pv.data = kCom;
            kk.onMessage(pv);
            pv.data = k0;
            kk.onMessage(pv);
            CHECK(rec.n == beforeCall + 2 && rec.locals == localsBefore + 1 && !strcmp(rec.localKey, "COM"));
            kk.setPhoneToIdrive(false);
            rec.n = beforeCall;
            rec.apps = appsBefore;
            rec.locals = localsBefore;
        }
        // While the BMW navigation guides, iDrive's map key stays with iDrive (its map, as iDrive keeps it from
        // CarPlay): MAP on a G controller, whose NAV still opens Android Auto's navigation. A MAP held when the
        // guidance starts is released to Android Auto, where its press went. Otherwise MAP opens Android Auto's
        // navigation.
        {
            const int before = rec.n, appsBefore = rec.apps, localsBefore = rec.locals;
            uint8_t kMap[7] = {0, 0, 0, 0, 0, 0, 1};
            pv.data = kMap;
            kk.onMessage(pv);
            pv.data = k0;
            kk.onMessage(pv);
            CHECK(rec.n == before + 2 && rec.e[before].keycode == aa::AAK_NAVIGATION && rec.e[before].down == 1 &&
                  rec.apps == appsBefore + 1 && !strcmp(rec.appKey, "MAP") && rec.locals == localsBefore);
            kk.setMapToIdrive(true);
            pv.data = kMap;
            kk.onMessage(pv);
            pv.data = k0;
            kk.onMessage(pv);
            CHECK(rec.n == before + 2 && rec.apps == appsBefore + 1 && rec.locals == localsBefore + 1 &&
                  !strcmp(rec.localKey, "MAP"));
            pv.data = kNav;
            kk.onMessage(pv);
            pv.data = k0;
            kk.onMessage(pv);
            CHECK(rec.n == before + 4 && rec.e[before + 2].keycode == aa::AAK_NAVIGATION &&
                  rec.apps == appsBefore + 2 && !strcmp(rec.appKey, "NAV") && rec.locals == localsBefore + 1);
            kk.setMapToIdrive(false);
            pv.data = kMap;
            kk.onMessage(pv);
            kk.setMapToIdrive(true);  // the guidance starts while MAP is held
            pv.data = k0;
            kk.onMessage(pv);
            CHECK(rec.n == before + 6 && rec.e[before + 4].down == 1 && rec.e[before + 5].down == 0 &&
                  rec.e[before + 5].keycode == aa::AAK_NAVIGATION && rec.locals == localsBefore + 1);
            kk.setMapToIdrive(false);  // it ended: MAP opens Android Auto's navigation again
            pv.data = kMap;
            kk.onMessage(pv);
            pv.data = k0;
            kk.onMessage(pv);
            CHECK(rec.n == before + 8 && rec.e[before + 6].keycode == aa::AAK_NAVIGATION &&
                  rec.e[before + 6].down == 1 && rec.locals == localsBefore + 1 && !strcmp(rec.appKey, "MAP"));
            rec.n = before;
            rec.apps = appsBefore;
            rec.locals = localsBefore;
        }
        // An F controller: iDrive's map key is its NAV (iDrive's code 17), left to iDrive the same way.
        {
            Rec fr;
            memset(&fr, 0, sizeof(fr));
            evo::EvoKnob kf;
            aa::ControllerCoding f = aa::defaultControllerCoding();
            f.known = true;
            f.gStyle = false;
            kf.setCoding(f);
            kf.attachForTest(evo::INPUT_FORWARD, &Rec::ev, &fr);
            kf.setOwned(true);
            kf.setHardKeyCallback(&Rec::local, &fr);
            kf.setAppKeyCallback(&Rec::app, &fr);
            kf.setMapToIdrive(true);
            pv.data = k0;
            kf.onMessage(pv);
            pv.data = kNav;
            kf.onMessage(pv);
            pv.data = k0;
            kf.onMessage(pv);
            CHECK(fr.n == 0 && fr.apps == 0 && fr.locals == 1 && !strcmp(fr.localKey, "NAV"));
            kf.setMapToIdrive(false);
            pv.data = kNav;
            kf.onMessage(pv);
            pv.data = k0;
            kf.onMessage(pv);
            CHECK(fr.n == 2 && fr.e[0].keycode == aa::AAK_NAVIGATION && fr.apps == 1 && fr.locals == 1);
        }
        // An ignored controller instance must not change the state retained for status 7 (no information).
        const int beforeForeign = rec.n;
        pv.inst = 5;
        pv.data = kNav;
        kk.onMessage(pv);
        pv.inst = 3;
        pv.data = noinf;
        kk.onMessage(pv);
        CHECK(rec.n == beforeForeign);
        pv.data = k0;
        kk.onMessage(pv);
        // Steering wheel phone button 15.02.400: 1 pressed / 0 released / 3 no information -> AA phone app.
        evo::VmostMsgView tv;
        tv.addr = 0x0100;
        tv.fblock = 0x15;
        tv.inst = 0x02;
        tv.fkt = 0x400;
        tv.op = 0xC;
        tv.len = 1;
        uint8_t t1[1] = {1}, t0[1] = {0}, t3[1] = {3};
        tv.data = t1;
        CHECK(evo::decodeTelephoneButton(tv) == 1);
        tv.data = t0;
        CHECK(evo::decodeTelephoneButton(tv) == 0);
        tv.data = t3;
        CHECK(evo::decodeTelephoneButton(tv) == -1);
        tv.fkt = 0x401;
        tv.data = t1;
        CHECK(evo::decodeTelephoneButton(tv) == -1);
        tv.fkt = 0x400;
        const int before = rec.n;
        tv.data = t1;
        kk.onMessage(tv);
        tv.data = t3;
        kk.onMessage(tv);
        tv.data = t1;
        kk.onMessage(tv);  // one press
        CHECK(rec.n == before + 2 && rec.e[before].keycode == aa::AAK_TEL && rec.e[before].down == 1 &&
              rec.e[before + 1].down == 0 && rec.apps == 4 && !strcmp(rec.appKey, "WHEEL_PHONE"));
        tv.data = t0;
        kk.onMessage(tv);
        // Voice button 15.02.512 (same status byte): stays with iDrive, nothing reaches Android Auto.
        evo::VmostMsgView pt = tv;
        pt.fkt = 0x512;
        {
            const int b0 = rec.n;
            uint8_t p1[1] = {1}, p0[1] = {0};
            pt.data = p1;
            kk.onMessage(pt);
            pt.data = p0;
            kk.onMessage(pt);
            CHECK(rec.n == b0);
        }
        const int beforeHidden = rec.n;
        kk.setOwned(false);
        tv.data = t1;
        kk.onMessage(tv);
        CHECK(rec.n == beforeHidden);  // AA not on screen: iDrive's
        tv.data = t0;
        kk.onMessage(tv);
        // Track rocker 15.02.511: one byte read in 0..3, 0 released, 1 down, 2 up, 3 no information.
        evo::VmostMsgView sv = tv;
        sv.fkt = 0x511;
        uint8_t st[5][1] = {{0}, {1}, {2}, {3}, {4}};
        for (int v = 0; v < 5; ++v) {
            sv.data = st[v];
            CHECK(evo::decodeSearchSwitch(sv) == (v < 4 ? v : -1));
        }
        sv.data = st[2];
        sv.op = 0x1;
        CHECK(evo::decodeSearchSwitch(sv) == -1);
        sv.op = 0xC;
        sv.inst = 0x0C;
        CHECK(evo::decodeSearchSwitch(sv) == -1);
        sv.inst = 0x02;
        sv.fkt = 0x512;
        CHECK(evo::decodeSearchSwitch(sv) == -1);
        sv.fkt = 0x511;
        sv.len = 0;
        CHECK(evo::decodeSearchSwitch(sv) == -1);
        sv.len = 1;
        CHECK(evo::decodeSearchSwitch(sv) == 2 && evo::decodeTelephoneButton(sv) == -1);
        // Through EvoKnob, Android Auto hidden: with no track keys (the box unticked) the rocker stays with iDrive.
        const int beforeRocker = rec.n;
        sv.data = st[2];
        kk.onMessage(sv);
        sv.data = st[0];
        kk.onMessage(sv);
        CHECK(rec.n == beforeRocker);
        // With them, while the car does not play the phone's music (Bluetooth, the route given back or lost): nothing.
        kk.setTrackKeys(&musicPlays, nullptr);
        g_musicPlays = false;
        sv.data = st[2];
        kk.onMessage(sv);
        sv.data = st[0];
        kk.onMessage(sv);
        CHECK(rec.n == beforeRocker);
        // While it plays: up, then released, is the next track; down the previous one; each a press and a release.
        g_musicPlays = true;
        sv.data = st[2];
        kk.onMessage(sv);
        CHECK(rec.n == beforeRocker);  // nothing at the push: iDrive skips at the release
        sv.data = st[0];
        kk.onMessage(sv);
        CHECK(rec.n == beforeRocker + 2 && rec.e[beforeRocker].keycode == aa::AAK_MEDIA_NEXT &&
              rec.e[beforeRocker].down == 1 && rec.e[beforeRocker + 1].keycode == aa::AAK_MEDIA_NEXT &&
              rec.e[beforeRocker + 1].down == 0);
        sv.data = st[1];
        kk.onMessage(sv);
        sv.data = st[0];
        kk.onMessage(sv);
        CHECK(rec.n == beforeRocker + 4 && rec.e[beforeRocker + 2].keycode == aa::AAK_MEDIA_PREVIOUS);
        kk.setTrackKeys(nullptr, nullptr);
        // With the track keys, the log tells what the wheel sends: the rocker's statuses, an error to a read, its
        // other functions (not volume, not phone), and why a key was held back; each capped per run.
        {
            Rec wr;
            memset(&wr, 0, sizeof(wr));
            evo::EvoKnob kw;
            kw.attachForTest(evo::INPUT_FORWARD, &Rec::ev, &wr);
            kw.setOwned(true);
            char path[] = "/tmp/entry-evo-wheel-XXXXXX";
            const int fd = mkstemp(path);
            CHECK(fd >= 0);
            fflush(stdout);
            const int console = dup(STDOUT_FILENO);
            CHECK(console >= 0 && dup2(fd, STDOUT_FILENO) >= 0);
            evo::VmostMsgView wv = sv;
            uint8_t err[1] = {0x03}, other[5] = {1, 2, 3, 4, 5};
            sv.data = st[2];
            kw.onMessage(sv);  // track keys off: nothing logged
            kw.setTrackKeys(&musicPlays, nullptr);
            g_musicPlays = false;
            kw.onMessage(sv);
            sv.data = st[0];
            kw.onMessage(sv);
            wv.op = 0xF;
            wv.data = err;
            kw.onMessage(wv);
            wv.op = 0xC;
            wv.fkt = 0x514;
            wv.len = 5;
            wv.data = other;
            kw.onMessage(wv);
            wv.fkt = 0x401;
            wv.len = 1;
            kw.onMessage(wv);  // volume: not an other function
            uint8_t steps[1] = {0x7F};
            wv.fkt = 0xC30;
            wv.data = steps;
            for (int i = 0; i < 40; ++i) {
                kw.onMessage(wv);  // the thumbwheel at rest: not logged, nor counted
            }
            steps[0] = 0x7E;
            kw.onMessage(wv);
            wv.data = other;
            wv.fkt = 0x511;
            wv.inst = 0x0C;
            kw.onMessage(wv);  // centre console: not the wheel
            // The centre console's skip buttons 15.0C.C07: their statuses and an error, capped at 12; nothing else
            // of the centre console.
            wv.fkt = 0xC07;
            wv.data = st[2];
            kw.onMessage(wv);
            wv.op = 0xF;
            wv.data = err;
            kw.onMessage(wv);
            wv.op = 0xC;
            for (int i = 0; i < 20; ++i) {
                wv.data = st[i % 2];
                kw.onMessage(wv);
            }
            wv.fkt = 0xC05;
            kw.onMessage(wv);
            for (int i = 0; i < 40; ++i) {
                sv.data = st[i % 2 ? 0 : 2];
                kw.onMessage(sv);
            }
            fflush(stdout);
            dup2(console, STDOUT_FILENO);
            close(console);
            std::string all;
            char buf[512];
            ssize_t got;
            lseek(fd, 0, SEEK_SET);
            while ((got = read(fd, buf, sizeof(buf))) > 0) {
                all.append(buf, static_cast<size_t>(got));
            }
            close(fd);
            unlink(path);
            size_t statuses = 0, unsent = 0;
            for (size_t at = 0; (at = all.find("track rocker: status", at)) != std::string::npos; ++at) {
                ++statuses;
            }
            for (size_t at = 0; (at = all.find("not sent, the phone's music", at)) != std::string::npos; ++at) {
                ++unsent;
            }
            CHECK(all.find("track rocker: status 2 (up), op 0xc") != std::string::npos);
            CHECK(all.find("track rocker: status 0 (released), op 0xc") != std::string::npos);
            CHECK(all.find("track rocker: WHEEL_NEXT not sent, the phone's music is not on the car's sound route") !=
                  std::string::npos);
            CHECK(all.find("steering wheel 15.02 function 0x511: error 0x03 from the car") != std::string::npos);
            CHECK(all.find("steering wheel 15.02 function 0x514: op 0xc, 5 byte(s): 01 02 03 04\n") !=
                  std::string::npos);
            CHECK(all.find("function 0x401") == std::string::npos && all.find("-> AA") == std::string::npos);
            CHECK(countOf(all, "function 0xc30") == 1 &&
                  all.find("function 0xc30: op 0xc, 1 byte(s): 7e\n") != std::string::npos);
            CHECK(statuses == 16 && unsent == 16 && wr.n == 0);
            CHECK(countOf(all, "centre console skip buttons 15.0c function 0xc07: status 2 (right), op 0xc\n") == 1);
            CHECK(countOf(all, "centre console skip buttons 15.0c function 0xc07: error 3 (-), op 0xf\n") == 1);
            CHECK(countOf(all, "centre console skip buttons") == 12 && all.find("0xc05") == std::string::npos);
            kw.setTrackKeys(nullptr, nullptr);
            g_musicPlays = true;
            puts(
                "PASS steering wheel log with the track keys: rocker statuses, errors, other functions, keys held "
                "back, capped");
        }
        // The steering wheel's voice key ("voice" from the app's hook): the phone's Assistant, a
        // press and a release of SEARCH, while the input goes to Android Auto and no call runs.
        {
            Rec vr;
            memset(&vr, 0, sizeof(vr));
            evo::EvoKnob kv;
            kv.attachForTest(evo::INPUT_FORWARD, &Rec::ev, &vr);
            kv.voiceKey();
            CHECK(vr.n == 2 && vr.e[0].keycode == aa::AAK_SEARCH && vr.e[0].down == 1 &&
                  vr.e[1].keycode == aa::AAK_SEARCH && vr.e[1].down == 0);
            kv.setPhoneToIdrive(true);  // a call: the phone's keys are iDrive's
            kv.voiceKey();
            CHECK(vr.n == 2);
            kv.setPhoneToIdrive(false);
            kv.attachForTest(evo::INPUT_OBSERVE, &Rec::ev, &vr);  // input not forwarded
            kv.voiceKey();
            CHECK(vr.n == 2);
        }
        // The thumbwheel 15.02.C30 and C31, which a MINI's track buttons send too: iDrive's, also while the phone's
        // music plays. The statuses of an X2 F39's log: turns both ways in iDrive's track selection, then the press
        // that confirms. The phone gets one key, iDrive's decision, 8 ms after the release in that log.
        {
            const uint8_t turns[] = {0xFF, 0x7E, 0x7E, 0x80, 0x7E, 0x80, 0x80, 0x7E, 0x7F}, press[] = {3, 0, 1, 0};
            g_musicPlays = true;
            for (int part = 0; part < 2; ++part) {
                Rec tr;
                memset(&tr, 0, sizeof(tr));
                evo::EvoKnob kt;
                kt.attachForTest(evo::INPUT_FORWARD, &Rec::ev, &tr);
                kt.setOwned(true);
                kt.setTrackKeys(&musicPlays, nullptr);
                evo::VmostMsgView wv = sv;
                wv.fkt = part ? 0xC31 : 0xC30;
                wv.len = 1;
                for (size_t i = 0; i < (part ? sizeof(press) : sizeof(turns)); ++i) {
                    wv.data = (part ? press : turns) + i;
                    kt.onMessage(wv);
                }
                CHECK(tr.n == 0);
                kt.idriveSkip(true);
                CHECK(tr.n == 2 && tr.e[0].keycode == aa::AAK_MEDIA_NEXT && tr.e[0].down == 1 &&
                      tr.e[1].keycode == aa::AAK_MEDIA_NEXT && tr.e[1].down == 0);
                kt.setTrackKeys(nullptr, nullptr);
            }
            puts(
                "PASS thumbwheel: iDrive's own, one key for the track chosen in its selection, none for a turn or a "
                "press");
        }
        // In a car whose BMW CarPlay is not activated, iDrive opens no such selection: one track per turn, on the
        // rocker's terms, the statuses as the reference car sent them (7d, 7f, 7e, 7f for one turn); left to iDrive
        // after its phone button and during a call.
        {
            Rec tr;
            memset(&tr, 0, sizeof(tr));
            evo::EvoKnob kt;
            kt.attachForTest(evo::INPUT_FORWARD, &Rec::ev, &tr);
            kt.setOwned(false);  // iDrive's screen shows, the phone's music plays
            evo::VmostMsgView wv = sv;
            uint8_t v = 0;
            wv.data = &v;
            wv.len = 1;
            const auto status = [&](uint16_t fkt, uint8_t value) {
                wv.fkt = fkt;
                v = value;
                kt.onMessage(wv);
            };
            const uint8_t turn[] = {0x7F, 0x7D, 0x7F, 0x7E, 0x7F};
            g_musicPlays = true;
            for (uint8_t b : turn) {
                status(0xC30, b);
            }
            CHECK(tr.n == 0);  // the box unticked
            kt.setTrackKeys(&musicPlays, nullptr, true);
            g_musicPlays = false;
            for (uint8_t b : turn) {
                status(0xC30, b);
            }
            CHECK(tr.n == 0);  // Bluetooth audio: iDrive skips there
            g_musicPlays = true;
            usleep((evo::Thumbwheel::kStillMs + 50) * 1000);
            for (uint8_t b : turn) {
                status(0xC30, b);
            }
            CHECK(tr.n == 2 && tr.e[0].keycode == aa::AAK_MEDIA_NEXT && tr.e[0].down == 1 &&
                  tr.e[1].keycode == aa::AAK_MEDIA_NEXT && tr.e[1].down == 0);
            kt.idriveSkip(true);  // iDrive's decision for the same turn: one key; for another: the wheel goes on
            CHECK(tr.n == 2);
            kt.idriveSkip(false);
            CHECK(tr.n == 4);
            usleep((evo::Thumbwheel::kStillMs + 350) * 1000);
            status(0xC30, 0x80);
            CHECK(tr.n == 6 && tr.e[4].keycode == aa::AAK_MEDIA_PREVIOUS);
            status(0xC31, 1);  // pressed by the turn itself: the music plays on
            status(0xC31, 0);
            CHECK(tr.n == 6);
            usleep((evo::Thumbwheel::kStillMs + 50) * 1000);
            status(0xC31, 1);  // alone: pause or play, at the release
            CHECK(tr.n == 6);
            status(0xC31, 0);
            CHECK(tr.n == 8 && tr.e[6].keycode == aa::AAK_MEDIA_PLAY_PAUSE && tr.e[6].down == 1 &&
                  tr.e[7].keycode == aa::AAK_MEDIA_PLAY_PAUSE && tr.e[7].down == 0);
            g_musicPlays = false;  // Bluetooth audio: iDrive's
            status(0xC31, 1);
            status(0xC31, 0);
            CHECK(tr.n == 8);
            g_musicPlays = true;
            kt.setPhoneToIdrive(true);  // a call: accept or refuse on the cluster
            status(0xC30, 0x7E);
            status(0xC31, 1);
            status(0xC31, 0);
            CHECK(tr.n == 8);
            kt.setTrackKeys(nullptr, nullptr);
            puts(
                "PASS thumbwheel without BMW's CarPlay: one track per turn and a press to pause or play while the car "
                "plays the phone's music, iDrive's during a call");
        }
        // iDrive's own skip decision ("skip next|prev" from the app's hook): on the rocker's terms, and
        // through the gate both share: the same press never sent twice, the rocker silent once iDrive's has sent one.
        {
            Rec ir;
            memset(&ir, 0, sizeof(ir));
            evo::EvoKnob ki;
            ki.attachForTest(evo::INPUT_FORWARD, &Rec::ev, &ir);
            ki.setOwned(true);
            char path[] = "/tmp/entry-evo-idrive-skip-XXXXXX";
            const int fd = mkstemp(path);
            CHECK(fd >= 0);
            fflush(stdout);
            const int console = dup(STDOUT_FILENO);
            CHECK(console >= 0 && dup2(fd, STDOUT_FILENO) >= 0);
            ki.idriveSkip(true);  // the track keys off (sound through Android Auto unticked): nothing
            ki.setTrackKeys(&musicPlays, nullptr);
            g_musicPlays = false;
            ki.idriveSkip(true);  // the phone's music not on the car's route: nothing
            CHECK(ir.n == 0);
            g_musicPlays = true;
            sv.data = st[0];
            ki.onMessage(sv);  // the rocker's first status: the read
            // The rocker first, then iDrive's decision for the same press: one key.
            sv.data = st[2];
            ki.onMessage(sv);
            sv.data = st[0];
            ki.onMessage(sv);
            CHECK(ir.n == 2 && ir.e[0].keycode == aa::AAK_MEDIA_NEXT);
            ki.idriveSkip(true);
            CHECK(ir.n == 2);
            // iDrive's decision for another key: a press and a release; from then on the rocker sends nothing.
            ki.idriveSkip(false);
            CHECK(ir.n == 4 && ir.e[2].keycode == aa::AAK_MEDIA_PREVIOUS && ir.e[2].down == 1 &&
                  ir.e[3].keycode == aa::AAK_MEDIA_PREVIOUS && ir.e[3].down == 0);
            for (int i = 0; i < 2; ++i) {
                sv.data = st[i ? 2 : 1];
                ki.onMessage(sv);
                sv.data = st[0];
                ki.onMessage(sv);
            }
            CHECK(ir.n == 4);
            ki.idriveSkip(true);  // iDrive's own presses: each sent
            CHECK(ir.n == 6 && ir.e[4].keycode == aa::AAK_MEDIA_NEXT && ir.e[5].down == 0);
            ki.attachForTest(evo::INPUT_OBSERVE, &Rec::ev, &ir);
            ki.idriveSkip(true);
            CHECK(ir.n == 6);
            ki.setTrackKeys(nullptr, nullptr);
            fflush(stdout);
            dup2(console, STDOUT_FILENO);
            close(console);
            std::string all;
            char buf[512];
            ssize_t got;
            lseek(fd, 0, SEEK_SET);
            while ((got = read(fd, buf, sizeof(buf))) > 0) {
                all.append(buf, static_cast<size_t>(got));
            }
            close(fd);
            unlink(path);
            CHECK(countOf(all, "iDrive's skip: IDRIVE_NEXT not sent, sound through Android Auto is off\n") == 1);
            CHECK(countOf(all,
                          "iDrive's skip: IDRIVE_NEXT not sent, the phone's music is not on the car's sound "
                          "route\n") == 1);
            CHECK(countOf(all, "iDrive's skip: IDRIVE_NEXT not sent, the steering wheel sent it ") == 1);
            CHECK(countOf(all, "iDrive's skip: IDRIVE_NEXT not sent, input not forwarded to Android Auto\n") == 1);
            CHECK(countOf(all, "-> AA IDRIVE_PREVIOUS code=") == 1 && countOf(all, "-> AA IDRIVE_NEXT code=") == 1);
            CHECK(countOf(all, "(iDrive's own skip decision)\n") == 2);
            CHECK(countOf(all, "-> AA WHEEL_NEXT code=") == 1 && countOf(all, "-> AA WHEEL_PREVIOUS") == 0);
            CHECK(countOf(all,
                          "track rocker: WHEEL_PREVIOUS not sent, nor any rocker key from now on: iDrive's own "
                          "skip decision reaches the phone (this run)\n") == 1);
            CHECK(countOf(all, "nor any rocker key") == 1);
            puts(
                "PASS iDrive's own skip decision: on the rocker's terms, one key per press with the rocker, the rocker "
                "silent after it");
        }
    }
    // The track rocker as iDrive's skip service reads it: the key at the release, the way it was pushed; nothing after
    // a long push (iDrive seeks), after "no information", for a repeated status, or for the first status (a read).
    {
        evo::TrackRocker r;
        CHECK(r.status(0, 50) == 0);  // the read at the start: released
        CHECK(r.status(2, 100) == 0 && r.status(0, 300) == aa::AAK_MEDIA_NEXT);
        CHECK(r.status(1, 1000) == 0 && r.status(0, 1999) == aa::AAK_MEDIA_PREVIOUS);
        CHECK(r.status(2, 5000) == 0 && r.status(0, 5000 + evo::TrackRocker::kLongPressMs) == 0);  // held: no skip
        CHECK(r.status(1, 7000) == 0 && r.status(2, 7100) == 0 && r.status(0, 7200) == aa::AAK_MEDIA_NEXT);
        CHECK(r.status(2, 8000) == 0 && r.status(3, 8050) == 0 && r.status(0, 8100) == 0);     // no information
        CHECK(r.status(2, 10000) == 0 && r.status(2, 10900) == 0 && r.status(0, 11000) == 0);  // a repeat: still held
        CHECK(r.status(0, 11100) == 0 && r.status(-1, 11200) == 0);
        CHECK(r.status(2, 0xFFFFFF00u) == 0 && r.status(0, 0x10) == aa::AAK_MEDIA_NEXT);  // the clock wraps
        puts("PASS track rocker: next or previous at the release, nothing held 1 s, after no information or a repeat");
        // Its last release, short or long, for the log of CarPlay's answers; none before the first push.
        evo::TrackRocker q;
        uint32_t at = 7;
        CHECK(!q.lastRelease(&at) && at == 7);
        CHECK(q.status(0, 50) == 0 && !q.lastRelease(&at));
        CHECK(q.status(1, 100) == 0 && !q.lastRelease(&at));
        CHECK(q.status(0, 300) == aa::AAK_MEDIA_PREVIOUS && q.lastRelease(&at) && at == 300);
        CHECK(q.status(2, 1000) == 0 && q.status(0, 3000) == 0 && q.lastRelease(&at) && at == 3000);  // held long
        CHECK(q.status(2, 4000) == 0 && q.status(3, 4100) == 0 && q.status(0, 4200) == 0 && q.lastRelease(&at) &&
              at == 3000);  // a push cancelled by "no information": not a release
        CHECK(q.lastRelease(nullptr));
        puts("PASS track rocker: its last release kept, short or long, not after no information");
    }
    // Volume level, AudioMaster 20.00.C08 Status [PosX, PosY, value, min, max], the Get the car refuses, and the
    // Notification.Set iDrive asks for it with.
    {
        evo::VmostMsgView lv;
        evo::VolumeLevel level = {0, 0, 0};
        uint8_t ok[5] = {0x01, 0x00, 17, 0, 40}, top[5] = {1, 0, 40, 0, 40}, over[5] = {1, 0, 41, 0, 40},
                flat[5] = {1, 0, 0, 0, 0};
        lv.addr = 0x0100;
        lv.fblock = 0x20;
        lv.inst = 0x00;
        lv.fkt = 0xC08;
        lv.op = 0xC;
        lv.len = 5;
        lv.data = ok;
        CHECK(evo::decodeVolumeLevel(lv, level) && level.value == 17 && level.min == 0 && level.max == 40);
        lv.data = top;
        CHECK(evo::decodeVolumeLevel(lv, level) && level.value == 40);
        lv.data = over;
        CHECK(!evo::decodeVolumeLevel(lv, level));  // above max
        lv.data = flat;
        CHECK(!evo::decodeVolumeLevel(lv, level));  // no range
        lv.data = ok;
        lv.len = 4;
        CHECK(!evo::decodeVolumeLevel(lv, level));  // cut short
        lv.len = 5;
        lv.op = 0xF;
        CHECK(!evo::decodeVolumeLevel(lv, level));  // error answer, e.g. to our Get
        lv.op = 0xC;
        lv.fkt = 0xC09;
        CHECK(!evo::decodeVolumeLevel(lv, level));
        lv.fkt = 0xC08;
        // The whole array (PosX 0): its first record, the front display's. Another display's record is not ours.
        uint8_t whole[8] = {0x00, 0x00, 21, 0, 40, 9, 0, 40}, second[5] = {0x02, 0x00, 9, 0, 40},
                column[5] = {0x01, 0x01, 9, 0, 40};
        lv.data = whole;
        lv.len = 8;
        CHECK(evo::decodeVolumeLevel(lv, level) && level.value == 21);
        lv.len = 5;
        lv.data = second;
        CHECK(!evo::decodeVolumeLevel(lv, level));
        lv.data = column;
        CHECK(!evo::decodeVolumeLevel(lv, level));
        lv.data = ok;
        static const uint8_t record[2] = {0x01, 0x00};
        evo::VmostMsgOut lg;
        evo::buildVmostGet(lg, 0x20, 0x00, 0xC08, record, 2);
        CHECK(lg.op == 1 && lg.len == 2 && lg.data == record && lg.fblock == 0x20 && lg.fkt == 0xC08);
        // Through the knob: the callback gets the level, whoever owns the screen.
        struct LevelSink {
            unsigned n, last;
            static void cb(const evo::VolumeLevel& l, void* u) {
                LevelSink* s = static_cast<LevelSink*>(u);
                ++s->n;
                s->last = l.value;
            }
        } sink = {0, 0};
        evo::EvoKnob lk;
        lk.setVolumeLevelCallback(LevelSink::cb, &sink);
        lk.onMessage(lv);
        CHECK(sink.n == 1 && sink.last == 17);
        lv.op = 0xF;
        lk.onMessage(lv);
        CHECK(sink.n == 1);
        // The car's answer to that read on every car (#288): error 0x03, three times; and an error to a Notification.
        uint8_t notAvailable[1] = {0x03};
        lv.data = notAvailable;
        lv.len = 1;
        for (int i = 0; i < 3; ++i) {
            lk.onMessage(lv);
        }
        lv.fkt = evo::kMostFktNotification;
        lk.onMessage(lv);
        CHECK(sink.n == 1);
        lv.fkt = 0xC08;
        lv.op = 0xC;
        lv.len = 5;
        lv.data = ok;
        // How iDrive asks for it instead: Notification.Set (fkt 0x001), SetFunction, this unit's address, 0xC08.
        uint8_t ns[5] = {0, 0, 0, 0, 0};
        evo::VmostMsgOut ln;
        evo::buildVmostNotificationSet(ln, 0x20, 0x00, 0x0100, 0xC08, ns);
        CHECK(ln.addr == 0xFFFF && ln.fblock == 0x20 && ln.inst == 0x00 && ln.fkt == 0x001 && ln.op == 0 &&
              ln.len == 5 && ln.data == ns);
        CHECK(ns[0] == 1 && ns[1] == 0x01 && ns[2] == 0x00 && ns[3] == 0x0C && ns[4] == 0x08);
        evo::buildVmostNotificationSet(ln, 0x20, 0x00, 0x0A42, 0xC08, ns);
        CHECK(ns[1] == 0x0A && ns[2] == 0x42);
        // Only a device's own address can take the Status messages.
        CHECK(evo::isMostNodeAddress(0x0100) && evo::isMostNodeAddress(0x0101) && evo::isMostNodeAddress(0x0500));
        CHECK(!evo::isMostNodeAddress(0x0000) && !evo::isMostNodeAddress(0xFFFF) && !evo::isMostNodeAddress(0x03C8) &&
              !evo::isMostNodeAddress(0x0300) && !evo::isMostNodeAddress(0x03FF));
    }
    // The Notification.Set sent again as iDrive's proxies do: 16 s without the level, then 32 s, three in all; the
    // level's Status ends it; the millisecond clock may wrap.
    {
        const uint32_t starts[] = {1000u, 0xFFFFF000u};
        for (size_t k = 0; k < sizeof(starts) / sizeof(starts[0]); ++k) {
            const uint32_t t = starts[k];
            evo::NotificationRetry r;
            CHECK(!r.due(t) && !r.due(t + 100000) && r.sends() == 0);  // nothing sent yet: nothing to send again
            r.sent(t);
            CHECK(!r.due(t + 15999) && r.due(t + 16000));
            r.sent(t + 16000);
            CHECK(!r.due(t + 16000 + 31999) && r.due(t + 16000 + 32000));
            r.sent(t + 48000);
            CHECK(r.sends() == 3 && !r.due(t + 48000 + 64000) && !r.due(t + 48000 + 1000000));
            evo::NotificationRetry answered;
            answered.sent(t);
            answered.answered();
            CHECK(answered.over() && !answered.due(t + 16000) && !answered.due(t + 100000));
        }
        puts("PASS volume level: asked as iDrive asks for it, again after 16 then 32 s, three times at most (#288)");
    }
    // Volume buttons (HmiMain3D CDevVolumeControl): CECenterStack 15.0C.C01 [AudioVolume, Steps],
    // ControlElementsMFL 15.02.401 [UWord, AudioVolume, Steps]; AudioVolume 1/2 = a step, 0/3 = nothing.
    {
        evo::VmostMsgView vv;
        unsigned st = 99;
        uint8_t cs1[2] = {1, 2}, cs2[2] = {2, 1}, cs0[2] = {0, 0}, cs3[2] = {3, 1}, mfl[4] = {0x00, 0x10, 2, 1};
        vv.addr = 0x0100;
        vv.fblock = 0x15;
        vv.inst = 0x0C;
        vv.fkt = 0xC01;
        vv.op = 0xC;
        vv.len = 2;
        vv.data = cs1;
        CHECK(evo::decodeVolumeButton(vv, &st) == 1 && st == 2);
        vv.data = cs2;
        CHECK(evo::decodeVolumeButton(vv, &st) == 1 && st == 1);
        vv.data = cs0;
        CHECK(evo::decodeVolumeButton(vv, &st) == 0);
        vv.data = cs3;
        CHECK(evo::decodeVolumeButton(vv, &st) == 0);
        vv.data = cs1;
        vv.op = 0xF;  // error, not status
        CHECK(evo::decodeVolumeButton(vv, &st) == 0);
        vv.op = 0xC;
        vv.fblock = 0xE5;
        CHECK(evo::decodeVolumeButton(vv, &st) == 0);
        vv.fblock = 0x15;
        vv.inst = 0x02;
        vv.fkt = 0x401;
        vv.len = 4;
        vv.data = mfl;
        CHECK(evo::decodeVolumeButton(vv, &st) == 1 && st == 1);
        vv.len = 2;
        CHECK(evo::decodeVolumeButton(vv, &st) == 0);  // short MFL frame
        // The audio knob's push button, CECenterStack 15.0C.C04 [EPushButton]: 1 pressed, 0 released.
        {
            uint8_t pressed[1] = {1}, released[1] = {0};
            evo::VmostMsgView ab = vv;
            ab.inst = 0x0C;
            ab.fkt = 0xC04;
            ab.len = 1;
            ab.data = pressed;
            CHECK(evo::decodeAudioButton(ab) == 1 && evo::decodeVolumeButton(ab, &st) == 0);
            ab.data = released;
            CHECK(evo::decodeAudioButton(ab) == 0);
            ab.data = pressed;
            ab.inst = 0x02;
            CHECK(evo::decodeAudioButton(ab) == 0);  // the steering wheel's instance
            ab.inst = 0x0C;
            ab.op = 0xF;
            CHECK(evo::decodeAudioButton(ab) == 0);
            ab.op = 0xC;
            struct Presses {
                static void cb(void* u) { ++*static_cast<unsigned*>(u); }
            };
            unsigned presses = 0;
            evo::EvoKnob kb;
            kb.setAudioButtonCallback(Presses::cb, &presses);
            kb.onMessage(ab);
            ab.data = released;
            kb.onMessage(ab);
            CHECK(presses == 1);
        }
        struct Count {
            static void cb(unsigned s, void* u) { *static_cast<unsigned*>(u) += s; }
        };
        unsigned total = 0;
        evo::EvoKnob kv;
        kv.setVolumeCallback(&Count::cb, &total);
        vv.len = 4;
        kv.onMessage(vv);
        vv.inst = 0x0C;
        vv.fkt = 0xC01;
        vv.len = 2;
        vv.data = cs1;
        kv.onMessage(vv);
        vv.data = cs0;
        kv.onMessage(vv);
        CHECK(total == 3);  // 1 (wheel) + 2 (knob), the idle frame ignored
    }
    {  // Older controller protocol (instance 0x01, other BMW models): knob, centre push, tilt, hard key.
        aa::CcsDecoder d;
        aa::CcsEvent ev[8];
        const uint8_t base[7] = {0x01, 0x1D, 0x21, 0x00, 0x10, 0x1E, 0x00};
        assert(d.feed(0xE5, 0x01, 0xC10, 0xC, base, 7, ev, 8) == 0);  // the first position only sets the base
        const uint8_t detent[7] = {0x01, 0x1D, 0x22, 0x00, 0x11, 0x1E, 0x00};
        assert(d.feed(0xE5, 0x01, 0xC10, 0xC, detent, 7, ev, 8) == 1 && ev[0].kind == 2 && ev[0].delta == 1);
        const uint8_t notConfigured[7] = {0x01, 0x1D, 0xFF, 0x00, 0x12, 0x1E, 0x00};
        assert(d.feed(0xE5, 0x01, 0xC10, 0xC, notConfigured, 7, ev, 8) == 0);
        const uint8_t push[7] = {0x01, 0x1D, 0x23, 0x01, 0x00, 0x1E, 0x01};
        assert(d.feed(0xE5, 0x01, 0xC20, 0xC, push, 7, ev, 8) == 1 && ev[0].keycode == aa::AAK_DPAD_CENTER &&
               ev[0].down);
        const uint8_t tilt[7] = {0x01, 0x1D, 0x24, 0x01, 0x01, 0x1D, 0x00};
        assert(d.feed(0xE5, 0x01, 0xC20, 0xC, tilt, 7, ev, 8) == 1 && ev[0].keycode == aa::AAK_DPAD_UP && ev[0].down);
        const uint8_t menu[7] = {0x01, 0x1D, 0x25, 0x01, 0x00, 0x00, 0x01};
        assert(d.feed(0xE5, 0x01, 0xC20, 0xC, menu, 7, ev, 8) == 1 && ev[0].keycode == aa::AAK_HOME && ev[0].down);
        assert(d.feed(0xE5, 0x03, 0xC10, 0xC, detent, 7, ev, 8) == 0);  // not on the CCS35up instance
    }
    {  // CCS35up: the G20 answers the first read of C46 with a record that says nothing. No press, no base.
        aa::CcsDecoder d;
        aa::CcsEvent ev[8];
        const uint8_t none[8] = {0xFF, 0xFF, 0xFF, 0x0F, 0x0F, 0x03, 0x03, 0xFF};
        CHECK(d.feed(0xE5, 0x03, 0xC46, 0xC, none, 8, ev, 8) == 0);
        const uint8_t first[8] = {0x00, 0x7F, 0xFF, 0x00, 0x00, 0x00, 0x00, 0xFF};
        CHECK(d.feed(0xE5, 0x03, 0xC46, 0xC, first, 8, ev, 8) == 0);  // the base; no release, nothing was pressed
        const uint8_t right[8] = {0x01, 0x80, 0x00, 0x00, 0x00, 0x00, 0x00, 0xFF};
        CHECK(d.feed(0xE5, 0x03, 0xC46, 0xC, right, 8, ev, 8) == 1 && ev[0].kind == 2 &&
              ev[0].keycode == aa::AAK_ROTARY_CONTROLLER && ev[0].delta == 1);  // was -32768
        const uint8_t left[8] = {0x02, 0x7F, 0xFF, 0x00, 0x00, 0x00, 0x00, 0xFF};
        CHECK(d.feed(0xE5, 0x03, 0xC46, 0xC, left, 8, ev, 8) == 1 && ev[0].kind == 2 && ev[0].delta == -1);
        // Pushed and tilted left, then values that say nothing: the record as a whole, then push and tilt alone.
        const uint8_t held[8] = {0x03, 0x7F, 0xFF, 0x01, 0x0A, 0x00, 0x00, 0xFF};
        CHECK(d.feed(0xE5, 0x03, 0xC46, 0xC, held, 8, ev, 8) == 2 && ev[0].keycode == aa::AAK_DPAD_LEFT && ev[0].down &&
              ev[1].keycode == aa::AAK_DPAD_CENTER && ev[1].down);
        CHECK(d.feed(0xE5, 0x03, 0xC46, 0xC, none, 8, ev, 8) == 0);
        const uint8_t unknown[8] = {0x04, 0x7F, 0xFF, 0x0F, 0x0F, 0x00, 0x00, 0xFF};
        CHECK(d.feed(0xE5, 0x03, 0xC46, 0xC, unknown, 8, ev, 8) == 0);
        const uint8_t released[8] = {0x05, 0x80, 0x00, 0x00, 0x00, 0x00, 0x00, 0xFF};  // the base was kept
        CHECK(d.feed(0xE5, 0x03, 0xC46, 0xC, released, 8, ev, 8) == 3 && ev[0].kind == 2 && ev[0].delta == 1 &&
              ev[1].keycode == aa::AAK_DPAD_LEFT && !ev[1].down && ev[2].keycode == aa::AAK_DPAD_CENTER && !ev[2].down);
        // The reader, Android Auto on screen, as in the car's log: the reply, the first record, one notch.
        struct Got {
            static void ev(const aa::CcsEvent& e, void* u) {
                Got* g = static_cast<Got*>(u);
                if (g->n < 8) {
                    g->e[g->n++] = e;
                }
            }
            aa::CcsEvent e[8];
            int n;
        } got;
        memset(&got, 0, sizeof(got));
        evo::EvoKnob k;
        k.attachForTest(evo::INPUT_FORWARD, &Got::ev, &got);
        k.setOwned(true);
        evo::VmostMsgView v;
        v.addr = 0x0100;
        v.fblock = 0xE5;
        v.inst = 0x03;
        v.fkt = 0xC46;
        v.op = 0xC;
        v.len = 8;
        v.data = none;
        k.onMessage(v);
        CHECK(got.n == 0 && k.protocol() == aa::CcsProtocol::kCcs35up);  // it still tells the protocol
        v.data = first;
        k.onMessage(v);
        v.data = right;
        k.onMessage(v);
        CHECK(got.n == 1 && got.e[0].kind == 2 && got.e[0].keycode == aa::AAK_ROTARY_CONTROLLER && got.e[0].delta == 1);
    }
    {  // Which protocol is read: the older one only on a car whose controller is silent on CCS35up.
        using aa::CcsProtocol;
        CcsProtocol never;
        CHECK(!never.olderDue(60000) && never.kind() == CcsProtocol::kUnknown);  // nothing was read yet
        CcsProtocol g20;  // answers its reads at once: never asked for the older functions
        g20.ccs35upAsked(1000);
        CHECK(g20.accept(0x03, 0xC46) && g20.kind() == CcsProtocol::kCcs35up);
        CHECK(!g20.olderDue(1000 + CcsProtocol::kSilenceMs) && !g20.olderDue(600000));
        CHECK(!g20.accept(0x01, 0xC10) && !g20.accept(0x01, 0xC20) && g20.accept(0x03, 0xC4F));
        CHECK(g20.accept(0x01, 0xC30));  // a function of neither protocol is not judged
        CcsProtocol i3;                  // silent on CCS35up: asked once, then kept on the older protocol
        i3.ccs35upAsked(0xFFFFFF00u);    // the clock wraps while waiting
        CHECK(i3.accept(0x01, 0xC30) && i3.kind() == CcsProtocol::kUnknown);
        CHECK(!i3.olderDue(0xFFFFFF00u + CcsProtocol::kSilenceMs - 1));
        CHECK(i3.olderDue(0xFFFFFF00u + CcsProtocol::kSilenceMs) && !i3.olderDue(5000));
        CHECK(i3.accept(0x01, 0xC10) && i3.kind() == CcsProtocol::kOlder && !i3.accept(0x03, 0xC46));
        CHECK(CcsProtocol::of(0x03, 0xC10) == CcsProtocol::kUnknown &&
              CcsProtocol::of(0x01, 0xC46) == CcsProtocol::kUnknown);

        // Through EvoKnob: the older controller's knob and BACK reach Android Auto, a later CCS35up message does not.
        struct Got {
            static void ev(const aa::CcsEvent& e, void* u) {
                Got* g = static_cast<Got*>(u);
                if (g->n < 8) {
                    g->e[g->n++] = e;
                }
            }
            aa::CcsEvent e[8];
            int n;
        } got;
        memset(&got, 0, sizeof(got));
        evo::EvoKnob old;
        old.attachForTest(evo::INPUT_FORWARD, &Got::ev, &got);
        old.setOwned(true);
        evo::VmostMsgView ov;
        ov.addr = 0x0100;
        ov.fblock = 0xE5;
        ov.inst = 0x01;
        ov.op = 0xC;
        const uint8_t other[4] = {0x01, 0x1D, 0x06, 0x00};  // the i3's only E5 message before the fix
        ov.fkt = 0xC30;
        ov.len = 4;
        ov.data = other;
        old.onMessage(ov);
        CHECK(got.n == 0 && old.protocol() == CcsProtocol::kUnknown);
        const uint8_t base[7] = {0x01, 0x1D, 0x21, 0x00, 0x10, 0x1E, 0x00};
        const uint8_t detent[7] = {0x01, 0x1D, 0x22, 0x00, 0x11, 0x1E, 0x00};
        ov.fkt = 0xC10;
        ov.len = 7;
        ov.data = base;
        old.onMessage(ov);
        ov.data = detent;
        old.onMessage(ov);
        CHECK(old.protocol() == CcsProtocol::kOlder && got.n == 1 && got.e[0].kind == 2 && got.e[0].delta == 1);
        const uint8_t back[7] = {0x01, 0x1D, 0x23, 0x01, 0x00, 0x00, 0x02};
        ov.fkt = 0xC20;
        ov.data = back;
        old.onMessage(ov);
        CHECK(got.n == 2 && got.e[1].keycode == aa::AAK_BACK && got.e[1].down == 1);
        const uint8_t turned[8] = {0x0C, 0x80, 0x00, 0x00, 0x00, 0x00, 0x00, 0xFF};
        const uint8_t turnedOn[8] = {0x0D, 0x80, 0x01, 0x00, 0x00, 0x00, 0x00, 0xFF};
        ov.inst = 0x03;
        ov.fkt = 0xC46;
        ov.len = 8;
        ov.data = turned;
        old.onMessage(ov);
        ov.data = turnedOn;
        old.onMessage(ov);
        CHECK(got.n == 2);  // the other protocol is left out: one action, one event
    }
    {  // Which key each button is, from the car's coding, as iDrive reads it (controller_layout.hpp).
        using aa::ControllerCoding;
        const ControllerCoding g = aa::defaultControllerCoding();  // no coding file: the table used before
        CHECK(!g.known && g.gStyle);
        const unsigned bits[7] = {0x01, 0x02, 0x04, 0x08, 0x10, 0x20, 0x40};
        for (int i = 0; i < 7; ++i) {
            CHECK(aa::olderSensorSlot(bits[i], g) == i && aa::ccs35upByteSlot(i, g) == i);  // G: bit n = byte n
        }
        ControllerCoding f = g;  // F20 ZBE3 (#55): no G-style variant
        f.known = true;
        f.gStyle = false;
        CHECK(aa::olderSensorCode(0x08, f) == 5 && aa::olderSensorSlot(0x08, f) == aa::kSlotMedia);  // its media key
        CHECK(aa::olderSensorCode(0x40, f) == 6 && aa::olderSensorSlot(0x40, f) == aa::kSlotCom);
        CHECK(aa::olderSensorCode(0x20, f) == 17 && aa::olderSensorSlot(0x20, f) == aa::kSlotNav);  // F's NAV key
        CHECK(aa::olderSensorSlot(0x01, f) == aa::kSlotMenu && aa::olderSensorSlot(0x02, f) == aa::kSlotBack &&
              aa::olderSensorSlot(0x04, f) == aa::kSlotOptions && aa::olderSensorSlot(0x10, f) == aa::kSlotMedia);
        CHECK(aa::ccs35upByteSlot(3, f) == aa::kSlotMedia && aa::ccs35upByteSlot(5, f) == aa::kSlotNav &&
              aa::ccs35upByteSlot(6, f) == aa::kSlotCom);
        ControllerCoding f5141 = f;  // the F20 of #55 as it reported it (b80=0 5141=1 4e59=1 4f1e=0 5486=0 role=1):
        f5141.v5141 = true;          // its MEDIA (0x08) is iDrive's code 15, MEDIA for Android Auto; COM still COM
        f5141.v4f1e = f5141.v5486 = false;
        f5141.role = 1;
        CHECK(aa::olderSensorCode(0x08, f5141) == 15 && aa::olderSensorSlot(0x08, f5141) == aa::kSlotMedia);
        CHECK(aa::olderSensorSlot(0x40, f5141) == aa::kSlotCom && aa::olderSensorSlot(0x20, f5141) == aa::kNoSlot);
        ControllerCoding fNoTel = f;  // without 0x4E59, 0x40 is nothing on an F controller
        fNoTel.v4e59 = false;
        CHECK(aa::olderSensorSlot(0x40, fNoTel) == aa::kNoSlot);
        ControllerCoding gRole1 = g;  // G, role 1, without 0x4E59: 0x08 is iDrive's RADIO (5), MEDIA
        gRole1.v4e59 = false;
        gRole1.role = 1;
        CHECK(aa::olderSensorCode(0x08, gRole1) == 5 && aa::olderSensorSlot(0x08, gRole1) == aa::kSlotMedia);
        ControllerCoding noNav = g;  // neither 0x4F1E nor 0x5486: 0x20 is no key
        noNav.v4f1e = noNav.v5486 = false;
        CHECK(aa::olderSensorSlot(0x20, noNav) == aa::kNoSlot);
        CHECK(aa::olderSensorSlot(0x03, g) == aa::kNoSlot && aa::olderSensorSlot(0x80, g) == aa::kNoSlot);

        char line[96];
        aa::formatControllerCoding(f, line, sizeof(line));
        CHECK(!strcmp(line, "coding b80=0 5141=0 4e59=1 4f1e=1 5486=1 role=0"));
        ControllerCoding back = g;
        CHECK(aa::parseControllerCoding(line, back) && back.known && !back.gStyle && back.v4e59 && back.role == 0);
        CHECK(aa::parseControllerCoding("coding b80=1 5141=1 4e59=0 4f1e=0 5486=1 role=2\n", back) && back.gStyle &&
              back.v5141 && !back.v4e59 && !back.v4f1e && back.v5486 && back.role == 2);
        ControllerCoding kept = g;
        CHECK(!aa::parseControllerCoding("coding b80=2 5141=0 4e59=1 4f1e=1 5486=1 role=0", kept) && !kept.known);
        CHECK(!aa::parseControllerCoding("coding b80=1", kept) && !aa::parseControllerCoding(nullptr, kept));

        // The F20 own messages (#55), with its reported coding: MEDIA (0x08) is MEDIA, COM (0x40) is COM.
        aa::CcsDecoder d;
        evo::configureHardKeys(d);
        d.setCoding(f5141);  // the coding the F20 reported
        aa::CcsEvent ev[8];
        const uint8_t media[7] = {0x01, 0x1D, 0x3F, 0x01, 0x00, 0x00, 0x08};
        CHECK(d.feed(0xE5, 0x01, 0xC20, 0xC, media, 7, ev, 8) == 1 && ev[0].keycode == aa::AAK_MEDIA && ev[0].down &&
              !strcmp(ev[0].what, "MEDIA"));
        const uint8_t mediaUp[7] = {0x01, 0x1D, 0x40, 0x00, 0x00, 0x00, 0x08};
        CHECK(d.feed(0xE5, 0x01, 0xC20, 0xC, mediaUp, 7, ev, 8) == 1 && ev[0].keycode == aa::AAK_MEDIA && !ev[0].down);
        const uint8_t com[7] = {0x01, 0x1D, 0xF1, 0x01, 0x00, 0x00, 0x40};
        CHECK(d.feed(0xE5, 0x01, 0xC20, 0xC, com, 7, ev, 8) == 1 && ev[0].keycode == aa::AAK_TEL &&
              !strcmp(ev[0].what, "COM"));
        CHECK(d.sensorSlot(0x08) == aa::kSlotMedia && d.sensorSlot(0x40) == aa::kSlotCom);
        // A CCS35up on an F coding: byte 3 (iDrive's RADIO) is MEDIA, byte 6 COM, each with its own state.
        aa::CcsDecoder c;
        evo::configureHardKeys(c);
        c.setCoding(f);
        const uint8_t radio[7] = {0, 0, 0, 1, 0, 0, 0}, radioAndMedia[7] = {0, 0, 0, 1, 1, 0, 0}, none[7] = {0};
        CHECK(c.feed(0xE5, 0x03, 0xC47, 0xC, radio, 7, ev, 8) == 1 && ev[0].keycode == aa::AAK_MEDIA && ev[0].down);
        CHECK(c.feed(0xE5, 0x03, 0xC47, 0xC, radioAndMedia, 7, ev, 8) == 1 && ev[0].keycode == aa::AAK_MEDIA);
        CHECK(c.feed(0xE5, 0x03, 0xC47, 0xC, none, 7, ev, 8) == 2 && !ev[0].down && !ev[1].down);

        // Double MEDIA through EvoKnob on the F20: its media key (0x08) is seen, COM (0x40) cancels the gesture.
        struct Media {
            static void cb(unsigned state, void* u) {
                Media* m = static_cast<Media*>(u);
                if (m->n < 8) {
                    m->s[m->n++] = state;
                }
            }
            static void key(const aa::CcsEvent&, void*) {}
            unsigned s[8];
            int n;
        } seen;
        memset(&seen, 0, sizeof(seen));
        evo::EvoKnob f20;
        f20.attachForTest(evo::INPUT_FORWARD, &Media::key, &seen);
        f20.setCoding(f5141);
        f20.setMediaCallback(&Media::cb, &seen);
        evo::VmostMsgView mv;
        mv.addr = 0x0100;
        mv.fblock = 0xE5;
        mv.inst = 0x01;
        mv.fkt = 0xC20;
        mv.op = 0xC;
        mv.len = 7;
        mv.data = media;
        f20.onMessage(mv);
        mv.data = mediaUp;
        f20.onMessage(mv);
        // An edge-only protocol: released before the press, then pressed, then released.
        CHECK(seen.n == 3 && seen.s[0] == 0 && seen.s[1] == 1 && seen.s[2] == 0);
        const int before = seen.n;
        mv.data = com;
        f20.onMessage(mv);
        CHECK(seen.n > before && seen.s[seen.n - 1] == evo::MediaDoublePress::kOtherInput);
    }
    puts(
        "PASS ancienne molette BMW (C10/C20), lue seulement si la CCS35up reste muette, un seul protocole par voiture "
        "; "
        "entrees : IPv4/UDP de la copie, machine tactile (appui, glisse, "
        "relache, doublon, trame fragmentee, relache forcee, rien avant l'image, relache d'un doigt vu par le "
        "telephone apres le depart de l'image), message vMOST -> decodeur molette ; "
        "touches comme CarPlay (effleurement ignore, NAV/MEDIA/COM et bouton telephone du volant -> applis AA, COM a "
        "l iDrive pendant un appel, sauf le relache d'un COM appuye avant) ; touches selon le codage de la voiture, "
        "comme l iDrive (controleur G ou F, F20 ZBE3 #55, double MEDIA) ; boutons de volume console/volant decodes ; "
        "niveau du volume (20.00.C08) ; lecteur de la molette quand vmostd part (raccroche, lecture cassee, envoi "
        "rate, "
        "copies du compteur) : connexion lachee une seule fois, rien desenregistre");
    return 0;
}
