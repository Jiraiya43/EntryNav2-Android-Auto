// Copyright (c) 2026 Jiraiya43
// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The service's wireless loop (wireless_loop) and app commands (service_app), with a fake Alps link and handshake.
// The AA session runs on a socketpair. The peeks' timing on its own: tests/test_peek_timing.cpp.
#include <assert.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

#include <atomic>
#include <string>

#include "alps_spp.hpp"
#include "evo_ap.hpp"
#include "evo_log.hpp"
#include "service_app.hpp"
#include "service_contract.hpp"
#include "wireless_setup.hpp"

static std::atomic<int> starts(0), waits(0), listens(0), serves(0), prepared(0), sppDrops(0), rebuilt(0);
static std::atomic<int> onHt(0);  // stations on 802.11n the fake access point reports
// The phone's calls and audio are looked after on every turn of the loop, told whether a projection runs.
static std::atomic<int> audioKeptBusy(0), audioKeptIdle(0);
static std::atomic<bool> fixtureLink(true), borrowed(false);
static std::atomic<bool> phoneKeepsLink(false);  // the phone keeps its Bluetooth link after accepting the Wi-Fi
static std::atomic<bool> bmwAppsLink(false);     // the link listened to is the BMW app's: BCL seen, link still up
static evo::ServiceApp* instance = 0;
static std::atomic<int> quitFlag(0);
static bool (*apStopping)(void*) = 0;  // how the access point's hostapd commands see the service's stop
static void* apUser = 0;
namespace evo {
AlpsSppLink::AlpsSppLink() : p_(0) {}
AlpsSppLink::~AlpsSppLink() {}
void AlpsSppLink::stop() {}
bool AlpsSppLink::running() {
    return true;
}
bool AlpsSppLink::linkUp() {
    return fixtureLink;
}
int AlpsSppLink::waitLink(int) {
    ++waits;
    bool expected = false;
    if (fixtureLink && borrowed.compare_exchange_strong(expected, true)) {
        return 42;
    }
    usleep(10000);
    return -1;
}
void AlpsSppLink::closeLink() {
    fixtureLink = false;
    borrowed = false;
}
// Asked of the Bluetooth stack: only that makes the phone see its link close (closeLink() closes our end).
bool AlpsSppLink::requestSppDisconnect() {
    ++sppDrops;
    return true;
}
void AlpsSppLink::keepPhoneAudio(bool sessionRunning, uint32_t) {
    ++(sessionRunning ? audioKeptBusy : audioKeptIdle);
}
// The access point is made ready (no U-APSD, no 802.11n) when the loop starts and once before every handshake, never
// during one, told how to see the service's stop (each hostapd command may take 5 s). again: for a station on 802.11n.
UapsdOffer withdrawAccessPointUapsd(bool (*stopping)(void*), void* user, bool again) {
    assert(stopping && !stopping(user));
    apStopping = stopping;
    apUser = user;
    if (again) {
        ++rebuilt;
        return UapsdOffer::kRejoined;
    }
    ++prepared;
    return UapsdOffer::kWithdrawn;
}
int accessPointHtStations() {
    return onHt;
}
}  // namespace evo
namespace aa {
WirelessSetup::WirelessSetup(int fd, const ApInfo& ap, uint16_t port, int peekMs)
    : fd_(fd), ap_(ap), port_(port), peekMs_(peekMs), foreign_(false), spoke_(true), heard_(0) {}
bool WirelessSetup::handshake(int) {
    assert(fd_ == 42 && peekMs_ == 300 && port_ == 50000);
    assert(prepared == starts + 2);  // the loop's start, then each handshake
    pthread_mutex_lock(&instance->mu);
    instance->tcpPreparing = true;
    pthread_mutex_unlock(&instance->mu);
    if (!phoneKeepsLink) {
        fixtureLink = false;
    }
    ++starts;
    return true;
}
bool WirelessSetup::serve(int) {
    if (!phoneKeepsLink) {
        return false;
    }
    ++serves;
    usleep(10000);
    return fixtureLink;
}
// As the real one: false once the link turned out to be the BMW app's (its BCL header), the Bluetooth link still up.
bool WirelessSetup::listen(int) {
    ++listens;
    usleep(10000);
    return !bmwAppsLink;
}
}  // namespace aa
static void preparing(bool value) {
    pthread_mutex_lock(&instance->mu);
    instance->tcpPreparing = value;
    pthread_mutex_unlock(&instance->mu);
}
static void awaitStarts(int count) {
    for (unsigned i = 0; i < 200 && starts < count; ++i) {
        usleep(10000);
    }
    assert(starts == count);
}
static void awaitServes() {
    const int before = serves;
    for (unsigned i = 0; i < 200 && serves < before + 3; ++i) {
        usleep(10000);
    }
    assert(serves >= before + 3);
}
static bool linkClosedWithin(unsigned ms) {
    for (unsigned i = 0; i < ms / 10 && fixtureLink; ++i) {
        usleep(10000);
    }
    return !fixtureLink;
}
// A session on a socketpair that ends by itself, without ByeBye: the phone's side of the connection closes.
static void loseSession(evo::ServiceApp& app) {
    int pair[2];
    assert(socketpair(AF_UNIX, SOCK_STREAM, 0, pair) == 0);
    assert(app.session.start(pair[0]) && app.session.isActive());
    preparing(false);  // the connection is set up: the session alone keeps the projection busy
    usleep(50000);
    assert(fixtureLink);  // a running session leaves the link alone
    close(pair[1]);
    for (unsigned i = 0; i < 200 && app.session.isActive(); ++i) {
        usleep(10000);
    }
    assert(!app.session.isActive());
}

// The decoder stalled and another cannot start (none here), or the one before was replaced less than 30 s ago, or the
// new one waits in vain for the phone's keyframe: the session ends as lost with the phone's next message, instead of
// staying black.
static void blackPicture(evo::ServiceApp& app) {
    const uint8_t frame[] = {0, 0, 0, 1, 0x41, 0x55};
    const uint8_t ping[] = {0, 3, 0, 2, 0, 11};  // the phone's, in clear: these sessions never reach TLS
    const bool focus = app.focus;
    app.videoEnabled = true;
    enum { kNoDecoder, kReplacedBefore, kNoKeyframe, kCases };
    for (int c = kNoDecoder; c < kCases; ++c) {
        int pair[2];
        assert(socketpair(AF_UNIX, SOCK_STREAM, 0, pair) == 0);
        assert(app.session.start(pair[0]) && app.session.isActive());
        app.decoderReplaced = c == kReplacedBefore;
        const uint32_t before = app.decoderReplacedMs = evo::monoMs() - 20000;
        if (c == kNoKeyframe) {
            app.focus = true;
            app.video.waitKeyframe();
            app.blackSinceMs = evo::monoMs() - 4000;
            assert(app.turn(true).shown);
            assert(write(pair[1], ping, sizeof(ping)) == static_cast<ssize_t>(sizeof(ping)));
            usleep(300000);
            assert(app.session.isActive());  // not before 5 s
            app.blackSinceMs = evo::monoMs() - 5000;
            app.reverse = true;
            assert(!app.turn(true).shown);  // behind the camera nothing is counted
            app.reverse = false;
            app.turn(true);
            assert(write(pair[1], ping, sizeof(ping)) == static_cast<ssize_t>(sizeof(ping)));
            usleep(300000);
            assert(app.session.isActive());
            app.blackSinceMs = evo::monoMs() - 5000;
            app.turn(true);
        } else {
            evo::ServiceApp::frame(0, frame, sizeof(frame), 0, &app);
            assert(app.session.isActive() && app.decoderReplacedMs == before);  // one that did not stall is left alone
            app.decoderStalled = true;
            evo::ServiceApp::frame(0, frame, sizeof(frame), 0, &app);
            assert(!app.decoderStalled && (app.decoderReplacedMs == before) == (c == kReplacedBefore));
        }
        assert(write(pair[1], ping, sizeof(ping)) == static_cast<ssize_t>(sizeof(ping)));
        for (unsigned i = 0; i < 100 && app.session.isActive(); ++i) {
            usleep(10000);
        }
        assert(!app.session.isActive());
        close(pair[1]);
    }
    app.focus = focus;
    app.pendingFocus = 0;
    app.videoEnabled = false;
    puts("PASS the service's picture: a decoder that cannot be replaced, or gets no keyframe in 5 s, ends the session");
}

static void mediaClicks(evo::ServiceApp& app) {
    const unsigned states[] = {0, 1, 0, 1, 0};
    for (unsigned i = 0; i < sizeof(states) / sizeof(states[0]); ++i) {
        evo::ServiceApp::mediaKey(states[i], &app);
    }
}

static void mediaRecall(evo::ServiceApp& app) {
    const char* request = evo::contract::kMediaRecallFile;
    unlink(request);
    quitFlag = 0;
    app.ready = app.videoEnabled = true;
    app.focus = false;
    mediaClicks(app);
    assert(!app.focus && evo::takeMediaRecall(request, static_cast<int>(getpid()), evo::monoMs()));
    assert(!evo::takeMediaRecall(request, static_cast<int>(getpid()), evo::monoMs()));
    // Every gate is checked while the real socketpair session is active.
    bool* gates[] = {&app.focus, &app.asking, &app.reverse, &app.inCall, &app.stopping};
    for (unsigned i = 0; i < sizeof(gates) / sizeof(gates[0]); ++i) {
        *gates[i] = true;
        mediaClicks(app);
        assert(access(request, F_OK) != 0);
        *gates[i] = false;
    }
    app.ready = false;
    mediaClicks(app);
    assert(access(request, F_OK) != 0);
    app.ready = true;
    quitFlag = 1;
    mediaClicks(app);
    assert(access(request, F_OK) != 0);
    quitFlag = 0;
    const char* verbs[] = {"call", "gear", "hide", "show", "quit"};
    for (unsigned i = 0; i < sizeof(verbs) / sizeof(verbs[0]); ++i) {
        app.focus = app.reverse = app.inCall = false;
        quitFlag = 0;
        mediaClicks(app);
        assert(access(request, F_OK) == 0);
        evo::ControlCommand command;
        command.verb = verbs[i];
        command.arg = i == 1 ? 2 : 1;
        command.hasArg = i < 2;
        evo::ServiceApp::command(command, &app);
        assert(access(request, F_OK) != 0);  // a queued request cannot outlive a guard or focus change
    }
    app.focus = app.reverse = app.inCall = false;
    quitFlag = 0;
    evo::ServiceApp::mediaKey(0, &app);
    evo::ServiceApp::mediaKey(1, &app);
    evo::ServiceApp::mediaKey(0, &app);
    evo::ControlCommand call;
    call.verb = "call";
    call.hasArg = true;
    call.arg = 1;
    evo::ServiceApp::command(call, &app);
    call.arg = 0;
    evo::ServiceApp::command(call, &app);
    evo::ServiceApp::mediaKey(1, &app);
    evo::ServiceApp::mediaKey(0, &app);
    assert(access(request, F_OK) != 0);  // two clicks straddling a call never pair
    app.mediaPress.cancel();
    app.videoEnabled = app.ready = false;
    app.focus = true;
    puts(
        "PASS service double MEDIA: live session, guarded request only, focus unchanged, queued and partial gestures "
        "cancelled");
}
// The car's ConnectionMaster for the service's sound: its table, and the build of 0x315 it is asked for.
class FakeCar : public evo::VmostPort {
public:
    explicit FakeCar(evo::CarAudio& audio) : audio_(audio), source_(evo::audio::kBluetoothConnection) {}
    int send(evo::VmostMsgOut& m) override {
        if (m.fkt == evo::audio::kBuildFkt) {
            source_ = static_cast<uint16_t>((m.data[2] << 8) | m.data[3]);
            const uint8_t handle[2] = {m.data[0], m.data[1]};
            answer(evo::audio::kBuildFkt, evo::audio::kOpResultAck, handle, sizeof(handle));
        }
        return 0;
    }
    int shadow(uint8_t, uint8_t, bool) override { return 0; }
    void pump(int) override {}
    // A turn of the reader, the car's table with it.
    void turn() {
        audio_.tick(evo::monoMs(), *this);
        const uint8_t table[5] = {0, 0, static_cast<uint8_t>(source_ >> 8), static_cast<uint8_t>(source_), 1};
        answer(evo::audio::kTableFkt, evo::audio::kOpStatus, table, sizeof(table));
    }
    uint16_t source() const { return source_; }

private:
    void answer(uint16_t fkt, uint32_t op, const uint8_t* data, size_t len) {
        evo::VmostMsgView v;
        v.addr = 0x100;
        v.fblock = evo::audio::kConnectionMasterFblock;
        v.inst = evo::audio::kConnectionMasterInstance;
        v.fkt = fkt;
        v.op = op;
        v.len = static_cast<uint16_t>(len);
        v.data = data;
        audio_.onMessage(v);
    }
    evo::CarAudio& audio_;
    uint16_t source_;
};

// The music paused by the switch from Bluetooth audio (platform/music_resume.hpp) in the service: the phone told to
// play on, unless the driver touched the screen or turned the controller first, or did something in iDrive.
static void played(bool play, void* plays) {
    assert(play);
    ++*static_cast<int*>(plays);
}
static void musicPlaysOn() {
    enum { kNothing, kTouch, kKnob, kIdrive, kCases };
    char proc[] = "/tmp/entry-lifecycle-proc-XXXXXX";
    assert(mkdtemp(proc));
    const std::string process = std::string(proc) + "/1", comm = process + "/comm";
    assert(mkdir(process.c_str(), 0700) == 0);
    FILE* f = fopen(comm.c_str(), "w");
    assert(f && fputs("CARPLAY\n", f) >= 0 && fclose(f) == 0);
    evo::CarAudio::setCarForTest(proc);
    for (int c = kNothing; c < kCases; ++c) {
        std::atomic<int> quit(0);
        evo::ServiceApp app(50001, false, &quit);
        FakeCar car(app.carAudio);
        int plays = 0;
        app.carAudio.setPlay(played, &plays);
        assert(app.carAudio.start(evo::ServiceApp::audioLoss, &app));
        car.turn();
        assert(evo::CarAudio::pathQuery(&app.carAudio));
        car.turn();
        evo::CarAudio::onPlaybackState(2, &app.carAudio);
        evo::CarAudio::onAudio(9, aa::AudioEvent::kStart, 0, 0, 0, &app.carAudio);
        evo::CarAudio::onAudio(9, aa::AudioEvent::kData, 0, 0, 0, &app.carAudio);  // no sound: no output to open here
        for (int i = 0; i < 4; ++i) {
            car.turn();
        }
        assert(car.source() == evo::audio::kMediaConnection);
        evo::CarAudio::onPlaybackState(3, &app.carAudio);
        if (c == kTouch) {
            evo::ServiceApp::touchEvent(aa::TouchEventOut(), &app);
        } else if (c == kKnob) {
            aa::CcsEvent ev = aa::CcsEvent();
            ev.kind = 2;
            ev.keycode = aa::AAK_ROTARY_CONTROLLER;
            ev.delta = 1;
            evo::ServiceApp::knobEvent(ev, &app);
        } else if (c == kIdrive) {
            evo::ServiceApp::idriveInput(&app);
        }
        for (int i = 0; i < 60; ++i) {
            car.turn();
            usleep(10000);
        }
        assert(plays == (c == kNothing ? 1 : 0));
        const unsigned inputs = app.phoneInputs;
        evo::ServiceApp::playMusic(true, &app);
        evo::ServiceApp::playMusic(false, &app);
        assert(app.phoneInputs == inputs);  // the service's own keys are nothing the driver did
        app.carAudio.stop();
    }
    evo::CarAudio::setCarForTest(0);
    unlink(comm.c_str());
    rmdir(process.c_str());
    rmdir(proc);
    puts("PASS service, music paused by the switch from Bluetooth: played on once, not after the driver's input");
}
// A car whose CarPlay is not activated: the thread that connects phones waits for the service to serve the sound's
// source, 5 s at most, and not at all in any other car.
static evo::audio::SourceOwner sourceOwner(void* owner) {
    return static_cast<evo::audio::SourceOwner>(static_cast<std::atomic<int>*>(owner)->load());
}
static void* awaitSound(void* app) {
    static_cast<evo::ServiceApp*>(app)->awaitSound();
    return 0;
}
static void phoneAwaitsSound() {
    enum { kOther, kNoBox, kServed, kSilent, kStopped, kCases };
    for (int c = kOther; c < kCases; ++c) {
        std::atomic<int> quit(0), owner(static_cast<int>(evo::audio::SourceOwner::kNobodyYet));
        evo::ServiceApp app(50001, false, &quit);
        FakeCar car(app.carAudio);
        app.awaitsSound = c != kOther;
        if (c != kNoBox) {
            app.carAudio.setSource(sourceOwner, &owner);
            assert(app.carAudio.start(evo::ServiceApp::audioLoss, &app));
            car.turn();
        }
        const uint32_t start = evo::monoMs();
        pthread_t t;
        assert(pthread_create(&t, 0, awaitSound, &app) == 0);
        usleep(200000);
        if (c == kServed) {
            owner = static_cast<int>(evo::audio::SourceOwner::kService);
            car.turn();
        } else if (c == kStopped) {
            pthread_mutex_lock(&app.mu);
            app.stopping = true;
            pthread_mutex_unlock(&app.mu);
        }
        assert(pthread_join(t, 0) == 0);
        const uint32_t took = evo::monoMs() - start;
        assert(c == kSilent ? took >= 5000 && took < 6500 : took >= 200 && took < 1500);
        app.carAudio.stop();
    }
    puts("PASS service, a car without CarPlay: a phone connected once its sound has a source, 5 s at most");
}

// One main-loop turn of the peeks, Android Auto on screen or not (no video in this test).
static void onScreen(evo::ServiceApp& app, bool on, uint32_t later = 0) {
    app.peek.turn(evo::monoMs() + later, on);
}
int main() {
    evo::ServiceApp app(50000, false, &quitFlag);
    instance = &app;
    blackPicture(app);
    phoneAwaitsSound();
    musicPlaysOn();
    {  // iDrive popup: picture aside with a time limit, back as soon as it closes, nothing when not on screen
        evo::ControlCommand on, off;
        on.verb = off.verb = "popup";
        on.hasArg = off.hasArg = true;
        on.arg = 1;
        off.arg = 0;
        onScreen(app, false);
        evo::ServiceApp::command(on, &app);
        assert(!app.peek.hideUntil() && !app.peek.popupOpen());
        onScreen(app, true);
        evo::ServiceApp::command(on, &app);
        assert(app.peek.hideUntil() && app.peek.popupOpen());
        assert(static_cast<int32_t>(app.peek.hideUntil() - evo::monoMs()) <= 120000);  // until popup 0, 2 min at most
        evo::ServiceApp::command(off, &app);
        assert(!app.peek.hideFrom() && !app.peek.hideUntil() && !app.peek.popupOpen());
        evo::ServiceApp::command(off, &app);
        assert(!app.peek.hideUntil());
        onScreen(app, false);
    }
    {  // Volume: dimmed while the pill cannot show the levels (here it never started), never over iDrive
        evo::ServiceApp::volumeEvent(1, &app);
        assert(!app.peek.dimUntil() && !app.peek.hideUntil());  // Android Auto not on screen: nothing
        onScreen(app, true);
        evo::ServiceApp::volumeEvent(1, &app);
        assert(app.peek.dimUntil() && static_cast<int32_t>(app.peek.dimUntil() - evo::monoMs()) <= 2500);
        onScreen(app, true, 3000);  // the dim ran out
        assert(!app.peek.dimUntil());
        evo::VolumeLevel level = {12, 0, 40};
        evo::ServiceApp::volumeLevel(level, &app);
        assert(app.peek.levelSeen());
        evo::ServiceApp::volumeEvent(1, &app);
        assert(app.peek.dimUntil());  // the pill never started here: still dimmed
        onScreen(app, true, 3000);
        app.peek.refuseOpacity(evo::monoMs(), evo::monoMs());  // compositor refused the opacity: stepped aside instead
        onScreen(app, true, 3000);                             // that step aside ran out
        assert(app.peek.dimRefused() && !app.peek.hideUntil());
        evo::ServiceApp::volumeEvent(1, &app);
        assert(!app.peek.dimUntil() && app.peek.hideUntil());
        onScreen(app, false);
    }
    {  // Hard keys iDrive acts on: the picture steps aside, the phone is told NATIVE
        onScreen(app, true);
        evo::ServiceApp::hardKey("MEDIA", &app);  // an Android Auto app: not this callback's business
        assert(app.focus && !app.pendingFocus);
        evo::ServiceApp::hardKey("MENU", &app);
        assert(!app.focus && app.pendingFocus == 2);
        // iDrive's map key, left to iDrive only while the BMW navigation guides (MAP on a G controller, NAV on an F
        // one): iDrive opens its map, the picture steps aside as for MENU.
        const char* const mapKeys[] = {"MAP", "NAV"};
        for (unsigned i = 0; i < sizeof(mapKeys) / sizeof(mapKeys[0]); ++i) {
            app.focus = true;
            app.pendingFocus = 0;
            onScreen(app, true);
            evo::ServiceApp::hardKey(mapKeys[i], &app);
            assert(!app.focus && app.pendingFocus == 2);
        }
        app.focus = true;
        app.pendingFocus = 0;
        onScreen(app, false);
    }
    {  // "await": the next session starts aside and says so, until "show"; "hide" ends the wait too
        evo::ControlCommand await, show, hide;
        await.verb = "await";
        show.verb = "show";
        hide.verb = "hide";
        await.hasArg = show.hasArg = hide.hasArg = false;
        await.arg = show.arg = hide.arg = 0;
        assert(!app.awaitShow && !app.asking);
        evo::ServiceApp::command(await, &app);
        assert(app.awaitShow && !app.asking && app.focus);  // nothing changes for a session already there
        app.focus = false;  // as startProjection leaves it for a phone that connects now
        app.asking = true;
        evo::ServiceApp::command(show, &app);
        assert(app.focus && !app.asking && app.pendingFocus == 1 && app.awaitShow);
        app.focus = false;
        app.asking = true;
        evo::ServiceApp::command(hide, &app);
        assert(!app.focus && !app.asking && app.pendingFocus == 2);
        app.focus = true;
        app.pendingFocus = 0;
        // The phone asks for the screen as soon as its video starts, while it waits aside: it goes on waiting. Only
        // the app's "show" ends the wait, so a hard key afterwards leaves Android Auto aside, not waiting (#203).
        app.focus = false;
        app.asking = true;
        evo::ServiceApp::videoFocus(true, 0, &app);
        assert(!app.focus && app.asking);
        evo::ServiceApp::videoFocus(false, 0, &app);  // its "exit to car" icon while waiting: still waiting
        assert(!app.focus && app.asking);
        evo::ServiceApp::command(show, &app);
        assert(app.focus && !app.asking);
        app.pendingFocus = 0;
        onScreen(app, true);
        evo::ServiceApp::hardKey("MENU", &app);
        assert(!app.focus && !app.asking && app.pendingFocus == 2);
        evo::ServiceApp::videoFocus(true, 0, &app);  // no wait any more: the phone's request shows it, as before
        assert(app.focus && !app.asking);
        evo::ServiceApp::videoFocus(false, 0, &app);
        assert(!app.focus);
        onScreen(app, false);
        app.focus = true;
        app.pendingFocus = 0;
        app.awaitShow = false;  // the rest of this test: a service that shows by itself
    }
    {  // quit from the iDrive app reaches the main loop's flag
        evo::ControlCommand quit;
        quit.verb = "quit";
        quit.hasArg = false;
        quit.arg = 0;
        evo::ServiceApp::command(quit, &app);
        assert(quitFlag == 1);
    }
    {  // A phone that connects while a station is on 802.11n: the beacon is rebuilt and the connection refused, so the
       // phone comes back; twice in a row at most. A clean check starts the count again; unreadable stations refuse
       // none.
        app.ready = true;
        const int cases[][4] = {// stations on 802.11n, session starts, rebuilds so far, sessions lost so far
                                {1, 0, 1, 1}, {1, 0, 2, 2}, {1, 1, 2, 2}, {0, 1, 2, 2}, {1, 0, 3, 3}, {-1, 1, 3, 3}};
        for (const auto& c : cases) {
            onHt = c[0];
            int pair[2];
            assert(socketpair(AF_UNIX, SOCK_STREAM, 0, pair) == 0);
            evo::ServiceApp::connected(pair[0], &app);
            assert(app.session.isActive() == (c[1] != 0) && rebuilt == c[2]);
            assert(static_cast<int>(app.lostSessions()) == c[3]);
            assert(!app.tcpPreparing);
            if (!c[1]) {
                char byte;
                assert(read(pair[1], &byte, 1) == 0);  // the phone's connection was closed, nothing sent into it
            }
            app.session.stop();
            close(pair[1]);
        }
        onHt = 0;
        app.ready = false;
        app.lostWireless = 0;
    }
    preparing(true);
    pthread_t thread;
    assert(pthread_create(&thread, 0, evo::ServiceApp::wireless, &app) == 0);
    usleep(250000);
    assert(starts == 0 && listens > 0);  // the link is listened to, no handshake goes into it
    {  // The link listened to turns out to be the BMW app's (BCL, slot 0 above all): closed, still no handshake.
        bmwAppsLink = true;
        assert(linkClosedWithin(2000));
        usleep(50000);
        pthread_mutex_lock(&app.mu);
        assert(starts == 0 && app.sppLinks == 0 && prepared == 1);
        pthread_mutex_unlock(&app.mu);
        bmwAppsLink = false;
        fixtureLink = true;  // the phone's own link comes next, listened to while the connection is prepared
        const int listened = listens;
        usleep(100000);
        assert(starts == 0 && listens > listened);
    }
    preparing(false);
    awaitStarts(1);
    int peers[2];
    assert(socketpair(AF_UNIX, SOCK_STREAM, 0, peers) == 0);
    assert(app.session.start(peers[0]) && app.session.isActive());
    mediaRecall(app);
    preparing(false);
    fixtureLink = true;  // phone reopens SPP while TCP projection is active
    const int listened = listens, keptBusy = audioKeptBusy;
    usleep(350000);
    assert(starts == 1 && app.session.isActive() && listens > listened);
    assert(audioKeptBusy > keptBusy + 1);  // looked after while the link is listened to, the session running
    app.session.stop();
    app.ready = app.videoEnabled = true;
    app.focus = false;
    mediaClicks(app);
    assert(access(evo::contract::kMediaRecallFile, F_OK) != 0);
    app.ready = app.videoEnabled = false;
    close(peers[1]);
    awaitStarts(2);  // rearming is allowed only after the real session ended
    {  // A phone that keeps its Bluetooth link after accepting (MINI F56, Galaxy Z Fold): a lost session closes the
       // link, the phone opens it again and gets a new handshake. A session that is not the wireless loop's (USB) or
       // that ended with ByeBye (tests/test_session_phone.cpp) leaves the link alone.
        app.session.setDisconnectCallback(evo::ServiceApp::ended, &app);
        phoneKeepsLink = true;
        preparing(false);
        fixtureLink = true;  // the phone opens the link
        awaitStarts(3);
        awaitServes();
        assert(fixtureLink && app.lostSessions() == 0 && sppDrops == 0);
        loseSession(app);
        assert(app.lostSessions() == 1 && linkClosedWithin(2000) && sppDrops == 1);
        fixtureLink = true;  // the phone opens it again at once
        awaitStarts(4);
        awaitServes();
        pthread_mutex_lock(&app.mu);
        app.projectionOverUsb = true;
        pthread_mutex_unlock(&app.mu);
        loseSession(app);
        assert(app.lostSessions() == 1 && !linkClosedWithin(300) && starts == 4 && sppDrops == 1);
        pthread_mutex_lock(&app.mu);
        app.projectionOverUsb = false;
        pthread_mutex_unlock(&app.mu);
        phoneKeepsLink = false;
    }
    assert(apStopping && !apStopping(apUser));
    app.requestStop();
    assert(apStopping(apUser));  // what the hostapd commands ask before each one
    pthread_join(thread, 0);
    pthread_mutex_lock(&app.mu);
    assert(app.wirelessDone && app.sppLinks == 4 && app.wppReply && app.wppAccepted);
    pthread_mutex_unlock(&app.mu);
    assert(audioKeptIdle > 0);  // and told when nothing runs
    puts(
        "PASS actual wireless loop: no handshake during TCP preparation or active session, nor into the BMW app's link "
        "found then, rearmed after session stop, Bluetooth link closed after a lost wireless session; app commands and "
        "volume through the peeks; PC socketpair only");
}
