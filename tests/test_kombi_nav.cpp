// Copyright (c) 2026 Jiraiya43
// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Tests platform/kombi_nav.cpp end to end: the arrows in the service, with their threads, files and a fake KOMBI.
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "evo_log.hpp"
#include "kombi_fake_kombi.hpp"
#include "kombi_most.hpp"
#include "kombi_most_fake.hpp"
#include "kombi_nav.hpp"
#include "kombi_test_util.hpp"
#include "service_contract.hpp"

namespace {

using namespace evo::kombi;
using kombitest::Bytes;
using kombitest::FakeKombi;
using kombitest::Step;

std::atomic<int> g_bmw(-1);
int bmwProbe() {
    return g_bmw;
}

// The BMW guidance's stop, as the watch calls it: counted; it ends that guidance, or not; answered, or not.
std::atomic<int> g_stops(0);
std::atomic<bool> g_stopEnds(true);
bool bmwStop(std::string* why) {
    ++g_stops;
    if (g_stopEnds) {
        g_bmw = 0;
        return true;
    }
    *why = "org.freedesktop.DBus.Error.NoReply";
    return false;
}

// Waits up to `seconds` for `count` stops: true when exactly that many were sent.
bool stopsReach(int count, double seconds) {
    for (double waited = 0; g_stops < count && waited < seconds; waited += 0.02) {
        usleep(20000);
    }
    return g_stops == count;
}

// Waits `seconds`: true when still exactly `count` stops were sent.
bool stopsStay(int count, double seconds) {
    usleep(static_cast<useconds_t>(seconds * 1e6));
    return g_stops == count;
}

bool exists(const std::string& path) {
    return access(path.c_str(), F_OK) == 0;
}

void write(const std::string& path, const char* text) {
    FILE* f = fopen(path.c_str(), "w");
    CHECK(f && fputs(text, f) >= 0);
    fclose(f);
}

void touch(const std::string& path) {
    write(path, "");
}

std::string contents(const std::string& path) {
    char text[32] = "";
    FILE* f = fopen(path.c_str(), "r");
    CHECK(f);
    const size_t n = fread(text, 1, sizeof(text), f);
    fclose(f);
    return std::string(text, n);
}

// A temporary folder for the setting and marker files, and the arrows' settings for the fake KOMBI.
struct Place {
    char dir[64];
    std::string off, menuOff, marker, navigation, mostMarker, mostLayout;
    Place() {
        snprintf(dir, sizeof(dir), "/tmp/kombi-navXXXXXX");
        CHECK(mkdtemp(dir));
        off = std::string(dir) + "/kombi-off";
        menuOff = std::string(dir) + "/kombi-nav-off";
        marker = std::string(dir) + "/kombi-nav.shown";
        navigation = std::string(dir) + "/navigation";
        mostMarker = std::string(dir) + "/kombi-most.shown";
        mostLayout = std::string(dir) + "/kombi-most-layout";
    }
    ~Place() {
        unlink(off.c_str());
        unlink(menuOff.c_str());
        unlink(marker.c_str());
        unlink(navigation.c_str());
        unlink(mostMarker.c_str());
        unlink(mostLayout.c_str());
        unlink((mostLayout + ".new").c_str());
        rmdir(dir);
    }
    ArrowsConfig config(uint16_t port) const {
        ArrowsConfig c;
        c.clusterAddress = "127.0.0.1";
        c.clusterPort = port;
        c.offFile = off;
        c.menuOffFile = menuOff;
        c.markerFile = marker;
        c.navigationFile = navigation;
        c.guide.approachMiles = 0;
        return c;
    }
    // The MOST cluster's settings: its registry asked at once, the Ethernet KOMBI (160.48.199.96) never a neighbour.
    MostHudConfig mostConfig() const {
        MostHudConfig c;
        c.markerFile = mostMarker;
        c.offFile = off;
        c.menuOffFile = menuOff;
        c.layoutFile = mostLayout;
        c.ethernetFirstS = 0;
        c.guide.graceS = 0;
        c.guide.firstDistanceS = 0;
        c.guide.distanceEveryS = 0;
        return c;
    }
};

// The service's log (stdout) caught in a temporary file while a test runs.
class LogCapture {
public:
    LogCapture() : file_(tmpfile()), saved_(-1) {
        CHECK(file_);
        fflush(stdout);
        saved_ = dup(STDOUT_FILENO);
        CHECK(saved_ >= 0 && dup2(fileno(file_), STDOUT_FILENO) >= 0);
    }
    // Waits until the log holds `what` (each line is flushed as it is written).
    bool waitFor(const std::string& what, double seconds = 10.0) {
        const double end = kombitest::secondsNow() + seconds;
        for (;;) {
            std::string text;
            char buf[4096];
            ssize_t n;
            for (off_t at = 0; (n = pread(fileno(file_), buf, sizeof(buf), at)) > 0; at += n) {
                text.append(buf, static_cast<size_t>(n));
            }
            if (text.find(what) != std::string::npos) {
                return true;
            }
            if (kombitest::secondsNow() >= end) {
                return false;
            }
            usleep(10000);
        }
    }
    std::string stop() {
        fflush(stdout);
        CHECK(dup2(saved_, STDOUT_FILENO) >= 0);
        close(saved_);
        rewind(file_);
        std::string text;
        char buf[4096];
        size_t n;
        while ((n = fread(buf, 1, sizeof(buf), file_)) > 0) {
            text.append(buf, n);
        }
        fclose(file_);
        fputs(text.c_str(), stdout);  // still in the test's output
        return text;
    }

private:
    FILE* file_;
    int saved_;
};

size_t occurrences(const std::string& text, const std::string& what) {
    size_t n = 0;
    for (size_t at = text.find(what); at != std::string::npos; at = text.find(what, at + 1)) {
        ++n;
    }
    return n;
}

// The messages of one moment, as the session hands them over.
void tell(Arrows& arrows, const Step& step, int64_t metres, const char* text, int unit) {
    const Bytes status = kombitest::status(1), state = kombitest::state(step),
                position = kombitest::position(metres, text, unit);
    Arrows::onNavStatus(kNavStatus, &status[0], status.size(), &arrows);
    Arrows::onNavStatus(kNavState, &state[0], state.size(), &arrows);
    Arrows::onNavStatus(kNavPosition, &position[0], position.size(), &arrows);
}

// The whole captured route, as on the car: 97 requests for a route start, the cancel's 6 at the stop.
void wholeRoute() {
    FakeKombi k;
    Place p;
    Arrows arrows(p.config(k.port()));
    arrows.start();
    const size_t count = 97;
    tell(arrows, Step(7, "TEST ST"), 800, "0.5", kUnitMilesTenths);
    CHECK(k.waitFor(count) && k.count() == count);
    arrows.stop();
    CHECK(k.count() == count + 6 && !exists(p.marker));
}

void endToEnd() {
    FakeKombi k;
    Place p;
    {
        Arrows arrows(p.config(k.port()));
        CHECK(arrows.settingOn());  // on by default
        arrows.start();
        tell(arrows, Step(7, "TEST ST"), 800, "0.5", kUnitMilesTenths);
        Arrows::onNavStatus(0x8001, nullptr, 0, &arrows);  // a message the arrows don't read
        CHECK(k.waitFor(97) && k.count() == 97);
        usleep(300000);
        CHECK(exists(p.marker));  // an arrow may be up
        tell(arrows, Step(7, "TEST ST"), 700, "0.4", kUnitMilesTenths);
        CHECK(k.waitFor(98) && k.count() == 98);
        arrows.onSessionEnded();  // the phone left: cleared at once
        CHECK(k.waitFor(104));
        usleep(400000);
        CHECK(k.count() == 104 && !exists(p.marker));
        tell(arrows, Step(7, "TEST ST"), 800, "0.5", kUnitMilesTenths);  // next session, new route
        CHECK(k.waitFor(104 + 97));
        touch(p.off);  // the menu turns the arrows off: cleared within a second
        CHECK(k.waitFor(104 + 97 + 6, 3.0) && !arrows.settingOn());
        arrows.stop();  // nothing up: no cancel at exit
        CHECK(k.count() == 104 + 97 + 6);
    }
    unlink(p.off.c_str());
    size_t base = k.count();
    {
        Arrows arrows(p.config(k.port()));  // exit with an arrow up: cancelled, marker gone
        arrows.start();
        tell(arrows, Step(8, "MAIN ST"), 300, "0.2", kUnitMilesTenths);
        CHECK(k.waitFor(base + 97));
        arrows.stop();
        CHECK(k.count() == base + 97 + 6 && !exists(p.marker));
    }
    base = k.count();
    touch(p.marker);  // left by a killed run
    touch(p.off);     // the cancel goes even when off
    {
        Arrows arrows(p.config(k.port()));
        arrows.start();
        CHECK(k.waitFor(base + 6));
        tell(arrows, Step(8, "MAIN ST"), 300, "0.2", kUnitMilesTenths);
        usleep(1200000);
        arrows.stop();
        CHECK(k.count() == base + 6 && !exists(p.marker));
    }
    const std::vector<kombitest::Seen> seen = k.seen();
    for (size_t i = 0; i < seen.size(); ++i) {
        CHECK(isAllowedMethod(seen[i].method));
    }
}

// The menu's "Guidance on the cluster" box: unticked, it writes kombi-nav-off; the arrow up is cleared within a second
// and nothing more goes to the KOMBI while the phone keeps guiding. Ticked, it removes kombi-nav-off and the arrow
// comes back. kombi-off, set over SSH, does the same by itself, and both together: the arrows come back only once
// neither file is there.
void menuGuidanceBox() {
    FakeKombi k;
    Place p;
    const ArrowsConfig car;
    CHECK(car.offFile == evo::contract::kKombiOff && car.menuOffFile == evo::contract::kKombiNavOff);
    CHECK(p.mostConfig().menuOffFile == p.menuOff);
    const MostHudConfig carMost;
    CHECK(carMost.offFile == evo::contract::kKombiOff && carMost.menuOffFile == evo::contract::kKombiNavOff);
    Arrows arrows(p.config(k.port()));
    CHECK(arrows.settingOn());  // ticked by default
    arrows.start();
    tell(arrows, Step(7, "TEST ST"), 800, "0.5", kUnitMilesTenths);
    CHECK(k.waitFor(97) && k.count() == 97 && exists(p.marker));

    const std::string files[] = {p.menuOff, p.off};
    for (size_t n = 0; n < 2; ++n) {
        const size_t base = k.count();
        touch(files[n]);  // the box unticked, or kombi-off set over SSH
        CHECK(k.waitFor(base + 6, 3.0) && !arrows.settingOn());
        for (int i = 0; i < 4; ++i) {  // the phone keeps guiding: nothing sent
            tell(arrows, Step(7, "TEST ST"), 700 - 100 * i, "0.4", kUnitMilesTenths);
            usleep(300000);
        }
        CHECK(k.count() == base + 6 && !exists(p.marker));
        unlink(files[n].c_str());
        CHECK(k.waitFor(base + 6 + 97, 3.0) && arrows.settingOn());
        usleep(400000);
        CHECK(k.count() == base + 6 + 97 && exists(p.marker));
    }

    // Both files: removing one keeps the arrows off.
    size_t base = k.count();
    touch(p.menuOff);
    touch(p.off);
    CHECK(k.waitFor(base + 6, 3.0) && !arrows.settingOn());
    unlink(p.menuOff.c_str());
    usleep(1500000);
    CHECK(k.count() == base + 6 && !arrows.settingOn() && !exists(p.marker));
    touch(p.menuOff);
    unlink(p.off.c_str());
    usleep(1500000);
    CHECK(k.count() == base + 6 && !arrows.settingOn() && !exists(p.marker));
    unlink(p.menuOff.c_str());
    tell(arrows, Step(7, "TEST ST"), 800, "0.5", kUnitMilesTenths);
    CHECK(k.waitFor(base + 6 + 97, 3.0) && arrows.settingOn());
    usleep(400000);
    base = k.count();
    CHECK(exists(p.marker));
    arrows.stop();
    CHECK(k.count() == base + 6 && !exists(p.marker));
}

// While the BMW navigation guides nothing is written and nothing cancelled; when it ends the arrow comes back whole.
// Unknown never stops the arrows. What the watch last read is what the service gives the phone's navigation focus and
// iDrive's map key: guiding only on the probe's yes, never without a probe.
void bmwNavigationWins() {
    FakeKombi k;
    Place p;
    g_bmw = -1;
    {
        Arrows arrows(p.config(k.port()));
        arrows.start(&bmwProbe);
        tell(arrows, Step(7, "TEST ST"), 800, "0.5", kUnitMilesTenths);
        CHECK(k.waitFor(97) && k.count() == 97);
        CHECK(!arrows.bmwGuiding());  // unknown
        g_bmw = 1;
        usleep(2600000);
        CHECK(arrows.bmwGuiding());
        tell(arrows, Step(7, "TEST ST"), 700, "0.4", kUnitMilesTenths);
        usleep(600000);
        CHECK(k.count() == 97 && !exists(p.marker));  // the factory graph owns the models
        g_bmw = 0;
        CHECK(k.waitFor(97 * 2, 5.0) && k.count() == 97 * 2);
        CHECK(!arrows.bmwGuiding());
        arrows.stop();
        CHECK(k.count() == 97 * 2 + 6 && !exists(p.marker));
    }
    g_bmw = 1;
    {
        Arrows arrows(p.config(k.port()));
        arrows.start();  // no probe: never guiding
        usleep(300000);
        CHECK(!arrows.bmwGuiding());
        arrows.stop();
    }
    g_bmw = -1;
}

// The stop's schedule, in explicit time (bmw_guidance_stop.hpp): one stop when the phone starts guiding and the BMW
// navigation guides, one more if it still guides the check delay later, then it is left guiding and not stopped again
// until that guidance ends. A start seen twice joins the run; no BMW guidance, or an unknown state, sends nothing.
void bmwStopSchedule() {
    typedef BmwGuidanceStop S;
    {
        S s(5.0);
        CHECK(s.dueIn(0) < 0 && s.next(0, 1) == S::kNothing);  // nothing wanted: no stop
        CHECK(s.want() && s.dueIn(0) == 0);
        CHECK(s.next(0, 0) == S::kNothing && s.next(1, 1) == S::kNothing);  // not guiding: the want ends unsent
        CHECK(s.want() && s.next(2, -1) == S::kNothing && s.next(3, 1) == S::kNothing);  // unknown: the same
        CHECK(s.sentCount() == 0 && s.dueIn(3) < 0);
    }
    {
        S s(5.0);  // the first stop works
        CHECK(s.want() && s.next(10, 1) == S::kSend);
        s.sent(10.5);
        CHECK(s.want() && s.next(10.6, 1) == S::kNothing);  // the same start seen twice: one stop
        CHECK(s.sentCount() == 1 && s.dueIn(11) == 4.5 && s.dueIn(16) == 0);
        CHECK(s.next(12, 0) == S::kNothing && s.dueIn(12) < 0);
        CHECK(s.next(20, 1) == S::kNothing);  // a later BMW guidance is not stopped unasked
    }
    {
        S s(5.0);  // it keeps guiding: one more stop, then left guiding until that guidance ends
        CHECK(s.want() && s.next(0, 1) == S::kSend);
        s.sent(0);
        CHECK(s.next(4.9, 1) == S::kNothing && s.next(5, 1) == S::kSend);
        s.sent(5);
        CHECK(s.sentCount() == 2 && s.next(9.9, 1) == S::kNothing);
        CHECK(s.next(10, 1) == S::kKept && s.dueIn(10) < 0);
        CHECK(s.next(30, 1) == S::kNothing);  // no third stop
        CHECK(!s.want() && s.next(31, 1) == S::kNothing);
        CHECK(s.next(32, 0) == S::kNothing);  // that guidance ended
        CHECK(s.want() && s.next(33, 1) == S::kSend);
    }
}

// Waits up to `seconds` for the BMW navigation kept its guidance through the stops; taken.
bool keptWithin(Arrows& arrows, double seconds) {
    for (double waited = 0; waited < seconds; waited += 0.02) {
        if (arrows.takeBmwKept()) {
            return true;
        }
        usleep(20000);
    }
    return false;
}

// The phone's guidance stops the BMW one through the watch (Arrows::stopBmwGuidance): sent on a fresh read that it
// guides, at once rather than at the next 2 s read; one more stop if it still guides the check delay later, then the
// phone is told, once, and no stop while that guidance lasts. Never without a BMW guidance, or without a stop or a
// probe given to start().
void bmwGuidanceStopped() {
    FakeKombi k;
    Place p;
    ArrowsConfig c = p.config(k.port());
    c.bmwStopCheckS = 0.4;
    g_bmw = 0;
    g_stops = 0;
    g_stopEnds = true;
    {
        Arrows arrows(c);
        arrows.start(&bmwProbe, &bmwStop);
        CHECK(arrows.stopBmwGuidance() && stopsStay(0, 0.5));  // no BMW guidance: nothing sent
        g_bmw = 1;
        CHECK(arrows.stopBmwGuidance() && arrows.stopBmwGuidance());  // one start seen twice
        CHECK(stopsReach(1, 1.5));
        CHECK(stopsStay(1, 1.0) && !arrows.takeBmwKept());  // it stopped: no second stop
        g_stopEnds = false;
        g_bmw = 1;
        CHECK(arrows.stopBmwGuidance() && stopsReach(2, 1.5));
        CHECK(stopsReach(3, 1.5));  // still guiding 0.4 s later: one more
        CHECK(keptWithin(arrows, 1.5) && !arrows.takeBmwKept() && stopsStay(3, 0.5));  // then left guiding
        CHECK(!arrows.stopBmwGuidance() && stopsStay(3, 0.5));  // not stopped again while that guidance lasts
        g_bmw = 0;
        usleep(2500000);  // the watch reads its end (every 2 s)
        g_bmw = 1;        // a new BMW guidance: stopped again
        g_stopEnds = true;
        CHECK(arrows.stopBmwGuidance() && stopsReach(4, 1.5));
        arrows.stop();
    }
    g_bmw = 1;
    {
        Arrows arrows(c);
        arrows.start(&bmwProbe);  // no stop given
        CHECK(!arrows.stopBmwGuidance());
        arrows.stop();
    }
    {
        Arrows arrows(c);
        arrows.start(nullptr, &bmwStop);  // no probe: no watch
        CHECK(!arrows.stopBmwGuidance());
        arrows.stop();
    }
    CHECK(g_stops == 4);
    g_bmw = -1;
}

// A refused request: the arrows stay off until the next session.
void offUntilNextSession() {
    FakeKombi k;
    Place p;
    k.refuse(1);
    Arrows arrows(p.config(k.port()));
    arrows.start();
    tell(arrows, Step(7, "TEST ST"), 800, "0.5", kUnitMilesTenths);
    CHECK(k.waitFor(1 + 6));
    tell(arrows, Step(7, "TEST ST"), 700, "0.4", kUnitMilesTenths);
    usleep(1000000);
    CHECK(k.count() == 1 + 6);
    arrows.onSessionEnded();
    usleep(600000);
    tell(arrows, Step(7, "TEST ST"), 700, "0.4", kUnitMilesTenths);
    CHECK(k.waitFor(1 + 6 + 97));
    arrows.stop();
    CHECK(k.count() == 1 + 6 + 97 + 6);
}

// The whole route start refused past its next maneuver's part (request 18, where an X3 G01 of software 146 refuses the
// second road): cleared, then the part alone at the next tick, the whole route start's first 14 requests again, for
// the rest of the session; the next session tries the whole route again. The part refused in turn: off until then.
void nextManeuverAfterALateRefusal() {
    {
        FakeKombi k;
        Place p;
        k.refuse(18);
        Arrows arrows(p.config(k.port()));
        LogCapture log;
        arrows.start();
        tell(arrows, Step(7, "TEST ST"), 800, "0.5", kUnitMilesTenths);
        CHECK(k.waitFor(18 + 6 + 14));
        usleep(300000);
        CHECK(k.count() == 18 + 6 + 14 && exists(p.marker));
        tell(arrows, Step(7, "TEST ST"), 700, "0.4", kUnitMilesTenths);  // its distance
        CHECK(k.waitFor(18 + 6 + 14 + 1));
        arrows.onSessionEnded();
        CHECK(k.waitFor(18 + 6 + 14 + 1 + 6));
        usleep(400000);
        const size_t base = 18 + 6 + 14 + 1 + 6;
        tell(arrows, Step(8, "MAIN ST"), 300, "0.2", kUnitMilesTenths);  // the next session's route
        CHECK(k.waitFor(base + 97));
        arrows.stop();
        CHECK(k.count() == base + 97 + 6 && !exists(p.marker));
        const std::vector<kombitest::Seen> seen = k.seen();
        for (size_t i = 0; i < 14; ++i) {
            CHECK(seen[18 + 6 + i].method == seen[i].method && seen[18 + 6 + i].body == seen[i].body);
        }
        const std::string text = log.stop();
        CHECK(occurrences(text, "graph: 97 request(s) FAILED at request 18: method 0x000E") == 1);
        CHECK(occurrences(text,
                          "the KOMBI rejected a frame: the next maneuver's graph alone until the next Android "
                          "Auto session") == 1);
        CHECK(occurrences(text, "graph: 14 request(s) sent") == 1 &&
              occurrences(text, "graph: 97 request(s) sent") == 1);
        CHECK(occurrences(text, "arrows off until the next Android Auto session") == 0);
    }
    {
        FakeKombi k;
        Place p;
        k.refuse(18);
        k.refuse(18 + 6 + 3);
        Arrows arrows(p.config(k.port()));
        LogCapture log;
        arrows.start();
        tell(arrows, Step(7, "TEST ST"), 800, "0.5", kUnitMilesTenths);
        CHECK(k.waitFor(18 + 6 + 3 + 6));
        tell(arrows, Step(7, "TEST ST"), 700, "0.4", kUnitMilesTenths);
        usleep(1000000);
        arrows.stop();
        CHECK(k.count() == 18 + 6 + 3 + 6);
        const std::string text = log.stop();
        CHECK(occurrences(text, "graph: 14 request(s) FAILED at request 3: method 0x0009") == 1);
        CHECK(occurrences(text, "the KOMBI rejected a frame: arrows off until the next Android Auto session") == 1);
    }
}

// The log of #415, a G20 of iDrive 202402191339: the whole route refused at request 18, the part accepted, then the
// first maneuver with lanes refused at its lane model, in place. The arrows go on without lanes, with nothing cleared.
// Then a session whose first maneuver has lanes: its whole graph is refused at the lane model and goes again without.
void noLanesAfterARefusedLaneModel() {
    FakeKombi k;
    Place p;
    k.refuse(18);
    const size_t inPlace = 18 + 6 + 14;
    k.refuse(inPlace + 5);  // text, road, thresholds, distance, lane model
    Arrows arrows(p.config(k.port()));
    LogCapture log;
    arrows.start();
    tell(arrows, Step(7, "TEST ST"), 800, "0.5", kUnitMilesTenths);
    CHECK(k.waitFor(inPlace));
    const Step laned = Step(8, "OAK AVE").with(kombitest::lane(5, 0)).with(kombitest::lane(5, 1));
    tell(arrows, laned, 400, "0.3", kUnitMilesTenths);
    CHECK(k.waitFor(inPlace + 5 + 14));
    tell(arrows, laned, 300, "0.2", kUnitMilesTenths);  // its distance: the arrow is up
    CHECK(k.waitFor(inPlace + 5 + 14 + 1));
    usleep(1200000);  // no route position, which goes with a lane row
    CHECK(k.count() == inPlace + 5 + 14 + 1 && exists(p.marker));
    CHECK(k.seen()[inPlace + 4].method == 0x0010);
    arrows.onSessionEnded();
    const size_t base = inPlace + 5 + 14 + 1 + 6;
    CHECK(k.waitFor(base));
    usleep(400000);
    k.refuse(base + 11);
    tell(arrows, laned, 400, "0.3", kUnitMilesTenths);
    CHECK(k.waitFor(base + 11 + 6 + 97));
    CHECK(k.seen()[base + 10].method == 0x0010);
    arrows.stop();
    CHECK(k.count() == base + 11 + 6 + 97 + 6);
    const std::string text = log.stop();
    CHECK(occurrences(text, "maneuver: 9 request(s) FAILED at request 5: method 0x0010") == 1);
    CHECK(occurrences(text, "graph: 93 request(s) FAILED at request 11: method 0x0010") == 1);
    CHECK(occurrences(text, "at its lane row: no lanes until the next Android Auto session") == 1);
    CHECK(occurrences(text, "the KOMBI rejected a frame: no lanes until the next Android Auto session") == 1);
    CHECK(occurrences(text, "arrows off until the next Android Auto session") == 0);
}

// Requests `from` to `to` (excluded) carry this handle, and none asks for an instance.
bool allWithHandle(const std::vector<kombitest::Seen>& seen, size_t from, size_t to, uint32_t handle) {
    for (size_t i = from; i < to; ++i) {
        if (seen[i].method == 0x0001 || seen[i].body.size() < 4 || readBE32(&seen[i].body[0]) != handle) {
            return false;
        }
    }
    return true;
}

size_t creates(FakeKombi& k) {
    const std::vector<kombitest::Seen> seen = k.seen();
    size_t n = 0;
    for (size_t i = 0; i < seen.size(); ++i) {
        n += seen[i].method == 0x0001;
    }
    return n;
}

const char* const kArrowsOff = "the KOMBI rejected a frame: arrows off until the next Android Auto session";

// #305, an F40 without BMW's navigation: the first request refused with 0x21, one instance asked for, then the whole
// graph, the updates and the cancel with its handle, in the next sessions too. The next run goes on with that instance.
void instanceCreated() {
    FakeKombi k;
    Place p;
    k.loseInstance();
    k.answerCreate(0, kombitest::instanceBody(0x12C, 2));
    write(p.navigation, "0\n");
    size_t n = 2 + 97;
    {
        Arrows arrows(p.config(k.port()));
        LogCapture log;
        arrows.start();
        tell(arrows, Step(7, "TEST ST"), 800, "0.5", kUnitMilesTenths);
        CHECK(k.waitFor(n));
        usleep(600000);
        CHECK(k.count() == n && contents(p.marker) == "0x12C\n");
        tell(arrows, Step(7, "TEST ST"), 700, "0.4", kUnitMilesTenths);
        CHECK(k.waitFor(n + 1));
        arrows.onSessionEnded();
        CHECK(k.waitFor(n + 1 + 6));
        usleep(400000);
        CHECK(contents(p.marker) == "0x12C\n");  // no arrow, but the instance is there
        tell(arrows, Step(8, "MAIN ST"), 300, "0.2", kUnitMilesTenths);
        n += 1 + 6 + 97;
        CHECK(k.waitFor(n));
        arrows.stop();
        n += 6;
        CHECK(k.count() == n && contents(p.marker) == "0x12C\n");
        const std::vector<kombitest::Seen> seen = k.seen();
        CHECK(allWithHandle(seen, 0, 1, 0xC8) && seen[1].method == 0x0001 && allWithHandle(seen, 2, n, 0x12C));
        // The same graph as with BMW's instance, its handle aside.
        std::vector<Request> graph;
        const RouteGraph same(0x12C);
        CHECK(same.routeStart(ClusterManeuver(kLeft, "TEST ST", "0.5", kClusterMiles), graph) && graph.size() == 97);
        for (size_t i = 0; i < graph.size(); ++i) {
            CHECK(seen[2 + i].method == graph[i].method && seen[2 + i].body == graph[i].body);
        }
        const std::string text = log.stop();
        CHECK(text.find("(configured) handle 0xC8, approach") != std::string::npos);
        CHECK(occurrences(text,
                          "graph: 97 request(s) FAILED at request 1: method 0x0009: reply type 0x81 return code 0x21 "
                          "(not a matching E_OK); instance created: handle 0x12C, 2 configuration(s), answer of 44 "
                          "byte(s): 0000012c00000024") == 1);
        CHECK(occurrences(text, "the whole graph again on the instance just created") == 1);
        CHECK(occurrences(text, "graph: 97 request(s) sent") == 2 && occurrences(text, kArrowsOff) == 0);
    }
    {
        Arrows arrows(p.config(k.port()));
        LogCapture log;
        arrows.start();
        CHECK(k.waitFor(n + 6));  // as after a killed run
        tell(arrows, Step(7, "TEST ST"), 800, "0.5", kUnitMilesTenths);
        CHECK(k.waitFor(n + 6 + 97));
        arrows.stop();
        CHECK(k.count() == n + 6 + 97 + 6 && allWithHandle(k.seen(), n, n + 6 + 97 + 6, 0x12C));
        n = k.count();
        const std::string text = log.stop();
        CHECK(text.find("handle 0x12C (created by an earlier run), approach") != std::string::npos);
    }
    // The navigation coded since then: the cluster's instance is BMW's, whatever the file says.
    write(p.navigation, "4\n");
    {
        Arrows arrows(p.config(k.port()));
        LogCapture log;
        arrows.start();
        CHECK(k.waitFor(n + 2) && log.waitFor("arrow possibly left by the previous run: cancel FAILED"));
        arrows.stop();
        CHECK(allWithHandle(k.seen(), n, k.count(), 0xC8));
        log.stop();
    }
}

// An instance refused, or not answered: off until the next session, with no cancel for an instance that isn't there.
// The next session asks again on another connection only, three times in all.
void instanceNotCreated() {
    {
        FakeKombi k;
        Place p;
        k.loseInstance();
        k.answerCreate(0x22, Bytes());
        write(p.navigation, "0\n");
        Arrows arrows(p.config(k.port()));
        LogCapture log;
        arrows.start();
        tell(arrows, Step(7, "TEST ST"), 800, "0.5", kUnitMilesTenths);
        CHECK(k.waitFor(2));
        usleep(800000);
        CHECK(k.count() == 2 && creates(k) == 1);
        arrows.onSessionEnded();
        usleep(400000);
        tell(arrows, Step(7, "TEST ST"), 800, "0.5", kUnitMilesTenths);
        CHECK(k.waitFor(3));
        usleep(400000);
        CHECK(k.count() == 3 && creates(k) == 1);  // the same connection
        arrows.stop();
        CHECK(k.count() == 3 && !exists(p.marker));
        const std::string text = log.stop();
        CHECK(occurrences(text,
                          "; instance refused: method 0x0001: reply type 0x81 return code 0x22 (not a matching E_OK), "
                          "answer of 0 byte(s)") == 1);
        CHECK(occurrences(text, "; no other instance asked for") == 1 && occurrences(text, kArrowsOff) == 2);
    }
    {
        FakeKombi k;
        Place p;
        k.loseInstance();
        for (size_t n = 2; n <= 8; n += 2) {
            k.hangUpAt(n);
        }
        write(p.navigation, "0\n");
        Arrows arrows(p.config(k.port()));
        arrows.start();
        for (size_t session = 1; session <= 4; ++session) {
            const size_t n = session < 4 ? 2 * session : 7;
            tell(arrows, Step(7, "TEST ST"), 800, "0.5", kUnitMilesTenths);
            CHECK(k.waitFor(n));
            usleep(400000);
            CHECK(k.count() == n && creates(k) == (session < 4 ? session : 3));
            arrows.onSessionEnded();
            usleep(400000);
        }
        arrows.stop();
        CHECK(k.count() == 7);
    }
}

// The cluster restarts under our instance: its next request finds none, one more is created, and the whole graph goes
// to it, whether that request was a distance or a new maneuver in place.
void instanceReplaced() {
    for (int newManeuver = 0; newManeuver < 2; ++newManeuver) {
        FakeKombi k;
        Place p;
        k.loseInstance();
        k.answerCreate(0, kombitest::instanceBody(0x12C, 1));
        write(p.navigation, "0\n");
        Arrows arrows(p.config(k.port()));
        arrows.start();
        tell(arrows, Step(7, "TEST ST"), 800, "0.5", kUnitMilesTenths);
        CHECK(k.waitFor(2 + 97));
        usleep(700000);
        k.loseInstance();
        k.answerCreate(0, kombitest::instanceBody(0x12D, 1));
        k.hangUpAll();
        usleep(100000);
        tell(arrows, newManeuver ? Step(8, "MAIN ST") : Step(7, "TEST ST"), 700, "0.4", kUnitMilesTenths);
        const size_t base = 2 + 97;
        CHECK(k.waitFor(base + 2 + 97));
        usleep(400000);
        CHECK(k.count() == base + 2 + 97 && creates(k) == 2 && contents(p.marker) == "0x12D\n");
        const std::vector<kombitest::Seen> seen = k.seen();
        CHECK(allWithHandle(seen, base, base + 1, 0x12C) && seen[base + 1].method == 0x0001);
        CHECK(allWithHandle(seen, base + 2, base + 2 + 97, 0x12D));
        arrows.stop();
        CHECK(k.count() == base + 2 + 97 + 6 && allWithHandle(k.seen(), base + 2 + 97, k.count(), 0x12D));
    }
}

// No instance is asked for: BMW's navigation coded, a coding that isn't known, another code at the first request, 0x21
// at a later one, 0x21 once the cluster took the handle. As before, the arrow is cancelled and stays off.
void noInstanceAskedFor() {
    for (int kind = 0; kind < 5; ++kind) {
        FakeKombi k;
        Place p;
        k.answerCreate(0, kombitest::instanceBody(0x12C, 1));
        if (kind != 1) {
            write(p.navigation, kind == 0 ? "4\n" : "0\n");
        }
        size_t refusedAt = 1;
        if (kind < 2) {
            k.loseInstance();
        } else if (kind < 4) {
            refusedAt = kind == 2 ? 1 : 2;
            k.refuse(refusedAt, kind == 2 ? 0x26 : 0x21);
        }
        Arrows arrows(p.config(k.port()));
        LogCapture log;
        arrows.start();
        tell(arrows, Step(7, "TEST ST"), 800, "0.5", kUnitMilesTenths);
        if (kind == 4) {
            CHECK(k.waitFor(97));
            usleep(700000);
            refusedAt = 98;
            k.loseInstance();
            tell(arrows, Step(7, "TEST ST"), 700, "0.4", kUnitMilesTenths);
        }
        // The cancel: whole where the handle is known, else its first request and its fallback's.
        CHECK(k.waitFor(refusedAt + (kind == 2 || kind == 3 ? 6 : 2)));
        usleep(400000);
        arrows.stop();
        CHECK(k.count() == refusedAt + (kind == 2 || kind == 3 ? 6 : 2));
        CHECK(allWithHandle(k.seen(), 0, k.count(), 0xC8));
        const std::string text = log.stop();
        CHECK(occurrences(text, kArrowsOff) == 1);
        CHECK(occurrences(text, "; no instance created: the car's coding doesn't say") == (kind < 2 ? 1u : 0u));
    }
}

// The MOST cluster's side of the arrows: what reaches vmostd.
class CountingPort : public evo::VmostPort {
public:
    CountingPort() : sent(0) {}
    int send(evo::VmostMsgOut&) override {
        ++sent;
        return 0;
    }
    int shadow(uint8_t, uint8_t, bool) override { return 0; }
    void pump(int) override {}
    int sent;
};

// Ticks the MOST cluster's calls for about a second, as the controller reader would.
int mostCalls(MostHud& most) {
    CountingPort port;
    for (int i = 0; i < 100; ++i) {
        most.tick(evo::monoMs(), port);
        usleep(10000);
    }
    return port.sent;
}

// The Ethernet KOMBI tells the MOST cluster it took an arrow: on a G-series car the MOST cluster stays alone, even with
// the phone guiding.
void mostAloneWithEthernet() {
    FakeKombi k;
    Place p;
    MostHud most(p.mostConfig());
    Arrows arrows(p.config(k.port()));
    arrows.attachMost(&most);
    arrows.start();
    tell(arrows, Step(7, "TEST ST"), 800, "0.5", kUnitMilesTenths);
    CHECK(k.waitFor(97));
    const Bytes status = kombitest::status(1), state = kombitest::state(Step(7, "TEST ST")),
                position = kombitest::position(800, "0.5", kUnitMilesTenths);
    MostHud::onNavStatus(kNavStatus, &status[0], status.size(), &most);
    MostHud::onNavStatus(kNavState, &state[0], state.size(), &most);
    MostHud::onNavStatus(kNavPosition, &position[0], position.size(), &most);
    CHECK(mostCalls(most) == 0 && most.phase() == MostHud::kIdle);
    CHECK(!most.fieldsReady());
    arrows.stop();
}

// The phone's messages of one moment, to the MOST cluster.
void tellMost(MostHud& most, const Step& step, int64_t metres, const char* text, int unit) {
    const Bytes status = kombitest::status(1), state = kombitest::state(step),
                position = kombitest::position(metres, text, unit);
    MostHud::onNavStatus(kNavStatus, &status[0], status.size(), &most);
    MostHud::onNavStatus(kNavState, &state[0], state.size(), &most);
    MostHud::onNavStatus(kNavPosition, &position[0], position.size(), &most);
}

// An F-series car: nothing answers at the Ethernet KOMBI's address (here a port that refuses every connection, nothing
// ever written), the MOST cluster's fields answer. The Ethernet KOMBI has its chance first; once the MOST fields are
// ready it is not tried again in this run, neither in this session nor in the next.
void ethernetLeftToMost() {
    Place p;
    const int closed = socket(AF_INET, SOCK_STREAM, 0);
    struct sockaddr_in a;
    memset(&a, 0, sizeof(a));
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    socklen_t size = sizeof(a);
    CHECK(closed >= 0 && bind(closed, reinterpret_cast<struct sockaddr*>(&a), sizeof(a)) == 0 &&
          getsockname(closed, reinterpret_cast<struct sockaddr*>(&a), &size) == 0);  // bound, not listening
    MostHud most(p.mostConfig());
    Arrows arrows(p.config(ntohs(a.sin_port)));
    arrows.attachMost(&most);
    LogCapture log;
    arrows.start();
    tell(arrows, Step(7, "TEST ST"), 800, "0.5", kUnitMilesTenths);  // tried once, refused: again in 30 s
    CHECK(log.waitFor("KOMBI link failed: retrying in 30 s"));
    // The MOST cluster, as the controller reader drives it: registry, six sizes, the picture.
    kombitest::FakePort port;
    kombitest::Car car;
    uint32_t now = 1000;
    tellMost(most, Step(7, "TEST ST"), 800, "0.5", kUnitMilesTenths);
    kombitest::run(most, port, car, now, 2000);
    CHECK(most.fieldsReady() && most.phase() == MostHud::kReady && most.showing());
    usleep(600000);  // the arrows' next ticks
    arrows.onSessionEnded();
    usleep(400000);
    tell(arrows, Step(8, "MAIN ST"), 300, "0.2", kUnitMilesTenths);  // the next session's route
    usleep(1200000);
    arrows.stop();
    const std::string text = log.stop();
    CHECK(occurrences(text, "request(s) FAILED") == 1);  // the first try only
    CHECK(occurrences(text, "the Ethernet KOMBI 127.0.0.1 is not tried again this run") == 1);
    // What the first picture's line says: what is known, nothing about what the driver sees.
    CHECK(occurrences(text, "first picture sent to the cluster, no call refused (176x126)") == 1);
    most.finish(port);
    close(closed);
}

// The cluster's announcements, as the test sets them.
class FakeOffers : public OfferSource {
public:
    explicit FakeOffers(uint16_t port = 0, const std::string& unreadable = "") : port_(port), unreadable_(unreadable) {}
    uint16_t offeredPort(int waitMs) override {
        if (!port_.load() && waitMs > 0) {
            usleep(static_cast<useconds_t>(waitMs) * 1000);
        }
        return port_.load();
    }
    std::string unreadable() const override { return unreadable_; }
    void announce(uint16_t port) { port_.store(port); }

private:
    std::atomic<uint16_t> port_;
    const std::string unreadable_;
};

// A local port that refuses every connection: the configured port when the cluster announces another one.
struct ClosedPort {
    int fd;
    uint16_t port;
    ClosedPort() : fd(socket(AF_INET, SOCK_STREAM, 0)), port(0) {
        struct sockaddr_in a;
        memset(&a, 0, sizeof(a));
        a.sin_family = AF_INET;
        a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        socklen_t size = sizeof(a);
        CHECK(fd >= 0 && bind(fd, reinterpret_cast<struct sockaddr*>(&a), sizeof(a)) == 0 &&
              getsockname(fd, reinterpret_cast<struct sockaddr*>(&a), &size) == 0);  // bound, not listening
        port = ntohs(a.sin_port);
    }
    ~ClosedPort() { close(fd); }
};

std::string startLine(uint16_t port, const char* from) {
    char line[160];
    snprintf(line, sizeof(line), "KOMBI 127.0.0.1:%u (%s)", static_cast<unsigned>(port), from);
    return line;
}

// The cluster announces its port (an F44 serves on 32502, not the G20's 30502): everything goes there, the cancel of a
// killed run's arrow first. The configured port is never tried.
void announcedPort() {
    FakeKombi k;
    Place p;
    ClosedPort configured;
    FakeOffers offers(k.port());
    touch(p.marker);  // left by a killed run
    Arrows arrows(p.config(configured.port));
    arrows.attachOffers(&offers);
    LogCapture log;
    arrows.start();
    CHECK(k.waitFor(6));
    tell(arrows, Step(7, "TEST ST"), 800, "0.5", kUnitMilesTenths);
    CHECK(k.waitFor(6 + 97));
    arrows.stop();
    CHECK(k.count() == 6 + 97 + 6 && !exists(p.marker));
    const std::string text = log.stop();
    CHECK(text.find(startLine(k.port(), "announced by the cluster")) != std::string::npos);
    CHECK(text.find("arrow possibly left by the previous run: cancel OK") != std::string::npos);
    CHECK(text.find("KOMBI link failed") == std::string::npos);
}

// A new announcement while the arrows run (the cluster restarted): the whole graph again on the new port, then the
// cancel there.
void portFollowsOffers() {
    FakeKombi first, second;
    Place p;
    FakeOffers offers(first.port());
    Arrows arrows(p.config(first.port()));
    arrows.attachOffers(&offers);
    arrows.start();
    tell(arrows, Step(7, "TEST ST"), 800, "0.5", kUnitMilesTenths);
    CHECK(first.waitFor(97));
    offers.announce(second.port());  // the next tick draws the arrow there, without a new message from the phone
    CHECK(second.waitFor(97));
    usleep(600000);  // a few more ticks: nothing else goes anywhere
    arrows.stop();
    CHECK(first.count() == 97 && second.count() == 97 + 6);
}

// No announcement within the wait, or announcements that can't be read: the configured port, as before.
void configuredPort() {
    for (int unreadable = 0; unreadable < 2; ++unreadable) {
        FakeKombi k;
        Place p;
        FakeOffers offers(0, unreadable ? "AF_PACKET: Operation not permitted" : "");
        ArrowsConfig config = p.config(k.port());
        config.offerWaitS = 0.5;
        Arrows arrows(config);
        arrows.attachOffers(&offers);
        LogCapture log;
        const double started = kombitest::secondsNow();
        arrows.start();
        CHECK(log.waitFor("KOMBI 127.0.0.1"));
        const double waited = kombitest::secondsNow() - started;
        CHECK(unreadable ? waited < 0.4 : waited >= 0.5);
        tell(arrows, Step(7, "TEST ST"), 800, "0.5", kUnitMilesTenths);
        CHECK(k.waitFor(97));
        arrows.stop();
        const std::string text = log.stop();
        CHECK(text.find(startLine(k.port(), unreadable ? "configured, the announcements can't be read: AF_PACKET: "
                                                         "Operation not permitted"
                                                       : "configured, no announcement in 0.5 s")) != std::string::npos);
    }
    // Without announcements attached (the other tests): the configured port at once.
    FakeKombi k;
    Place p;
    Arrows arrows(p.config(k.port()));
    LogCapture log;
    arrows.start();
    CHECK(log.waitFor(startLine(k.port(), "configured"), 1.0));
    arrows.stop();
    log.stop();
}

}  // namespace

int main() {
    wholeRoute();
    endToEnd();
    menuGuidanceBox();
    bmwNavigationWins();
    bmwStopSchedule();
    bmwGuidanceStopped();
    offUntilNextSession();
    nextManeuverAfterALateRefusal();
    noLanesAfterARefusedLaneModel();
    instanceCreated();
    instanceNotCreated();
    instanceReplaced();
    noInstanceAskedFor();
    mostAloneWithEthernet();
    ethernetLeftToMost();
    announcedPort();
    portFollowsOffers();
    configuredPort();
    puts(
        "PASS kombi nav: whole route, menu setting, the menu box unticked then ticked, session end, exit, marker of a "
        "killed run, BMW navigation, "
        "its guidance stopped for the phone's (once, one more at most, never without it), refusal, the next maneuver's "
        "part after a refusal past it, no lanes after a refused lane model, a guidance instance created without BMW's "
        "navigation and only then, kept for the next run, replaced after a cluster restart, MOST cluster left alone by "
        "an Ethernet KOMBI, Ethernet KOMBI left once the MOST fields answered, port announced by "
        "the cluster, followed, configured without announcement");
    return 0;
}
