// Copyright (c) 2026 Jiraiya43
// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// CarPlay's source as iDrive sees it (platform/carplay_source.cpp) on a fake vMOST port: one copy and two reads at the
// first tick, nothing more; DeviceInfo2's record 0 read as iDrive reads it and logged once; TrackInformation's statuses
// and errors logged only while the phone's music is on the route, with the rocker's last release, capped; the copy
// given back at the end, not once the link is lost. The track's details (off unless the service shows them): sent as
// CARPLAY's CurrentAudioFileInfo status while the music is on the route, once per track, a second apart at most, again
// after CARPLAY's own replaced them, CARPLAY's own asked back when the music leaves, the session ends or the service
// stops; never a text in the log. The source ours where nobody answers: when it is taken and when never, the car's
// requests answered, and all of it given back at the stop.
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include <functional>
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
    FakePort() : sentAtRelease(0), refuseShadow(false), refuseStream(false), gone(false), ownBlock(false) {}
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
        return on && (refuseShadow || (refuseStream && fblock == 0xF3)) ? -1 : 0;
    }
    int registerBlock(uint8_t fblock, uint8_t inst, bool on) override {
        CHECK(fblock == C::kFblock && inst == C::kInstance);
        blocks.push_back(on);
        if (!on) {
            sentAtRelease = sent.size();
        }
        return ownBlock ? 0 : -1;
    }
    void pump(int) override {
        if (onPump) {
            onPump();
        }
    }
    bool linked() override { return !gone; }

    std::vector<Sent> sent;
    std::vector<unsigned> shadows;
    std::vector<bool> blocks;  // 24.70 registered (true), given back (false)
    size_t sentAtRelease;      // messages sent when 24.70 was given back
    std::function<void()> onPump;
    bool refuseShadow;
    bool refuseStream;  // the copy of F3.08 only
    bool gone;
    bool ownBlock;  // nobody owns 24.70: it can be registered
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

// The phone's track details on iDrive's CarPlay source.
evo::VmostMsgView statusOf(const Sent& s) {
    return view(s.fkt, s.op, s.data.data(), static_cast<uint16_t>(s.data.size()));
}
aa::MediaMetadata track(const char* title, const char* artist, const char* album) {
    aa::MediaMetadata m;
    m.title = title;
    m.artist = artist;
    m.album = album;
    return m;
}
bool isStatusOf(const Sent& s, const aa::MediaMetadata& m) {
    return s.addr == 0xFFFF && s.fblock == 0x24 && s.inst == 0x70 && s.fkt == 0xC9D && s.op == 0xC &&
           s.data == C::currentAudioFileInfo(m.title, m.artist, m.album, nullptr);
}
bool isAskBack(const Sent& s) {
    return s.addr == 0xFFFF && s.fblock == 0x24 && s.inst == 0x70 && s.fkt == 0xC9D && s.op == 1 && s.data.empty();
}

void trackDetails() {
    // Off by default: no read of 0xC9D, nothing kept, nothing sent.
    {
        evo::CarPlaySource off;
        FakePort port;
        off.setMusicQuery(&music, nullptr);
        g_music = true;
        const std::string log = logOf([&] {
            off.tick(1000, port);
            off.setTrack(track("SongOne", "SingerOne", "RecordOne"));
            off.tick(2000, port);
            off.tick(4000, port);
            const uint8_t foreign[] = {0x00, 0x01, 0x01, 0x2A, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00};
            off.onMessage(view(0xC9D, 0xC, foreign, sizeof(foreign)));
            off.sessionEnded();
            off.tick(6000, port);
            off.finish(port);
        });
        CHECK(port.sent.size() == 2 && countOf(log, "0xc9d") == 0);
    }
    evo::CarPlaySource src;
    FakePort port;
    src.setMusicQuery(&music, nullptr);
    src.showTrackDetails(true);
    const aa::MediaMetadata one = track("SongOne", "SingerOne", "RecordOne");
    const aa::MediaMetadata two = track("SongTwo", "", "RecordTwo");
    const uint8_t foreign[] = {0x00, 0x01, 0x01, 0x2A, 0x00, 0x00, 0x43, 0x00,
                               0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00};
    const uint8_t refused[] = {0x07};
    g_music = false;
    size_t n = 0;
    const std::string log = logOf([&] {
        src.tick(1000, port);  // the copy, 0x434, 0xCC8 and 0xC9D read
        CHECK(port.sent.size() == 3 && isAskBack(port.sent[2]));
        src.tick(1100, port);  // no track yet
        src.setTrack(one);
        src.tick(1200, port);  // the music not on the route
        CHECK(port.sent.size() == 3);
        g_music = true;
        src.tick(1300, port);
        CHECK(port.sent.size() == 4 && isStatusOf(port.sent[3], one));
        src.onMessage(statusOf(port.sent[3]));  // ours, handed back by vmostd: nothing to do
        src.tick(1400, port);
        CHECK(port.sent.size() == 4 && src.dueInMs(1400) == 1000);
        // A new track: at most one Status a second.
        src.setTrack(two);
        src.tick(1500, port);
        CHECK(port.sent.size() == 4);
        src.tick(2300, port);
        CHECK(port.sent.size() == 5 && isStatusOf(port.sent[4], two));
        // CARPLAY's own replaces ours: ours again a second after the last; 100 ms after it when that is later.
        src.onMessage(view(0xC9D, 0xC, foreign, sizeof(foreign)));
        CHECK(src.dueInMs(2350) == 0);
        src.tick(2350, port);
        CHECK(port.sent.size() == 5 && src.dueInMs(2350) == 950);
        src.tick(3300, port);
        CHECK(port.sent.size() == 6 && isStatusOf(port.sent[5], two));
        src.tick(9000, port);
        src.onMessage(view(0xC9D, 0xC, foreign, sizeof(foreign)));
        src.tick(9000, port);
        src.tick(9050, port);
        CHECK(port.sent.size() == 6);
        src.tick(9100, port);
        CHECK(port.sent.size() == 7 && isStatusOf(port.sent[6], two));
        // The music leaves the route: CARPLAY's own asked back once; back on the route, ours again.
        g_music = false;
        src.onMessage(view(0xC9D, 0xC, foreign, sizeof(foreign)));  // CARPLAY's own while the music is away: kept
        src.tick(9200, port);
        src.tick(9300, port);
        CHECK(port.sent.size() == 8 && isAskBack(port.sent[7]));
        g_music = true;
        src.tick(9400, port);
        CHECK(port.sent.size() == 8);  // a second after the last
        src.tick(10100, port);
        CHECK(port.sent.size() == 9 && isStatusOf(port.sent[8], two));
        // The session ends: CARPLAY's own asked back, nothing more until the next session's track.
        src.sessionEnded();
        src.tick(10200, port);
        src.tick(13000, port);
        CHECK(port.sent.size() == 10 && isAskBack(port.sent[9]));
        src.onMessage(view(0xC9D, 0xF, refused, sizeof(refused)));
        src.setTrack(one);
        src.tick(13100, port);
        CHECK(port.sent.size() == 11 && isStatusOf(port.sent[10], one));
        // Details with no text: nothing to show, ours stay until the music or the session goes.
        src.setTrack(track("", "", ""));
        src.tick(14200, port);
        CHECK(port.sent.size() == 11);
        // 60 tracks: one line each, 50 in all; CARPLAY's statuses, 5 lines in all.
        n = port.sent.size();
        for (int i = 0; i < 60; ++i) {
            src.setTrack(track(i % 2 ? "SongOne" : "SongTwo", "", ""));
            src.tick(20000 + 1000 * i, port);
            src.onMessage(view(0xC9D, 0xC, foreign, sizeof(foreign)));
        }
        // The service stops: CARPLAY's own asked back, then the copy given back.
        src.finish(port);
    });
    CHECK(port.sent.size() == n + 60 + 1 && isAskBack(port.sent.back()));
    CHECK(port.shadows.size() == 2 && port.shadows[1] == (0x24u << 16 | 0x70u << 8));
    CHECK(countOf(log,
                  "[CarPlay] the track's details on iDrive's CarPlay source: on; read (Get) 0xc9d sent "
                  "(0), shown while the phone's music is on the car's route") == 1);
    CHECK(
        countOf(log,
                "[CarPlay] track details sent to iDrive as CarPlay's (24.70 0xc9d status, 63 bytes): title, artist and "
                "album of 7, 9 and 9 characters\n") == 2);
    CHECK(countOf(log, "title, artist and album of 7, 0 and 9 characters") == 1);
    CHECK(countOf(log, "[CarPlay] track details sent") == 50);
    CHECK(countOf(log,
                  "[CarPlay] its track details (24.70 0xc9d status), 15 byte(s), position 1, result data 2a: they "
                  "replaced ours, sent again\n") == 3);
    CHECK(countOf(log, "result data 2a: ours kept (the music is not on the route)") == 1);
    CHECK(countOf(log, "[CarPlay] its track details (24.70 0xc9d): error 0x07") == 1);
    CHECK(countOf(log, "[CarPlay] its track details") == 5);
    CHECK(countOf(log,
                  "[CarPlay] CarPlay's own track details asked back (Get 24.70 0xc9d) sent (0): the music left the "
                  "car's route") == 1);
    CHECK(countOf(log, "asked back (Get 24.70 0xc9d) sent (0): the session ended") == 1);
    CHECK(countOf(log, "asked back (Get 24.70 0xc9d) sent (0): Android Auto stops") == 1);
    CHECK(log.find("Song") == std::string::npos && log.find("Singer") == std::string::npos &&
          log.find("Record") == std::string::npos);
    // The link lost: nothing asked back, nothing given back.
    evo::CarPlaySource lost;
    FakePort gone;
    lost.setMusicQuery(&music, nullptr);
    lost.showTrackDetails(true);
    logOf([&] {
        lost.tick(1000, gone);
        lost.setTrack(one);
        lost.tick(2000, gone);
    });
    CHECK(gone.sent.size() == 4);
    gone.gone = true;
    lost.connectionLost();
    lost.finish(gone);
    CHECK(gone.sent.size() == 4 && gone.shadows.size() == 1);
    puts(
        "PASS CarPlay's source, the track's details: off by default; while the music is on the route, once per track, "
        "a second apart, again after CARPLAY's own; CARPLAY's asked back; no text logged");
}

// A message of the stream manager (F3.08), an answer to a request for 24.70's channels.
evo::VmostMsgView stream(uint16_t fkt, uint32_t op, const std::vector<uint8_t>& data) {
    evo::VmostMsgView m = view(fkt, op, data.data(), static_cast<uint16_t>(data.size()));
    m.fblock = 0xF3;
    m.inst = 0x08;
    return m;
}
void request(evo::CarPlaySource& s, uint16_t fkt, uint32_t op, const std::vector<uint8_t>& data) {
    s.onMessage(view(fkt, op, data.data(), static_cast<uint16_t>(data.size())));
}
bool is(const Sent& s, uint8_t fblock, uint16_t fkt, uint32_t op, const std::vector<uint8_t>& data) {
    return s.fblock == fblock && s.inst == (fblock == 0xF3 ? 0x08 : 0x70) && s.fkt == fkt && s.op == op &&
           s.addr == (fblock == 0xF3 ? 0xFFFF : 0x0100) && s.data == data;
}
const std::vector<uint8_t> kTwo = {0x02};
const std::vector<uint8_t> kChannels = {0x24, 0x70, 0x02, 0x04, 0x3c, 0x3d, 0x3e, 0x3f};  // as an F20 answers
const std::vector<uint8_t> kGiven = {0x24, 0x70, 0x02, 0x3c, 0x3d, 0x3e, 0x3f};

// Nobody answers on 24.70: registered as ours past the first minute. What was sent before is forgotten.
void takeSource(evo::CarPlaySource& s, FakePort& port) {
    port.ownBlock = true;
    s.tick(100000, port);
    s.tick(102000, port);
    CHECK(evo::CarPlaySource::ownSourceRegistered(&s) && port.blocks == std::vector<bool>({true}));
    port.sent.clear();
}
// Source 2 allocated, its channels the stream manager's.
void allocateTwo(evo::CarPlaySource& s, FakePort& port, uint32_t nowMs) {
    request(s, 0x101, 0x2, kTwo);
    s.tick(nowMs, port);
    s.onMessage(stream(0x200, 0xC, kChannels));
    s.tick(nowMs + 10, port);
    CHECK(is(port.sent.back(), 0x24, 0x101, 0xC, {0x02, 0x00, 0x3c, 0x3d, 0x3e, 0x3f}));
    port.sent.clear();
}

// Whose source it is: the block tells, never a process. Taken only once silent since the reads and past the unit's
// first minute, tried once a run; never once anything came from it.
void whoseSource() {
    const unsigned copyOn = 0x247001u, copyOff = 0x247000u, streamOn = 0xF30801u, streamOff = 0xF30800u;
    const char* const again =
        "[CarPlay] copy of CarPlay's source 24.70: OK (0); read (Get) 0x434 sent (0), 0xcc8 sent (0); nobody answered "
        "there, not ours: ";
    {
        evo::CarPlaySource s;
        FakePort port;
        port.ownBlock = true;
        const std::string log = logOf([&] {
            s.tick(20000, port);
            s.tick(30000, port);
            s.tick(59999, port);
            CHECK(port.blocks.empty() && !evo::CarPlaySource::ownSourceRegistered(&s) &&
                  !evo::CarPlaySource::sourceAnswered(&s));
            s.tick(60000, port);
            s.tick(61000, port);
            s.finish(port);
        });
        CHECK(port.blocks == std::vector<bool>({true, false}));
        CHECK(port.shadows == std::vector<unsigned>({copyOn, copyOff, streamOn, streamOff}));
        CHECK(countOf(log,
                      "[CarPlay] copy of CarPlay's source 24.70: given back, nobody answered there: the source is ours "
                      "(0), with a copy of f3.08 (0)\n") == 1);
        CHECK(countOf(log, "\n") == 2);  // the first copy, then this
    }
    // Started later: the reads have 2 s to be answered.
    {
        evo::CarPlaySource s;
        FakePort port;
        port.ownBlock = true;
        logOf([&] {
            s.tick(100000, port);
            s.tick(101999, port);
            CHECK(port.blocks.empty());
            s.tick(102000, port);
            CHECK(port.blocks == std::vector<bool>({true}));
        });
    }
    // CARPLAY answers at the first look, a status or an error: never ours in that run, though it never speaks again
    // (CARPLAY stopped) and vmostd would allow it. A request is no answer.
    for (uint32_t op : {0xCu, 0xFu, 0x6u}) {
        evo::CarPlaySource s;
        FakePort port;
        port.ownBlock = true;
        logOf([&] {
            s.tick(20000, port);
            request(s, 0x434, op, {0x07});
            for (uint32_t at = 30000; at < 400000; at += 1000) {
                s.tick(at, port);
            }
        });
        CHECK(port.blocks.empty() == (op != 0x6) && evo::CarPlaySource::ownSourceRegistered(&s) == (op == 0x6) &&
              evo::CarPlaySource::sourceAnswered(&s) == (op != 0x6));
    }
    // The copy refused, so nothing read: silence says nothing.
    {
        evo::CarPlaySource s;
        FakePort port;
        port.ownBlock = port.refuseShadow = true;
        logOf([&] {
            s.tick(100000, port);
            s.tick(110000, port);
        });
        CHECK(port.blocks.empty());
    }
    // Another program owns it (vmostd refuses): tried once, the copy taken again.
    {
        evo::CarPlaySource s;
        FakePort port;
        s.showTrackDetails(true);
        const std::string log = logOf([&] {
            s.tick(100000, port);
            for (uint32_t at = 102000; at < 200000; at += 1000) {
                s.tick(at, port);
            }
        });
        CHECK(port.blocks == std::vector<bool>({true}) && !evo::CarPlaySource::ownSourceRegistered(&s));
        CHECK(port.shadows == std::vector<unsigned>({copyOn, copyOff, copyOn}));
        CHECK(countOf(log, (std::string(again) + "registration refused (-1)\n").c_str()) == 1);
        CHECK(countOf(log, "the track's details on iDrive's CarPlay source: on") == 1);
    }
    // No copy of the stream manager's messages: the source given back at once, the copy taken again.
    {
        evo::CarPlaySource s;
        FakePort port;
        port.ownBlock = port.refuseStream = true;
        const std::string log = logOf([&] {
            s.tick(100000, port);
            s.tick(102000, port);
            s.tick(110000, port);
            s.finish(port);
        });
        CHECK(port.blocks == std::vector<bool>({true, false}) && !evo::CarPlaySource::ownSourceRegistered(&s));
        CHECK(port.shadows == std::vector<unsigned>({copyOn, copyOff, streamOn, copyOn, copyOff}));
        CHECK(countOf(log, (std::string(again) + "copy of f3.08 refused (-1)\n").c_str()) == 1);
    }
    puts(
        "PASS CarPlay's source, whose it is: ours once nobody answered past the first minute, tried once; never once "
        "CARPLAY answered; given back without the stream manager's copy");
}

// The source ours: the car's requests for its music (as an F20 sends them) are answered.
void ownSource() {
    evo::CarPlaySource s;
    FakePort port;
    logOf([&] {
        takeSource(s, port);
        // RequestConnection for 0x315: yes.
        request(s, 0xCE5, 0x6, {0xa6, 0x01, 0xa5, 0xc1, 0x03, 0x15, 0x00});
        CHECK(s.dueInMs(103000) == 0);
        s.tick(103000, port);
        CHECK(port.sent.size() == 1 && is(port.sent[0], 0x24, 0xCE5, 0xD, {0xa6, 0x01, 0xa5, 0xc1, 0x01}));
        // Allocate source 2: its channels asked of the stream manager with a StartResult (0x2).
        request(s, 0x101, 0x2, kTwo);
        s.tick(103010, port);
        CHECK(port.sent.size() == 2 && is(port.sent[1], 0xF3, 0x200, 0x2, {0x24, 0x70, 0x02, 0x04}));
        // DeAllocate, or Allocate again, before its answer: busy, and the channels are not lost.
        request(s, 0x102, 0x2, kTwo);
        request(s, 0x101, 0x2, kTwo);
        s.tick(103020, port);
        CHECK(port.sent.size() == 4 && is(port.sent[2], 0x24, 0x102, 0xF, {0x40, 0x00}) &&
              is(port.sent[3], 0x24, 0x101, 0xF, {0x40, 0x00}));
        // The answer passed on to who asked.
        CHECK(s.wants(stream(0x200, 0xC, kChannels)));
        s.onMessage(stream(0x200, 0xC, kChannels));
        s.tick(103030, port);
        CHECK(port.sent.size() == 5 && is(port.sent[4], 0x24, 0x101, 0xC, {0x02, 0x00, 0x3c, 0x3d, 0x3e, 0x3f}));
        // SourceActivity: what was asked.
        request(s, 0x103, 0x2, {0x02, 0x02});
        s.tick(103040, port);
        CHECK(port.sent.size() == 6 && is(port.sent[5], 0x24, 0x103, 0xC, {0x02, 0x02}));
        // DeAllocate: the channels given back, a StartResult too; again before the answer: busy.
        request(s, 0x102, 0x2, kTwo);
        request(s, 0x102, 0x2, kTwo);
        s.tick(103050, port);
        CHECK(port.sent.size() == 8 && is(port.sent[6], 0xF3, 0x201, 0x2, kGiven) &&
              is(port.sent[7], 0x24, 0x102, 0xF, {0x40, 0x00}));
        s.onMessage(stream(0x201, 0xC, kGiven));
        s.tick(103060, port);
        CHECK(port.sent.size() == 9 && is(port.sent[8], 0x24, 0x102, 0xC, kTwo));
        // A request we do not serve, with a handle: ErrorAck (0x9).
        request(s, 0x777, 0x6, {0xa6, 0x01, 0x00});
        s.tick(103070, port);
        CHECK(port.sent.size() == 10 && port.sent[9].op == 0x9);
        // The stream manager never answers: the asker is told after 3 s, and may ask again.
        allocateTwo(s, port, 103080);
        request(s, 0x102, 0x2, kTwo);
        s.tick(103100, port);
        s.tick(106089, port);
        CHECK(port.sent.size() == 1);
        s.tick(106090, port);
        CHECK(port.sent.size() == 2 && is(port.sent[1], 0x24, 0x102, 0xC, kTwo));
        request(s, 0x101, 0x2, kTwo);
        s.tick(106110, port);
        s.tick(109110, port);
        CHECK(port.sent.size() == 4 && is(port.sent[3], 0x24, 0x101, 0xF, {0x40, 0x00}));
        // The first tick's copy is not taken again, nor the source registered twice.
        CHECK(port.blocks.size() == 1 && port.shadows.size() == 3);
    });
    puts("PASS CarPlay's source, ours: the car's requests answered, busy while the stream manager has not");
}

// Android Auto stops with the source ours.
void ownSourceStops() {
    // While another peer gives the routes back (EvoKnob::pump): answered without a tick.
    {
        evo::CarPlaySource s;
        FakePort port;
        logOf([&] {
            takeSource(s, port);
            allocateTwo(s, port, 103000);
            request(s, 0x102, 0x2, kTwo);
            s.answer(103100, port);
            CHECK(port.sent.size() == 1 && is(port.sent[0], 0xF3, 0x201, 0x2, kGiven));
            s.onMessage(stream(0x201, 0xC, kGiven));
            s.answer(103110, port);
            CHECK(port.sent.size() == 2 && is(port.sent[1], 0x24, 0x102, 0xC, kTwo));
        });
    }
    // The channels still held go back to the stream manager, the requests queued or arriving meanwhile are answered,
    // then the source is given back.
    {
        evo::CarPlaySource s;
        FakePort port;
        logOf([&] {
            takeSource(s, port);
            allocateTwo(s, port, 103000);
            request(s, 0x103, 0x2, {0x02, 0x00});  // queued
            unsigned pumps = 0;
            port.onPump = [&] {
                CHECK(port.blocks.size() == 1);
                if (++pumps == 1) {
                    CHECK(port.sent.size() == 2 && is(port.sent[0], 0x24, 0x103, 0xC, {0x02, 0x00}) &&
                          is(port.sent[1], 0xF3, 0x201, 0x2, kGiven));
                    request(s, 0x102, 0x2, kTwo);    // arriving: told once the stream manager answered
                    request(s, 0x101, 0x2, {0x04});  // no channels taken any more
                } else if (pumps == 2) {
                    CHECK(port.sent.size() == 3 && is(port.sent[2], 0x24, 0x101, 0xF, {0x40, 0x00}));
                    s.onMessage(stream(0x201, 0xC, kGiven));
                }
            };
            s.finish(port);
            CHECK(pumps == 2 && port.sent.size() == 4 && is(port.sent[3], 0x24, 0x102, 0xC, kTwo));
            CHECK(port.blocks == std::vector<bool>({true, false}) && port.sentAtRelease == 4);
            CHECK(port.shadows.back() == 0xF30800u && !evo::CarPlaySource::ownSourceRegistered(&s));
        });
    }
    // Channels being allocated at the stop: given back once they are.
    {
        evo::CarPlaySource s;
        FakePort port;
        logOf([&] {
            takeSource(s, port);
            request(s, 0x101, 0x2, kTwo);
            unsigned pumps = 0;
            port.onPump = [&] {
                if (++pumps == 1) {
                    s.onMessage(stream(0x200, 0xC, kChannels));
                } else if (pumps == 2) {
                    CHECK(is(port.sent.back(), 0xF3, 0x201, 0x2, kGiven));
                    s.onMessage(stream(0x201, 0xC, kGiven));
                }
            };
            s.finish(port);
            CHECK(pumps == 2 && port.sentAtRelease == port.sent.size());
        });
    }
    // Nothing held: what arrived is still read and answered.
    {
        evo::CarPlaySource s;
        FakePort port;
        logOf([&] {
            takeSource(s, port);
            unsigned pumps = 0;
            port.onPump = [&] {
                ++pumps;
                request(s, 0x103, 0x2, {0x02, 0x00});
            };
            s.finish(port);
            CHECK(pumps == 1 && port.sentAtRelease == 1 && is(port.sent[0], 0x24, 0x103, 0xC, {0x02, 0x00}));
        });
    }
    // A stream manager that never answers holds the stop a second, the asker told all the same.
    {
        evo::CarPlaySource s;
        FakePort port;
        logOf([&] {
            takeSource(s, port);
            allocateTwo(s, port, 103000);
            request(s, 0x102, 0x2, kTwo);
            port.onPump = [] { usleep(20000); };
            const uint32_t start = evo::monoMs();
            s.finish(port);
            const uint32_t took = evo::monoMs() - start;
            CHECK(took >= 1000 && took < 2500 && port.blocks == std::vector<bool>({true, false}));
            CHECK(port.sentAtRelease == 2 && is(port.sent[1], 0x24, 0x102, 0xC, kTwo));
        });
    }
    // The connection lost: nothing is sent nor given back, and the source is no longer ours.
    {
        evo::CarPlaySource s;
        FakePort port;
        logOf([&] {
            takeSource(s, port);
            allocateTwo(s, port, 103000);
            request(s, 0x103, 0x2, {0x02, 0x00});
            port.gone = true;
            const size_t shadows = port.shadows.size();
            s.connectionLost();
            CHECK(!evo::CarPlaySource::ownSourceRegistered(&s) && !s.wants(stream(0x200, 0xC, kChannels)));
            port.gone = false;  // whatever the port would still take
            s.answer(103100, port);
            s.finish(port);
            CHECK(port.sent.empty() && port.blocks.size() == 1 && port.shadows.size() == shadows);
        });
    }
    // The connection gone in the middle of the stop: not waited for, the source not given back on it.
    {
        evo::CarPlaySource s;
        FakePort port;
        logOf([&] {
            takeSource(s, port);
            allocateTwo(s, port, 103000);
            unsigned pumps = 0;
            port.onPump = [&] {
                ++pumps;
                port.gone = true;
            };
            s.finish(port);
            CHECK(pumps == 1 && port.blocks.size() == 1 && !evo::CarPlaySource::ownSourceRegistered(&s));
        });
    }
    puts(
        "PASS CarPlay's source, ours, at the stop: the last requests answered, the channels back to the stream "
        "manager, "
        "then the source; nothing once the connection is lost");
}

}  // namespace

int main() {
    deviceRecord();
    firstTick();
    logs();
    trackDetails();
    whoseSource();
    ownSource();
    ownSourceStops();
    return 0;
}
