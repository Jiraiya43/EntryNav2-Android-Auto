// Copyright (c) 2026 Jiraiya43
// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// platform/audio_routes.hpp: the car's routes for sound through Android Auto, asked, kept, lost and given back, with
// the requests checked byte for byte against the layout read in the car's system (BuildHighSyncConnection 0x053 and
// RemoveHighSyncConnection 0x054: StartResultAck, [handle][connection]; HighSyncConnectionTableExt 0xC03: Get
// [PosX 0][PosY 0], Status [PosX][PosY] then {connection u16, status u8}). Every turn also checks that once what is
// due has been taken, nothing is due at the same moment (the controller reader would spin on poll(..., 0)).
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <algorithm>
#include <initializer_list>
#include <string>
#include <vector>

#include "../platform/audio_routes.hpp"

#define CHECK(x)                                                \
    do {                                                        \
        if (!(x)) {                                             \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); \
            exit(1);                                            \
        }                                                       \
    } while (0)

namespace {

using evo::audio::AudioRoutes;
using evo::audio::RouteRequest;
namespace A = evo::audio;

// FM and Bluetooth audio are entertainment sources (class 1 in libhmiaudio); 0x058 is the BMW navigation's own prompt
// (class 4), 0x0C4 a source of class 11: neither is a source the music's route replaces.
const uint16_t kFm = 0x001, kBtAudio = 0x0C7, kNavOwn = 0x058, kOther = 0x0C4;

// A whole table as the ConnectionMaster sends it: PosX 0, PosY 0, then each connection with status 1.
std::vector<uint8_t> table(std::initializer_list<uint16_t> connections) {
    std::vector<uint8_t> t;
    t.push_back(0);
    t.push_back(0);
    for (uint16_t c : connections) {
        t.push_back(static_cast<uint8_t>(c >> 8));
        t.push_back(static_cast<uint8_t>(c));
        t.push_back(1);
    }
    return t;
}

void sendTable(AudioRoutes& r, std::initializer_list<uint16_t> connections, uint32_t now) {
    const std::vector<uint8_t> t = table(connections);
    r.message(A::kTableFkt, A::kOpStatus, t.data(), t.size(), now);
}

void answer(AudioRoutes& r, uint16_t fkt, uint32_t op, uint16_t handle, uint32_t now) {
    const uint8_t data[3] = {static_cast<uint8_t>(handle >> 8), static_cast<uint8_t>(handle), 0x41};
    r.message(fkt, op, data, op == A::kOpErrorAck ? 3 : 2, now);
}

std::string describe(const RouteRequest& q) {
    char text[48];
    if (q.fkt == A::kTableFkt) {
        CHECK(q.op == A::kOpGet && q.len == 2 && q.data[0] == 0 && q.data[1] == 0);
        snprintf(text, sizeof(text), "get");
    } else {
        CHECK(q.op == A::kOpStartResultAck && q.len == 4 && (q.fkt == A::kBuildFkt || q.fkt == A::kRemoveFkt));
        const unsigned handle = (q.data[0] << 8) | q.data[1], connection = (q.data[2] << 8) | q.data[3];
        CHECK((handle & 0xFF00) == A::kHandleBase);
        snprintf(text, sizeof(text), "%s %x %04x", q.fkt == A::kBuildFkt ? "build" : "remove", connection, handle);
    }
    return text;
}

// The requests due now, as "get", "build 315 ea00" or "remove 31a ea01". Once they are taken, nothing more may be due
// at the same moment.
std::vector<std::string> due(AudioRoutes& r, uint32_t now) {
    std::vector<std::string> out;
    RouteRequest q;
    while (r.nextRequest(now, q)) {
        out.push_back(describe(q));
        CHECK(out.size() < 10);
    }
    CHECK(r.dueInMs(now) > 0);
    return out;
}

// The same without the table reads (the read every 3 s while a route is held), each answered at once with the car's
// table of the moment.
std::vector<std::string> routesDue(AudioRoutes& r, uint32_t now, std::initializer_list<uint16_t> car) {
    std::vector<std::string> out;
    const std::vector<std::string> all = due(r, now);
    bool read = false;
    for (size_t i = 0; i < all.size(); ++i) {
        if (all[i] != "get") {
            out.push_back(all[i]);
        } else {
            read = true;
        }
    }
    if (read) {
        sendTable(r, car, now);
    }
    return out;
}

uint16_t handleOf(const std::string& request) {
    return static_cast<uint16_t>(strtoul(request.substr(request.rfind(' ') + 1).c_str(), nullptr, 16));
}

bool starts(const std::string& s, const char* head) {
    return s.compare(0, strlen(head), head) == 0;
}

bool has(const std::vector<std::string>& requests, const char* head) {
    for (size_t i = 0; i < requests.size(); ++i) {
        if (starts(requests[i], head)) {
            return true;
        }
    }
    return false;
}

// A car whose check passed: the table read at the start, with the radio playing.
void usable(AudioRoutes& r, uint32_t now) {
    r.begin(now);
    const std::vector<std::string> first = due(r, now);
    CHECK(first.size() == 1 && first[0] == "get");
    sendTable(r, {kFm, kNavOwn}, now + 50);
    CHECK(r.check() == AudioRoutes::kUsable);
}

// A session that declared the sinks, the table it read then.
void session(AudioRoutes& r, uint32_t now, std::initializer_list<uint16_t> connections) {
    const char* why = "x";
    CHECK(r.sessionAsks(now, why) && !why);
    const std::vector<std::string> read = due(r, now);
    CHECK(read.size() == 1 && read[0] == "get");
    sendTable(r, connections, now + 10);
}

// The music asked: the table read, then 0x315 built; returns its request.
std::string askMedia(AudioRoutes& r, std::initializer_list<uint16_t> before, uint32_t now) {
    r.mediaStarted(now);
    const std::vector<std::string> snapshot = due(r, now);
    CHECK(snapshot.size() == 1 && snapshot[0] == "get");
    sendTable(r, before, now + 30);
    const std::vector<std::string> build = due(r, now + 30);
    CHECK(build.size() == 1 && starts(build[0], "build 315 "));
    return build[0];
}

// The music's route granted at now, then listed in the table.
void granted(AudioRoutes& r, uint16_t handle, uint32_t now, std::initializer_list<uint16_t> after) {
    answer(r, A::kBuildFkt, A::kOpResultAck, handle, now);
    CHECK(r.mediaHeld());
    const std::vector<std::string> read = due(r, now);
    CHECK(read.size() == 1 && read[0] == "get");
    sendTable(r, after, now + 20);
}

// A route given back: its answer, then the table read; returns what follows that table.
std::vector<std::string> givenBack(AudioRoutes& r, const std::string& request, uint32_t op, uint32_t now,
                                   std::initializer_list<uint16_t> after) {
    answer(r, starts(request, "build") ? A::kBuildFkt : A::kRemoveFkt, op, handleOf(request), now);
    const std::vector<std::string> read = due(r, now);
    CHECK(read.size() == 1 && read[0] == "get");
    sendTable(r, after, now + 20);
    return due(r, now + 20);
}

void checkStart() {
    {
        AudioRoutes r;
        const char* why = nullptr;
        CHECK(r.check() == AudioRoutes::kChecking && due(r, 0).empty());  // nothing before begin()
        CHECK(!r.sessionAsks(0, why) && !why);                            // the car's answer awaited: no reason
        usable(r, 1000);
        CHECK(r.idle() && !r.mediaHeld() && !r.guidanceHeld());
        // A session reads the table again; an iPhone that came since holds CarPlay's routes: this session keeps
        // Bluetooth, the next one may not.
        CHECK(r.sessionAsks(2000, why) && !why);
        CHECK(due(r, 2000).size() == 1);
        sendTable(r, {kFm, A::kMediaConnection}, 2010);
        CHECK(!r.sessionAsks(3000, why) && why && !strcmp(why, "CarPlay's sound routes are in use"));
        CHECK(r.check() == AudioRoutes::kUsable);
        r.mediaStarted(3000);  // a session that did not declare the sinks asks nothing
        CHECK(due(r, 3000).size() == 1);
        sendTable(r, {kFm}, 3010);
        CHECK(r.sessionAsks(4000, why) && !why);
    }
    {
        AudioRoutes r;  // an iPhone on CarPlay holds its media route
        r.begin(0);
        due(r, 0);
        sendTable(r, {kFm, A::kMediaConnection}, 10);
        CHECK(r.check() == AudioRoutes::kRefused && !strcmp(r.refusal(), "CarPlay's sound routes are in use"));
        const char* why = nullptr;
        CHECK(!r.sessionAsks(20, why));
        r.mediaStarted(20);
        r.guidanceStarted(20);
        CHECK(due(r, 20).empty() && r.idle());
    }
    {
        AudioRoutes r;  // CarPlay's prompt route in use
        r.begin(0);
        due(r, 0);
        sendTable(r, {A::kGuidanceConnection}, 10);
        CHECK(r.check() == AudioRoutes::kRefused);
    }
    {
        AudioRoutes r;  // no answer
        r.begin(0);
        due(r, 0);
        CHECK(r.dueInMs(4000) > 0 && r.dueInMs(4000) <= 100);
        due(r, A::kCheckMs - 1);
        CHECK(r.check() == AudioRoutes::kChecking);
        due(r, A::kCheckMs);
        CHECK(r.check() == AudioRoutes::kRefused && !strcmp(r.refusal(), "the car's ConnectionMaster did not answer"));
    }
    {
        AudioRoutes r;  // an error to the read
        r.begin(0);
        due(r, 0);
        r.message(A::kTableFkt, A::kOpError, nullptr, 0, 10);
        CHECK(r.check() == AudioRoutes::kRefused);
    }
    {
        AudioRoutes r;  // a single record (PosX 1) is not the table
        r.begin(0);
        due(r, 0);
        const uint8_t single[] = {1, 0, 0x00, 0x01, 1};
        r.message(A::kTableFkt, A::kOpStatus, single, sizeof(single), 10);
        CHECK(r.check() == AudioRoutes::kChecking);
    }
    std::vector<uint16_t> c;
    const std::vector<uint8_t> t = table({0x315, 0x0C7});
    CHECK(A::parseConnectionTable(t.data(), t.size(), c) && c.size() == 2 && c[0] == 0x315 && c[1] == 0x0C7);
    const uint8_t empty[] = {0, 0};
    CHECK(A::parseConnectionTable(empty, 2, c) && c.empty());
    const uint8_t cut[] = {0, 0, 0x03, 0x15};
    CHECK(!A::parseConnectionTable(cut, sizeof(cut), c) && !A::parseConnectionTable(nullptr, 0, c));
    CHECK(A::isEntertainment(kFm) && A::isEntertainment(kBtAudio) && !A::isEntertainment(kNavOwn) &&
          !A::isEntertainment(kOther) && !A::isEntertainment(A::kMediaConnection));
    puts(
        "PASS audio routes, start check: the table read once; in use, silent, refused or partial is no; a session "
        "keeps Bluetooth while the last table shows CarPlay's routes held");
}

// Radio playing, the phone's music asked for, granted (more time while the car says it works on it), then given back
// to the radio at the end of the session, and the table read to see 0x315 gone.
void checkMediaRestored() {
    AudioRoutes r;
    usable(r, 0);
    session(r, 500, {kFm, kNavOwn});
    const std::string build = askMedia(r, {kFm, kNavOwn}, 1000);
    const uint16_t h = handleOf(build);
    answer(r, A::kBuildFkt, A::kOpProcessingAck, h, 14000);   // still working on it: more time
    answer(r, A::kBuildFkt, A::kOpResultAck, 0xC301, 15000);  // CARPLAY's answer to its own request: not ours
    answer(r, A::kBuildFkt, A::kOpResultAck, 0x0101, 15000);  // iDrive's
    CHECK(due(r, 1030 + A::kMediaAnswerMs).empty() && r.check() == AudioRoutes::kUsable);
    CHECK(!r.mediaHeld());
    granted(r, h, 20000, {A::kMediaConnection, kNavOwn});  // FM left the table: 0x315 took its place
    CHECK(r.previousSource() == kFm && r.mediaHeld() && !r.takeLost());
    r.mediaStarted(21000);  // music paused and played again: the route is kept, nothing asked
    CHECK(due(r, 21000).empty());
    r.sessionEnded(22000);
    CHECK(!r.mediaHeld());
    const std::vector<std::string> back = due(r, 22000);
    CHECK(back.size() == 1 && starts(back[0], "build 1 "));  // FM built again, as iDrive picks a source
    CHECK(!r.idle());
    CHECK(givenBack(r, back[0], A::kOpResultAck, 22500, {kFm, kNavOwn}).empty());
    CHECK(r.idle() && !r.takeLost() && r.check() == AudioRoutes::kUsable);
    puts(
        "PASS audio routes, media: 0x315 asked at the music, the radio it replaced built again at the end, its "
        "going checked in the table");
}

// What is built again and what is removed: only an entertainment source the music replaced is built again; a rebuild
// refused, or one that left 0x315 in the table, ends in its removal.
void checkMediaRemoved() {
    {
        AudioRoutes r;  // Bluetooth audio replaced, its rebuild refused: 0x315 still there, removed
        usable(r, 0);
        session(r, 50, {kBtAudio});
        const uint16_t h = handleOf(askMedia(r, {kBtAudio}, 100));
        granted(r, h, 200, {A::kMediaConnection});
        CHECK(r.previousSource() == kBtAudio);
        r.sessionEnded(400);
        const std::vector<std::string> back = due(r, 400);
        CHECK(back.size() == 1 && starts(back[0], "build c7 "));
        const std::vector<std::string> remove = givenBack(r, back[0], A::kOpErrorAck, 500, {A::kMediaConnection});
        CHECK(remove.size() == 1 && starts(remove[0], "remove 315 "));
        CHECK(givenBack(r, remove[0], A::kOpResultAck, 600, {}).empty() && r.idle());
    }
    {
        AudioRoutes r;  // the rebuild granted but 0x315 still listed: removed
        usable(r, 0);
        session(r, 50, {kFm});
        const uint16_t h = handleOf(askMedia(r, {kFm}, 100));
        granted(r, h, 200, {A::kMediaConnection});
        r.sessionEnded(400);
        const std::vector<std::string> back = due(r, 400);
        CHECK(back.size() == 1 && starts(back[0], "build 1 "));
        const std::vector<std::string> remove = givenBack(r, back[0], A::kOpResultAck, 500, {kFm, A::kMediaConnection});
        CHECK(remove.size() == 1 && starts(remove[0], "remove 315 "));
        CHECK(givenBack(r, remove[0], A::kOpResultAck, 600, {kFm}).empty() && r.idle());
    }
    {
        AudioRoutes r;  // FM and the navigation's own prompt left together: only FM is a source the music replaces
        usable(r, 0);
        session(r, 50, {kFm, kNavOwn, kOther});
        const uint16_t h = handleOf(askMedia(r, {kFm, kNavOwn, kOther}, 100));
        granted(r, h, 200, {A::kMediaConnection});
        CHECK(r.previousSource() == kFm);
    }
    {
        AudioRoutes r;  // FM and Bluetooth audio both gone: no guess, removed
        usable(r, 0);
        session(r, 50, {kFm, kBtAudio});
        const uint16_t h = handleOf(askMedia(r, {kFm, kBtAudio}, 100));
        granted(r, h, 200, {A::kMediaConnection});
        CHECK(r.previousSource() == 0);
        r.sessionEnded(400);
        const std::vector<std::string> back = due(r, 400);
        CHECK(back.size() == 1 && starts(back[0], "remove 315 "));
    }
    {
        AudioRoutes r;  // nothing was playing: nothing to build again
        usable(r, 0);
        session(r, 50, {});
        const uint16_t h = handleOf(askMedia(r, {}, 100));
        granted(r, h, 200, {A::kMediaConnection});
        due(r, 200 + A::kLearnMs);
        r.sessionEnded(200 + A::kLearnMs);
        const std::vector<std::string> back = routesDue(r, 200 + A::kLearnMs, {A::kMediaConnection});
        CHECK(back.size() == 1 && starts(back[0], "remove 315 "));
    }
    {
        AudioRoutes r;  // the table never answered before the request: what it replaced is unknown
        usable(r, 0);
        session(r, 50, {kFm});
        r.mediaStarted(100);
        CHECK(due(r, 100).size() == 1);
        const std::vector<std::string> build = due(r, 100 + A::kTableAnswerMs);
        CHECK(build.size() == 1 && starts(build[0], "build 315 "));
        granted(r, handleOf(build[0]), 3000, {A::kMediaConnection});
        CHECK(r.previousSource() == 0);
        r.sessionEnded(4000);
        const std::vector<std::string> back = due(r, 4000);
        CHECK(back.size() == 1 && starts(back[0], "remove 315 "));
    }
    puts(
        "PASS audio routes, media: only the entertainment source it replaced is built again; refused, unknown or "
        "still listed, 0x315 is removed");
}

// Another source picked in iDrive while the phone's music plays: the driver's choice stays, the phone is told. A route
// granted but not listed yet is not taken: the table is read again.
void checkMediaTaken() {
    {
        AudioRoutes r;
        usable(r, 0);
        session(r, 50, {kFm});
        const uint16_t h = handleOf(askMedia(r, {kFm}, 100));
        answer(r, A::kBuildFkt, A::kOpResultAck, h, 200);
        CHECK(due(r, 200).size() == 1);
        sendTable(r, {kFm}, 250);  // the grant came before the table lists it
        CHECK(r.mediaHeld() && !r.takeLost());
        CHECK(due(r, 250 + A::kRereadMs - 1).empty());
        const std::vector<std::string> again = due(r, 250 + A::kRereadMs);
        CHECK(again.size() == 1 && again[0] == "get");
        sendTable(r, {A::kMediaConnection}, 800);
        CHECK(r.previousSource() == kFm && r.mediaHeld());
        // Read every 3 s while held: the change notifications may never reach us.
        CHECK(due(r, 750 + A::kHeldPollMs - 1).empty());  // read last at 750
        CHECK(due(r, 750 + A::kHeldPollMs).size() == 1);
        r.driverInput(4900);  // picked in iDrive's menu
        sendTable(r, {kBtAudio}, 5000);
        CHECK(!r.mediaHeld() && r.takeLost() && !r.takeLost());
        r.sessionEnded(6000);
        CHECK(due(r, 6000).empty() && r.idle());
        // The phone plays again in another session: asked again, with a new snapshot.
        session(r, 7000, {kBtAudio});
        const std::string next = askMedia(r, {kBtAudio}, 7100);
        CHECK(handleOf(next) != h);
    }
    {
        AudioRoutes r;  // granted, never listed: its taking could not be seen; given back, refused for what follows
        usable(r, 0);
        session(r, 50, {kFm});
        const uint16_t h = handleOf(askMedia(r, {kFm}, 100));
        answer(r, A::kBuildFkt, A::kOpResultAck, h, 200);
        due(r, 200);
        sendTable(r, {kFm}, 250);
        CHECK(r.mediaHeld() && r.check() == AudioRoutes::kUsable);
        const std::vector<std::string> back = due(r, 200 + A::kLearnMs);
        CHECK(has(back, "remove 315 ") && r.takeLost() && !r.mediaHeld());
        CHECK(r.check() == AudioRoutes::kRefused &&
              !strcmp(r.refusal(), "the car's table never listed its media route"));
    }
    puts(
        "PASS audio routes, media: taken by another source only once listed, nothing given back, the phone told "
        "once; read every 3 s; never listed in 10 s, given back");
}

// The car drops 0x315 with no other source in its place (its sound system restarted with the phone connected): asked
// again 2 s later, the radio it first replaced still the one built again at the end; 3 times a session, then the phone
// is told. A source that appears as 0x315 leaves stays the driver's choice.
void checkMediaDropped() {
    {
        AudioRoutes r;
        r.setReporting(true);
        usable(r, 0);
        session(r, 50, {kFm, kNavOwn});
        const uint16_t h = handleOf(askMedia(r, {kFm, kNavOwn}, 100));
        granted(r, h, 200, {A::kMediaConnection, kNavOwn});
        CHECK(r.previousSource() == kFm);
        CHECK(routesDue(r, 3200, {kNavOwn}).empty());  // read every 3 s: gone, the navigation's prompt alone left
        CHECK(!r.mediaHeld() && !r.takeLost());
        std::vector<std::string> notes;
        r.takeEvents(notes);
        CHECK(!notes.empty() && notes.back() ==
                                    "0x315 left the table, no other source in its place: asked again in "
                                    "2000 ms (1 of 3)");
        CHECK(r.dueInMs(3200 + A::kReaskMs - 30) == 30);  // the reader wakes for it
        CHECK(due(r, 3200 + A::kReaskMs - 1).empty());
        const std::vector<std::string> snapshot = due(r, 3200 + A::kReaskMs);
        CHECK(snapshot.size() == 1 && snapshot[0] == "get");
        sendTable(r, {kNavOwn}, 5300);
        const std::vector<std::string> build = due(r, 5300);
        CHECK(build.size() == 1 && starts(build[0], "build 315 ") && handleOf(build[0]) != h);
        granted(r, handleOf(build[0]), 6000, {A::kMediaConnection, kNavOwn});
        CHECK(r.mediaHeld() && !r.takeLost());
        due(r, 6000 + A::kLearnMs);  // nothing left this time: what it replaced is not learnt again
        r.sessionEnded(17000);
        const std::vector<std::string> back = routesDue(r, 17000, {A::kMediaConnection, kNavOwn});
        CHECK(back.size() == 1 && starts(back[0], "build 1 "));  // the radio the music first replaced
    }
    {
        AudioRoutes r;  // dropped over and over: 3 times asked again, then the phone is told
        usable(r, 0);
        session(r, 50, {kFm});
        uint16_t h = handleOf(askMedia(r, {kFm}, 100));
        granted(r, h, 200, {A::kMediaConnection});
        uint32_t t = 1000;
        for (unsigned i = 0; i < A::kReasks; ++i) {
            sendTable(r, {}, t);
            CHECK(!r.mediaHeld() && !r.takeLost());
            t += A::kReaskMs;
            CHECK(due(r, t).size() == 1);
            sendTable(r, {}, t);
            const std::vector<std::string> build = due(r, t);
            CHECK(build.size() == 1 && starts(build[0], "build 315 "));
            granted(r, handleOf(build[0]), t + 100, {A::kMediaConnection});
            t += 1000;
        }
        sendTable(r, {}, t);
        CHECK(!r.mediaHeld() && r.takeLost() && due(r, t + A::kReaskMs).empty());
        // The next session may ask again 3 times.
        r.sessionEnded(t + 3000);
        session(r, t + 4000, {});
        h = handleOf(askMedia(r, {}, t + 4100));
        granted(r, h, t + 4200, {A::kMediaConnection});
        sendTable(r, {}, t + 5000);
        CHECK(!r.takeLost() && due(r, t + 5000 + A::kReaskMs).size() == 1);
    }
    {
        AudioRoutes r;  // another source appeared as 0x315 left: the driver's choice, the phone told, nothing asked
        usable(r, 0);
        session(r, 50, {kFm, kNavOwn});
        const uint16_t h = handleOf(askMedia(r, {kFm, kNavOwn}, 100));
        granted(r, h, 200, {A::kMediaConnection, kNavOwn});
        r.driverInput(2900);  // the radio picked again in iDrive's menu
        sendTable(r, {kFm, kNavOwn}, 3000);
        CHECK(!r.mediaHeld() && r.takeLost() && due(r, 3000 + A::kReaskMs).empty() && r.idle());
    }
    {
        AudioRoutes r;  // dropped while the session ends during the wait: nothing asked, nothing to give back
        usable(r, 0);
        session(r, 50, {kFm});
        const uint16_t h = handleOf(askMedia(r, {kFm}, 100));
        granted(r, h, 200, {A::kMediaConnection});
        sendTable(r, {}, 1000);
        r.sessionEnded(1500);
        CHECK(due(r, 1000 + A::kReaskMs).empty() && r.idle());
        // The next session's music replaced nothing: 0x315 removed at its end, the radio of before not built again.
        session(r, 4000, {});
        granted(r, handleOf(askMedia(r, {}, 4100)), 4200, {A::kMediaConnection});
        due(r, 4200 + A::kLearnMs);
        r.sessionEnded(15000);
        const std::vector<std::string> back = routesDue(r, 15000, {A::kMediaConnection});
        CHECK(back.size() == 1 && starts(back[0], "remove 315 "));
    }
    puts(
        "PASS audio routes, media: dropped by the car with no source in its place, asked again 2 s later, 3 times a "
        "session; a source in its place is the driver's choice");
}

// 0x315 gone by the driver's doing is never taken back from them: a connection that was not there while it was listed,
// of any class (the class-10 ones too), on the table where it went or on any table before it is asked again; the audio
// knob pressed within 5 s; no table to compare. The phone is told, nothing is built. The prompts' 0x31A and our own
// 0x315 do not count.
void checkDriversChoice() {
    // A held route, the radio before it; returns the time.
    const auto held = [](AudioRoutes& r) {
        usable(r, 0);
        session(r, 50, {kFm, kNavOwn});
        granted(r, handleOf(askMedia(r, {kFm, kNavOwn}, 100)), 200, {A::kMediaConnection, kNavOwn});
        return 1000u;
    };
    const uint16_t kClass10[] = {0x103, 0x106, 0x113, 0x116, 0x203, 0x206, 0x306, 0x309, 0x31B, 0x31E};
    for (size_t i = 0; i < sizeof(kClass10) / sizeof(kClass10[0]); ++i) {
        AudioRoutes r;  // on the table where 0x315 went
        const uint32_t t = held(r);
        sendTable(r, {kNavOwn, kClass10[i]}, t);
        CHECK(!r.mediaHeld() && r.takeLost() && due(r, t + A::kReaskMs).empty() && r.idle());
    }
    {
        AudioRoutes r;  // during the wait: the prompts' route does not count, another connection does
        r.setReporting(true);
        const uint32_t t = held(r);
        sendTable(r, {kNavOwn}, t);
        sendTable(r, {kNavOwn, A::kGuidanceConnection}, t + 500);
        CHECK(!r.takeLost());
        sendTable(r, {kNavOwn, A::kGuidanceConnection, 0x206}, t + 1000);
        CHECK(r.takeLost() && due(r, t + A::kReaskMs).empty() && r.idle());
        std::vector<std::string> notes;
        r.takeEvents(notes);
        CHECK(notes.back() == "0x315 left the table, not asked again: another source took it");
    }
    {
        AudioRoutes r;  // in the table read just before asking
        const uint32_t t = held(r);
        sendTable(r, {kNavOwn}, t);
        r.driverInput(t + 10);  // Bluetooth audio picked in iDrive's menu meanwhile
        CHECK(due(r, t + A::kReaskMs).size() == 1);
        sendTable(r, {kNavOwn, kBtAudio}, t + A::kReaskMs + 20);
        CHECK(r.takeLost() && due(r, t + A::kReaskMs + 20).empty() && r.idle());
    }
    {
        AudioRoutes r;  // no answer to that read: nothing to compare, not asked
        const uint32_t t = held(r);
        sendTable(r, {kNavOwn}, t);
        CHECK(due(r, t + A::kReaskMs).size() == 1);
        CHECK(due(r, t + A::kReaskMs + A::kTableAnswerMs).empty() && r.takeLost() && r.idle());
    }
    {
        AudioRoutes r;  // the audio knob pressed a second before 0x315 went: the sound switched off, left so
        const uint32_t t = held(r);
        r.audioButton(t - 1000);
        sendTable(r, {kNavOwn}, t);
        CHECK(r.takeLost() && due(r, t + A::kReaskMs).empty() && r.idle());
    }
    {
        AudioRoutes r;  // pressed 6 s before: unrelated, asked again
        const uint32_t t = held(r) + 6000;
        r.audioButton(t - 6000);
        sendTable(r, {kNavOwn}, t);
        CHECK(!r.takeLost() && due(r, t + A::kReaskMs).size() == 1);
    }
    {
        AudioRoutes r;  // pressed during the wait: left dropped at once
        const uint32_t t = held(r);
        sendTable(r, {kNavOwn}, t);
        r.audioButton(t + 1000);
        CHECK(r.takeLost() && due(r, t + A::kReaskMs).empty() && r.idle());
    }
    puts(
        "PASS audio routes, media: never taken back from the driver: a new connection of any class, on any table "
        "before it is asked again, the audio knob within 5 s, or no table, and the phone is told");
}

// iDrive brings its last source back by itself once the phone's Bluetooth audio is there, seconds after the phone came
// (#393: 0x0C7 built 1 s after 0x315 was granted, 3 s into the session, the driver touching nothing; the music stopped
// at each such start). An entertainment source in 0x315's place within 30 s of the session's start, with nothing of the
// driver's left to iDrive since Android Auto last took the screen, is taken for that once a session: 0x315 is asked
// again as when the car drops it, and that source is the one built again at the end. Anything the driver did in iDrive,
// the audio knob, a second time, a later moment or a connection of another class keeps it their choice.
void checkLastSourceBroughtBack() {
    // A held route 950 ms into a session that starts 50 ms after `from`, the radio before it; returns the time.
    const auto held = [](AudioRoutes& r, uint32_t from) {
        usable(r, from);
        session(r, from + 50, {kFm, kNavOwn});
        granted(r, handleOf(askMedia(r, {kFm, kNavOwn}, from + 100)), from + 200, {A::kMediaConnection, kNavOwn});
        return from + 1000;
    };
    // Asked again at `at`, the table of the moment given; returns the build's handle.
    const auto askedAgain = [](AudioRoutes& r, uint32_t at, std::initializer_list<uint16_t> car) {
        CHECK(due(r, at - 1).empty());
        const std::vector<std::string> snapshot = due(r, at);
        CHECK(snapshot.size() == 1 && snapshot[0] == "get");
        sendTable(r, car, at + 20);
        const std::vector<std::string> build = due(r, at + 20);
        CHECK(build.size() == 1 && starts(build[0], "build 315 "));
        return handleOf(build[0]);
    };
    {
        AudioRoutes r;  // as on the car: one table without 0x315, the next with Bluetooth audio in its place
        r.setReporting(true);
        const uint32_t t = held(r, 0);
        sendTable(r, {kNavOwn}, t);
        sendTable(r, {kNavOwn, kBtAudio}, t + 50);
        CHECK(!r.mediaHeld() && !r.takeLost());
        std::vector<std::string> notes;
        r.takeEvents(notes);
        CHECK(notes.size() >= 2 && notes.back() == "table changed: 058 0c7" &&
              notes[notes.size() - 2] ==
                  "0x315 left the table, no other source in its place: asked again in 2000 ms (1 of 3)");
        const uint16_t h = askedAgain(r, t + A::kReaskMs, {kNavOwn, kBtAudio});
        granted(r, h, t + 3000, {A::kMediaConnection, kNavOwn});
        CHECK(r.mediaHeld() && !r.takeLost() && r.previousSource() == kBtAudio);
        r.sessionEnded(20000);
        const std::vector<std::string> back = routesDue(r, 20000, {A::kMediaConnection, kNavOwn});
        CHECK(back.size() == 1 && starts(back[0], "build c7 "));  // iDrive's own choice, back at the end
    }
    {
        AudioRoutes r;  // Bluetooth audio first seen in the table read just before asking again: asked all the same
        const uint32_t t = held(r, 0);
        sendTable(r, {kNavOwn}, t);
        const uint16_t h = askedAgain(r, t + A::kReaskMs, {kNavOwn, kBtAudio});
        granted(r, h, t + 3000, {A::kMediaConnection, kNavOwn});
        CHECK(r.mediaHeld() && !r.takeLost() && r.previousSource() == kBtAudio);
    }
    {
        AudioRoutes r;  // once a session: the same source again 4 s later, well within the 30 s, is the driver's
        const uint32_t t = held(r, 0);
        sendTable(r, {kNavOwn, kBtAudio}, t);
        const uint16_t h = askedAgain(r, t + A::kReaskMs, {kNavOwn, kBtAudio});
        granted(r, h, t + 3000, {A::kMediaConnection, kNavOwn});
        sendTable(r, {kNavOwn, kBtAudio}, t + 4000);
        CHECK(!r.mediaHeld() && r.takeLost() && due(r, t + 4000 + A::kReaskMs).empty() && r.idle());
    }
    {
        AudioRoutes r;  // one table shows both, at the last moment of the 30 s: said so, and once only
        r.setReporting(true);
        held(r, 0);
        const uint32_t t = 50 + A::kRestoreMs;
        sendTable(r, {kNavOwn, kBtAudio}, t);
        CHECK(!r.mediaHeld() && !r.takeLost());
        std::vector<std::string> notes;
        r.takeEvents(notes);
        CHECK(!notes.empty() && notes.back() ==
                                    "0x315 left the table, the source iDrive brought back in its place: asked again "
                                    "in 2000 ms (1 of 3)");
        const uint16_t h = askedAgain(r, t + A::kReaskMs, {kNavOwn, kBtAudio});
        granted(r, h, t + 3000, {A::kMediaConnection, kNavOwn});
        // The same source again in the same session: nobody brings a last source back twice.
        sendTable(r, {kNavOwn, kBtAudio}, t + 4000);
        CHECK(!r.mediaHeld() && r.takeLost() && due(r, t + 4000 + A::kReaskMs).empty() && r.idle());
        // The next session may see it once.
        r.sessionEnded(t + 5000);
        session(r, t + 6000, {kNavOwn, kBtAudio});
        granted(r, handleOf(askMedia(r, {kNavOwn, kBtAudio}, t + 6100)), t + 6200, {A::kMediaConnection, kNavOwn});
        sendTable(r, {kNavOwn, kFm}, t + 7000);
        CHECK(!r.takeLost() && due(r, t + 7000 + A::kReaskMs).size() == 1);
    }
    {
        AudioRoutes r;  // 1 ms later: no longer the phone's arrival
        held(r, 0);
        sendTable(r, {kNavOwn, kBtAudio}, 50 + A::kRestoreMs + 1);
        CHECK(r.takeLost() && r.idle());
    }
    {
        AudioRoutes r;  // the driver used iDrive's menus: theirs, on the table where 0x315 went
        const uint32_t t = held(r, 0);
        r.driverInput(t - 10);
        sendTable(r, {kNavOwn, kBtAudio}, t);
        CHECK(r.takeLost() && due(r, t + A::kReaskMs).empty() && r.idle());
    }
    {
        AudioRoutes r;  // however long before, as long as Android Auto did not take the screen since
        const uint32_t t = held(r, 0);
        r.driverInput(t);
        sendTable(r, {kNavOwn, kBtAudio}, t + 4 * A::kInputMs);
        CHECK(r.takeLost() && r.idle());
    }
    {
        AudioRoutes r;  // and while it waited to be asked again
        const uint32_t t = held(r, 0);
        sendTable(r, {kNavOwn}, t);
        r.driverInput(t + 10);
        sendTable(r, {kNavOwn, kBtAudio}, t + 50);
        CHECK(r.takeLost() && due(r, t + A::kReaskMs).empty() && r.idle());
    }
    {
        AudioRoutes r;  // what they did before Android Auto took the screen (opening it) picks nothing 5 s later
        const uint32_t t = held(r, 0);
        r.driverInput(t);
        r.pictureShown();
        sendTable(r, {kNavOwn, kBtAudio}, t + A::kInputMs + 1);
        CHECK(!r.takeLost() && due(r, t + A::kInputMs + 1 + A::kReaskMs).size() == 1);
    }
    {
        AudioRoutes r;  // within those 5 s it may be the source they picked just before the picture came: theirs
        const uint32_t t = held(r, 0);
        r.driverInput(t);
        r.pictureShown();
        sendTable(r, {kNavOwn, kBtAudio}, t + A::kInputMs);
        CHECK(r.takeLost() && r.idle());
    }
    {
        AudioRoutes r;  // nor does what they did before the phone came, 5 s later
        r.driverInput(4000);
        const uint32_t t = held(r, 10000);
        sendTable(r, {kNavOwn, kBtAudio}, t);
        CHECK(!r.takeLost() && due(r, t + A::kReaskMs).size() == 1);
    }
    {
        AudioRoutes r;  // the audio knob a second before: the sound switched off
        r.setReporting(true);
        const uint32_t t = held(r, 0);
        r.audioButton(t - 1000);
        sendTable(r, {kNavOwn, kBtAudio}, t);
        CHECK(r.takeLost() && r.idle());
        std::vector<std::string> notes;
        r.takeEvents(notes);
        CHECK(notes.back() == "0x315 left the table, not asked again: the audio knob was pressed");
    }
    {
        AudioRoutes r;  // a connection of another class with it (0x0C4, class 11): not a source brought back
        const uint32_t t = held(r, 0);
        sendTable(r, {kNavOwn, kBtAudio, kOther}, t);
        CHECK(r.takeLost() && r.idle());
    }
    {
        AudioRoutes r;  // asked again 3 times already: the phone is told, as for a route the car drops
        usable(r, 0);
        session(r, 50, {kFm});
        granted(r, handleOf(askMedia(r, {kFm}, 100)), 200, {A::kMediaConnection});
        uint32_t t = 1000;
        for (unsigned i = 0; i < A::kReasks; ++i) {
            sendTable(r, {}, t);
            t += A::kReaskMs;
            CHECK(due(r, t).size() == 1);
            sendTable(r, {}, t);
            const std::vector<std::string> build = due(r, t);
            CHECK(build.size() == 1 && starts(build[0], "build 315 "));
            granted(r, handleOf(build[0]), t + 100, {A::kMediaConnection});
            t += 1000;
        }
        sendTable(r, {kBtAudio}, t);
        CHECK(t < 50 + A::kRestoreMs && !r.mediaHeld() && r.takeLost() && due(r, t + A::kReaskMs).empty());
    }
    puts(
        "PASS audio routes, media: the last source iDrive brings back by itself as the phone comes is not the "
        "driver's choice: asked again, once a session, within 30 s, nothing of theirs left to iDrive since Android "
        "Auto took the screen nor in the last 5 s");
}

// Refused or unanswered: sound through Android Auto refused for what follows, a late grant removed; a late answer of
// a session that ended does not pause the next one.
void checkMediaRefused() {
    {
        AudioRoutes r;
        usable(r, 0);
        session(r, 50, {kFm});
        const uint16_t h = handleOf(askMedia(r, {kFm}, 100));
        answer(r, A::kBuildFkt, A::kOpErrorAck, h, 3000);
        CHECK(r.takeLost() && !r.mediaHeld() && r.idle());
        const char* why = "x";
        CHECK(!r.sessionAsks(3001, why) && !why);  // being judged: Bluetooth for a session until then
        CHECK(routesDue(r, 3010, {kFm}).empty() && r.check() == AudioRoutes::kUsable);
        CHECK(due(r, 3000 + A::kJudgeMs - 1).empty());
        CHECK(due(r, 3000 + A::kJudgeMs) == std::vector<std::string>(1, "get"));
        sendTable(r, {kFm}, 3010 + A::kJudgeMs);  // never empty in that time: it counts
        CHECK(r.check() == AudioRoutes::kRefused && !strcmp(r.refusal(), "the car refused its media route"));
        r.mediaStarted(6000);
        CHECK(due(r, 6000).empty());
    }
    {
        AudioRoutes r;  // refused, then no table at all: nothing says the car's sound is off
        usable(r, 0);
        session(r, 50, {kFm});
        answer(r, A::kBuildFkt, A::kOpErrorAck, handleOf(askMedia(r, {kFm}, 100)), 3000);
        const uint32_t end = 3000 + A::kJudgeMs + A::kTableAnswerMs;
        for (uint32_t t = 3000; t < end; t += 100) {
            due(r, t);
            CHECK(r.check() == AudioRoutes::kUsable);
        }
        due(r, end);
        CHECK(r.check() == AudioRoutes::kRefused);
    }
    {
        AudioRoutes r;
        usable(r, 0);
        session(r, 50, {kFm});
        const uint16_t build = handleOf(askMedia(r, {kFm}, 100));  // 0x315 asked at 130
        CHECK(due(r, 130 + A::kMediaAnswerMs - 1).empty());
        const std::vector<std::string> remove = due(r, 130 + A::kMediaAnswerMs);
        CHECK(remove.size() == 1 && starts(remove[0], "remove 315 "));
        CHECK(r.check() == AudioRoutes::kRefused && r.takeLost());
        // Not built yet when the removal is answered: done for now, but its build may still be granted.
        CHECK(givenBack(r, remove[0], A::kOpErrorAck, 16000, {kFm}).empty() && !r.idle());
        answer(r, A::kBuildFkt, A::kOpResultAck, build, 17000);  // granted after its removal: removed again
        const std::vector<std::string> again = due(r, 17000);
        CHECK(again.size() == 1 && starts(again[0], "remove 315 "));
        CHECK(givenBack(r, again[0], A::kOpResultAck, 17100, {kFm}).empty() && r.idle());
    }
    {
        AudioRoutes r;  // its build never answered at all: forgotten 30 s after its sending
        usable(r, 0);
        session(r, 50, {kFm});
        askMedia(r, {kFm}, 100);
        const std::vector<std::string> remove = due(r, 130 + A::kMediaAnswerMs);
        CHECK(givenBack(r, remove[0], A::kOpErrorAck, 16000, {kFm}).empty() && !r.idle());
        CHECK(due(r, 130 + A::kAnswerCapMs - 1).empty() && !r.idle());
        CHECK(due(r, 130 + A::kAnswerCapMs).empty() && r.idle());
    }
    {
        AudioRoutes r;  // vmostd never takes the build: its time runs all the same, refused, the phone told
        usable(r, 0);
        session(r, 50, {kFm});
        r.mediaStarted(100);
        due(r, 100);
        sendTable(r, {kFm}, 130);
        RouteRequest q;
        for (uint32_t t = 130; t < 130 + A::kMediaAnswerMs; t += A::kResendMs) {
            if (r.nextRequest(t, q)) {
                CHECK(q.fkt == A::kBuildFkt);
                r.notSent(q, t);
            }
        }
        CHECK(r.check() == AudioRoutes::kUsable);
        CHECK(due(r, 130 + A::kMediaAnswerMs).empty());  // never sent: nothing to remove
        CHECK(r.check() == AudioRoutes::kRefused && r.takeLost() && r.idle());
    }
    {
        AudioRoutes r;  // the session ended while the table before 0x315 was read: nothing is asked
        usable(r, 0);
        session(r, 50, {kFm});
        r.mediaStarted(100);
        CHECK(due(r, 100).size() == 1);
        r.sessionEnded(120);
        sendTable(r, {kFm}, 150);
        CHECK(due(r, 150).empty() && r.idle());
        r.mediaStarted(200);  // a session that ended asks nothing
        CHECK(due(r, 200 + A::kTableAnswerMs).empty() && r.idle());
    }
    {
        AudioRoutes r;  // ProcessingAcks give more time, 30 s at most from the sending
        usable(r, 0);
        session(r, 50, {kFm});
        const uint16_t h = handleOf(askMedia(r, {kFm}, 100));
        for (uint32_t t = 10000; t < 130 + A::kAnswerCapMs; t += 10000) {
            answer(r, A::kBuildFkt, A::kOpProcessingAck, h, t);
            CHECK(due(r, t).empty());
        }
        CHECK(due(r, 130 + A::kAnswerCapMs - 1).empty() && r.check() == AudioRoutes::kUsable);
        CHECK(has(due(r, 130 + A::kAnswerCapMs), "remove 315 ") && r.check() == AudioRoutes::kRefused);
    }
    {
        AudioRoutes r;  // an iPhone took CarPlay's media route since the session began: this music is not heard
        usable(r, 0);
        session(r, 50, {kFm});
        r.mediaStarted(100);
        due(r, 100);
        sendTable(r, {A::kMediaConnection}, 150);
        CHECK(r.check() == AudioRoutes::kUsable && r.takeLost() && due(r, 150).empty() && r.idle());
    }
    {
        AudioRoutes r;  // the session ended while the route was asked: given back once granted, the source learned
        usable(r, 0);
        session(r, 50, {kFm});
        const uint16_t h = handleOf(askMedia(r, {kFm}, 100));
        r.sessionEnded(200);
        CHECK(due(r, 200).empty());
        answer(r, A::kBuildFkt, A::kOpResultAck, h, 3000);
        CHECK(!r.mediaHeld());
        const std::vector<std::string> read = due(r, 3000);
        CHECK(read.size() == 1 && read[0] == "get");
        sendTable(r, {A::kMediaConnection}, 3050);
        const std::vector<std::string> back = due(r, 3050);
        CHECK(back.size() == 1 && starts(back[0], "build 1 "));
    }
    {
        AudioRoutes r;  // the first session's request times out during the second: the second is not paused
        usable(r, 0);
        session(r, 50, {kFm});
        askMedia(r, {kFm}, 100);
        r.sessionEnded(200);
        session(r, 1000, {kFm});
        const std::vector<std::string> remove = due(r, 130 + A::kMediaAnswerMs);
        CHECK(has(remove, "remove 315 ") && !r.takeLost());
    }
    puts(
        "PASS audio routes, media: refused or silent car refuses what follows, a late grant is removed, "
        "ProcessingAck gives up to 30 s, a timeout of a session that ended does not pause the next");
}

// The ignition switched off with Android Auto connected, as the reference car did it twice: 0x315 leaves the table, the
// table empties, and what is asked then is refused. That refusal is the moment's: the phone is told, and once the car
// has its sound again, the next music, prompt or voice asks as before.
void checkSoundOff() {
    {
        AudioRoutes r;
        r.setReporting(true);
        usable(r, 0);
        session(r, 50, {kFm});
        granted(r, handleOf(askMedia(r, {kFm}, 100)), 200, {A::kMediaConnection, 0x084, 0x085});
        CHECK(routesDue(r, 4000, {0x084, 0x085}).empty() && !r.mediaHeld());  // dropped: asked again in 2 s
        sendTable(r, {0x084}, 4030);
        sendTable(r, {}, 4040);
        CHECK(!r.takeLost());
        const std::vector<std::string> again = [&] {
            CHECK(due(r, 4000 + A::kReaskMs) == std::vector<std::string>(1, "get"));
            sendTable(r, {}, 4005 + A::kReaskMs);
            return due(r, 4005 + A::kReaskMs);
        }();
        CHECK(again.size() == 1 && starts(again[0], "build 315 "));
        const uint8_t refusal[] = {static_cast<uint8_t>(handleOf(again[0]) >> 8),
                                   static_cast<uint8_t>(handleOf(again[0])),
                                   0x07,
                                   0x01,
                                   0x03,
                                   0x15};
        r.message(A::kBuildFkt, A::kOpErrorAck, refusal, sizeof(refusal), 6050);
        CHECK(r.takeLost() && !r.mediaHeld() && r.idle() && routesDue(r, 6060, {}).empty());
        CHECK(due(r, 6050 + A::kJudgeMs + A::kTableAnswerMs).empty());
        CHECK(r.check() == AudioRoutes::kUsable && !r.refusal());
        std::vector<std::string> notes;
        r.takeEvents(notes);
        CHECK(!notes.empty() && notes.back() ==
                                    "build of 0x315 refused after 45 ms: ErrorAck 07 01 03 15 (nothing connected in "
                                    "the last table)");
        // The sound back, with iDrive's last source; the driver plays on the phone.
        const uint16_t h = handleOf(askMedia(r, {kBtAudio}, 60000));
        granted(r, h, 60200, {A::kMediaConnection});
        CHECK(r.mediaHeld() && r.previousSource() == kBtAudio && !r.takeLost());
        r.sessionEnded(70000);
        const char* why = "x";
        CHECK(r.sessionAsks(80000, why) && !why);
    }
    {
        AudioRoutes r;  // nothing held, so the last table is an old one: read again, empty, the refusal does not count
        usable(r, 0);
        session(r, 50, {kFm});
        r.guidanceStarted(1000);
        std::vector<std::string> asked = due(r, 1000);
        answer(r, A::kBuildFkt, A::kOpErrorAck, handleOf(asked[0]), 1040);
        CHECK(r.takeGuidanceDropped() && routesDue(r, 1040, {}).empty());
        CHECK(due(r, 1040 + A::kJudgeMs + A::kTableAnswerMs).empty() && r.check() == AudioRoutes::kUsable);
        r.guidanceStopped(6000);
        sendTable(r, {kFm}, 7000);
        r.guidanceStarted(8000);  // the sound back: the next prompt asks as before
        asked = due(r, 8000);
        answer(r, A::kBuildFkt, A::kOpResultAck, handleOf(asked[0]), 8040);
        CHECK(r.guidanceHeld());
    }
    {
        AudioRoutes r;  // a prompt as the connections go one by one: the first table read is not empty yet
        usable(r, 0);
        session(r, 50, {kFm, 0x084});
        r.guidanceStarted(1000);
        const std::vector<std::string> asked = due(r, 1000);
        answer(r, A::kBuildFkt, A::kOpErrorAck, handleOf(asked[0]), 1040);
        CHECK(routesDue(r, 1040, {0x084}).empty());
        sendTable(r, {}, 1400);  // the car sends its table as it changes
        sendTable(r, {kFm}, 1900);
        CHECK(due(r, 1040 + A::kJudgeMs + A::kTableAnswerMs).empty() && r.check() == AudioRoutes::kUsable);
    }
    {
        AudioRoutes r;  // refused, then granted before the end: a passing refusal, whatever the tables say
        usable(r, 0);
        session(r, 50, {kFm});
        r.guidanceStarted(1000);
        std::vector<std::string> asked = due(r, 1000);
        answer(r, A::kBuildFkt, A::kOpErrorAck, handleOf(asked[0]), 1040);
        CHECK(routesDue(r, 1040, {kFm}).empty());
        r.guidanceStopped(1100);
        r.guidanceStarted(1500);
        asked = due(r, 1500);
        answer(r, A::kBuildFkt, A::kOpResultAck, handleOf(asked[0]), 1540);
        for (uint32_t t = 1540; t < 6000; t += 100) {
            routesDue(r, t, {kFm, A::kGuidanceConnection});
        }
        CHECK(r.guidanceHeld() && r.check() == AudioRoutes::kUsable);
    }
    {
        AudioRoutes r;  // the first read lost: the one at the end is asked all the same
        usable(r, 0);
        session(r, 50, {kFm});
        r.guidanceStarted(1000);
        const std::vector<std::string> asked = due(r, 1000);
        answer(r, A::kBuildFkt, A::kOpErrorAck, handleOf(asked[0]), 1040);
        CHECK(due(r, 1040) == std::vector<std::string>(1, "get"));
        CHECK(due(r, 1040 + A::kJudgeMs) == std::vector<std::string>(1, "get"));
        sendTable(r, {}, 1100 + A::kJudgeMs);
        CHECK(due(r, 1040 + A::kJudgeMs + A::kTableAnswerMs).empty() && r.check() == AudioRoutes::kUsable);
    }
    {
        AudioRoutes r;  // nothing connected right before 0x315 was asked: not counted, though the sound is back at once
        usable(r, 0);
        session(r, 50, {kFm});
        r.mediaStarted(1000);
        CHECK(routesDue(r, 1000, {}).empty());
        const std::vector<std::string> asked = due(r, 1010);
        answer(r, A::kBuildFkt, A::kOpErrorAck, handleOf(asked[0]), 1050);
        routesDue(r, 1050, {kFm});
        for (uint32_t t = 1100; t < 6000; t += 100) {
            routesDue(r, t, {kFm});
        }
        CHECK(r.takeLost() && r.check() == AudioRoutes::kUsable);
    }
    {
        AudioRoutes r;  // the other way round: an old empty table, and a car that does refuse
        usable(r, 0);
        session(r, 50, {});
        r.guidanceStarted(1000);
        const std::vector<std::string> asked = due(r, 1000);
        answer(r, A::kBuildFkt, A::kOpErrorAck, handleOf(asked[0]), 1040);
        CHECK(routesDue(r, 1040, {kFm}).empty());
        CHECK(routesDue(r, 1040 + A::kJudgeMs, {kFm}).empty() && r.check() == AudioRoutes::kRefused);
    }
    {
        // The Assistant's voice, the sound off: 0x319 refused, 0x31A refused, nothing given up for the next one.
        AudioRoutes r;
        usable(r, 0);
        session(r, 50, {kFm});
        r.microphone(true, 100);
        r.guidanceStarted(200);
        std::vector<std::string> asked = due(r, 200);
        CHECK(asked.size() == 1 && starts(asked[0], "build 319 "));
        answer(r, A::kBuildFkt, A::kOpErrorAck, handleOf(asked[0]), 240);
        asked = due(r, 240);
        CHECK(asked.size() == 2 && asked[0] == "get" && starts(asked[1], "build 31a "));
        answer(r, A::kBuildFkt, A::kOpErrorAck, handleOf(asked[1]), 280);
        sendTable(r, {}, 290);
        CHECK(routesDue(r, 300, {}).empty() && r.takeGuidanceDropped() && r.idle());
        CHECK(due(r, 240 + A::kJudgeMs + A::kTableAnswerMs).empty());
        CHECK(r.check() == AudioRoutes::kUsable && !r.speechRefusal());
        r.guidanceStopped(5000);
        r.guidanceStarted(6000);
        asked = due(r, 6000);
        CHECK(asked.size() == 1 && starts(asked[0], "build 319 "));
    }
    {
        // 0x319 refused and not judged yet: the next voice asks 0x31A, not 0x319 again.
        AudioRoutes r;
        usable(r, 0);
        session(r, 50, {kFm});
        r.microphone(true, 100);
        r.guidanceStarted(200);
        std::vector<std::string> asked = due(r, 200);
        answer(r, A::kBuildFkt, A::kOpErrorAck, handleOf(asked[0]), 240);
        asked = routesDue(r, 260, {kFm});
        CHECK(asked.size() == 1 && starts(asked[0], "build 31a "));
        answer(r, A::kBuildFkt, A::kOpResultAck, handleOf(asked[0]), 300);
        r.guidanceStopped(310);
        const std::vector<std::string> back = routesDue(r, 310 + A::kGuidanceTailMs, {kFm, A::kGuidanceConnection});
        CHECK(givenBack(r, back[0], A::kOpResultAck, 320 + A::kGuidanceTailMs, {kFm}).empty());
        r.guidanceStarted(2000);
        asked = due(r, 2000);
        CHECK(2000 < 240 + A::kJudgeMs && asked.size() == 1 && starts(asked[0], "build 31a "));
    }
    {
        // The source 0x315 had replaced before the sound went off is not built again after it.
        AudioRoutes r;
        usable(r, 0);
        session(r, 50, {kFm});
        granted(r, handleOf(askMedia(r, {kFm}, 100)), 200, {A::kMediaConnection});
        CHECK(r.previousSource() == kFm);
        routesDue(r, 4000, {});  // dropped with everything else
        CHECK(due(r, 4000 + A::kReaskMs) == std::vector<std::string>(1, "get"));
        sendTable(r, {}, 4010 + A::kReaskMs);
        const std::vector<std::string> again = due(r, 4010 + A::kReaskMs);
        answer(r, A::kBuildFkt, A::kOpErrorAck, handleOf(again[0]), 6050);
        routesDue(r, 6050, {});
        granted(r, handleOf(askMedia(r, {kOther}, 20000)), 20100, {A::kMediaConnection, kOther});
        due(r, 20100 + A::kLearnMs);
        sendTable(r, {A::kMediaConnection, kOther}, 20110 + A::kLearnMs);
        r.sessionEnded(40000);
        r.outputsClosed(true, true);
        const std::vector<std::string> back = routesDue(r, 40000, {A::kMediaConnection, kOther});
        CHECK(back.size() == 1 && starts(back[0], "remove 315 "));
    }
    puts(
        "PASS audio routes, the car's sound off: a route refused while the table is or becomes empty is asked again at "
        "the next sound, the music, the prompts and the Assistant's voice; an old table is read again first");
}

// Prompts: 0x31A at each one, kept 1.5 s after it and until its output played it, then given back.
void checkGuidance() {
    AudioRoutes r;
    usable(r, 0);
    session(r, 500, {kFm});
    r.guidanceStarted(1000);
    const std::vector<std::string> build = due(r, 1000);
    CHECK(build.size() == 1 && starts(build[0], "build 31a "));
    CHECK(!r.guidanceHeld());
    answer(r, A::kBuildFkt, A::kOpProcessingAck, handleOf(build[0]), 4500);  // the first one may be slow
    CHECK(due(r, 1000 + A::kGuidanceAnswerMs).size() <= 1 && r.check() == AudioRoutes::kUsable);
    answer(r, A::kBuildFkt, A::kOpResultAck, handleOf(build[0]), 6000);
    CHECK(r.guidanceHeld());
    due(r, 6000);
    sendTable(r, {kFm, A::kGuidanceConnection}, 6050);
    r.guidanceStopped(7000);
    CHECK(routesDue(r, 7000 + A::kGuidanceTailMs - 1, {kFm, A::kGuidanceConnection}).empty() && r.guidanceHeld());
    r.guidanceStarted(8000);  // the next prompt within the tail: kept
    r.guidanceStopped(9000);
    CHECK(routesDue(r, 8000 + A::kGuidanceTailMs, {kFm, A::kGuidanceConnection}).empty() && r.guidanceHeld());
    r.guidanceDraining(true);  // its output still plays it: kept
    CHECK(routesDue(r, 9000 + A::kGuidanceTailMs, {kFm, A::kGuidanceConnection}).empty() && r.guidanceHeld());
    r.guidanceDraining(false);
    const std::vector<std::string> back = routesDue(r, 9000 + A::kGuidanceTailMs + 100, {kFm, A::kGuidanceConnection});
    CHECK(back.size() == 1 && starts(back[0], "remove 31a "));
    CHECK(!r.guidanceHeld());
    // A prompt starts and ends while the route is given back: built again afterwards, and given back after it.
    r.guidanceStarted(10700);
    r.guidanceStopped(10800);
    const std::vector<std::string> rebuild = givenBack(r, back[0], A::kOpResultAck, 10900, {kFm});
    CHECK(rebuild.size() == 1 && starts(rebuild[0], "build 31a "));
    answer(r, A::kBuildFkt, A::kOpResultAck, handleOf(rebuild[0]), 11000);
    CHECK(r.guidanceHeld());
    const std::vector<std::string> release = routesDue(r, 10800 + A::kGuidanceTailMs, {kFm, A::kGuidanceConnection});
    CHECK(release.size() == 1 && starts(release[0], "remove 31a "));
    CHECK(givenBack(r, release[0], A::kOpResultAck, 12500, {kFm}).empty() && r.idle());
    // CarPlay's prompt route held by someone else in the last table: no build, this prompt is not heard.
    due(r, 13000);
    sendTable(r, {kFm, A::kGuidanceConnection}, 13000);
    r.takeGuidanceDropped();
    r.guidanceStarted(13100);
    CHECK(routesDue(r, 13100, {kFm, A::kGuidanceConnection}).empty() && !r.guidanceHeld() && r.idle());
    CHECK(r.takeGuidanceDropped() && !r.takeGuidanceDropped());  // what it left for the output goes
    r.guidanceStopped(13200);
    sendTable(r, {kFm}, 14000);
    // Refused: refused for what follows; the media route of this session is not touched.
    const uint16_t media = handleOf(askMedia(r, {kFm}, 15000));
    granted(r, media, 15100, {A::kMediaConnection});
    r.guidanceStarted(16000);
    const std::vector<std::string> again = routesDue(r, 16000, {A::kMediaConnection});
    CHECK(again.size() == 1 && starts(again[0], "build 31a "));
    answer(r, A::kBuildFkt, A::kOpErrorAck, handleOf(again[0]), 16100);
    CHECK(routesDue(r, 16100, {A::kMediaConnection}).empty() && r.check() == AudioRoutes::kUsable);
    CHECK(routesDue(r, 16100 + A::kJudgeMs, {A::kMediaConnection}).empty());
    CHECK(r.check() == AudioRoutes::kRefused && r.mediaHeld() && !r.guidanceHeld() && !r.takeLost());
    puts(
        "PASS audio routes, guidance: 0x31A per prompt, kept for the next and while it plays, given back 1.5 s after; "
        "a prompt during the giving back is not stranded");
}

// A route given back that stays in the table, or whose answer never comes: removed again, 3 requests in all.
void checkGiveBackChecked() {
    AudioRoutes r;
    usable(r, 0);
    session(r, 50, {kFm});
    r.guidanceStarted(100);
    const std::vector<std::string> build = due(r, 100);
    answer(r, A::kBuildFkt, A::kOpResultAck, handleOf(build[0]), 200);
    due(r, 200);
    sendTable(r, {kFm, A::kGuidanceConnection}, 250);
    r.guidanceStopped(300);
    const std::vector<std::string> first = routesDue(r, 300 + A::kGuidanceTailMs, {kFm, A::kGuidanceConnection});
    CHECK(first.size() == 1 && starts(first[0], "remove 31a "));
    // No answer: the table is read, the route still there, removed again.
    const uint32_t t1 = 300 + A::kGuidanceTailMs + A::kGiveBackAnswerMs;
    const std::vector<std::string> read = due(r, t1);
    CHECK(read.size() == 1 && read[0] == "get");
    sendTable(r, {kFm, A::kGuidanceConnection}, t1 + 10);
    const std::vector<std::string> second = due(r, t1 + 10);
    CHECK(second.size() == 1 && starts(second[0], "remove 31a ") && handleOf(second[0]) != handleOf(first[0]));
    // Answered, still listed: the third and last.
    const std::vector<std::string> third =
        givenBack(r, second[0], A::kOpResultAck, t1 + 100, {kFm, A::kGuidanceConnection});
    CHECK(third.size() == 1 && starts(third[0], "remove 31a "));
    // No table at all after it: given up, refused.
    answer(r, A::kRemoveFkt, A::kOpResultAck, handleOf(third[0]), t1 + 200);
    due(r, t1 + 200);
    sendTable(r, {kFm, A::kGuidanceConnection}, t1 + 300);
    CHECK(r.idle() && r.check() == AudioRoutes::kRefused && !strcmp(r.refusal(), "the car kept CarPlay's sound route"));
    // No table at all after the last removal: given up, refused all the same.
    AudioRoutes s;
    usable(s, 0);
    session(s, 50, {kFm});
    s.guidanceStarted(100);
    const std::vector<std::string> sb = due(s, 100);
    answer(s, A::kBuildFkt, A::kOpResultAck, handleOf(sb[0]), 200);
    due(s, 200);
    sendTable(s, {kFm, A::kGuidanceConnection}, 250);
    s.guidanceStopped(300);
    uint32_t t = 300 + A::kGuidanceTailMs;
    std::vector<std::string> back = routesDue(s, t, {kFm, A::kGuidanceConnection});
    for (int tries = 0; tries < 3; ++tries) {
        CHECK(back.size() == 1 && starts(back[0], "remove 31a "));
        answer(s, A::kRemoveFkt, A::kOpResultAck, handleOf(back[0]), t + 10);
        CHECK(due(s, t + 10).size() == 1);  // the table asked, never answered
        t += 10 + 2 * A::kTableAnswerMs;
        back = due(s, t);
        if (tries < 2) {
            CHECK(s.check() == AudioRoutes::kUsable);
        }
    }
    CHECK(s.idle() && s.check() == AudioRoutes::kRefused &&
          !strcmp(s.refusal(), "the car's ConnectionMaster stopped answering"));
    puts("PASS audio routes, giving back: the table read after it; still there or unanswered, removed again, 3 tries");
}

// vmostd did not take a request: it is not done, and is sent again a moment later.
void checkNotSent() {
    AudioRoutes r;
    usable(r, 0);
    session(r, 50, {kFm});
    r.guidanceStarted(100);
    RouteRequest q;
    CHECK(r.nextRequest(100, q) && q.fkt == A::kBuildFkt);
    r.notSent(q, 100);
    CHECK(r.dueInMs(100) > 0 && due(r, 100 + A::kResendMs - 1).empty());
    const std::vector<std::string> again = due(r, 100 + A::kResendMs);
    CHECK(again.size() == 1 && starts(again[0], "build 31a ") && handleOf(again[0]) == ((q.data[0] << 8) | q.data[1]));
    answer(r, A::kBuildFkt, A::kOpResultAck, handleOf(again[0]), 700);
    CHECK(r.guidanceHeld());
    // vmostd said no, but the car got it and answers while it waits to go again: it is not sent a second time.
    AudioRoutes s;
    usable(s, 0);
    session(s, 50, {kFm});
    s.guidanceStarted(100);
    CHECK(s.nextRequest(100, q) && q.fkt == A::kBuildFkt);
    s.notSent(q, 100);
    answer(s, A::kBuildFkt, A::kOpResultAck, static_cast<uint16_t>((q.data[0] << 8) | q.data[1]), 200);
    CHECK(s.guidanceHeld() && routesDue(s, 100 + A::kResendMs, {kFm, A::kGuidanceConnection}).empty());
    puts("PASS audio routes, a request vmostd refused: sent again 500 ms later, never taken as done");
}

// One table read at a time: a read wanted while another is unanswered waits for it, or for its 2 s, without the
// reader spinning meanwhile (due() checks that nothing is due once what was due is taken).
void checkOneReadAtATime() {
    AudioRoutes r;
    usable(r, 0);
    session(r, 50, {kFm});
    r.mediaStarted(100);
    const std::vector<std::string> snapshot = due(r, 100);  // left unanswered
    CHECK(snapshot.size() == 1 && snapshot[0] == "get");
    r.guidanceStarted(150);
    const std::vector<std::string> build = due(r, 150);
    CHECK(build.size() == 1 && starts(build[0], "build 31a "));
    answer(r, A::kBuildFkt, A::kOpResultAck, handleOf(build[0]), 200);  // a read wanted, the snapshot's outstanding
    CHECK(due(r, 200).empty() && due(r, 100 + A::kTableAnswerMs - 1).empty());
    const std::vector<std::string> later = due(r, 100 + A::kTableAnswerMs);
    CHECK(later.size() == 2 && later[0] == "get" && starts(later[1], "build 315 "));  // asked without its snapshot
    puts("PASS audio routes, one table read at a time, the next one 2 s after an unanswered one");
}

// The service stops: a route being asked is removed at once, a held one given back once its output is closed.
void checkClosing() {
    {
        AudioRoutes r;
        usable(r, 0);
        session(r, 50, {kFm});
        const uint16_t h = handleOf(askMedia(r, {kFm}, 100));
        granted(r, h, 200, {A::kMediaConnection});
        r.guidanceStarted(400);
        const std::vector<std::string> g = due(r, 400);
        answer(r, A::kBuildFkt, A::kOpResultAck, handleOf(g[0]), 500);
        CHECK(r.mediaHeld() && r.guidanceHeld());
        r.outputsClosed(false, false);
        r.closing(1000);
        CHECK(!r.mediaHeld() && !r.guidanceHeld());
        CHECK(routesDue(r, 1000, {A::kMediaConnection, A::kGuidanceConnection})
                  .empty());  // the outputs still open: nothing given back yet
        r.outputsClosed(true, true);
        const std::vector<std::string> back = routesDue(r, 1000, {A::kMediaConnection, A::kGuidanceConnection});
        CHECK(back.size() == 2 && starts(back[0], "build 1 ") && starts(back[1], "remove 31a "));
        r.mediaStarted(1100);
        r.guidanceStarted(1100);
        CHECK(routesDue(r, 1100, {A::kMediaConnection, A::kGuidanceConnection}).empty());
        CHECK(givenBack(r, back[0], A::kOpResultAck, 1200, {kFm, A::kGuidanceConnection}).empty() && !r.idle());
        CHECK(givenBack(r, back[1], A::kOpResultAck, 1300, {kFm}).empty() && r.idle());
    }
    {
        AudioRoutes r;  // stopped while 0x315 is asked: its removal sent at once, behind the build
        usable(r, 0);
        session(r, 50, {kFm});
        const uint16_t h = handleOf(askMedia(r, {kFm}, 100));
        r.closing(500);
        const std::vector<std::string> remove = due(r, 500);
        CHECK(remove.size() == 1 && starts(remove[0], "remove 315 ") && handleOf(remove[0]) != h);
        answer(r, A::kBuildFkt, A::kOpResultAck, h, 3000);  // the build's late grant: the removal follows it
        CHECK(!r.mediaHeld());
        CHECK(givenBack(r, remove[0], A::kOpResultAck, 3100, {kFm}).empty() && r.idle());
    }
    {
        AudioRoutes r;  // the same, answered out of order: the removal first, then the build's grant
        usable(r, 0);
        session(r, 50, {kFm});
        const uint16_t h = handleOf(askMedia(r, {kFm}, 100));
        r.closing(500);
        const std::vector<std::string> remove = due(r, 500);
        CHECK(givenBack(r, remove[0], A::kOpErrorAck, 600, {kFm}).empty() && !r.idle());  // not idle: h may come
        answer(r, A::kBuildFkt, A::kOpResultAck, h, 3000);
        const std::vector<std::string> again = due(r, 3000);
        CHECK(again.size() == 1 && starts(again[0], "remove 315 "));
        CHECK(givenBack(r, again[0], A::kOpResultAck, 3100, {kFm}).empty() && r.idle());
    }
    puts(
        "PASS audio routes, closing: the outputs closed first, both routes given back, a route being asked removed "
        "at once, nothing asked after");
}

// A service killed while the car holds its routes (#521): what is to be given back is told at each step, from the
// request to the table that shows the route gone, and the next service gives back what its first table still lists, as
// a stop does, before anything is asked.
void checkLeftByAKilledService() {
    typedef std::vector<uint16_t> List;
    const uint16_t media = A::kMediaConnection, guidance = A::kGuidanceConnection, speech = A::kSpeechConnection;
    {
        AudioRoutes r;
        usable(r, 0);
        session(r, 50, {kFm, kNavOwn});
        CHECK(r.toGiveBack().empty());
        const uint16_t h = handleOf(askMedia(r, {kFm, kNavOwn}, 100));
        CHECK(r.toGiveBack() == List({media}));  // sent: the car may grant it once we are gone
        granted(r, h, 200, {media, kNavOwn});
        CHECK(r.toGiveBack() == List({media, kFm}));
        r.guidanceStarted(400);
        const std::vector<std::string> prompt = due(r, 400);
        CHECK(prompt.size() == 1 && r.toGiveBack() == List({media, guidance, kFm}));
        answer(r, A::kBuildFkt, A::kOpResultAck, handleOf(prompt[0]), 450);
        CHECK(routesDue(r, 450, {media, guidance, kNavOwn}).empty());
        r.guidanceStopped(500);
        const uint32_t t = 500 + A::kGuidanceTailMs;
        const std::vector<std::string> remove = routesDue(r, t, {media, guidance, kNavOwn});
        CHECK(remove.size() == 1 && r.toGiveBack() == List({media, guidance, kFm}));
        CHECK(givenBack(r, remove[0], A::kOpResultAck, t + 10, {media, kNavOwn}).empty());
        CHECK(r.toGiveBack() == List({media, kFm}));
        r.sessionEnded(t + 100);
        const std::vector<std::string> back = routesDue(r, t + 100, {media, kNavOwn});
        CHECK(back.size() == 1 && r.toGiveBack() == List({media, kFm}));  // until 0x315 is seen gone
        const std::vector<std::string> last = givenBack(r, back[0], A::kOpErrorAck, t + 200, {media, kNavOwn});
        CHECK(last.size() == 1 && starts(last[0], "remove 315 ") && r.toGiveBack() == List({media}));  // FM refused
        CHECK(givenBack(r, last[0], A::kOpResultAck, t + 300, {kNavOwn}).empty() && r.toGiveBack().empty());
    }
    {
        AudioRoutes r;  // a build given up counts until it can no longer be answered
        usable(r, 0);
        session(r, 50, {kFm});
        askMedia(r, {kFm}, 100);
        r.closing(500);
        const std::vector<std::string> remove = due(r, 500);
        CHECK(givenBack(r, remove[0], A::kOpErrorAck, 600, {kFm}).empty() && r.toGiveBack() == List({media}));
        CHECK(due(r, 200 + A::kAnswerCapMs).empty() && r.toGiveBack().empty());
    }
    {
        AudioRoutes r;  // the source 0x315 first took the place of, dropped by the car and asked again since
        usable(r, 0);
        session(r, 50, {kFm});
        granted(r, handleOf(askMedia(r, {kFm}, 100)), 200, {media});
        CHECK(due(r, 200 + A::kHeldPollMs).size() == 1);
        sendTable(r, {}, 3300);
        CHECK(r.toGiveBack().empty());  // dropped: the car holds nothing for us
        const uint32_t t = 3300 + A::kReaskMs;
        CHECK(due(r, t).size() == 1);
        sendTable(r, {}, t + 10);
        const std::vector<std::string> again = due(r, t + 10);
        CHECK(again.size() == 1 && starts(again[0], "build 315 ") && r.toGiveBack() == List({media, kFm}));
    }
    // The next service: the radio built again in the place of 0x315, and a session that comes meanwhile has its sound,
    // its music asked for once that is done.
    {
        AudioRoutes r;
        r.setReporting(true);
        r.leftToGiveBack(List({media, kFm}));
        CHECK(r.toGiveBack() == List({media, kFm}));  // until the table tells
        r.begin(0);
        CHECK(due(r, 0).size() == 1);
        sendTable(r, {media, kNavOwn}, 20);
        CHECK(r.check() == AudioRoutes::kUsable && !r.mediaHeld());
        const std::vector<std::string> back = due(r, 20);
        CHECK(back.size() == 1 && starts(back[0], "build 1 "));
        std::vector<std::string> notes;
        r.takeEvents(notes);
        CHECK(notes.size() == 2 && notes[0] == "table at start: 315 058; left by the last service: 315 001");
        CHECK(notes[1] == "gives back 0x315: builds 0x001 again (handle 0xea00)");
        session(r, 30, {media, kNavOwn});
        r.mediaStarted(60);
        CHECK(due(r, 60).empty() && !r.mediaHeld());
        const std::vector<std::string> next = givenBack(r, back[0], A::kOpResultAck, 100, {kFm, kNavOwn});
        CHECK(next.size() == 1 && next[0] == "get" && r.toGiveBack().empty());
        sendTable(r, {kFm, kNavOwn}, 130);
        const std::vector<std::string> ask = due(r, 130);
        CHECK(ask.size() == 1 && starts(ask[0], "build 315 "));
        granted(r, handleOf(ask[0]), 200, {media, kNavOwn});
        CHECK(r.mediaHeld() && r.previousSource() == kFm);
    }
    // All three, and nothing known of what 0x315 took the place of: each removed.
    {
        AudioRoutes r;
        r.leftToGiveBack(List({media, guidance, speech}));
        r.begin(0);
        due(r, 0);
        sendTable(r, {speech, kNavOwn, guidance, media}, 20);
        const std::vector<std::string> back = due(r, 20);
        CHECK(back.size() == 3 && starts(back[0], "remove 315 ") && starts(back[1], "remove 31a ") &&
              starts(back[2], "remove 319 "));
        CHECK(givenBack(r, back[0], A::kOpResultAck, 100, {speech, kNavOwn, guidance}).empty());
        CHECK(givenBack(r, back[1], A::kOpResultAck, 200, {speech, kNavOwn}).empty());
        CHECK(r.toGiveBack() == List({speech}));
        CHECK(givenBack(r, back[2], A::kOpResultAck, 300, {kNavOwn}).empty());
        CHECK(r.idle() && r.check() == AudioRoutes::kUsable && r.toGiveBack().empty());
    }
    // Gone since, the driver having picked the radio: nothing asked, the radio left alone.
    {
        AudioRoutes r;
        r.leftToGiveBack(List({media, guidance, kBtAudio}));
        r.begin(0);
        due(r, 0);
        sendTable(r, {kFm}, 20);
        CHECK(due(r, 20).empty() && r.idle() && r.check() == AudioRoutes::kUsable && r.toGiveBack().empty());
        session(r, 1000, {kFm});
        CHECK(!r.previousSource() && starts(askMedia(r, {kFm}, 1100), "build 315 "));
    }
    // A route that is not one of those left is an iPhone's, as ever: it is not touched, and refuses the sound.
    {
        AudioRoutes r;
        r.leftToGiveBack(List({guidance}));
        r.begin(0);
        due(r, 0);
        sendTable(r, {media, guidance}, 20);
        CHECK(r.check() == AudioRoutes::kRefused && !strcmp(r.refusal(), "CarPlay's sound routes are in use"));
        const std::vector<std::string> back = due(r, 20);
        CHECK(back.size() == 1 && starts(back[0], "remove 31a "));
        CHECK(givenBack(r, back[0], A::kOpResultAck, 100, {media}).empty() && r.idle());
        AudioRoutes g;  // the same for CarPlay's prompts
        g.leftToGiveBack(List({media}));
        g.begin(0);
        due(g, 0);
        sendTable(g, {media, guidance}, 20);
        CHECK(g.check() == AudioRoutes::kRefused && has(due(g, 20), "remove 315 "));
    }
    // The car keeps it: three removals, then the sound is refused; forgotten once the service serves CarPlay's source
    // itself, as any refusal of its routes.
    {
        AudioRoutes r;
        r.leftToGiveBack(List({media}));
        r.begin(0);
        due(r, 0);
        sendTable(r, {media}, 20);
        std::vector<std::string> back = due(r, 20);
        for (unsigned i = 0; i < A::kGiveBackTries; ++i) {
            CHECK(back.size() == 1 && starts(back[0], "remove 315 ") && r.check() == AudioRoutes::kUsable);
            back = givenBack(r, back[0], A::kOpErrorAck, 100 + i * 100, {media});
        }
        CHECK(back.empty() && r.idle() && r.check() == AudioRoutes::kRefused && r.toGiveBack().empty() &&
              !strcmp(r.refusal(), "the car kept CarPlay's sound route"));
        r.setOwnSource(true, 1000);
        CHECK(due(r, 1000).size() == 1);
        sendTable(r, {media}, 1010);
        CHECK(r.check() == AudioRoutes::kUsable && due(r, 1010).empty());
    }
    // Stopped before any table came: what was left is still to be given back, by the next one.
    {
        AudioRoutes r;
        r.leftToGiveBack(List({media, kFm}));
        r.begin(0);
        due(r, 0);
        r.closing(100);
        CHECK(r.idle() && due(r, 100).empty() && r.toGiveBack() == List({media, kFm}));
    }
    CHECK(A::formatConnections(List({media, kFm, guidance})) == "315 001 31a" && A::formatConnections(List()).empty());
    CHECK(A::readConnections("315 001 31a") == List({media, kFm, guidance}));
    CHECK(A::readConnections("315\n") == List({media}) && A::readConnections("").empty());
    CHECK(A::readConnections("315 table") == List({media}) && A::readConnections("fffff 315").empty());
    puts(
        "PASS audio routes, a killed service: what the car holds told from the request to the table that shows it "
        "gone; "
        "given back by the next one before anything is asked, unless it went meanwhile or is an iPhone's");
}

// The vMOST link lost with the music held: the phone told, refused, nothing more asked (nothing could be sent).
void checkLinkLost() {
    AudioRoutes r;
    usable(r, 0);
    session(r, 50, {kFm});
    const uint16_t h = handleOf(askMedia(r, {kFm}, 100));
    granted(r, h, 200, {A::kMediaConnection});
    r.linkLost(300);
    CHECK(r.takeLost() && !r.mediaHeld() && r.check() == AudioRoutes::kRefused &&
          !strcmp(r.refusal(), "the vMOST link to the car was lost"));
    const char* why = nullptr;
    CHECK(!r.sessionAsks(400, why));
    puts("PASS audio routes, link lost: the phone told for its music, refused for what follows");
}

// The Assistant's voice (a prompt while the phone's microphone is open, or within 5 s after it closed): 0x319, Siri's
// route, asked for it alone and given back after it as a prompt's; 0x31A for every other prompt.
void checkSpeech() {
    AudioRoutes r;
    usable(r, 0);
    session(r, 50, {kFm});
    // No microphone: a prompt is a prompt.
    r.guidanceStarted(100);
    std::vector<std::string> asked = due(r, 100);
    CHECK(asked.size() == 1 && starts(asked[0], "build 31a ") && !r.promptOnSpeech());
    answer(r, A::kBuildFkt, A::kOpResultAck, handleOf(asked[0]), 200);
    r.guidanceStopped(300);
    std::vector<std::string> back = routesDue(r, 300 + A::kGuidanceTailMs, {kFm, A::kGuidanceConnection});
    CHECK(back.size() == 1 && starts(back[0], "remove 31a "));
    CHECK(givenBack(r, back[0], A::kOpResultAck, 2000, {kFm}).empty() && r.idle());
    // The Assistant listens, then speaks: 0x319, held for its voice only, given back 1.5 s after it as a prompt's.
    r.microphone(true, 3000);
    r.guidanceStarted(3100);  // its tone while it listens
    asked = due(r, 3100);
    CHECK(asked.size() == 1 && starts(asked[0], "build 319 ") && r.promptOnSpeech() && !r.guidanceHeld());
    answer(r, A::kBuildFkt, A::kOpResultAck, handleOf(asked[0]), 3150);
    CHECK(r.guidanceHeld() && r.promptOnSpeech());
    CHECK(routesDue(r, 3150, {kFm, A::kSpeechConnection}).empty());
    r.guidanceStopped(3300);
    r.microphone(false, 4000);
    r.guidanceStarted(4500);  // the answer, within the tail of the tone: kept on 0x319
    CHECK(routesDue(r, 4500, {kFm, A::kSpeechConnection}).empty() && r.guidanceHeld() && r.promptOnSpeech());
    r.guidanceStopped(10000);
    CHECK(routesDue(r, 10000 + A::kGuidanceTailMs - 1, {kFm, A::kSpeechConnection}).empty() && r.guidanceHeld());
    back = routesDue(r, 10000 + A::kGuidanceTailMs, {kFm, A::kSpeechConnection});
    CHECK(back.size() == 1 && starts(back[0], "remove 319 ") && !r.guidanceHeld());
    CHECK(givenBack(r, back[0], A::kOpResultAck, 12000, {kFm}).empty() && r.idle());
    // The answer starts after its tone's route was given back, within 5 s of the microphone's close: 0x319 again.
    r.microphone(true, 13000);
    r.microphone(false, 14000);
    r.guidanceStarted(14000 + A::kVoiceAnswerMs - 1);
    asked = due(r, 14000 + A::kVoiceAnswerMs - 1);
    CHECK(asked.size() == 1 && starts(asked[0], "build 319 "));
    answer(r, A::kBuildFkt, A::kOpResultAck, handleOf(asked[0]), 19100);
    r.guidanceStopped(19200);
    back = routesDue(r, 19200 + A::kGuidanceTailMs, {kFm, A::kSpeechConnection});
    CHECK(givenBack(r, back[0], A::kOpResultAck, 21000, {kFm}).empty() && r.idle());
    // 5 s after the microphone closed, or never opened in this session: a navigation prompt again.
    r.microphone(true, 22000);
    r.microphone(false, 23000);
    r.guidanceStarted(23000 + A::kVoiceAnswerMs);
    asked = due(r, 23000 + A::kVoiceAnswerMs);
    CHECK(asked.size() == 1 && starts(asked[0], "build 31a ") && !r.promptOnSpeech());
    answer(r, A::kBuildFkt, A::kOpResultAck, handleOf(asked[0]), 28100);
    // The Assistant opens during the tail of that prompt: its voice stays on the held 0x31A, as before.
    r.guidanceStopped(28200);
    r.microphone(true, 28300);
    r.guidanceStarted(28400);
    CHECK(routesDue(r, 28400, {kFm, A::kGuidanceConnection}).empty() && r.guidanceHeld() && !r.promptOnSpeech());
    r.guidanceStopped(28500);
    r.microphone(false, 28500);
    back = routesDue(r, 28500 + A::kGuidanceTailMs, {kFm, A::kGuidanceConnection});
    CHECK(back.size() == 1 && starts(back[0], "remove 31a "));
    CHECK(givenBack(r, back[0], A::kOpResultAck, 30500, {kFm}).empty() && r.idle());
    // The Assistant asks back: the phone wants the microphone as its voice ends, and the capture is busy as long as
    // 0x319 is there. Nothing while the voice still comes or plays; then the route goes back at once, not 1.5 s later.
    r.microphone(true, 30600);
    r.microphone(false, 30610);
    r.guidanceStarted(30620);
    asked = due(r, 30620);
    CHECK(asked.size() == 1 && starts(asked[0], "build 319 "));
    answer(r, A::kBuildFkt, A::kOpResultAck, handleOf(asked[0]), 30630);
    r.microphone(true, 30640);
    r.microphoneBlocked(30650);
    CHECK(routesDue(r, 30650, {kFm, A::kSpeechConnection}).empty() && r.guidanceHeld());  // still speaking
    r.guidanceStopped(30700);
    CHECK(routesDue(r, 30700, {kFm, A::kSpeechConnection}).empty() && r.guidanceHeld());  // a capture that opens
    r.guidanceDraining(true);
    r.microphoneBlocked(30750);
    CHECK(routesDue(r, 30750, {kFm, A::kSpeechConnection}).empty() && r.guidanceHeld());  // its end still plays
    r.guidanceDraining(false);
    CHECK(r.dueInMs(30800) == 0);
    back = routesDue(r, 30800, {kFm, A::kSpeechConnection});
    CHECK(back.size() == 1 && starts(back[0], "remove 319 "));
    CHECK(givenBack(r, back[0], A::kOpResultAck, 30850, {kFm}).empty() && r.idle());
    r.microphone(false, 30900);
    // Only the Assistant's route, and only for a microphone the phone wants: a prompt's 0x31A keeps its tail.
    r.guidanceStarted(36000);
    asked = due(r, 36000);
    CHECK(asked.size() == 1 && starts(asked[0], "build 31a "));
    answer(r, A::kBuildFkt, A::kOpResultAck, handleOf(asked[0]), 36050);
    r.guidanceStopped(36100);
    r.microphoneBlocked(36150);
    r.microphone(true, 36200);
    r.microphoneBlocked(36250);
    CHECK(routesDue(r, 36250, {kFm, A::kGuidanceConnection}).empty() && r.guidanceHeld());
    r.microphone(false, 36300);
    back = routesDue(r, 36100 + A::kGuidanceTailMs, {kFm, A::kGuidanceConnection});
    CHECK(givenBack(r, back[0], A::kOpResultAck, 38000, {kFm}).empty() && r.idle());
    // A session that ends forgets its microphone: the next one's first prompt is a prompt.
    r.microphone(true, 41000);
    r.sessionEnded(41100);
    session(r, 41200, {kFm});
    r.guidanceStarted(41300);
    asked = due(r, 41300);
    CHECK(asked.size() == 1 && starts(asked[0], "build 31a "));
    CHECK(r.check() == AudioRoutes::kUsable && !r.speechRefusal());
    puts(
        "PASS audio routes, the Assistant's voice: 0x319 while the microphone is open and for the answer within 5 s "
        "after, given back 1.5 s after it, at once when it keeps the microphone busy; 0x31A for every other prompt, a "
        "held route keeps the next prompt");
}

// A build asked at `now` and granted at once; which one.
std::string grantedNow(AudioRoutes& r, uint32_t now, std::initializer_list<uint16_t> car) {
    const std::vector<std::string> asked = routesDue(r, now, car);
    CHECK(asked.size() == 1 && starts(asked[0], "build "));
    answer(r, A::kBuildFkt, A::kOpResultAck, handleOf(asked[0]), now);
    return asked[0].substr(0, 9);
}

// A removal asked at `now`, done: the car's table follows. Which one.
std::string removedNow(AudioRoutes& r, uint32_t now, std::initializer_list<uint16_t> car) {
    const std::vector<std::string> asked = due(r, now);
    size_t i = 0;
    while (i < asked.size() && asked[i] == "get") {
        ++i;
    }
    CHECK(i < asked.size() && starts(asked[i], "remove "));
    answer(r, A::kRemoveFkt, A::kOpResultAck, handleOf(asked[i]), now);
    due(r, now);
    sendTable(r, car, now);
    return asked[i].substr(0, 10);
}

// The phone's Assistant from its start to its end, the radio playing: the voice's route from the moment the car's
// capture is open, while it speaks, listens and thinks. Never for its voice session alone.
void checkConversation() {
    const uint16_t kSpeech = A::kSpeechConnection, kAlt = A::kGuidanceConnection;
    AudioRoutes r;
    usable(r, 0);
    session(r, 50, {kFm});
    // The order of the phones seen: the session, the microphone, then the tone. 0x319 before the tone, once.
    r.assistant(true, 1000);
    r.microphone(true, 1000);
    CHECK(due(r, 1005).empty());  // not before the capture is open: 0x319 would keep it busy
    r.capture(true, 1010);
    CHECK(r.dueInMs(1010) == 0 && grantedNow(r, 1010, {kFm}) == "build 319" && !r.guidanceHeld());
    r.guidanceStarted(1200);
    CHECK(routesDue(r, 1200, {kFm, kSpeech}).empty() && r.guidanceHeld() && r.promptOnSpeech());
    r.guidanceStopped(1800);
    // The driver speaks for 20 s, the phone thinks for 10 s: nothing is given back. Its answer needs no request.
    for (uint32_t t = 1800; t <= 21000; t += 100) {
        CHECK(routesDue(r, t, {kFm, kSpeech}).empty());
    }
    CHECK(!r.guidanceHeld());  // nothing to play: its output may close
    r.microphone(false, 21000);
    for (uint32_t t = 21000; t <= 31000; t += 100) {
        CHECK(routesDue(r, t, {kFm, kSpeech}).empty());
    }
    r.guidanceStarted(31000);
    CHECK(routesDue(r, 31000, {kFm, kSpeech}).empty() && r.guidanceHeld() && r.promptOnSpeech());
    r.guidanceStopped(35000);
    // The session ends as its last words still play: given back once they have, without the 1.5 s of a tail.
    r.guidanceDraining(true);
    r.assistant(false, 35010);
    CHECK(routesDue(r, 35010, {kFm, kSpeech}).empty() && r.guidanceHeld());
    r.guidanceDraining(false);
    CHECK(removedNow(r, 35200, {kFm}) == "remove 319" && r.idle());
    // The session alone, a message read aloud: a prompt's route, and nothing kept after it.
    r.assistant(true, 40000);
    CHECK(due(r, 40000).empty());
    r.guidanceStarted(42000);
    CHECK(grantedNow(r, 42000, {kFm}) == "build 31a");
    CHECK(routesDue(r, 42010, {kFm, kAlt}).empty());
    r.guidanceStopped(43000);
    // It asks for the reply: the microphone opens under 0x31A, 0x319 takes over once the message has played its end.
    r.microphone(true, 43010);
    r.capture(true, 43020);
    CHECK(routesDue(r, 43020, {kFm, kAlt}).empty() && r.guidanceHeld() && !r.promptOnSpeech());
    std::vector<std::string> both = routesDue(r, 43000 + A::kGuidanceTailMs, {kFm, kAlt});
    CHECK(both.size() == 2 && has(both, "build 319 ") && has(both, "remove 31a ") && r.promptOnSpeech());
    for (size_t i = 0; i < both.size(); ++i) {
        answer(r, starts(both[i], "build") ? A::kBuildFkt : A::kRemoveFkt, A::kOpResultAck, handleOf(both[i]), 44600);
    }
    CHECK(routesDue(r, 44600, {kFm, kSpeech}).empty());
    // A second question: the capture is busy under 0x319, which goes at once, and comes back once the capture is open.
    r.microphone(false, 50000);
    r.guidanceStarted(50100);
    CHECK(routesDue(r, 50100, {kFm, kSpeech}).empty() && r.guidanceHeld());
    r.microphone(true, 52000);
    r.microphoneBlocked(52010);
    CHECK(routesDue(r, 52010, {kFm, kSpeech}).empty() && r.guidanceHeld());  // it still speaks
    r.guidanceStopped(52100);
    r.microphoneBlocked(52110);
    std::vector<std::string> back = routesDue(r, 52110, {kFm, kSpeech});
    CHECK(back.size() == 1 && starts(back[0], "remove 319 "));
    r.capture(true, 52500);  // the car frees the microphone a moment before its answer
    CHECK(routesDue(r, 52500, {kFm}).empty());
    answer(r, A::kRemoveFkt, A::kOpResultAck, handleOf(back[0]), 52540);
    CHECK(due(r, 52540).size() == 1);
    sendTable(r, {kFm}, 52560);
    CHECK(grantedNow(r, 52560, {kFm}) == "build 319");
    CHECK(routesDue(r, 52570, {kFm, kSpeech}).empty());
    // The same with nothing spoken in between, the voice's tail long over: at once too.
    r.microphone(false, 56000);
    CHECK(routesDue(r, 57000, {kFm, kSpeech}).empty());
    r.microphone(true, 58000);
    r.microphoneBlocked(58010);
    CHECK(removedNow(r, 58010, {kFm}) == "remove 319" && r.idle());
    r.capture(true, 58100);
    CHECK(grantedNow(r, 58100, {kFm}) == "build 319");
    CHECK(routesDue(r, 58110, {kFm, kSpeech}).empty());
    // Another source takes its place (BMW's voice control): not taken back from it.
    CHECK(routesDue(r, 61200, {kFm, 0x036}).empty() && r.idle());
    r.capture(true, 61300);
    CHECK(grantedNow(r, 61300, {kFm}) == "build 319");
    CHECK(routesDue(r, 61310, {kFm, kSpeech}).empty());
    // A call: the route goes, and does not come back by itself.
    r.callChanged(true);
    CHECK(removedNow(r, 62000, {kFm}) == "remove 319" && r.idle());
    r.callChanged(false);
    CHECK(due(r, 62100).empty());
    r.capture(true, 62200);
    CHECK(grantedNow(r, 62200, {kFm}) == "build 319");
    CHECK(routesDue(r, 62210, {kFm, kSpeech}).empty());
    // The end of the session never comes: 30 s after the microphone closed. An answer longer than that counts too, not
    // a navigation prompt.
    CHECK(routesDue(r, 150000, {kFm, kSpeech}).empty());
    r.microphone(false, 150000);
    r.guidanceStarted(152000);
    CHECK(routesDue(r, 152000, {kFm, kSpeech}).empty());
    CHECK(routesDue(r, 200000, {kFm, kSpeech}).empty());
    r.guidanceStopped(200000);
    r.guidanceStarted(228000);
    CHECK(routesDue(r, 228000, {kFm, kSpeech}).empty());
    r.guidanceStopped(228500);
    CHECK(routesDue(r, 200000 + A::kConversationIdleMs - 1, {kFm, kSpeech}).empty());
    CHECK(removedNow(r, 200000 + A::kConversationIdleMs, {kFm}) == "remove 319" && r.idle());
    // The same without an answer.
    r.assistant(true, 231000);
    r.microphone(true, 231000);
    r.capture(true, 231010);
    CHECK(grantedNow(r, 231010, {kFm}) == "build 319");
    CHECK(routesDue(r, 270000, {kFm, kSpeech}).empty());
    r.microphone(false, 270000);
    CHECK(routesDue(r, 270000 + A::kConversationIdleMs - 1, {kFm, kSpeech}).empty());
    CHECK(removedNow(r, 270000 + A::kConversationIdleMs, {kFm}) == "remove 319" && r.idle());
    // Nor does the microphone ever close: two minutes after the last voice.
    r.assistant(true, 301000);
    r.microphone(true, 301000);
    r.capture(true, 301010);
    CHECK(grantedNow(r, 301010, {kFm}) == "build 319");
    CHECK(routesDue(r, 301020, {kFm, kSpeech}).empty());
    r.guidanceStarted(360000);
    CHECK(routesDue(r, 360000, {kFm, kSpeech}).empty());
    r.guidanceStopped(361000);
    CHECK(routesDue(r, 360000 + A::kConversationListenMs - 1, {kFm, kSpeech}).empty());
    CHECK(removedNow(r, 360000 + A::kConversationListenMs, {kFm}) == "remove 319" && r.idle());
    r.microphone(false, 489000);
    // The capture fails under it: given back, and not kept again in this run; the voice itself as before.
    r.assistant(true, 490000);
    r.microphone(true, 490000);
    r.capture(true, 490010);
    CHECK(grantedNow(r, 490010, {kFm}) == "build 319");
    CHECK(routesDue(r, 490020, {kFm, kSpeech}).empty());
    r.capture(false, 491000);
    CHECK(removedNow(r, 491000, {kFm}) == "remove 319" && r.idle());
    r.capture(true, 492000);
    CHECK(due(r, 492000).empty());
    r.guidanceStarted(492100);
    CHECK(grantedNow(r, 492100, {kFm}) == "build 319");
    CHECK(routesDue(r, 492110, {kFm, kSpeech}).empty());
    r.guidanceStopped(492200);
    CHECK(removedNow(r, 492200 + A::kGuidanceTailMs, {kFm}) == "remove 319" && r.idle());
    puts(
        "PASS audio routes, the Assistant's conversation: 0x319 from the capture's opening to the end of the voice "
        "session, given back for the microphone of the next question, for a call, another source or a failed capture, "
        "and without an end 30 s after the last voice, or two minutes with the microphone open");
}

// The microphone waits for the car's, busy: the phone's tone comes meanwhile, and does not keep 0x319 for itself.
void checkConversationToneWhileWaiting() {
    const uint16_t kSpeech = A::kSpeechConnection, kAlt = A::kGuidanceConnection;
    {
        AudioRoutes r;
        usable(r, 0);
        session(r, 50, {kFm});
        r.assistant(true, 1000);
        r.microphone(true, 1000);
        r.capture(true, 1010);
        CHECK(grantedNow(r, 1010, {kFm}) == "build 319");
        r.microphone(false, 3000);
        r.guidanceStarted(9000);  // a late answer, 6 s after the question
        CHECK(routesDue(r, 9000, {kFm, kSpeech}).empty() && r.promptOnSpeech());
        // It ends, the microphone is asked in the same millisecond, the tone 140 ms later: the answer's last words
        // still play.
        r.guidanceStopped(12000);
        r.guidanceDraining(true);
        r.microphone(true, 12000);
        r.microphoneBlocked(12003);
        CHECK(routesDue(r, 12003, {kFm, kSpeech}).empty() && r.promptOnSpeech());
        r.guidanceStarted(12140);
        CHECK(!r.promptOnSpeech());
        std::vector<std::string> moved = routesDue(r, 12140, {kFm, kSpeech});
        CHECK(has(moved, "build 31a "));
        // 0x319 goes as soon as its output is closed, the tone playing or not; the capture opens, 0x319 comes back
        // after the tone.
        r.guidanceDraining(false);
        std::vector<std::string> more = routesDue(r, 12300, {kFm, kSpeech});
        moved.insert(moved.end(), more.begin(), more.end());
        CHECK(moved.size() == 2 && has(moved, "remove 319 "));
        for (size_t i = 0; i < moved.size(); ++i) {
            answer(r, starts(moved[i], "build") ? A::kBuildFkt : A::kRemoveFkt, A::kOpResultAck, handleOf(moved[i]),
                   12400);
        }
        CHECK(routesDue(r, 12400, {kFm, kAlt}).empty() && r.guidanceHeld() && !r.promptOnSpeech());
        r.microphoneBlocked(12410);
        r.capture(true, 12420);
        CHECK(routesDue(r, 12420, {kFm, kAlt}).empty());
        r.guidanceStopped(12800);
        const std::vector<std::string> back = routesDue(r, 12800 + A::kGuidanceTailMs, {kFm, kAlt});
        CHECK(back.size() == 2 && has(back, "build 319 ") && has(back, "remove 31a ") && r.promptOnSpeech());
    }
    {  // Busy from the first question, for a reason that is not ours: the tone leaves 0x319 alone.
        AudioRoutes r;
        usable(r, 0);
        session(r, 50, {kFm});
        r.assistant(true, 1000);
        r.microphone(true, 1000);
        r.microphoneBlocked(1003);
        r.guidanceStarted(1200);
        CHECK(grantedNow(r, 1200, {kFm}) == "build 31a" && !r.promptOnSpeech());
        r.guidanceStopped(1500);
        CHECK(removedNow(r, 1500 + A::kGuidanceTailMs, {kFm}) == "remove 31a");
        // Closed without having opened: its answer is a voice like any other. So is the one after a capture that
        // failed.
        r.microphone(false, 5000);
        r.guidanceStarted(6000);
        CHECK(grantedNow(r, 6000, {kFm}) == "build 319" && r.promptOnSpeech());
        CHECK(routesDue(r, 6010, {kFm, kSpeech}).empty());
        r.guidanceStopped(7000);
        CHECK(removedNow(r, 7000 + A::kGuidanceTailMs, {kFm}) == "remove 319" && r.idle());
        r.microphone(true, 10000);
        r.microphoneBlocked(10003);
        r.capture(false, 10500);
        r.guidanceStarted(11000);
        CHECK(grantedNow(r, 11000, {kFm}) == "build 319" && r.promptOnSpeech());
    }
    puts(
        "PASS audio routes, the Assistant's conversation: a tone that starts while the microphone waits for the car's "
        "takes 0x31A, 0x319 given back at once, and comes back for what follows");
}

// The same where the route cannot be 0x319, or not at all.
void checkConversationWithout() {
    const uint16_t kSpeech = A::kSpeechConnection, kAlt = A::kGuidanceConnection;
    {  // The car refuses 0x319: 0x31A, its prompts' route, for the whole conversation.
        AudioRoutes r;
        usable(r, 0);
        session(r, 50, {kFm});
        r.assistant(true, 1000);
        r.microphone(true, 1000);
        r.capture(true, 1010);
        std::vector<std::string> asked = due(r, 1010);
        CHECK(asked.size() == 1 && starts(asked[0], "build 319 "));
        answer(r, A::kBuildFkt, A::kOpErrorAck, handleOf(asked[0]), 1060);
        CHECK(grantedNow(r, 1060, {kFm}) == "build 31a");
        for (uint32_t t = 1100; t < 9000; t += 100) {
            CHECK(routesDue(r, t, {kFm, kAlt}).empty());
        }
        CHECK(r.speechRefusal() && r.check() == AudioRoutes::kUsable);
        r.assistant(false, 9000);
        CHECK(removedNow(r, 9000, {kFm}) == "remove 31a" && r.idle());
    }
    {  // Someone else holds both routes (an iPhone): nothing asked, and nothing asked again and again.
        AudioRoutes r;
        usable(r, 0);
        session(r, 50, {kFm});
        r.assistant(true, 1000);
        r.microphone(true, 1000);
        sendTable(r, {kFm, kSpeech, kAlt}, 1005);
        r.capture(true, 1010);
        CHECK(routesDue(r, 1010, {kFm, kSpeech, kAlt}).empty() && r.idle());
        CHECK(routesDue(r, 1020, {kFm, kSpeech, kAlt}).empty() && r.dueInMs(1020) > 0);
    }
    {  // During a call, in a session that kept Bluetooth, with the microphone's session over: nothing.
        AudioRoutes r;
        usable(r, 0);
        session(r, 50, {kFm});
        r.callChanged(true);
        r.assistant(true, 1000);
        r.microphone(true, 1000);
        r.capture(true, 1010);
        CHECK(due(r, 1010).empty());
        r.callChanged(false);
        r.sessionEnded(2000);
        r.capture(true, 2010);  // the capture of the session that ended, late
        CHECK(due(r, 2010).empty());
        session(r, 3000, {kFm});
        r.assistant(true, 3100);
        CHECK(due(r, 3100).empty());
        r.microphone(true, 3110);
        r.microphone(false, 3120);
        r.capture(true, 3130);  // the phone closed it meanwhile
        CHECK(due(r, 3130).empty() && r.idle());
        AudioRoutes none;
        usable(none, 0);
        none.assistant(true, 1000);
        none.microphone(true, 1000);
        none.capture(true, 1010);
        CHECK(due(none, 1010).empty() && none.idle());
    }
    {  // The session ends in the middle (the cable, the link), or the service stops: given back.
        for (int stops = 0; stops < 2; ++stops) {
            AudioRoutes r;
            usable(r, 0);
            session(r, 50, {kFm});
            r.microphone(true, 1000);
            r.capture(true, 1010);
            CHECK(due(r, 1010).empty());
            r.assistant(true, 1020);  // told after the microphone: the same
            CHECK(grantedNow(r, 1020, {kFm}) == "build 319");
            CHECK(routesDue(r, 1030, {kFm, kSpeech}).empty());
            if (stops) {
                r.closing(2000);
            } else {
                r.sessionEnded(2000);
            }
            CHECK(removedNow(r, 2000, {kFm}) == "remove 319" && r.idle());
        }
    }
    puts(
        "PASS audio routes, the Assistant's conversation: 0x31A when 0x319 is refused, never over someone else's "
        "routes, during a call, without our sinks, or past the session");
}

// 0x319 never during a call, nor while someone else holds it; refused, unanswered or its output not opening: not asked
// again, the voice of the moment and the next ones on 0x31A, sound through Android Auto not refused.
void checkSpeechFallback() {
    {
        AudioRoutes r;  // a call: the Assistant's voice on 0x31A, 0x319 never asked; after the call, 0x319 again
        usable(r, 0);
        session(r, 50, {kFm});
        r.callChanged(true);
        r.microphone(true, 100);
        r.guidanceStarted(200);
        std::vector<std::string> asked = due(r, 200);
        CHECK(asked.size() == 1 && starts(asked[0], "build 31a ") && !r.promptOnSpeech());
        answer(r, A::kBuildFkt, A::kOpResultAck, handleOf(asked[0]), 300);
        r.guidanceStopped(400);
        r.microphone(false, 400);
        std::vector<std::string> back = routesDue(r, 400 + A::kGuidanceTailMs, {kFm, A::kGuidanceConnection});
        CHECK(back.size() == 1 && starts(back[0], "remove 31a "));
        CHECK(givenBack(r, back[0], A::kOpResultAck, 2000, {kFm}).empty() && r.idle());
        r.callChanged(false);
        r.microphone(true, 3000);
        r.guidanceStarted(3100);
        asked = due(r, 3100);
        CHECK(asked.size() == 1 && starts(asked[0], "build 319 "));
        // A call that begins while it is asked: nothing more is asked for the voice, its route given back after it.
        r.callChanged(true);
        answer(r, A::kBuildFkt, A::kOpResultAck, handleOf(asked[0]), 3200);
        r.guidanceStopped(3300);
        back = routesDue(r, 3300 + A::kGuidanceTailMs, {kFm, A::kSpeechConnection});
        CHECK(back.size() == 1 && starts(back[0], "remove 319 "));
        CHECK(r.check() == AudioRoutes::kUsable && !r.speechRefusal());
    }
    {
        AudioRoutes r;  // someone else holds 0x319 (an iPhone's Siri): this voice on 0x31A, not a refusal
        usable(r, 0);
        session(r, 50, {kFm, A::kSpeechConnection});
        r.microphone(true, 100);
        r.guidanceStarted(200);
        const std::vector<std::string> asked = due(r, 200);
        CHECK(asked.size() == 1 && starts(asked[0], "build 31a ") && !r.speechRefusal());
    }
    {
        AudioRoutes r;  // refused: the same voice asks 0x31A at once and plays; 0x319 never again; nothing refused
        r.setReporting(true);
        usable(r, 0);
        session(r, 50, {kFm});
        const uint16_t media = handleOf(askMedia(r, {kFm}, 60));
        granted(r, media, 95, {A::kMediaConnection});
        r.microphone(true, 100);
        r.guidanceStarted(200);
        std::vector<std::string> asked = routesDue(r, 200, {A::kMediaConnection});
        CHECK(asked.size() == 1 && starts(asked[0], "build 319 "));
        answer(r, A::kBuildFkt, A::kOpErrorAck, handleOf(asked[0]), 240);
        asked = routesDue(r, 240, {A::kMediaConnection});
        CHECK(asked.size() == 1 && starts(asked[0], "build 31a ") && !r.promptOnSpeech());
        answer(r, A::kBuildFkt, A::kOpResultAck, handleOf(asked[0]), 300);
        CHECK(r.guidanceHeld() && r.mediaHeld() && !r.takeLost() && !r.takeGuidanceDropped());
        r.guidanceStopped(400);
        r.microphone(false, 400);
        const std::vector<std::string> back =
            routesDue(r, 400 + A::kGuidanceTailMs, {A::kMediaConnection, A::kGuidanceConnection});
        CHECK(givenBack(r, back[0], A::kOpResultAck, 2000, {A::kMediaConnection}).empty());
        CHECK(!r.speechRefusal());
        CHECK(routesDue(r, 240 + A::kJudgeMs, {A::kMediaConnection}).empty());  // never empty since: it counts
        CHECK(r.check() == AudioRoutes::kUsable && !strcmp(r.speechRefusal(), "the car refused its speech route"));
        r.microphone(true, 3000);
        r.guidanceStarted(3100);
        asked = routesDue(r, 3100, {A::kMediaConnection});
        CHECK(asked.size() == 1 && starts(asked[0], "build 31a "));
        std::vector<std::string> notes;
        r.takeEvents(notes);
        bool said = false;
        for (size_t i = 0; i < notes.size(); ++i) {
            said = said || notes[i] ==
                               "0x319 not asked again: the car refused its speech route; the Assistant's voice "
                               "on 0x31a";
        }
        CHECK(said);
        const char* why = "x";
        CHECK(r.sessionAsks(4000, why) && !why);  // the next session still has its sound through Android Auto
    }
    {
        AudioRoutes r;  // never answered: removed, the voice on 0x31A meanwhile, 0x319 never again
        usable(r, 0);
        session(r, 50, {kFm});
        r.microphone(true, 100);
        r.guidanceStarted(200);
        std::vector<std::string> asked = due(r, 200);
        CHECK(asked.size() == 1 && starts(asked[0], "build 319 "));
        const uint16_t built = handleOf(asked[0]);
        const uint32_t late = 200 + A::kGuidanceAnswerMs;
        asked = due(r, late);
        CHECK(asked.size() == 2 && has(asked, "remove 319 ") && has(asked, "build 31a "));
        CHECK(r.check() == AudioRoutes::kUsable &&
              !strcmp(r.speechRefusal(), "the car did not answer for its speech route"));
        // Its grant comes once its removal was checked: 0x319 removed again, the voice's 0x31A left alone.
        const std::string removal = starts(asked[0], "remove 319 ") ? asked[0] : asked[1];
        CHECK(givenBack(r, removal, A::kOpResultAck, late + 100, {kFm}).empty());
        answer(r, A::kBuildFkt, A::kOpResultAck, built, late + 500);
        asked = due(r, late + 500);
        CHECK(asked.size() == 1 && starts(asked[0], "remove 319 "));
    }
    {
        AudioRoutes r;  // its output never opened (pcm.tts held): given back once closed, the voice on 0x31A
        usable(r, 0);
        session(r, 50, {kFm});
        r.microphone(true, 100);
        r.guidanceStarted(200);
        std::vector<std::string> asked = due(r, 200);
        answer(r, A::kBuildFkt, A::kOpResultAck, handleOf(asked[0]), 300);
        CHECK(r.guidanceHeld() && r.promptOnSpeech());
        r.outputsClosed(true, false);
        r.speechOutputFailed();
        CHECK(!r.guidanceHeld() && !r.promptOnSpeech() && r.check() == AudioRoutes::kUsable);
        asked = routesDue(r, 400, {kFm, A::kSpeechConnection});
        CHECK(asked.size() == 1 && starts(asked[0], "build 31a "));  // 0x319 kept while the output is open
        r.outputsClosed(true, true);
        asked = routesDue(r, 500, {kFm, A::kSpeechConnection});
        CHECK(asked.size() == 1 && starts(asked[0], "remove 319 "));
        CHECK(!strcmp(r.speechRefusal(), "the car's speech output did not open"));
    }
    {
        // The music held; the table that shows 0x319 come with the voice shows 0x315 gone: not another source taking
        // it, the car dropping it (asked again 2 s later).
        AudioRoutes r;
        usable(r, 0);
        session(r, 50, {kFm});
        const uint16_t media = handleOf(askMedia(r, {kFm}, 60));
        granted(r, media, 95, {A::kMediaConnection});
        r.microphone(true, 100);
        r.guidanceStarted(200);
        const std::vector<std::string> asked = routesDue(r, 200, {A::kMediaConnection});
        CHECK(asked.size() == 1 && starts(asked[0], "build 319 "));
        answer(r, A::kBuildFkt, A::kOpResultAck, handleOf(asked[0]), 300);
        CHECK(routesDue(r, 300, {A::kSpeechConnection}).empty() && !r.takeLost());
        const std::vector<std::string> snapshot = due(r, 300 + A::kReaskMs);
        CHECK(snapshot.size() == 1 && snapshot[0] == "get");
        sendTable(r, {A::kSpeechConnection}, 300 + A::kReaskMs + 10);
        const std::vector<std::string> again = due(r, 300 + A::kReaskMs + 10);
        CHECK(again.size() == 1 && starts(again[0], "build 315 ") && !r.takeLost());
    }
    puts(
        "PASS audio routes, the Assistant's voice: never 0x319 during a call or held by another; refused, unanswered "
        "or its output closed: the voice on 0x31A, 0x319 not asked again, sound through Android Auto kept");
}

// The notes for the service's log (maintenance profile): each step of a grant and its giving back, the tables at the
// start, at the session and when they change while held; with reporting off, none.
void checkNotes() {
    for (int on = 0; on < 2; ++on) {
        AudioRoutes r;
        r.setReporting(on != 0);
        usable(r, 0);
        session(r, 50, {kFm, kNavOwn});
        const uint16_t h = handleOf(askMedia(r, {kFm, kNavOwn}, 100));
        answer(r, A::kBuildFkt, A::kOpProcessingAck, h, 1000);
        granted(r, h, 2000, {A::kMediaConnection, kNavOwn});
        sendTable(r, {A::kMediaConnection, kNavOwn}, 2500);  // the same table: not noted again
        sendTable(r, {A::kMediaConnection}, 3000);
        r.sessionEnded(4000);
        const std::vector<std::string> back = due(r, 4000);
        CHECK(givenBack(r, back[0], A::kOpResultAck, 4500, {kFm}).empty() && r.idle());
        std::vector<std::string> notes;
        r.takeEvents(notes);
        if (!on) {
            CHECK(notes.empty());
            continue;
        }
        const std::vector<std::string> want = {
            "table at start: 001 058",
            "table at session start: 001 058",
            "asks 0x315 (handle 0xea00)",
            "build of 0x315 granted after 1870 ms, 1 ProcessingAck",
            "table changed: 315 058",
            "0x315 took the place of 0x001",
            "table changed: 315",
            "gives back 0x315: builds 0x001 again (handle 0xea01)",
            "rebuild of 0x001 granted after 500 ms, 0 ProcessingAck",
            "0x315 gone from the table",
        };
        for (size_t i = 0; i < notes.size() || i < want.size(); ++i) {
            if (i >= notes.size() || i >= want.size() || notes[i] != want[i]) {
                printf("note %u: got '%s', want '%s'\n", static_cast<unsigned>(i),
                       i < notes.size() ? notes[i].c_str() : "-", i < want.size() ? want[i].c_str() : "-");
            }
        }
        CHECK(notes == want);
        r.takeEvents(notes);
        CHECK(notes.empty());
    }
    puts("PASS audio routes, notes for the log: each step with reporting on, none with it off");
}

// The output that never opened: everything given back, refused, the phone told. A route goes back only once its
// output is closed.
void checkOutputFailed() {
    AudioRoutes r;
    usable(r, 0);
    session(r, 50, {kFm});
    const uint16_t h = handleOf(askMedia(r, {kFm}, 100));
    granted(r, h, 200, {A::kMediaConnection});
    r.outputsClosed(false, true);
    r.outputFailed(20000);
    CHECK(r.check() == AudioRoutes::kRefused && !strcmp(r.refusal(), "the car's sound output did not open"));
    CHECK(r.takeLost() && !r.mediaHeld());
    CHECK(routesDue(r, 20000, {A::kMediaConnection}).empty());
    r.outputsClosed(true, true);
    const std::vector<std::string> back = routesDue(r, 20100, {A::kMediaConnection});
    CHECK(back.size() == 1 && starts(back[0], "build 1 "));
    puts("PASS audio routes, output failed: given back once closed, refused for what follows, the phone told");
}

// CarPlay's source served by the service (setOwnSource): iDrive then builds 0x315 by itself, as an F20 showed (084 085
// in the table at the start, 084 085 315 at the session). That route is nobody else's: asked for all the same.
void checkOwnSource() {
    const uint16_t a = 0x084, b = 0x085;
    const std::initializer_list<uint16_t> built = {a, b, A::kMediaConnection};
    // Listed at the service's start, at the session and when it is asked: sound through Android Auto all the way.
    {
        AudioRoutes r;
        r.setOwnSource(true, 0);
        r.begin(0);
        due(r, 0);
        sendTable(r, {a, b, A::kMediaConnection, A::kGuidanceConnection}, 10);
        CHECK(r.check() == AudioRoutes::kUsable);
        const char* why = "x";
        CHECK(r.sessionAsks(100, why) && !why);
        CHECK(due(r, 100).size() == 1);
        sendTable(r, built, 110);
        r.mediaStarted(200);
        CHECK(due(r, 200).size() == 1);  // the table before
        sendTable(r, built, 210);
        const std::vector<std::string> ask = due(r, 210);
        CHECK(ask.size() == 1 && starts(ask[0], "build 315 "));
        granted(r, handleOf(ask[0]), 230, built);
        CHECK(r.mediaHeld() && !r.takeLost());
        sendTable(r, {a, b, A::kMediaConnection, A::kGuidanceConnection}, 300);
        r.guidanceStarted(310);
        CHECK(has(routesDue(r, 310, built), "build 31a "));
    }
    // Given back at the session's end and built again by iDrive each time: left to it, no refusal for the next session.
    {
        AudioRoutes r;
        r.setOwnSource(true, 0);
        usable(r, 0);
        session(r, 50, built);
        r.mediaStarted(100);
        due(r, 100);
        sendTable(r, built, 110);
        const std::vector<std::string> ask = due(r, 110);
        CHECK(ask.size() == 1);
        granted(r, handleOf(ask[0]), 130, built);
        r.outputsClosed(true, true);
        r.sessionEnded(20000);
        std::vector<std::string> back = routesDue(r, 20000, built);
        for (uint32_t i = 0; i < A::kGiveBackTries; ++i) {
            CHECK(back.size() == 1 && starts(back[0], "remove 315 "));
            back = givenBack(r, back[0], A::kOpResultAck, 20100 + i * 100, built);
        }
        CHECK(back.empty() && r.idle() && r.check() == AudioRoutes::kUsable);
        const char* why = "x";
        CHECK(r.sessionAsks(30000, why) && !why);
    }
    // The car refused its routes while nothing served the source: forgotten once the service does, and only then.
    enum { kInUse, kSilent, kRefused, kStillJudged, kCases };
    for (int c = kInUse; c < kCases; ++c) {
        AudioRoutes r;
        uint32_t t = 10;
        if (c == kInUse) {
            r.begin(0);
            due(r, 0);
            sendTable(r, built, t);
        } else {
            usable(r, 0);
            session(r, 50, {a, b});
            r.mediaStarted(100);
            due(r, 100);
            sendTable(r, {a, b}, 110);
            const std::vector<std::string> ask = due(r, 110);
            CHECK(ask.size() == 1);
            t = 110 + A::kMediaAnswerMs;
            if (c == kSilent) {
                due(r, t);
            } else {
                answer(r, A::kBuildFkt, A::kOpErrorAck, handleOf(ask[0]), t);
                if (c == kRefused) {
                    due(r, t);
                    sendTable(r, {a, b}, t + 10);
                    due(r, t + A::kJudgeMs);
                    t += A::kJudgeMs + 10;
                    sendTable(r, {a, b}, t);
                }
            }
        }
        CHECK(r.check() == (c == kStillJudged ? AudioRoutes::kUsable : AudioRoutes::kRefused));
        r.setOwnSource(false, t + 5);
        CHECK(r.check() == (c == kStillJudged ? AudioRoutes::kUsable : AudioRoutes::kRefused) && !r.ownSource());
        r.setOwnSource(true, t + 10);
        CHECK(r.ownSource());
        for (uint32_t at = t + 20; at < t + 8000; at += 200) {  // the table, and what is given back, until all is quiet
            for (const std::string& q : due(r, at)) {
                if (starts(q, "remove ")) {
                    answer(r, A::kRemoveFkt, A::kOpResultAck, handleOf(q), at + 5);
                }
            }
            sendTable(r, built, at + 10);
        }
        CHECK(r.check() == AudioRoutes::kUsable && !r.refusal());
        const char* why = "x";
        CHECK(r.sessionAsks(t + 20000, why) && !why);
    }
    // A refusal that has nothing to do with the source stays, and so does one that comes once it is served.
    {
        AudioRoutes r;
        usable(r, 0);
        r.outputFailed(100);
        r.setOwnSource(true, 200);
        CHECK(r.check() == AudioRoutes::kRefused);
        AudioRoutes q;
        q.setOwnSource(true, 0);
        usable(q, 0);
        session(q, 50, {a, b});
        q.mediaStarted(100);
        due(q, 100);
        sendTable(q, {a, b}, 110);
        CHECK(due(q, 110).size() == 1);
        due(q, 110 + A::kMediaAnswerMs);
        q.setOwnSource(true, 30000);
        CHECK(q.check() == AudioRoutes::kRefused);
    }
    puts(
        "PASS audio routes, CarPlay's source the service's own: 0x315 built by iDrive asked for all the same and left "
        "to "
        "it at the end; what the car refused before forgotten, not another refusal");
}

// A car with nothing playing: its amplifier's two connections alone (a G20's tables, the night of the 86 minute drive
// whose track menu stayed closed).
const std::initializer_list<uint16_t> kSilent = {0x084, 0x085};
const std::initializer_list<uint16_t> kSilentWithOurs = {0x084, 0x085, A::kMediaConnection};

void silentCar(AudioRoutes& r) {
    r.begin(0);
    CHECK(due(r, 0).size() == 1);
    sendTable(r, kSilent, 20);
    CHECK(r.check() == AudioRoutes::kUsable);
    session(r, 500, kSilent);
}

// The first 0x315, asked at 1000: granted and listed, its output kept closed; returns the removal asked at 1350.
std::string firstTake(AudioRoutes& r) {
    const uint16_t h = handleOf(askMedia(r, kSilent, 1000));
    answer(r, A::kBuildFkt, A::kOpResultAck, h, 1330);
    CHECK(!r.mediaHeld());
    const std::vector<std::string> read = due(r, 1330);
    CHECK(read.size() == 1 && read[0] == "get");
    sendTable(r, kSilentWithOurs, 1350);
    CHECK(!r.mediaHeld() && !r.musicSwitch().listed && r.musicSwitch().wanted);
    const std::vector<std::string> back = due(r, 1350);
    CHECK(back.size() == 1 && starts(back[0], "remove 315 ") && handleOf(back[0]) != h);
    return back[0];
}

// Given back at 1450, gone at 1470: the table read, then 0x315 asked again; returns its request.
std::string secondAsked(AudioRoutes& r, const std::string& back) {
    const std::vector<std::string> next = givenBack(r, back, A::kOpResultAck, 1450, kSilent);
    CHECK(next.size() == 1 && next[0] == "get" && !r.takeLost());
    sendTable(r, kSilent, 1480);
    const std::vector<std::string> build = due(r, 1480);
    CHECK(build.size() == 1 && starts(build[0], "build 315 "));
    return build[0];
}

// iDrive's track menu follows 0x315 only when its current player changes: the first one from nothing is given back
// and asked again at once, once, and never at the price of the sound.
void checkFirstFromNothing() {
    {
        AudioRoutes r;
        r.setReporting(true);
        silentCar(r);
        const std::string build = secondAsked(r, firstTake(r));
        granted(r, handleOf(build), 1780, kSilentWithOurs);
        CHECK(r.mediaHeld() && r.musicSwitch().listed && !r.takeLost());
        CHECK(due(r, 1800).empty());
        std::vector<std::string> notes;
        r.takeEvents(notes);
        CHECK(std::count(notes.begin(), notes.end(),
                         "gives back 0x315: removes it (handle 0xea01, try 1 of 3), asked again at once for iDrive's "
                         "track menu") == 1);
        // The next session of the same start takes it once, though nothing plays; what it gives back is noted as ever.
        CHECK(routesDue(r, 1780 + A::kLearnMs, kSilentWithOurs).empty());
        r.sessionEnded(20000);
        const std::vector<std::string> back = routesDue(r, 20000, kSilentWithOurs);
        CHECK(back.size() == 1 && starts(back[0], "remove 315 "));
        CHECK(givenBack(r, back[0], A::kOpResultAck, 20100, kSilent).empty() && r.idle());
        r.takeEvents(notes);
        CHECK(std::count(notes.begin(), notes.end(), "gives back 0x315: removes it (handle 0xea03, try 1 of 3)") == 1);
        session(r, 30000, kSilent);
        granted(r, handleOf(askMedia(r, kSilent, 31000)), 31300, kSilentWithOurs);
        CHECK(r.mediaHeld() && due(r, 31400).empty());
    }
    for (int seen = 0; seen < 3; ++seen) {
        AudioRoutes r;  // an entertainment source at the start, at the session or before the music, gone or not: once
        r.begin(0);
        due(r, 0);
        const std::initializer_list<uint16_t> radio = {0x084, 0x085, kFm};
        sendTable(r, seen == 0 ? radio : kSilent, 20);
        session(r, 500, seen == 1 ? radio : kSilent);
        const uint16_t h = handleOf(askMedia(r, seen == 2 ? radio : kSilent, 1000));
        granted(r, h, 1330, kSilentWithOurs);
        CHECK(r.mediaHeld() && due(r, 1360).empty());
    }
    {
        AudioRoutes r;  // a prompt of the BMW navigation is not one: twice
        r.begin(0);
        due(r, 0);
        sendTable(r, {0x084, 0x085, kNavOwn, kOther}, 20);
        session(r, 500, kSilent);
        CHECK(!firstTake(r).empty());
    }
    {
        AudioRoutes r;  // CarPlay's source is the service's own: iDrive has no CarPlay player, once
        silentCar(r);
        r.setOwnSource(true, 900);
        granted(r, handleOf(askMedia(r, kSilent, 1000)), 1330, kSilentWithOurs);
        CHECK(r.mediaHeld() && due(r, 1360).empty());
    }
    {
        AudioRoutes r;  // no table before the request: what plays is not known, once
        silentCar(r);
        r.mediaStarted(1000);
        CHECK(due(r, 1000).size() == 1);
        const std::vector<std::string> build = due(r, 1000 + A::kTableAnswerMs);
        CHECK(build.size() == 1 && starts(build[0], "build 315 "));
        granted(r, handleOf(build[0]), 3300, kSilentWithOurs);
        CHECK(r.mediaHeld() && due(r, 3330).empty());
    }
    puts(
        "PASS audio routes, iDrive's track menu: the first 0x315 from nothing given back once listed and asked again "
        "at once, its output closed meanwhile, once a start; not after an entertainment source, nor with the "
        "service's own CarPlay source");
}

void checkFirstFromNothingKept() {
    for (const uint32_t op : {A::kOpResultAck, A::kOpErrorAck}) {
        AudioRoutes r;  // the car keeps it, its removal granted or refused: it plays, and goes at the end as any
        silentCar(r);
        CHECK(givenBack(r, firstTake(r), op, 1450, kSilentWithOurs).empty());
        CHECK(r.mediaHeld() && r.musicSwitch().listed && !r.takeLost() && r.check() == AudioRoutes::kUsable);
        r.sessionEnded(3000);
        std::vector<std::string> back = due(r, 3000);
        for (unsigned i = 0; i < A::kGiveBackTries; ++i) {  // still listed then: its removal asked 3 times, as before
            CHECK(back.size() == 1 && starts(back[0], "remove 315 "));
            back = givenBack(r, back[0], A::kOpResultAck, 3100 + i * 100, kSilentWithOurs);
        }
        CHECK(back.empty() && r.check() == AudioRoutes::kRefused);
    }
    {
        AudioRoutes r;  // the second one refused: asked once more, granted
        silentCar(r);
        const std::string build = secondAsked(r, firstTake(r));
        answer(r, A::kBuildFkt, A::kOpErrorAck, handleOf(build), 1500);
        CHECK(!r.mediaHeld() && !r.takeLost() && r.check() == AudioRoutes::kUsable);
        CHECK(r.dueInMs(1500 + A::kReaskMs - 40) == 40 && due(r, 1500 + A::kReaskMs - 1).empty());
        CHECK(due(r, 1500 + A::kReaskMs).size() == 1);
        sendTable(r, kSilent, 3520);
        const std::vector<std::string> again = due(r, 3520);
        CHECK(again.size() == 1 && starts(again[0], "build 315 "));
        granted(r, handleOf(again[0]), 3800, kSilentWithOurs);
        CHECK(r.mediaHeld() && due(r, 3830).empty() && !r.takeLost());
    }
    {
        AudioRoutes r;  // refused twice: the car's refusal, as any
        silentCar(r);
        const std::string build = secondAsked(r, firstTake(r));
        answer(r, A::kBuildFkt, A::kOpErrorAck, handleOf(build), 1500);
        due(r, 1500 + A::kReaskMs);
        sendTable(r, kSilent, 3520);
        const std::vector<std::string> again = due(r, 3520);
        CHECK(again.size() == 1);
        answer(r, A::kBuildFkt, A::kOpErrorAck, handleOf(again[0]), 3600);
        CHECK(r.takeLost() && r.check() == AudioRoutes::kUsable);
        due(r, 3600);
        sendTable(r, kSilent, 3620);
        due(r, 3600 + A::kJudgeMs);
        sendTable(r, kSilent, 3620 + A::kJudgeMs);
        CHECK(r.check() == AudioRoutes::kRefused && !strcmp(r.refusal(), "the car refused its media route"));
    }
    {
        AudioRoutes r;  // it left the table by itself as it was listed: the car's drop, asked again as any
        silentCar(r);
        const uint16_t h = handleOf(askMedia(r, kSilent, 1000));
        answer(r, A::kBuildFkt, A::kOpResultAck, h, 1330);
        due(r, 1330);
        sendTable(r, kSilentWithOurs, 1350);
        sendTable(r, kSilent, 1351);
        CHECK(due(r, 1351).empty() && due(r, 1351 + A::kReaskMs).size() == 1);
        sendTable(r, kSilent, 3370);
        const std::vector<std::string> build = due(r, 3370);
        CHECK(build.size() == 1 && starts(build[0], "build 315 "));
        granted(r, handleOf(build[0]), 3700, kSilentWithOurs);
        CHECK(r.mediaHeld() && due(r, 3730).empty());
    }
    puts(
        "PASS audio routes, iDrive's track menu: never at the price of the sound: a 0x315 the car keeps plays, the "
        "second one refused is asked once more before it counts, one the car drops is asked again");
}

void checkPickedMeanwhile() {
    {
        AudioRoutes r;  // the radio picked in iDrive between the two: the driver's, left alone, the phone told
        silentCar(r);
        r.driverInput(1300);
        const std::vector<std::string> next = givenBack(r, firstTake(r), A::kOpResultAck, 1450, {0x084, 0x085, kFm});
        CHECK(next.size() == 1 && next[0] == "get");
        sendTable(r, {0x084, 0x085, kFm}, 1480);
        CHECK(due(r, 1480).empty() && r.takeLost() && !r.mediaHeld() && due(r, 6000).empty());
        // Music played on the phone later takes the radio's place, as any.
        granted(r, handleOf(askMedia(r, {0x084, 0x085, kFm}, 9000)), 9300, kSilentWithOurs);
        CHECK(r.previousSource() == kFm && due(r, 9330).empty());
    }
    {
        AudioRoutes r;  // iDrive's last source, back by itself (#393): 0x315 takes its place, it comes back at the end
        silentCar(r);
        const std::initializer_list<uint16_t> bluetooth = {0x084, 0x085, kBtAudio};
        CHECK(givenBack(r, firstTake(r), A::kOpResultAck, 1450, bluetooth).size() == 1);
        sendTable(r, bluetooth, 1480);
        const std::vector<std::string> build = due(r, 1480);
        CHECK(build.size() == 1 && starts(build[0], "build 315 ") && r.musicSwitch().fromBluetooth);
        granted(r, handleOf(build[0]), 1780, kSilentWithOurs);
        CHECK(r.previousSource() == kBtAudio && !r.takeLost());
        // Once a session: a source that takes its place now is the driver's.
        sendTable(r, {0x084, 0x085, kFm}, 5000);
        CHECK(r.takeLost() && !r.mediaHeld());
    }
    {
        AudioRoutes r;  // the car muted and unmuted meanwhile, the knob pressed: no source picked
        silentCar(r);
        r.audioButton(900);
        const std::vector<std::string> next = givenBack(r, firstTake(r), A::kOpResultAck, 1450, {0x008, 0x084, 0x085});
        CHECK(next.size() == 1 && next[0] == "get");
        sendTable(r, {0x008, 0x084, 0x085}, 1480);
        const std::vector<std::string> build = due(r, 1480);
        CHECK(build.size() == 1 && starts(build[0], "build 315 ") && !r.takeLost());
    }
    puts(
        "PASS audio routes, iDrive's track menu: a source that came between the two is the driver's, iDrive's own last "
        "source is taken the place of, a mute is no source");
}

void checkEndedMeanwhile() {
    // The session ends at each step of the two takes: nothing stays in the car, and the next session, the radio
    // playing by then, takes its place at once.
    for (int step = 0; step < 5; ++step) {
        AudioRoutes r;
        silentCar(r);
        std::string back, build;
        if (step == 0) {  // granted, not listed yet
            const uint16_t h = handleOf(askMedia(r, kSilent, 1000));
            answer(r, A::kBuildFkt, A::kOpResultAck, h, 1330);
        } else {
            back = firstTake(r);  // step 1: its removal sent
        }
        if (step == 2) {
            answer(r, A::kRemoveFkt, A::kOpResultAck, handleOf(back), 1450);  // and answered
        } else if (step == 3) {
            CHECK(givenBack(r, back, A::kOpResultAck, 1450, kSilent).size() == 1);  // gone, the table read again
        } else if (step == 4) {
            build = secondAsked(r, back);  // asked again
        }
        r.sessionEnded(1500);
        CHECK(!r.mediaHeld());
        bool listed = step < 2;
        for (uint32_t t = 1500; t < 14000 && !r.idle(); t += 50) {  // kLearnMs after a late grant, as any
            if (step == 4 && t == 1700) {
                answer(r, A::kBuildFkt, A::kOpResultAck, handleOf(build), t);
                listed = true;
            }
            if (step == 1 && t == 1600) {
                listed = false;
                answer(r, A::kRemoveFkt, A::kOpResultAck, handleOf(back), t);
            }
            const std::vector<std::string> asked = listed ? routesDue(r, t, kSilentWithOurs) : routesDue(r, t, kSilent);
            for (size_t i = 0; i < asked.size(); ++i) {
                CHECK(starts(asked[i], "remove 315 "));
                listed = false;
                answer(r, A::kRemoveFkt, A::kOpResultAck, handleOf(asked[i]), t);
            }
        }
        CHECK(r.idle() && !listed && !r.takeLost() && r.check() == AudioRoutes::kUsable);
        session(r, 20000, {0x084, 0x085, kFm});
        granted(r, handleOf(askMedia(r, {0x084, 0x085, kFm}, 21000)), 21300, kSilentWithOurs);
        CHECK(r.mediaHeld() && r.previousSource() == kFm && due(r, 21330).empty() && !r.takeLost());
    }
    {
        AudioRoutes r;  // the service stops while 0x315 is held for the menu
        silentCar(r);
        const uint16_t h = handleOf(askMedia(r, kSilent, 1000));
        answer(r, A::kBuildFkt, A::kOpResultAck, h, 1330);
        r.closing(1340);
        std::vector<std::string> back = routesDue(r, 1340, kSilentWithOurs);
        CHECK(back.size() == 1 && starts(back[0], "remove 315 "));
        CHECK(givenBack(r, back[0], A::kOpResultAck, 1450, kSilent).empty() && r.idle());
    }
    puts(
        "PASS audio routes, iDrive's track menu: a session or the service ended at any step leaves nothing in the car, "
        "and the next session takes the place of what plays");
}

}  // namespace

int main() {
    checkOwnSource();
    checkFirstFromNothing();
    checkFirstFromNothingKept();
    checkPickedMeanwhile();
    checkEndedMeanwhile();
    checkStart();
    checkMediaRestored();
    checkMediaRemoved();
    checkMediaTaken();
    checkMediaDropped();
    checkDriversChoice();
    checkLastSourceBroughtBack();
    checkMediaRefused();
    checkSoundOff();
    checkGuidance();
    checkGiveBackChecked();
    checkNotSent();
    checkOneReadAtATime();
    checkClosing();
    checkLeftByAKilledService();
    checkLinkLost();
    checkOutputFailed();
    checkSpeech();
    checkSpeechFallback();
    checkConversation();
    checkConversationToneWhileWaiting();
    checkConversationWithout();
    checkNotes();
    return 0;
}
