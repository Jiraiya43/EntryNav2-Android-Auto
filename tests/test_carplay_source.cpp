// Copyright (c) 2026 Jiraiya43
// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// CarPlay's source as iDrive sees it (platform/carplay_source.cpp) on a fake vMOST port: one copy and two reads at the
// first tick, nothing more; DeviceInfo2's record 0 read as iDrive reads it and logged once; TrackInformation's statuses
// and errors logged only while the phone's music is on the route, with the rocker's last release, capped; the copy
// given back at the end, not once the link is lost.
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include <string>
#include <vector>

#include "carplay_source.hpp"
#include "evo_log.hpp"

#define CHECK(c)                                                 \
    do {                                                         \
        if (!(c)) {                                              \
            fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #c); \
            _exit(1);                                            \
        }                                                        \
    } while (0)

namespace {

namespace C = evo::carplay;

struct Sent {
    uint16_t addr;
    uint8_t fblock, inst;
    uint16_t fkt;
    uint32_t op;
    std::vector<uint8_t> data;
};

class FakePort : public evo::VmostPort {
public:
    FakePort() : refuseShadow(false), gone(false) {}
    int send(evo::VmostMsgOut& m) override {
        if (gone) {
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
        shadows.push_back(static_cast<unsigned>(fblock << 16 | inst << 8 | (on ? 1 : 0)));
        return on && refuseShadow ? -1 : 0;
    }
    void pump(int) override {}
    bool linked() override { return !gone; }

    std::vector<Sent> sent;
    std::vector<unsigned> shadows;
    bool refuseShadow;
    bool gone;
};

bool g_music = false;
bool music(void*) {
    return g_music;
}
bool g_released = false;
uint32_t g_releasedAt = 0;
bool release(void*, uint32_t* at) {
    if (g_released) {
        *at = g_releasedAt;
    }
    return g_released;
}

evo::VmostMsgView view(uint16_t fkt, uint32_t op, const uint8_t* data, uint16_t len) {
    evo::VmostMsgView m;
    m.addr = 0x0100;
    m.fblock = C::kFblock;
    m.inst = C::kInstance;
    m.fkt = fkt;
    m.op = op;
    m.len = len;
    m.data = data;
    return m;
}

// The service's log lines written while fn runs.
template <typename Fn>
std::string logOf(Fn fn) {
    char path[] = "/tmp/test-carplay-source-XXXXXX";
    const int fd = mkstemp(path);
    CHECK(fd >= 0);
    fflush(stdout);
    const int console = dup(1);
    CHECK(console >= 0 && dup2(fd, 1) >= 0);
    fn();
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
    return all;
}

size_t countOf(const std::string& s, const char* part) {
    size_t n = 0;
    for (size_t at = s.find(part); at != std::string::npos; at = s.find(part, at + 1)) {
        ++n;
    }
    return n;
}

// DeviceInfo2's record 0 as iDrive reads it, and the way iDrive skips for it.
void deviceRecord() {
    const uint8_t iphone[] = {0x00, 0x00, 0x01, 0x00, 0x02, 0x08, 0x00, 0x00};
    C::DeviceRecord r;
    CHECK(C::readDeviceRecord(iphone, sizeof(iphone), r) && r.number == 1 && r.status == 0 && r.cls == 2 &&
          r.type == 8 && C::iap2Skips(r));
    const uint8_t first[] = {0x01, 0x00, 0x01, 0x01, 0x02, 0x08};
    CHECK(C::readDeviceRecord(first, sizeof(first), r) && C::iap2Skips(r));
    const uint8_t none[] = {0x00, 0x00};
    CHECK(!C::readDeviceRecord(none, sizeof(none), r) && !C::readDeviceRecord(nullptr, 6, r));
    const uint8_t later[] = {0x02, 0x00, 0x01, 0x01, 0x02, 0x08};
    CHECK(!C::readDeviceRecord(later, sizeof(later), r));  // another record than the first
    for (unsigned cls = 0; cls < 256; ++cls) {
        const uint8_t rec[] = {0x00, 0x00, 0x01, 0x00, static_cast<uint8_t>(cls), 0x08};
        CHECK(C::readDeviceRecord(rec, sizeof(rec), r));
        CHECK(C::iap2Skips(r) == (cls != 0 && cls != 1 && cls != 0xFF));
    }
    const uint8_t usb[] = {0x00, 0x00, 0x01, 0x00, 0x02, 0x07};
    CHECK(C::readDeviceRecord(usb, sizeof(usb), r) && !C::iap2Skips(r));
    puts("PASS CarPlay's device record: record 0 read as iDrive reads it, iAP2 only for a valid class and type 8");
}

// The first tick: one copy of 0x24/0x70 and one read each of 0x434 and 0xCC8 [00 00], to the address vmostd
// resolves; nothing at the next ticks; the copy given back at the end.
void firstTick() {
    evo::CarPlaySource src;
    FakePort port;
    CHECK(src.dueInMs(1000) == 0);
    const std::string log = logOf([&] {
        src.tick(1000, port);
        src.tick(1100, port);
        src.tick(5000, port);
    });
    CHECK(port.shadows.size() == 1 && port.shadows[0] == (0x24u << 16 | 0x70u << 8 | 1u));
    CHECK(port.sent.size() == 2);
    CHECK(port.sent[0].addr == 0xFFFF && port.sent[0].fblock == 0x24 && port.sent[0].inst == 0x70 &&
          port.sent[0].fkt == 0x434 && port.sent[0].op == 1 && port.sent[0].data.empty());
    CHECK(port.sent[1].fkt == 0xCC8 && port.sent[1].op == 1 && port.sent[1].data == std::vector<uint8_t>(2, 0x00));
    CHECK(src.dueInMs(6000) == 1000);
    CHECK(countOf(log, "[CarPlay] copy of CarPlay's source 24.70: OK (0); read (Get) 0x434 sent (0), 0xcc8 sent (0)") ==
          1);
    src.finish(port);
    CHECK(port.shadows.size() == 2 && port.shadows[1] == (0x24u << 16 | 0x70u << 8));
    CHECK(port.sent.size() == 2);

    // The copy refused: no read, nothing given back.
    evo::CarPlaySource refused;
    FakePort no;
    no.refuseShadow = true;
    const std::string r = logOf([&] { refused.tick(1000, no); });
    CHECK(no.sent.empty() && countOf(r, "24.70: refused (-1); read (Get) 0x434 not sent (-1), 0xcc8 not sent (-1)"));
    refused.finish(no);
    CHECK(no.shadows.size() == 1);

    // The link lost: nothing given back at the end.
    evo::CarPlaySource lost;
    FakePort gone;
    logOf([&] { lost.tick(1000, gone); });
    gone.gone = true;
    lost.connectionLost();
    lost.finish(gone);
    CHECK(gone.shadows.size() == 1);
    puts("PASS CarPlay's source: one copy and two reads at the start, the copy given back, not once the link is lost");
}

// Only 0x24/0x70 is the peer's; DeviceInfo2 logged once; TrackInformation only while the music is on the route, with
// the rocker's last release, 20 lines a run.
void logs() {
    evo::CarPlaySource src;
    src.setMusicQuery(&music, nullptr);
    src.setRockerRelease(&release, nullptr);
    CHECK(src.wants(view(0x434, 0xC, nullptr, 0)));
    evo::VmostMsgView other = view(0x434, 0xC, nullptr, 0);
    other.inst = 0x71;
    CHECK(!src.wants(other));
    other.inst = 0x70;
    other.fblock = 0x25;
    CHECK(!src.wants(other));

    const uint8_t record[] = {0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00};
    const uint8_t tracks[] = {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x09};
    const uint8_t err[] = {0x07};
    g_music = false;
    g_released = false;
    const std::string log = logOf([&] {
        src.onMessage(view(0xCC8, 0x1, record, sizeof(record)));  // a request: not CARPLAY's word
        src.onMessage(view(0xCC8, 0xC, record, sizeof(record)));
        src.onMessage(view(0xCC8, 0xC, record, sizeof(record)));  // once only
        src.onMessage(view(0x434, 0xC, tracks, sizeof(tracks)));  // the music not on the route: nothing
        g_music = true;
        src.onMessage(view(0x434, 0xC, tracks, sizeof(tracks)));
        g_released = true;
        g_releasedAt = evo::monoMs() - 40;
        src.onMessage(view(0x434, 0xF, err, sizeof(err)));
        src.onMessage(view(0x434, 0x3, tracks, 4));  // an Increment: never seen on a copy, never logged
        for (int i = 0; i < 40; ++i) {
            src.onMessage(view(0x434, 0xC, tracks, sizeof(tracks)));
        }
    });
    CHECK(countOf(log,
                  "its device record (24.70 0xcc8): class 0, type 0, status 0: iDrive's skips go to CARPLAY as "
                  "TrackInformation 0x434 increment and decrement") == 1);
    CHECK(countOf(log,
                  "TrackInformation 24.70 0x434: status, 9 byte(s): 00 00 00 00 00 00 00 00, no rocker release "
                  "yet") == 1);
    CHECK(countOf(log, "TrackInformation 24.70 0x434: error, 1 byte(s): 07, ") == 1);
    CHECK(countOf(log, " ms after the rocker's last release") == 19);
    CHECK(countOf(log, "TrackInformation 24.70 0x434:") == 20);

    // An iPhone's record: iAP2; an empty array; an error to the read.
    const uint8_t iphone[] = {0x00, 0x00, 0x01, 0x01, 0x02, 0x08, 0x00, 0x00};
    const uint8_t empty[] = {0x00, 0x00};
    const uint8_t refused[] = {0x02, 0x01};
    evo::CarPlaySource a, b, c;
    const std::string l = logOf([&] {
        a.onMessage(view(0xCC8, 0xC, iphone, sizeof(iphone)));
        b.onMessage(view(0xCC8, 0xC, empty, sizeof(empty)));
        c.onMessage(view(0xCC8, 0xF, refused, sizeof(refused)));
    });
    CHECK(countOf(l,
                  "class 2, type 8, status 1: iDrive's skips go to CARPLAY as iAP2PlaybackControl 0xce0 (no answer)") ==
          1);
    CHECK(countOf(l,
                  "its device record (24.70 0xcc8): none (2 byte(s)): iDrive's skips go to CARPLAY as "
                  "TrackInformation 0x434 increment and decrement") == 1);
    CHECK(countOf(l, "its device record (24.70 0xcc8): error 0x02 to the read") == 1);
    puts("PASS CarPlay's source log: its device record once, TrackInformation while the music plays, capped at 20");
}

}  // namespace

int main() {
    deviceRecord();
    firstTick();
    logs();
    return 0;
}
