// Copyright (c) 2026 Jiraiya43
// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The entry-aad service's state and callbacks (see service_app.hpp).
#include "service_app.hpp"

#include <unistd.h>

#include <cstdio>
#include <cstring>
#include <string>

#include "atomic_file.hpp"
#include "evo_ap.hpp"
#include "evo_log.hpp"
#include "evo_spp_snapshot.hpp"
#include "idrive_language.hpp"
#include "service_contract.hpp"
#include "spp_advertisement.hpp"

namespace evo {

namespace {
const unsigned kLanguageChangesLogged = 8;  // iDrive's language: lines per run
}  // namespace

ServiceApp::ServiceApp(uint16_t p, bool v, std::atomic<int>* quit)
    : knob(nullptr),
      server(p),
      port(p),
      videoEnabled(v),
      awaitsSound(false),
      stopping(false),
      wirelessDone(false),
      focus(true),
      ready(false),
      tcpPreparing(false),
      reverse(false),
      parkAssist(false),
      inCall(false),
      awaitShow(false),
      asking(false),
      pendingFocus(0),
      sppLinks(0),
      tcpLinks(0),
      usbLinks(0),
      videoFrames(0),
      videoBytes(0),
      pictureWaits(false),
      phoneInputs(0),
      decoderStalled(false),
      decoderReplaced(false),
      decoderReplacedMs(0),
      blackSinceMs(0),
      wppReply(false),
      wppAccepted(false),
      projectionOverUsb(false),
      lostWireless(0),
      htRebuilds(0),
      quit_(quit) {
    pthread_mutex_init(&mu, nullptr);
    pthread_mutex_init(&connectMu, nullptr);
    pthread_mutex_init(&videoMu, nullptr);
    pictureDelay.start(shownFrame, this);  // without its thread every frame goes as it comes
}

ServiceApp::~ServiceApp() {
    pill.stop();
    server.stop();
    mic.stop();
    kombi.stop();
    session.stop();
    pictureDelay.stop();
    video.stop();
    bt.stop();
    pthread_mutex_destroy(&mu);
    pthread_mutex_destroy(&connectMu);
    pthread_mutex_destroy(&videoMu);
}

void ServiceApp::markReady() {
    pthread_mutex_lock(&mu);
    ready = true;
    pthread_mutex_unlock(&mu);
}

void ServiceApp::requestStop() {
    pthread_mutex_lock(&mu);
    stopping = true;
    mediaPress.cancel();
    unlink(contract::kMediaRecallFile);
    pthread_mutex_unlock(&mu);
}

bool ServiceApp::stopRequested() {
    pthread_mutex_lock(&mu);
    bool v = stopping;
    pthread_mutex_unlock(&mu);
    return v;
}

bool ServiceApp::projectionBusy() {
    pthread_mutex_lock(&mu);
    bool v = tcpPreparing;
    pthread_mutex_unlock(&mu);
    return v || session.isActive();
}

void ServiceApp::sppLinkOpened() {
    pthread_mutex_lock(&mu);
    ++sppLinks;
    pthread_mutex_unlock(&mu);
}

// The hostapd commands of prepareAccessPoint ask it before each one.
static bool stopAsked(void* app) {
    return static_cast<ServiceApp*>(app)->stopRequested();
}

void ServiceApp::prepareAccessPoint() {
    ELOG("ServiceApp", "car access point: %s", describeUapsdOffer(withdrawAccessPointUapsd(stopAsked, this)));
}

// A phone on 802.11n although it was taken off the beacon (#203): the beacon is rebuilt again, which disconnects it, so
// that it joins and connects again. Twice in a row at most: then the session starts as it is.
bool ServiceApp::phoneMustRejoin() {
    const unsigned kMaxRebuilds = 2;
    const int onHt = accessPointHtStations();
    if (onHt <= 0) {
        if (onHt == 0) {
            htRebuilds = 0;
        }
        ELOG("ServiceApp", "car access point: %s",
             onHt == 0 ? "no station on 802.11n" : "stations unreadable, 802.11n not checked");
        return false;
    }
    if (htRebuilds >= kMaxRebuilds) {
        ELOG("ServiceApp", "car access point: a station still on 802.11n after %u rebuilds, the session starts on it",
             htRebuilds);
        return false;
    }
    ++htRebuilds;
    const UapsdOffer offer = withdrawAccessPointUapsd(stopAsked, this, true);
    ELOG("ServiceApp", "car access point: a station on 802.11n (rebuild %u of %u): %s", htRebuilds, kMaxRebuilds,
         describeUapsdOffer(offer));
    return offer == UapsdOffer::kWithdrawn || offer == UapsdOffer::kRejoined || offer == UapsdOffer::kReloadUnanswered;
}

void ServiceApp::handshakeEnded(bool spoke, bool accepted) {
    pthread_mutex_lock(&mu);
    wppReply = wppReply || spoke;
    wppAccepted = wppAccepted || accepted;
    pthread_mutex_unlock(&mu);
}

unsigned ServiceApp::lostSessions() {
    pthread_mutex_lock(&mu);
    const unsigned v = lostWireless;
    pthread_mutex_unlock(&mu);
    return v;
}

ServiceApp::Turn ServiceApp::turn(bool service) {
    Turn t;
    bool carMuted = false;
    const bool muteKnown = carAudio.carMute(carMuted);  // outside mu: CarAudio takes its own lock only
    pthread_mutex_lock(&mu);
    t.failed = wirelessDone;
    t.active = session.isActive();
    t.onScreen = videoEnabled && t.active && focus && !reverse && !parkAssist;  // what the iDrive app is told
    t.asks = t.active && asking && !focus;
    const uint32_t nowMs = monoMs();
    if (muteKnown) {
        showVolume(volume.carMute(carMuted, nowMs));
    }
    const PeekTiming::Picture picture = peek.turn(nowMs, t.onScreen);
    t.shown = picture.shown;
    if (!t.shown) {
        pill.hide();  // camera, menu, popup: the pill never stays over iDrive
    }
    t.focusMsg = pendingFocus;
    pendingFocus = 0;
    t.idleForAdvert = !tcpPreparing && !t.active && (service || (!sppLinks && !tcpLinks));
    pthread_mutex_unlock(&mu);
    t.pictureUp = false;
    t.pictureStarted = false;
    if (videoEnabled) {
        pthread_mutex_lock(&videoMu);
        if (t.shown) {
            // A decoder being started or replaced holds videoMu for half a second: the camera may have come since.
            pthread_mutex_lock(&mu);
            t.shown = focus && !reverse && !parkAssist;
            pthread_mutex_unlock(&mu);
        }
        video.setVisible(t.shown);
        const bool opacityRefused = t.shown && !video.setOpacity(picture.opacity) && picture.opacity < 1.f;
        t.pictureUp = video.isVisible();
        t.pictureStarted = video.isReady();
        // A decoder replaced in the session, and no keyframe from the phone: black, so the session ends after all.
        // Under videoMu: the next session's decoder, which waits for nothing, comes before that session starts.
        const uint32_t kKeyframeMs = 5000;
        const uint32_t heldMs = monoMs();  // after the wait for videoMu, which a decoder being replaced holds
        if (!t.shown || !video.awaitsKeyframe()) {
            blackSinceMs = heldMs;
        } else if (heldMs - blackSinceMs >= kKeyframeMs) {
            blackSinceMs = heldMs;
            ELOG("ServiceApp", "decoder stalled: the session ends so that the phone comes back to a new decoder");
            session.giveUp();
        }
        pthread_mutex_unlock(&videoMu);
        if (opacityRefused) {
            ELOG("ServiceApp", "the compositor refused the opacity: the volume now steps the picture aside");
            pthread_mutex_lock(&mu);
            peek.refuseOpacity(monoMs(), nowMs);
            pthread_mutex_unlock(&mu);
        }
    }
    return t;
}

bool ServiceApp::refreshAdvertisementIfIdle(bool service, SppSnapshotReader& reader, unsigned slot) {
    // Same lock order as connected(): a TCP session cannot start during an idle refresh.
    bool failed = false;
    pthread_mutex_lock(&connectMu);
    pthread_mutex_lock(&mu);
    bool idle = !tcpPreparing && !session.isActive() && (service || (!sppLinks && !tcpLinks));
    pthread_mutex_unlock(&mu);
    if (idle) {
        failed = !refreshAdvertisement(bt, reader, slot);
    }
    pthread_mutex_unlock(&connectMu);
    return !failed;
}

void ServiceApp::frame(uint32_t, const uint8_t* data, size_t len, uint64_t pts, void* user) {
    ServiceApp* a = static_cast<ServiceApp*>(user);
    if (a->videoEnabled) {
        // Phone frames never wait for mu: the main loop holds it while LayerManagerControl runs (show/hide,
        // opacity), which would stall the picture.
        ++a->videoFrames;
        a->videoBytes += static_cast<unsigned>(len);
        // A video's frame waits for its sound on the phone's clock while the car stands still (platform/
        // music_clock.hpp, platform/picture_delay.hpp); any other goes to the decoder here, before put() returns. The
        // clock sees every frame's stamp, from the session's start, to know the picture's floor and stamps before a
        // video.
        const uint32_t nowMs = monoMs();
        uint32_t dueMs = 0;
        const bool due = a->carAudio.pictureDue(pts, dueMs);
        a->pictureDelay.put(data, len, pts, nowMs, due && a->pictureWaits.load(), dueMs);
        if (a->decoderStalled.exchange(false) && !a->replaceDecoder(data, len, pts)) {
            // The next connection starts a decoder of its own. The session ends as lost: over Wi-Fi the phone's
            // Bluetooth link is then closed for a fresh start (wireless_loop.cpp), over USB the phone is asked again
            // (usb_loop.cpp).
            ELOG("ServiceApp", "decoder stalled: the session ends so that the phone comes back to a new decoder");
            a->session.giveUp();
        }
    }
}

void ServiceApp::shownFrame(const uint8_t* data, size_t len, uint64_t pts, void* user) {
    ServiceApp* a = static_cast<ServiceApp*>(user);
    const FrameFate fate = a->video.postVideoFrame(data, len, pts);
    if (fate == FrameFate::kLost) {
        a->session.postKeyframeRequest();  // the session decides whether and when to ask the phone
    } else if (fate == FrameFate::kStalled) {
        a->decoderStalled = true;  // frame() replaces it: on the session thread, at once for a frame not held
    }
}

// A new decoder in the middle of the session: only a new one plays again, and it needs no more than the phone's next
// keyframe, which can be asked for, so the session goes on, sound included. False when it does not start, or when the
// previous one was replaced less than kDecoderLastedMs ago: the session is to end, as it always did.
// On the session thread, the only one that feeds the decoder but for the frames that wait for their sound, dropped
// here. Half a second on the reference car, during which the phone's messages wait in the socket. Our surface comes
// back hidden, and the main loop shows it again at its next turn.
bool ServiceApp::replaceDecoder(const uint8_t* data, size_t len, uint64_t pts) {
    const uint32_t kDecoderLastedMs = 30000;
    const uint32_t nowMs = monoMs();
    if (decoderReplaced && nowMs - decoderReplacedMs < kDecoderLastedMs) {
        return false;
    }
    decoderReplaced = true;
    decoderReplacedMs = nowMs;
    ELOG("ServiceApp", "decoder stalled: a new one in the same session");
    pictureDelay.drop();
    pthread_mutex_lock(&videoMu);
    video.stop();
    // The event thread has read an abort by the end of start(): 7 to 11 ms after xsv_start on the reference car, and
    // attaching the surface takes 250 ms more.
    const bool ok = video.init(videoConfig) && video.start() && !video.aborted();
    video.waitKeyframe();
    pthread_mutex_unlock(&videoMu);
    decoderStalled = false;
    if (ok && video.postVideoFrame(data, len, pts) != FrameFate::kDecoding) {  // the frame at hand may be a keyframe
        session.postKeyframeRequest(true);
    }
    return ok;
}

bool ServiceApp::carStill() const {
    const aa::CarReadings r = vehicle.readings();
    const WheelSpeed wheel = vehicle.wheelSpeed();  // the last one, however old: the car sends it when it changes
    return (r.hasGear && r.gear == aa::kGearPark) || (r.hasParkingBrake && r.parkingBrake) ||
           (wheel.valid() && wheel.raw == 0);
}

void ServiceApp::codec(const uint8_t* data, size_t len, void* user) {
    ServiceApp* a = static_cast<ServiceApp*>(user);
    if (a->videoEnabled) {
        // The frames that still wait belong to the stream before this config, and none is in the decoder's feed while
        // the config changes (platform/picture_delay.hpp).
        a->pictureDelay.drop();
        a->video.postCodecConfig(data, len);
    }
}

void ServiceApp::touchEvent(const aa::TouchEventOut& ev, void* user) {
    ServiceApp* a = static_cast<ServiceApp*>(user);
    a->phoneInput();
    a->session.postTouchEvent(ev);
}

// Volume key (knob or steering wheel; vMOST thread). With the pill working, the level message that follows shows it;
// without one nothing shows, as nothing shows under the picture either (peek_timing.hpp). The picture dims only when
// the pill cannot show the car's levels: not ready, or those levels not copied to us.
void ServiceApp::volumeEvent(unsigned steps, void* user) {
    ServiceApp* a = static_cast<ServiceApp*>(user);
    const bool copied = !a->knob || a->knob->levelsCopied();  // the knob's own thread: no lock needed
    pthread_mutex_lock(&a->mu);
    const uint32_t now = monoMs();
    a->volume.volumeKey(now);
    const bool start = a->peek.volumeKey(now, a->pill.ready() && copied);
    const bool refused = a->peek.dimRefused();
    pthread_mutex_unlock(&a->mu);
    if (start) {
        ELOG("ServiceApp", "volume (%u step(s)): %s %u ms", steps, refused ? "AA picture aside" : "AA picture dimmed",
             kVolumePeekMs);
    }
}

// mu held. The pill, over a picture that is on screen.
void ServiceApp::showVolume(const VolumeState::Shown& shown) {
    if (shown.show && peek.volumeLevel(pill.ready())) {
        pill.show(shown.level.value, shown.level.min, shown.level.max);  // only takes the pill's own short lock
    }
}

// Volume level from the car (vMOST thread): the pill over Android Auto, which stays opaque. Only a change, or a level
// right after a volume key, shows; the other source's level as the call's volume, or the volume of a voice the knob
// just changed (volume_state.hpp). The first one, the car's answer at the start, shows nothing.
void ServiceApp::volumeLevel(const VolumeLevel& level, void* user) {
    ServiceApp* a = static_cast<ServiceApp*>(user);
    pthread_mutex_lock(&a->mu);
    const bool first = !a->peek.levelSeen();
    const bool ready = a->pill.ready();
    const VolumeState::Shown shown = a->volume.level(level, monoMs());
    if (a->volume.known()) {
        a->peek.levelKnown();
    }
    a->showVolume(shown);
    const bool seen = a->peek.levelSeen();
    pthread_mutex_unlock(&a->mu);
    if (first && seen) {
        ELOG("ServiceApp", "volume level received from the car: pill %s", ready ? "on" : "unavailable");
    }
}

// The audio knob pressed (vMOST thread): iDrive mutes or unmutes, the pill shows the speaker crossed out or not.
void ServiceApp::audioButton(void* user) {
    ServiceApp* a = static_cast<ServiceApp*>(user);
    pthread_mutex_lock(&a->mu);
    a->showVolume(a->volume.audioButton(monoMs()));
    const bool muted = a->volume.muted();
    pthread_mutex_unlock(&a->mu);
    a->carAudio.audioButton();  // outside mu: CarAudio takes its own lock only
    ELOG("ServiceApp", "audio knob: %s, as iDrive", muted ? "muted" : "sound back");
}

// Hard key iDrive acts on (MENU and OPTION, COM during a call, the map key while the BMW navigation guides; not
// forwarded to the phone): the picture steps aside at once, so the result does not depend on timing (observed on the
// car otherwise: iDrive sometimes came back, sometimes not). If iDrive stays on the blank Android Auto page the iDrive
// app opens its main menu. The Android Auto row brings the phone back.
// A key file for the iDrive app: one line, renamed into place so it is never read half written; its time is the
// file's own.
static void writeKeyFile(const char* path, const char* word, const char* name) {
    char line[96];
    const int n = snprintf(line, sizeof(line), "%s %s\n", word, name);
    if (n > 0 && n < static_cast<int>(sizeof(line))) {
        writeAtomicFile(path, line, static_cast<size_t>(n), 0644);
    }
}

void ServiceApp::idriveInput(void* user) {
    static_cast<ServiceApp*>(user)->carAudio.driverInput();  // CarAudio takes its own lock only
}

void ServiceApp::hardKey(const char* name, void* user) {
    // Every key left to iDrive, whatever it does next: the iDrive app tells iDrive leaving its blank state for a key
    // from iDrive raising one of its screens by itself (its radio page, when the tuner follows the station, #138).
    writeKeyFile(contract::kHardKeyFile, "hardkey", name);
    // OPTION opens the Android Auto menu of the iDrive app (Stop, start automatically): see the app's hold logic.
    // MEDIA always goes to Android Auto (appKey); COM reaches here only during a call, and MAP or NAV only as iDrive's
    // map key while the BMW navigation guides (EvoKnob::setMapToIdrive): iDrive opens its map, as it leaves CarPlay.
    static const char* const leave[] = {"MENU", "COM", "OPTIONS", "MAP", "NAV"};
    bool match = false;
    for (unsigned i = 0; i < sizeof(leave) / sizeof(leave[0]); ++i) {
        if (!strcmp(name, leave[i])) {
            match = true;
        }
    }
    if (!match) {
        return;
    }
    ServiceApp* a = static_cast<ServiceApp*>(user);
    pthread_mutex_lock(&a->mu);
    const bool was = a->peek.hardKey();
    if (was) {
        a->focus = false;
        a->pendingFocus = 2;
        a->mediaPress.cancel();
        unlink(contract::kMediaRecallFile);
        unlink(contract::kAppKeyFile);  // a BACK just before: iDrive leaves for this key, not to be pulled back
    }
    pthread_mutex_unlock(&a->mu);
    if (was) {
        ELOG("ServiceApp",
             "key %s: AA picture aside, iDrive takes the screen back (the Android Auto row brings it back)", name);
    }
}

void ServiceApp::knobEvent(const aa::CcsEvent& ev, void* user) {
    ServiceApp* a = static_cast<ServiceApp*>(user);
    a->phoneInput();
    if (ev.kind == 1) {
        a->session.postKeyEvent(ev.keycode, ev.down != 0);
    } else if (ev.kind == 2) {
        a->session.postRelativeEvent(ev.keycode, ev.delta);
    }
}

// NAV / MEDIA / COM / steering wheel phone opened an Android Auto app, or BACK / tilt left went to it (evo_knob.cpp):
// Android Auto stays on screen. iDrive may also have switched screens underneath; the iDrive app sees this file and,
// if iDrive left its blank state, puts it back.
void ServiceApp::appKey(const char* name, void* user) {
    (void)user;
    writeKeyFile(contract::kAppKeyFile, "appkey", name);
    if (!strcmp(name, "BACK") || !strcmp(name, "TILT_LEFT")) {
        // Every BACK goes through here: logged with the knob's own line only.
        return;
    }
    ELOG("ServiceApp", "key %s: opened in Android Auto (as with CarPlay), iDrive brought back under Android Auto",
         name);
}

void ServiceApp::mediaKey(unsigned state, void* user) {
    ServiceApp* a = static_cast<ServiceApp*>(user);
    pthread_mutex_lock(&a->mu);
    const bool allowed = a->ready && a->videoEnabled && !a->asking && !*a->quit_ &&
                         mediaRecallAllowed(a->session.isActive(), a->focus, a->stopping, a->inCall, a->reverse);
    if (a->mediaPress.feed(state, monoMs(), allowed)) {
        const bool written = writeMediaRecall(contract::kMediaRecallFile, static_cast<int>(getpid()), monoMs());
        ELOG("ServiceApp", "double MEDIA: guarded iDrive recall request %s", written ? "written" : "FAILED");
    }
    pthread_mutex_unlock(&a->mu);
}

// Commands from the iDrive app (service mode): show, hide, await, drivemode, popup, gear, pdc, call, daynight, skip,
// voice, language, quit.
void ServiceApp::command(const ControlCommand& c, void* user) {
    ServiceApp* a = static_cast<ServiceApp*>(user);
    pthread_mutex_lock(&a->mu);
    if (c.verb == "show" || c.verb == "hide" || c.verb == "await" || c.verb == "quit" ||
        (c.verb == "call" && (c.arg != 0) != a->inCall) || (c.verb == "gear" && (c.arg == 2) != a->reverse)) {
        a->mediaPress.cancel();
        unlink(contract::kMediaRecallFile);
    }
    if (c.verb == "show") {
        a->focus = true;
        a->asking = false;
        a->pendingFocus = 1;
    } else if (c.verb == "hide") {
        a->focus = false;
        a->asking = false;
        a->pendingFocus = 2;
    } else if (c.verb == "await") {
        // iDrive performs no screen request of an app while one of its own windows is on top, and the knob acts on
        // whatever iDrive shows under Android Auto. So the app first brings iDrive to its blank page, then says
        // "show": until then a phone that connects is served, its picture kept aside.
        if (!a->awaitShow) {
            ELOG("ServiceApp", "a phone that connects now waits aside for the iDrive app's \"show\"");
        }
        a->awaitShow = true;
    } else if (c.verb == "drivemode") {
        // Sent by the iDrive app only for a real change between two valid modes.
        if (a->peek.driveMode(monoMs())) {
            ELOG("ServiceApp", "driving mode %d: AA picture aside %u ms (after %u ms) for iDrive's display",
                 c.hasArg ? c.arg : -1, kDriveModeShowMs, kDriveModeDelayMs);
        }
    } else if (c.verb == "popup") {
        const PeekTiming::Popup popup = a->peek.popup(monoMs(), c.arg != 0);
        if (popup == PeekTiming::kPopupShown) {
            ELOG("ServiceApp", "iDrive popup: AA picture aside %u ms at most", kPopupShowMs);
        } else if (popup == PeekTiming::kPopupGone) {
            ELOG("ServiceApp", "iDrive popup closed: AA picture back");
        }
    } else if (c.verb == "gear") {
        const bool r = c.arg == 2;  // CDS driving.gear reverse (2 = reverse), logged by the app
        if (r != a->reverse) {
            // Either one keeps the picture hidden: the log said "back" while park assist still hid it (#88).
            ELOG("ServiceApp", "reverse gear %s: AA picture %s", r ? "engaged" : "left",
                 r               ? "hidden"
                 : a->parkAssist ? "still hidden by park assist"
                                 : "back");
        }
        a->reverse = r;
    } else if (c.verb == "pdc") {
        // The iDrive app decides: park assist on, and the driver has not chosen Android Auto over it.
        const bool owns = c.arg != 0;
        if (owns != a->parkAssist) {
            ELOG("ServiceApp", "park assist %s: AA picture %s", owns ? "on" : "off",
                 owns         ? "hidden"
                 : a->reverse ? "still hidden by the reverse gear"
                              : "back");
        }
        a->parkAssist = owns;
    } else if (c.verb == "call") {  // iDrive app (CDS communication.callStatus): phone keys go to iDrive's call screen
        a->inCall = c.arg != 0;
        a->volume.call(a->inCall);  // during a call the pill shows the call's volume (volume_state.hpp)
        if (a->knob) {
            a->knob->setPhoneToIdrive(c.arg != 0);
        }
        ELOG("ServiceApp", "call %s: phone keys %s", c.arg ? "in progress" : "ended",
             c.arg ? "left to iDrive" : "to Android Auto");
    }
    pthread_mutex_unlock(&a->mu);
    if (c.verb == "call") {
        a->carAudio.callChanged(c.arg != 0);  // outside mu: CarAudio takes its own lock only; no speech route in a call
    }
    if (c.verb == "daynight") {
        a->applyDayNight(c.arg, "iDrive app");
    }
    if (c.verb == "language") {  // outside mu: an atomic the cluster's labels read
        applyLanguage(c.arg, false);
    }
    if (c.verb == "skip" && a->knob) {  // outside mu: the knob's gate has its own lock
        a->knob->idriveSkip(c.arg == kSkipNext);
    }
    if (c.verb == "voice" && a->knob) {  // likewise
        a->knob->voiceKey();
    }
    if (c.verb == "quit") {
        *a->quit_ = 1;
    }
}

void ServiceApp::applyLanguage(int v, bool atStart) {
    if (!aa::validLanguage(v)) {
        return;
    }
    int was = aa::kLanguageUnknown;
    if (atStart) {
        if (!kombi::setIdriveLanguageIfUnknown(v)) {
            return;  // the app told one since the service started: newer than the file
        }
    } else if ((was = kombi::setIdriveLanguage(v)) == v) {
        return;
    }
    // A few lines a run: the language changes only when the driver changes it.
    static std::atomic<unsigned> logged(0);
    if (logged.fetch_add(1) < kLanguageChangesLogged) {
        ELOG("ServiceApp",
             "iDrive language %d (%s) from the %s, was %d: the cluster's roundabout exit reads \"%s <n>\"", v,
             aa::languageName(v), atStart ? "last known state" : "iDrive app", was, kombi::exitWord(v));
    }
}

void ServiceApp::applyDayNight(int v, const char* src) {
    if (v != 1 && v != 2) {
        return;
    }
    session.postNightMode(v == 2);
    ELOG("ServiceApp", "car day/night = %s (%s): Android Auto theme %s", v == 2 ? "night" : "day", src,
         v == 2 ? "dark" : "light");
}

// The phone asks for the screen (projected) or gives it back to the car (native, its "exit to car" icon). A phone that
// waits aside for the iDrive app's "show" asks for the screen as soon as its video starts: it goes on waiting, and the
// app's "show" gives it the screen once iDrive is on the app's blank page. Shown by the phone's request instead,
// Android Auto came up over whatever iDrive showed, which may refuse the blank page (iDrive's touch then stayed on
// under it, #266), and the wait was never over: the next hard key left it waiting, and the app brought it back 2 s
// later (#203).
void ServiceApp::videoFocus(bool projected, uint32_t reason, void* user) {
    ServiceApp* a = static_cast<ServiceApp*>(user);
    pthread_mutex_lock(&a->mu);
    const bool focus = projected && !a->asking;
    if (a->focus != focus) {
        a->mediaPress.cancel();
        unlink(contract::kMediaRecallFile);
    }
    a->focus = focus;
    const bool kept = projected && !focus;
    pthread_mutex_unlock(&a->mu);
    ELOG("ServiceApp", "video focus=%s reason=%u%s", projected ? "AA" : "BMW", reason,
         kept ? " (kept aside for the iDrive app's \"show\")" : "");
}

// Phone opened/closed the car mic (Assistant). Session thread: non-blocking.
void ServiceApp::micRequest(bool open, void* user) {
    ServiceApp* a = static_cast<ServiceApp*>(user);
    a->carAudio.microphone(open);  // its voice for the speech route: only a session with the box's sinks uses it
    a->mic.request(open);          // then the capture: carAudio hears that it opened after what it is for
    ELOG("ServiceApp", "phone: microphone %s", open ? "open" : "closed");
}

void ServiceApp::micData(const uint8_t* pcm, size_t len, void* user) {
    static_cast<ServiceApp*>(user)->session.postMicData(pcm, len);
}

// The car's capture is busy while the phone wants it (microphone thread).
void ServiceApp::micBusy(void* user) {
    static_cast<ServiceApp*>(user)->carAudio.microphoneBlocked();
}

// The car's capture opened for the phone, or failed (microphone thread).
void ServiceApp::micCapture(bool open, void* user) {
    static_cast<ServiceApp*>(user)->carAudio.capture(open);
}

// The phone's Assistant starts or ends (session thread).
void ServiceApp::voiceSession(bool on, void* user) {
    static_cast<ServiceApp*>(user)->carAudio.assistant(on);
}

// AA navigation status (ch 10): next maneuver for the cluster/HUD. Session thread: non-blocking.
void ServiceApp::navStatus(uint16_t msgId, const uint8_t* body, size_t len, void* user) {
    ServiceApp* a = static_cast<ServiceApp*>(user);
    evo::kombi::Arrows::onNavStatus(msgId, body, len, &a->kombi);
    evo::kombi::MostHud::onNavStatus(msgId, body, len, &a->kombiMost);  // F-series cluster over MOST
}

// The phone starts guiding while the BMW navigation guides (session thread, never blocks): the BMW guidance is stopped
// for it by the arrows' watch, as iDrive stops it for CarPlay, unless the bmw-guidance-keep file is there.
bool ServiceApp::bmwGuidanceStop(void* user) {
    return static_cast<ServiceApp*>(user)->kombi.stopBmwGuidance();
}

void ServiceApp::audioLoss(void* user) {
    static_cast<ServiceApp*>(user)->session.postAudioLoss();
}

// Not through knobEvent: nothing the driver did.
void ServiceApp::playMusic(bool play, void* user) {
    ServiceApp* a = static_cast<ServiceApp*>(user);
    const uint32_t key = play ? aa::AAK_MEDIA_PLAY : aa::AAK_MEDIA_PAUSE;
    a->session.postKeyEvent(key, true);
    a->session.postKeyEvent(key, false);
}

void ServiceApp::mediaMetadata(const aa::MediaMetadata& m, void* user) {
    static_cast<ServiceApp*>(user)->carPlaySource.setTrack(m);  // shown while the music is on the route
}

void ServiceApp::ended(void* user) {
    ServiceApp* a = static_cast<ServiceApp*>(user);
    // No stop()/join here: this callback runs on the AA session thread.
    a->mic.request(false);
    a->carAudio.sessionEnded();       // what the car gave the phone's sound is given back
    a->carPlaySource.sessionEnded();  // CARPLAY's own track details back, if ours were shown
    a->kombi.onSessionEnded();
    a->kombiMost.onSessionEnded();
    const bool goodbye = a->session.phoneSaidGoodbye();
    pthread_mutex_lock(&a->mu);
    a->focus = false;
    a->asking = false;
    a->mediaPress.cancel();
    unlink(contract::kMediaRecallFile);
    const bool lost = !goodbye && !a->projectionOverUsb;
    if (lost) {
        ++a->lostWireless;
    }
    pthread_mutex_unlock(&a->mu);
    a->server.notifySessionEnded();
    ELOG("ServiceApp", "session ended%s", goodbye ? " (the phone said goodbye)" : lost ? " (lost)" : "");
}

void ServiceApp::connected(int fd, void* user) {
    static_cast<ServiceApp*>(user)->startProjection(fd, false);
}

void ServiceApp::usbPhoneReady(int fd) {
    startProjection(fd, true);
}

void ServiceApp::startProjection(int fd, bool overUsb) {
    ServiceApp* a = this;
    pthread_mutex_lock(&a->connectMu);
    if (a->stopRequested()) {
        close(fd);
        pthread_mutex_unlock(&a->connectMu);
        return;
    }
    pthread_mutex_lock(&a->mu);
    bool ready = a->ready;
    pthread_mutex_unlock(&a->mu);
    if (!ready) {
        close(fd);
        a->server.notifySessionEnded();
        pthread_mutex_unlock(&a->connectMu);
        return;
    }
    pthread_mutex_lock(&a->mu);
    ++(overUsb ? a->usbLinks : a->tcpLinks);
    a->projectionOverUsb = overUsb;
    a->tcpPreparing = true;
    a->mediaPress.cancel();
    unlink(contract::kMediaRecallFile);
    pthread_mutex_unlock(&a->mu);
    ELOG("ServiceApp", "phone %s connection received; preparing the video and the AA session", overUsb ? "USB" : "TCP");
    a->session.stop();       // join callbacks before destroying/reinitializing video buffers
    a->pictureDelay.drop();  // nor does a frame that waited reach the decoder from here on
    a->decoderStalled = false;
    a->decoderReplaced = false;
    if (!overUsb && a->phoneMustRejoin()) {
        close(fd);
        a->server.notifySessionEnded();
        pthread_mutex_lock(&a->mu);
        a->tcpPreparing = false;
        // Not a session lost without ByeBye, but counted with them on purpose: the wireless loop then drops the
        // Bluetooth link the phone kept, and the phone starts again with the rebuilt beacon.
        ++a->lostWireless;
        pthread_mutex_unlock(&a->mu);
        pthread_mutex_unlock(&a->connectMu);
        return;
    }
    bool videoOk = true;
    if (a->videoEnabled) {
        pthread_mutex_lock(&a->videoMu);
        a->video.stop();
        videoOk = a->video.init(a->videoConfig) && a->video.start();
        pthread_mutex_unlock(&a->videoMu);
    }
    pthread_mutex_lock(&a->mu);
    if (!videoOk) {
        close(fd);
        a->server.notifySessionEnded();
        a->tcpPreparing = false;
        pthread_mutex_unlock(&a->mu);
        pthread_mutex_unlock(&a->connectMu);
        return;
    }
    a->focus = !a->awaitShow;
    a->asking = a->awaitShow;
    const bool aside = a->asking;
    pthread_mutex_unlock(&a->mu);
    if (aside) {
        ELOG("ServiceApp", "Android Auto starts aside: the iDrive app shows it once iDrive is on its page");
    }
    if (!overUsb) {
        a->wifiLink.connected(fd);  // before the session owns fd
    }
    if (!a->session.start(fd)) {
        a->server.notifySessionEnded();  // start owns/cleans fd even on failure
    } else {
        a->server.markSessionActive();
        if (!a->session.isActive()) {
            a->server.notifySessionEnded();
        }
    }
    pthread_mutex_lock(&a->mu);
    a->tcpPreparing = false;
    pthread_mutex_unlock(&a->mu);
    pthread_mutex_unlock(&a->connectMu);
}

void ServiceApp::awaitSound() {
    const uint32_t start = monoMs();
    while (awaitsSound && !stopRequested() && !carAudio.settled() && monoMs() - start < kSoundWaitMs) {
        usleep(20000);
    }
}

void* ServiceApp::usb(void* user) {
    ServiceApp* a = static_cast<ServiceApp*>(user);
    a->awaitSound();
    UsbLoopSetup setup;
    setup.port = a->usbPort;
    runUsbLoop(setup, *a);
    pthread_mutex_lock(&a->mu);
    a->wirelessDone = true;
    pthread_mutex_unlock(&a->mu);
    return nullptr;
}

void* ServiceApp::wireless(void* user) {
    ServiceApp* a = static_cast<ServiceApp*>(user);
    a->awaitSound();
    runWirelessLoop(a->bt, a->ap, a->port, *a);
    pthread_mutex_lock(&a->mu);
    a->wirelessDone = true;
    pthread_mutex_unlock(&a->mu);
    return nullptr;
}

}  // namespace evo
