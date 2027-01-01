// Copyright (c) 2026 Jiraiya43
// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// libEntryAad.so: Android Auto as a native iDrive "PluginApp" on EntryNav2 / EntryEVO (Linux), the framework of
// BMW's SecurityMenu / ActiveSeating. This file is the app object: its creation by HmiMain3D, the entry button and the
// menu, the focus of its states handed to the hold machine, and the status poll that keeps them in step with the
// service.
//
// EntryEVO facts (reverse-engineered on the copied rootfs):
//   - CHmiGenMain::start adds getDataPath(0)+"/Plugins" (-ro=/opt/hmi/data/ro) and getDataPath(1)+"/Plugins"
//     (-rw=/var/local/data/HMI). The writable one is mounted noexec (PerspartitionMount.sh: /var/local noexec,nosuid,
//     nodev; confirmed on the car), so dlopen fails there. The installation therefore adds
//     /opt/hmi/data/ro/Plugins/EntryAad and /opt/aa on the system partition (new folders only);
//     settings and logs stay in /var/local/data/AA (data only, nothing executed from there).
//   - ManagedPluginApp::init: {pluginDir}/EntryAad -> libEntryAad.so; dlsym "pluginAppInfo"; create at +0x10,
//     destroy at +0x14.
//   - CSpecialAppsHelper::getPluginAppConnector has no coding gate on this HU.
//   - ST_Ent_Selection is native state 20 here too (CRHMIEntertainmentInfo::onEntryPointEvent compares with 0x14).
// The other parts of the app:
//   bmw_framework  stand-ins for BMW's framework: declarations, the app's Runnable, the PluginApp vtable hooks
//   app_log        app.log, maintenance profile only
//   app_guards     off switch, crash guard, start automatically and its boot-loop guard
//   service_link   the supervisor /opt/aa/aa-supervisor, control messages, the service's state, the stop sequence
//   car_signals    gear, phone calls, day/night and driving mode from the car's CDS
//   hold_machine   iDrive kept on the blank state while Android Auto is on screen (pure, tested on the PC)
//   pending_restart  the restart the USB cable or phone's GPS checkbox asks for while Android Auto runs (pure, tested)
// The menu also keeps the logs (maintenance profile), copies them onto a USB stick (platform/log_copy.hpp) and updates
// Android Auto from one (update_flow.hpp, platform/update_install.hpp).
// Uninstall: delete the plugin folder and reboot.
#include <cxxabi.h>
#include <dlfcn.h>
#include <pthread.h>
#include <stdint.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "../platform/log_copy.hpp"
#include "../platform/media_recall.hpp"
#include "../platform/service_contract.hpp"
#include "app_guards.hpp"
#include "app_log.hpp"
#include "bmw_framework.hpp"
#include "car_signals.hpp"
#include "hold_machine.hpp"
#include "idrive_coding.hpp"
#include "idrive_touch.hpp"
#include "mono_clock.hpp"
#include "pending_restart.hpp"
#include "rhmi_ids.hpp"
#include "service_link.hpp"
#include "service_state.hpp"
#include "update_flow.hpp"

namespace evo {
namespace app {

namespace {

const unsigned kStatusPollMs = 1000;
const unsigned kSpinMs = 200;

bmw::PluginApp* g_app = nullptr;     // created by HmiMain3D, until destroyed
bmw::PluginApp* g_runApp = nullptr;  // initialized, until finalized: the posted tasks run while it is set
long g_initTime = 0;                 // monoSeconds() when onInit ran

void touchPictureBack();

// ---- the hold (hmiapp/hold_machine.hpp): iDrive's focus in, iDrive events and control messages out ------------------
class AppHoldIo : public HoldIo {
public:
    void triggerEvent(unsigned event) override {
        if (g_app) {
            g_app->triggerEvent(event);
        }
    }
    void ownPopup(bool open) override {
        if (g_app) {
            g_app->triggerEvent(kEvOwnPopup, bmw::Parcel(open));
        }
    }
    void send(const char* message) override { sendToService(message); }
    void log(const char* line) override { alog("%s", line); }
    ServiceState readService() override { return readServiceState(); }
    // The only delays read from a date, the files': a few seconds between the service writing one and this app
    // seeing it. Negative when the car's date moved back since: the hold machine takes it as not recent.
    bool appKeyAge(long* seconds) override { return fileAge(contract::kAppKeyFile, seconds); }
    void removeAppKey() override { unlink(contract::kAppKeyFile); }
    bool hardKeyAge(long* seconds) override { return fileAge(contract::kHardKeyFile, seconds); }
    bool phoneAudioOn() override { return evo::app::phoneAudioOn(); }
    void pictureBack() override { touchPictureBack(); }

private:
    static bool fileAge(const char* path, long* seconds) {
        struct stat st;
        if (stat(path, &st) != 0) {
            return false;
        }
        *seconds = static_cast<long>(time(nullptr) - st.st_mtime);
        return true;
    }
};
AppHoldIo g_holdIo;
HoldMachine g_hold(g_holdIo);

// ---- iDrive's touchscreen, switched off for iDrive while Android Auto is on screen (hmiapp/idrive_touch.hpp)
// ----------
// Turned from iDrive's page handler, the hold machine, the status poll and onFinalize: one at a time. Never while a
// call into the hold machine holds the lock (pictureBack takes it).
pthread_mutex_t g_touchMu = PTHREAD_MUTEX_INITIALIZER;
class TouchLock {
public:
    TouchLock() { pthread_mutex_lock(&g_touchMu); }
    ~TouchLock() { pthread_mutex_unlock(&g_touchMu); }

private:
    TouchLock(const TouchLock&);
    TouchLock& operator=(const TouchLock&);
};
TouchSwitchHolder g_touch;
bool g_pageVisible = false;  // state 13 visible, as its handler last said
int g_touchPortKept = -1;    // asked once per iDrive start: 1 kept by iDrive, 0 shared with the service
bool touchPortKeptOnce() {
    if (g_touchPortKept < 0) {
        g_touchPortKept = touchPortKept() ? 1 : 0;
        alog("iDrive touchscreen port %s", g_touchPortKept
                                               ? "kept by iDrive: iDrive's touch is off while Android Auto's "
                                                 "picture is on top"
                                               : "shared with the service: iDrive's touch left as it is");
    }
    return g_touchPortKept == 1;
}
// Handed back to iDrive for one of its screens over Android Auto's page, and taken again: a line each, 40 at most per
// start of iDrive. The other turns (the page shown or gone) are not logged.
unsigned g_touchLogs = 0;
void logTouch(TouchSwitchHolder::Action a) {
    if ((a != TouchSwitchHolder::kHandedBack && a != TouchSwitchHolder::kTakenAgain) || ++g_touchLogs > 40) {
        return;
    }
    if (a == TouchSwitchHolder::kTakenAgain) {
        alog("iDrive touchscreen: off again for iDrive, Android Auto back on top");
        return;
    }
    alog("iDrive touchscreen: given back to iDrive, %s",
         g_hold.cameraWins()   ? "the camera or park assist covers Android Auto"
         : g_hold.popupAside() ? "an iDrive pop-up covers Android Auto"
                               : "Android Auto's picture is not shown over its page");
}
// The hold machine is about to let Android Auto's picture back (HoldIo::pictureBack): off first.
void touchPictureBack() {
    TouchLock lock;
    logTouch(g_touch.back(g_pageVisible, &touchPortKeptOnce));
}

// iDrive's focus on the blank state, our menu or its Help page, handed to the hold machine.
bool onAaFocus(void*, const bmw::Parcel& p) {
    try {
        g_hold.aaFocus(parcelBool(p), monoSeconds());
    } catch (abi::__forced_unwind&) {
        throw;  // a thread being cancelled
    } catch (...) {
        alog("exception in onAaFocus");
    }
    return true;
}
bool onAaVisible(void*, const bmw::Parcel& p) {
    try {
        const bool visible = parcelBool(p);
        g_hold.aaVisible(visible, monoSeconds());
        TouchLock lock;
        g_pageVisible = visible;
        logTouch(g_touch.shown(visible, g_hold.pictureKeptAside(), &touchPortKeptOnce));
    } catch (abi::__forced_unwind&) {
        throw;  // a thread being cancelled
    } catch (...) {
        alog("exception in onAaVisible");
    }
    return true;
}

void showClusterGuidance(bmw::PluginApp* app, bool force);

bool menuFocus(unsigned state, const bmw::Parcel& p) {
    try {
        const bool focused = parcelBool(p);
        g_hold.menuFocus(state, focused, monoSeconds(), monoMs());
        if (focused && state == kMenuState && g_runApp) {
            showClusterGuidance(g_runApp, true);  // the menu opened by any route
        }
    } catch (abi::__forced_unwind&) {
        throw;  // a thread being cancelled
    } catch (...) {
        alog("exception in menuFocus");
    }
    return true;
}
bool onMenuFocus(void*, const bmw::Parcel& p) {
    return menuFocus(kMenuState, p);
}
bool onHelpFocus(void*, const bmw::Parcel& p) {
    return menuFocus(kHelpState, p);
}

// ---- connecting animation of the entry button -----------------------------------------------------------------------
AppRunnable g_spinRunnable;
bool g_spinWanted = false, g_spinRunning = false;
unsigned g_spinFrame = 0;

void spinRun(void*) {
    try {
        bmw::PluginApp* app = g_runApp;
        if (!app) {
            g_spinRunning = false;
            return;
        }
        if (!g_spinWanted) {
            bmw::ImageID icon(kImgEntryIcon);
            app->updateModel(kEntryImageModel, icon);
            g_spinRunning = false;
            return;
        }
        bmw::ImageID frame(kImgSpinFirst + (g_spinFrame++ % kSpinFrames));
        app->updateModel(kEntryImageModel, frame);
        postRunnable(app, g_spinRunnable, kSpinMs);
    } catch (abi::__forced_unwind&) {
        throw;  // a thread being cancelled
    } catch (...) {
        g_spinRunning = false;
        alog("exception in spinRun");
    }
}

void setConnectingAnimation(bmw::PluginApp* app, bool on) {
    if (on == g_spinWanted) {
        return;
    }
    g_spinWanted = on;
    bmw::Parcel busy(on);
    app->setProperty(kStartButton, kPropWaiting, busy);
    if (on && !g_spinRunning) {
        makeRunnable(g_spinRunnable, &spinRun);
        g_spinRunning = true;
        postRunnable(app, g_spinRunnable, kSpinMs);
    }
}

// ---- the entry button and the menu ----------------------------------------------------------------------------------
// "Guidance on the cluster" is a row of the menu only while kombi-off, the switch set over SSH, is not there.
int g_clusterGuidanceShown = -1;
void showClusterGuidance(bmw::PluginApp* app, bool force) {
    const int wanted = clusterGuidanceShown() ? 1 : 0;
    if (force || wanted != g_clusterGuidanceShown) {
        bmw::Parcel visible(wanted != 0);
        app->setProperty(kClusterGuidanceBox, kPropVisible, visible);
        g_clusterGuidanceShown = wanted;
    }
}

bool g_settingsShown = false;
void showSettings(bmw::PluginApp* app) {
    app->updateModel(kAutostartModel, autostartOn());
    app->updateModel(kUsbCableModel, usbCableOn());
    app->updateModel(kPhoneGpsModel, phoneGpsOn());
    app->updateModel(kPhoneAudioModel, phoneAudioOn());
    app->updateModel(kLargerTextModel, largerTextOn());
    app->updateModel(kKombiBoxModel, kombiCreateOn());
    app->updateModel(kClusterGuidanceModel, clusterGuidanceOn());
    showClusterGuidance(app, true);
    app->updateModel(kKeepLogsModel, keepLogsOn());
    g_settingsShown = true;
}
// A checkbox the service reads at its start (USB cable, GPS, sound, text) changed while it ran; the arrows' one too,
// so that a tick takes effect at once.
PendingRestart g_restart;
// "Update from USB stick" (hmiapp/update_flow.hpp): a press checks the stick; a second one installs.
UpdateFlow g_update;

bool guardedByOverlay(const char* what) {
    ServiceState d = readServiceState();
    if (d.onScreen()) {
        alog("%s ignored: Android Auto is on screen (stray knob input)", what);
        return true;
    }
    return false;
}

// Android Auto connected and nothing against showing it (stop in progress, call, reverse gear).
bool readyToShow(const ServiceState& d) {
    return d.pid > 0 && !strcmp(d.state, "connected") && !stopInProgress() && !callActive() &&
           lastGear() != kReverseGear;
}

void startServiceOrShow() {
    ServiceState d = readServiceState();
    if (d.pid > 0) {
        alog("start: service running (pid %d, %s): asking it to come to the front", d.pid, d.state);
        g_hold.requestShow();  // the coming overlay is new: hold iDrive on state 13
    } else if (d.pid < 0) {
        alog("start: service starting (%s): waiting for it", d.state);
    } else {
        g_restart.cancel();
        g_update.cancelRestart();
        launchService();
    }
}

bool onStartRow(void*, const bmw::Parcel&) {
    try {
        if (!g_runApp) {
            return true;
        }
        alog("menu: Start (raAction %u)", kActStart);
        if (stopInProgress()) {
            alog("start ignored: a stop is in progress");
            return true;
        }
        forgetBootGuard();
        // Connected: the row reads "Open Android Auto" (the same path as the old direct entry, validated on the car).
        if (readyToShow(readServiceState())) {
            g_hold.showAndHold("Open row", monoSeconds());
            return true;
        }
        startServiceOrShow();
    } catch (abi::__forced_unwind&) {
        throw;  // a thread being cancelled
    } catch (...) {
        alog("exception in onStartRow");
    }
    return true;
}

bool onStopRow(void*, const bmw::Parcel&) {
    try {
        if (!g_runApp) {
            return true;
        }
        alog("menu: Stop (raAction %u)", kActStop);
        g_restart.cancel();  // stopped by hand: it stays stopped
        g_update.cancelRestart();
        if (stopInProgress() || guardedByOverlay("stop")) {
            return true;
        }
        beginStop();
    } catch (abi::__forced_unwind&) {
        throw;  // a thread being cancelled
    } catch (...) {
        alog("exception in onStopRow");
    }
    return true;
}

// Entry button "Android Auto" (iDrive Media menu): the app's menu and nothing else, so Stop never requires Android
// Auto on screen and a setting can be changed without starting it (#455). Its first row starts or opens Android Auto;
// "Start automatically" starts it with iDrive (serviceAutostart), never the menu.
bool onEntry(void* self, const bmw::Parcel&) {
    try {
        if (!g_runApp || !self) {
            return true;
        }
        bmw::PluginApp* app = static_cast<bmw::PluginApp*>(self);
        ServiceState d = readServiceState();
        alog("entry: Android Auto selected (service %s, pid %d)", d.state, d.pid);
        showClusterGuidance(app, true);
        app->triggerEvent(kEvOpenMenu);
    } catch (abi::__forced_unwind&) {
        throw;  // a thread being cancelled
    } catch (...) {
        alog("exception in onEntry");
    }
    return true;
}

bool onAutostartToggle(void*, const bmw::Parcel&) {
    try {
        if (!g_runApp) {
            return true;
        }
        if (guardedByOverlay("start automatically")) {
            showSettings(g_runApp);  // the checkbox flipped on screen: show the unchanged setting again
            return true;
        }
        toggleAutostart();
        showSettings(g_runApp);
    } catch (abi::__forced_unwind&) {
        throw;  // a thread being cancelled
    } catch (...) {
        alog("exception in onAutostartToggle");
    }
    return true;
}

// A setting the service reads at its start changed: one that runs is stopped, and started again by the status poll
// once nothing of it is left.
void restartForSetting(const char* what) {
    if (stopInProgress()) {
        if (g_restart.asked()) {
            g_restart.ask(monoSeconds());  // changed again during its own restart
        }
    } else if (readServiceState().pid != 0) {
        alog("menu: %s changed while Android Auto runs: stopping it, then starting it again", what);
        beginStop();
        g_restart.ask(monoSeconds());
    }
}

// Wireless or USB cable: chosen here and nowhere else, never guessed from what is plugged in (a passenger's
// phone on charge must not take Android Auto over).
bool onUsbCableToggle(void*, const bmw::Parcel&) {
    try {
        if (!g_runApp) {
            return true;
        }
        if (!guardedByOverlay("USB cable")) {
            toggleUsbCable();
            restartForSetting("link");
        }
        showSettings(g_runApp);  // the setting as it is now, changed or not
    } catch (abi::__forced_unwind&) {
        throw;  // a thread being cancelled
    } catch (...) {
        alog("exception in onUsbCableToggle");
    }
    return true;
}

// The car's position or the phone's own GPS: Android Auto takes the car's when it is offered, and on some cars it
// wanders at a stop (#265). The service decides what it offers the phone at its start.
bool onPhoneGpsToggle(void*, const bmw::Parcel&) {
    try {
        if (!g_runApp) {
            return true;
        }
        if (!guardedByOverlay("phone's GPS")) {
            togglePhoneGps();
            restartForSetting("GPS");
        }
        showSettings(g_runApp);
    } catch (abi::__forced_unwind&) {
        throw;  // a thread being cancelled
    } catch (...) {
        alog("exception in onPhoneGpsToggle");
    }
    return true;
}

// The phone's sound over the car's Bluetooth, or played by the car as CarPlay's is (experimental,
// platform/car_audio.hpp). The service decides what it declares to the phone at its start.
bool onPhoneAudioToggle(void*, const bmw::Parcel&) {
    try {
        if (!g_runApp) {
            return true;
        }
        if (!guardedByOverlay("Android Auto sound")) {
            togglePhoneAudio();
            restartForSetting("sound");
        }
        showSettings(g_runApp);
    } catch (abi::__forced_unwind&) {
        throw;  // a thread being cancelled
    } catch (...) {
        alog("exception in onPhoneAudioToggle");
    }
    return true;
}

// Android Auto's text and icons, larger on a small panel (#434): the density the service tells the phone at its start.
bool onLargerTextToggle(void*, const bmw::Parcel&) {
    try {
        if (!g_runApp) {
            return true;
        }
        if (!guardedByOverlay("larger text")) {
            toggleLargerText();
            restartForSetting("text size");
        }
        showSettings(g_runApp);
    } catch (abi::__forced_unwind&) {
        throw;  // a thread being cancelled
    } catch (...) {
        alog("exception in onLargerTextToggle");
    }
    return true;
}

// The cluster's guidance fields created by the service on an F series without BMW navigation (#381, experimental). The
// service reads the box every second; Android Auto restarts so that a tick takes effect at once.
bool onKombiCreateToggle(void*, const bmw::Parcel&) {
    try {
        if (!g_runApp) {
            return true;
        }
        if (!guardedByOverlay("arrows without navigation")) {
            toggleKombiCreate();
            restartForSetting("arrows without navigation");
        }
        showSettings(g_runApp);
    } catch (abi::__forced_unwind&) {
        throw;  // a thread being cancelled
    } catch (...) {
        alog("exception in onKombiCreateToggle");
    }
    return true;
}

// "Guidance on the cluster": Android Auto's next turn on the cluster and the head-up display, on by default (the
// kombi-nav-off file only while unticked). The service reads it every second: unticked, an arrow up is cleared within a
// second and nothing more is sent; ticked, the arrows come back at the next maneuver. Android Auto is not restarted.
// Hidden while kombi-off is there.
bool onClusterGuidanceToggle(void*, const bmw::Parcel&) {
    try {
        if (!g_runApp) {
            return true;
        }
        if (!guardedByOverlay("guidance on the cluster") && clusterGuidanceShown()) {
            toggleClusterGuidance();
        }
        showSettings(g_runApp);
    } catch (abi::__forced_unwind&) {
        throw;
    } catch (...) {
        alog("exception in onClusterGuidanceToggle");
    }
    return true;
}

// "Keep logs": the maintenance profile's file, so the logs need no SSH either.
bool onKeepLogsToggle(void*, const bmw::Parcel&) {
    try {
        if (!g_runApp) {
            return true;
        }
        if (!guardedByOverlay("keep logs")) {
            toggleKeepLogs();
        }
        showSettings(g_runApp);
    } catch (abi::__forced_unwind&) {
        throw;  // a thread being cancelled
    } catch (...) {
        alog("exception in onKeepLogsToggle");
    }
    return true;
}

// "Copy logs to USB stick": the button's text says what happens, then what came of it, for kCopyResultS.
const long kCopyResultS = 15;
unsigned g_copyText = kTextCopyLogs;
long g_copyShownAt = 0;

void showCopyText(bmw::PluginApp* app, unsigned text) {
    if (text != g_copyText) {
        bmw::TextID id(text);
        app->updateModel(kCopyLogsModel, id);
        g_copyText = text;
    }
    g_copyShownAt = monoSeconds();
}

unsigned copyResultText(int code) {
    if (code == static_cast<int>(LogCopyResult::kCopied)) {
        return kTextCopied;
    }
    if (code == static_cast<int>(LogCopyResult::kNoStick)) {
        return kTextNoStick;
    }
    if (code == static_cast<int>(LogCopyResult::kNothingToCopy)) {
        return kTextNoLogs;
    }
    return kTextCopyFailed;
}

bool onCopyLogs(void*, const bmw::Parcel&) {
    try {
        if (!g_runApp) {
            return true;
        }
        alog("menu: copy logs (raAction %u)", kActCopyLogs);
        if (guardedByOverlay("copy logs") || logCopyRunning()) {
            return true;
        }
        if (startLogCopy()) {
            showCopyText(g_runApp, kTextCopying);
        } else {
            showCopyText(g_runApp, kTextCopyFailed);
        }
    } catch (abi::__forced_unwind&) {
        throw;  // a thread being cancelled
    } catch (...) {
        alog("exception in onCopyLogs");
    }
    return true;
}

void pollLogCopy(bmw::PluginApp* app) {
    const int ended = logCopyEnded(monoSeconds());
    if (ended != -1) {
        showCopyText(app, copyResultText(ended));
    } else if (g_copyText != kTextCopyLogs && g_copyText != kTextCopying &&
               monoSeconds() - g_copyShownAt >= kCopyResultS) {
        showCopyText(app, kTextCopyLogs);
    }
}

// The update button (g_update, above): its text as shown.
unsigned g_updateText = kTextUpdate;

// Android Auto runs, or its supervisor is still giving the Bluetooth back; and whether the unit may restart now.
UpdateFlow::Car updateCar(const ServiceState& d, long now, bool probeSupervisor, bool waitLaunchCooldown) {
    UpdateFlow::Car car;
    car.androidAuto = stopInProgress() || d.pid != 0 || (probeSupervisor && supervisorRunning()) ||
                      (waitLaunchCooldown && launchCoolingDown(now));
    car.mayRestart = !callActive() && lastGear() != kReverseGear;
    return car;
}

void updateStep(bmw::PluginApp* app, UpdateFlow::Step step) {
    const long now = monoSeconds();
    if (step == UpdateFlow::kStartCheck && !startUpdate(false)) {
        g_update.startFailed(now);
    } else if (step == UpdateFlow::kStartInstall && !startUpdate(true)) {
        g_update.startFailed(now);
    } else if (step == UpdateFlow::kStopAndroidAuto) {
        alog("update: stopping Android Auto before the install");
        g_restart.cancel();
        beginStop();
    }
    holdServiceStarts(g_update.holdsAndroidAuto());
    // Only once nothing of Android Auto is left: asked for while its supervisor still gave the Bluetooth back, the
    // start was refused and Android Auto stayed stopped.
    const PendingRestart::Turn restart = g_update.takeRestart();
    if (restart == PendingRestart::kStart) {
        alog("update: nothing installed, Android Auto has stopped: starting it again");
        forgetBootGuard();
        launchService();
    } else if (restart == PendingRestart::kGiveUp) {
        alog("update: nothing installed, Android Auto still there after %ld s: left as it is", kRestartGiveUpS);
    }
    if (app && g_update.text() != g_updateText) {
        bmw::TextID id(g_update.text());
        app->updateModel(kUpdateModel, id);
        g_updateText = g_update.text();
    }
}

bool onUpdate(void*, const bmw::Parcel&) {
    try {
        if (!g_runApp) {
            return true;
        }
        alog("menu: update from USB stick (raAction %u)", kActUpdate);
        const ServiceState d = readServiceState();
        if (d.onScreen()) {
            alog("update ignored: Android Auto is on screen (stray knob input)");
            return true;
        }
        const long now = monoSeconds();
        updateStep(g_runApp, g_update.press(now, updateCar(d, now, true, false)));
    } catch (abi::__forced_unwind&) {
        throw;  // a thread being cancelled
    } catch (...) {
        alog("exception in onUpdate");
    }
    return true;
}

void pollUpdate(bmw::PluginApp* app, const ServiceState& d, long now) {
    const int ended = updateEnded(now);
    if (ended != -1) {
        g_update.ended(ended, now);
    }
    const bool probeSupervisor = g_update.needsAndroidAutoState();
    updateStep(app, g_update.poll(now, updateCar(d, now, probeSupervisor, g_update.restartAsked())));
}

// ---- the status poll: service state -> entry text, menu rows, hold, stop --------------------------------------------
AppRunnable g_statusRunnable;
unsigned g_shownText = kTextDefault;
unsigned g_shownRow = kTextStart;
int g_stopShown = -1;

void statusRun(void*) {
    bmw::PluginApp* app = g_runApp;
    if (!app) {
        return;
    }
    try {
        const long now = monoSeconds();
        reapChildren();
        if (!g_settingsShown) {
            showSettings(app);
        }
        markRunLived(g_initTime);
        resetGuardsWhenStable(g_initTime);
        serviceStop();
        if (g_restart.asked()) {
            const bool busy =
                stopInProgress() || launchCoolingDown(now) || readServiceState().pid != 0 || supervisorRunning();
            const PendingRestart::Turn restart = g_restart.turn(now, busy);
            if (restart == PendingRestart::kStart) {
                alog("setting changed: Android Auto has stopped, starting it again over %s",
                     usbCableOn() ? "the USB cable" : "wireless");
                forgetBootGuard();
                launchService();
            } else if (restart == PendingRestart::kGiveUp) {
                alog("setting changed: Android Auto still there after %ld s, not started again (Start in the menu)",
                     kRestartGiveUpS);
            }
        }
        serviceAutostart(g_initTime);
        const ServiceState d = readServiceState();
        bool connecting = !strcmp(d.state, "connecting"), connected = !strcmp(d.state, "connected");
        unsigned want = connecting ? kTextConnecting : kTextDefault;
        if (want != g_shownText) {
            bmw::TextID text(want);
            app->updateModel(kEntryTextModel, text);
            alog("entry text -> %u (%s)", want, d.state);
            g_shownText = want;
        }
        setConnectingAnimation(app, connecting);
        // Menu: "Stop Android Auto" only while it runs; the call state is (re)sent when the phone connects.
        const int stopWanted = d.pid != 0 ? 1 : 0;
        if (stopWanted != g_stopShown) {
            bmw::Parcel visible(stopWanted != 0);
            app->setProperty(kStopButton, kPropVisible, visible);
            g_stopShown = stopWanted;
        }
        showClusterGuidance(app, false);  // kombi-off made or removed over SSH while the menu is open
        // A (re)started service knows neither: started in reverse, Android Auto would come up over the camera.
        g_hold.tellService(d);
        if (takeMediaRecall(contract::kMediaRecallFile, d.pid, static_cast<uint32_t>(monoMs()))) {
            // Consume even a blocked request: ending a call or leaving reverse must never replay it later.
            const ServiceState current = readServiceState();
            if (current.pid == d.pid && current.overlay == 0 && readyToShow(current)) {
                g_hold.showAndHold("double MEDIA", now);
            } else {
                alog("double MEDIA ignored: disconnected, visible, stopping, call or reverse");
            }
        }
        unsigned row = connected ? kTextRowOpen : connecting ? kTextRowConnecting : kTextStart;
        if (row != g_shownRow) {
            bmw::TextID text(row);
            app->updateModel(kStartRowModel, text);
            alog("start row text -> %u (%s)", row, d.state);
            g_shownRow = row;
        }
        g_hold.poll(d, now);
        {
            // iDrive's touch follows Android Auto's picture (hmiapp/idrive_touch.hpp): given back to iDrive while one
            // of its screens covers the blank page, off when Android Auto is shown without that page (iDrive refused
            // it over one of its screens).
            TouchLock lock;
            logTouch(g_touch.poll(g_pageVisible, g_hold.pictureOnTop(d), &touchPortKeptOnce));
        }
        pollLogCopy(app);
        pollUpdate(app, d, now);
    } catch (abi::__forced_unwind&) {
        throw;  // a thread being cancelled
    } catch (...) {
        alog("exception in statusRun");
    }
    if (g_runApp == app) {
        try {
            postRunnable(app, g_statusRunnable, kStatusPollMs);
        } catch (abi::__forced_unwind&) {
            throw;  // a thread being cancelled
        } catch (...) {
            alog("exception re-posting statusRun");
        }
    }
}

// ---- the car's CDS properties, subscribed once the app runs ---------------------------------------------------------
AppRunnable g_subRunnable;
void subscribeRun(void*) {
    try {
        if (!g_runApp) {
            return;
        }
        subscribeCarSignals(g_runApp, g_hold);
    } catch (abi::__forced_unwind&) {
        throw;  // a thread being cancelled
    } catch (...) {
        alog("exception in subscribeRun");
    }
}

// ---- iDrive's own skip decision (skip_hook.hpp, idrive_coding.cpp) --------------------------------------------------
// On iDrive's thread, inside its dispatcher: a datagram to the service, which never waits, and one line (50 at most).
// The service decides whether the phone gets it (the phone's music on the car's sound route).
unsigned g_skipLogs = 0;
void onIdriveSkip(int reason) {
    try {
        const char* message = skipMessage(reason);
        const bool told = message && sendToService(message);
        if (++g_skipLogs <= 50) {
            if (message) {
                alog("iDrive skip decision: %s (reason %d), %s", reason == kSkipNext ? "next" : "previous", reason,
                     told ? "told to the service" : "no service to tell");
            } else {
                alog("iDrive skip decision: reason %d (a long push or its end), not sent", reason);
            }
        }
    } catch (abi::__forced_unwind&) {
        throw;  // a thread being cancelled
    } catch (...) {
        alog("exception in onIdriveSkip");
    }
}

// ---- the steering wheel's voice key (voice_key.hpp, idrive_coding.cpp) ----------------------------------------------
// On iDrive's thread, inside its dispatcher: at a press, iDrive's voice dialog set aside while Android Auto is on
// screen (given back otherwise); the release of a short press then told to the service, which asks the phone for its
// Assistant. Each event of the voice key logged, 30 at most.
unsigned g_voiceLogs = 0;
VoiceKeyPress g_voicePress;
void onVoiceKey(int event) {
    try {
        int atPress = -1;
        if (event == kVoiceDown) {
            atPress = voiceKeyDialogAtPress(readServiceState().onScreen());
        }
        const bool ask = g_voicePress.onEvent(event, dialogReleaseIsOurs(atPress));
        const bool told = ask && sendToService("voice");
        if (++g_voiceLogs <= 30) {
            alog("steering wheel voice key: %s%s%s%s", voiceKeyEventName(event), atPress >= 0 ? ", " : "",
                 atPress >= 0 ? dialogAtPressName(atPress) : "",
                 !ask   ? ""
                 : told ? ", the Assistant asked of the service"
                        : ", no service to tell");
        }
    } catch (abi::__forced_unwind&) {
        throw;  // a thread being cancelled
    } catch (...) {
        alog("exception in onVoiceKey");
    }
}

// ---- the app object -------------------------------------------------------------------------------------------------
bool appOnInit(bmw::PluginApp* self) {
    try {
        alog("onInit: begin");
        addAction(self, kActStart, &onStartRow);
        addAction(self, kActStop, &onStopRow);
        addAction(self, kActEntry, &onEntry);
        addAction(self, kActAutostart, &onAutostartToggle);
        addAction(self, kActUsbCable, &onUsbCableToggle);
        addAction(self, kActPhoneGps, &onPhoneGpsToggle);
        addAction(self, kActPhoneAudio, &onPhoneAudioToggle);
        addAction(self, kActLargerText, &onLargerTextToggle);
        addAction(self, kActKombiBox, &onKombiCreateToggle);
        addAction(self, kActClusterGuidance, &onClusterGuidanceToggle);
        addAction(self, kActKeepLogs, &onKeepLogsToggle);
        addAction(self, kActCopyLogs, &onCopyLogs);
        addAction(self, kActUpdate, &onUpdate);
        addStateHandler(self, kMenuState, kHandlerFocus, &onMenuFocus);
        addStateHandler(self, kHelpState, kHandlerFocus, &onHelpFocus);
        addStateHandler(self, kAaState, kHandlerFocus, &onAaFocus);
        addStateHandler(self, kAaState, kHandlerVisible, &onAaVisible);
        g_initTime = monoSeconds();
        bool ok = self->onInit();
        writeIdriveCoding();   // the car's keys, brand and driver's side, for the service
        readDriveModePopup();  // only logged here: read again at each driving mode change
        g_touch.set(findTouchSwitch());
        armSkipHook(&onIdriveSkip);
        armVoiceKeyHook(&onVoiceKey);
        alog(
            "onInit: handlers registered, base onInit -> %d, start automatically %s, USB cable %s, phone's GPS %s, "
            "Android Auto sound %s, larger text %s, arrows without navigation %s, guidance on the cluster %s",
            static_cast<int>(ok), autostartOn() ? "on" : "off", usbCableOn() ? "on" : "off",
            phoneGpsOn() ? "on" : "off", phoneAudioOn() ? "on" : "off", largerTextOn() ? "on" : "off",
            kombiCreateOn() ? "on" : "off", clusterGuidanceOn() ? "on" : "off");
        g_runApp = self;
        makeRunnable(g_subRunnable, &subscribeRun);
        postRunnable(self, g_subRunnable, 1500);
        makeRunnable(g_statusRunnable, &statusRun);
        postRunnable(self, g_statusRunnable, 2000);
        return ok;
    } catch (abi::__forced_unwind&) {
        throw;  // a thread being cancelled
    } catch (...) {
        alog("exception in appOnInit");
        return false;
    }
}

void appOnError(bmw::PluginApp*, unsigned code, const bmw::BasicString<char>& text) {
    try {
        const char* s = text.raw();
        alog("onError %u: %s", code, s ? s : "(null)");
    } catch (abi::__forced_unwind&) {
        throw;  // a thread being cancelled
    } catch (...) {
        alog("exception in appOnError");
    }
}

void appOnFinalize(bmw::PluginApp* self) {
    try {
        alog("onFinalize");
        g_runApp = nullptr;
        {
            TouchLock lock;
            g_touch.release();  // iDrive gets its touchscreen back, whatever was on screen
        }
        detachCarSignals();
        disarmSkipHook();
        disarmVoiceKeyHook();
        self->onFinalize();
    } catch (abi::__forced_unwind&) {
        throw;  // a thread being cancelled
    } catch (...) {
        alog("exception in appOnFinalize");
    }
}

bmw::PluginApp* createApp(bmw::IDispatcher& dispatcher, const char* name, const bmw::Bundle& params,
                          const bmw::Bundle& config) {
    try {
        mkdir(contract::kDataDir, 0755);
        alog("create(name=%s) %s, HMI pid %d", name ? name : "(null)", ENTRY_AA_APP_VERSION,
             static_cast<int>(getpid()));
        if (appDisabled() || !crashGuardAllows()) {
            return nullptr;
        }
        if (g_app) {
            alog("create: already created");
            return nullptr;
        }
        const PluginAppHooks hooks = {&appOnInit, &appOnError, &appOnFinalize};
        void* base = nullptr;
        bmw::PluginApp* app = newPluginApp(dispatcher, name, params, config, hooks, &base);
        if (!app) {
            alog(
                "create: bmw::PluginApp's onError / onInit / onFinalize are not where this app expects them (vtable "
                "%p, another iDrive software?): not created",
                base);
            return nullptr;
        }
        g_app = app;
        alog("create: app %p (PluginApp vtable %p)", static_cast<void*>(app), base);
        return app;
    } catch (abi::__forced_unwind&) {
        throw;  // a thread being cancelled
    } catch (...) {
        alog("exception in createApp");
        return nullptr;
    }
}

void destroyApp(void* app) {
    try {
        alog("destroy(%p)", app);
        if (!app) {
            return;
        }
        if (app == g_app) {
            g_runApp = nullptr;
            g_app = nullptr;
            g_spinWanted = false;
            g_spinRunning = false;
            g_settingsShown = false;
            g_shownText = kTextDefault;
            g_shownRow = kTextStart;
            g_copyText = kTextCopyLogs;
            g_updateText = kTextUpdate;
            g_stopShown = -1;
            g_clusterGuidanceShown = -1;
            detachCarSignals();
        }
        disarmSkipHook();  // before HmiMain3D unloads the library (CAppManager::shutdown: destroy, then free)
        disarmVoiceKeyHook();
        deletePluginApp(app);
    } catch (abi::__forced_unwind&) {
        throw;  // a thread being cancelled
    } catch (...) {
        alog("exception in destroyApp");
    }
}

__attribute__((constructor)) void libraryLoaded() {
    try {
        mkdir(contract::kDataDir, 0755);
        Dl_info info;
        memset(&info, 0, sizeof(info));
        const char* self =
            (dladdr(reinterpret_cast<void*>(&libraryLoaded), &info) && info.dli_fname) ? info.dli_fname : "?";
        alog("library loaded into pid %d from %s, %s; supervisor %s %s", static_cast<int>(getpid()), self,
             ENTRY_AA_APP_VERSION, contract::kSupervisor,
             access(contract::kSupervisor, X_OK) == 0 ? "executable" : "MISSING or not executable");
    } catch (abi::__forced_unwind&) {
        throw;  // a thread being cancelled
    } catch (...) {
    }
}

}  // namespace
}  // namespace app
}  // namespace evo

// What ManagedPluginApp::init reads with dlsym: create at +0x10, destroy at +0x14. The library's only exported symbol.
extern "C" {
struct EntryPluginAppInfo {
    uint16_t versionMajor;
    uint16_t versionMinor;
    const char* name;
    const char* vendor;
    uint32_t rhmiInterfaceVersion;
    bmw::PluginApp* (*create)(bmw::IDispatcher&, const char*, const bmw::Bundle&, const bmw::Bundle&);
    void (*destroy)(void*);
};
__attribute__((visibility("default"))) EntryPluginAppInfo pluginAppInfo = {
    1, 0, "Android Auto", "EntryAad", 1, &evo::app::createApp, &evo::app::destroyApp};
}
