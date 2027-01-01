// Copyright (c) 2026 Jiraiya43
// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The off switch, the crash guard, the boot-loop guard and the automatic start (app_guards.hpp).
#include "app_guards.hpp"

#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "../platform/service_contract.hpp"
#include "app_log.hpp"
#include "guard_file.hpp"
#include "mono_clock.hpp"
#include "service_link.hpp"

namespace evo {
namespace app {

namespace {

// 30 s until 0.13.0-rc.17: close to a minute before Android Auto showed (#203). The supervisor's preflight waits up to
// 2 minutes for Bluetooth and the hotspot; on an F52 whose service started 22 s after the unit, the Bluetooth stack was
// readable and wland switched the hotspot on at 24 s, and Android Auto was ready at 31 s.
const long kAutostartDelayS = 10;
const int kBootGuardMax = 3;
const long kBootGuardWindowS = 15 * 60;
const int kCrashGuardMax = 3;  // starts without 2 min of uptime before the app turns itself off
// Only loads this recent count: three short trips over days are not a crash loop, and turned the app off until someone
// removed the file over SSH (#4).
const long kCrashGuardWindowS = 15 * 60;
const long kStableAfterS = 120;
// A run that goes on this long after loading the app, or after its automatic start, did not end because of it: the
// load or the start no longer counts (guard_file.hpp). Each wake-up of a parked car (#261) lasted about a minute, the
// automatic start coming 10 s after iDrive's; an iDrive brought down by the app went down within seconds.
const long kLoadLivedAfterS = 30;
const long kAutostartLivedAfterS = 15;

bool g_autostartDone = false, g_stableMarked = false, g_loadLived = false, g_autostartLived = false;
long g_autostartAt = 0;  // monotonic seconds when the automatic start launched the service, 0 before

// This start of the unit, as the kernel names it ("" when it cannot be read): the guards tell the events of this start
// from those of earlier ones.
const char* bootId() {
    static char id[kBootIdMax] = "";
    static bool read = false;
    if (!read) {
        read = true;
        FILE* f = fopen("/proc/sys/kernel/random/boot_id", "re");
        if (f) {
            if (fgets(id, sizeof(id), f)) {
                id[strcspn(id, "\n")] = '\0';
            }
            fclose(f);
        }
        if (!validBootId(id)) {
            id[0] = '\0';
        }
    }
    return id;
}

bool fileExists(const char* p) {
    struct stat st;
    return stat(p, &st) == 0;
}

// A setting that is a file: there or not. content: what a new file holds.
void setSwitch(const char* what, const char* path, bool on, const char* content) {
    if (!on) {
        if (unlink(path) != 0 && errno != ENOENT) {
            alog("%s: cannot remove %s (errno %d)", what, path, errno);
        }
        return;
    }
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    if (fd < 0) {
        alog("%s: cannot create %s (errno %d)", what, path, errno);
        return;
    }
    ssize_t w = write(fd, content, strlen(content));
    (void)w;
    fsync(fd);
    close(fd);
}

// Both guards count on the date, not on the monotonic clock (mono_clock.hpp): the starts they count can be in
// different runs of the unit, and that clock starts again at each. Each line also names the unit's start it was
// written in (bootId), and is marked once its run lasted (markRunLived).
bool bootGuardAllows() {
    int n = 0;
    if (!guardTurn(contract::kBootGuard, static_cast<long>(time(nullptr)), kBootGuardWindowS, kBootGuardMax, bootId(),
                   &n)) {
        alog("autostart SKIPPED by the bootloop guard (%d starts within %ld min): use Start in the menu", n,
             kBootGuardWindowS / 60);
        return false;
    }
    return true;
}

}  // namespace

bool appDisabled() {
    if (fileExists(contract::kAppDisable)) {
        alog("disabled by %s", contract::kAppDisable);
        return true;
    }
    return false;
}

// ---- crash guard (HMI crash loop protection) ------------------------------------------------------------------------
// create() adds one line; 30 s later the status poll marks it lived, 2 minutes later it deletes the file.
// kCrashGuardMax counted lines of the last kCrashGuardWindowS (not lived, or of this start of the unit) = the HMI went
// down that many times shortly after loading us: create() then refuses (iDrive starts without the app), until those
// loads are older.
bool crashGuardAllows() {
    int n = 0;
    if (!guardTurn(contract::kAppGuard, static_cast<long>(time(nullptr)), kCrashGuardWindowS, kCrashGuardMax, bootId(),
                   &n)) {
        alog(
            "crash guard: the HMI restarted %d times within %ld min, each time shortly after loading this app: app "
            "turned off. It loads again at an iDrive start once these are %ld min old; to load it at once, remove %s "
            "after checking the logs, then restart the unit.",
            n, kCrashGuardWindowS / 60, kCrashGuardWindowS / 60, contract::kAppGuard);
        return false;
    }
    return true;
}

void markRunLived(long initTime) {
    const long now = monoSeconds();
    if (!g_loadLived && initTime && now - initTime >= kLoadLivedAfterS) {
        g_loadLived = true;
        if (!markGuardLived(contract::kAppGuard, bootId())) {
            alog("crash guard: %s could not be updated (errno %d)", contract::kAppGuard, errno);
        }
    }
    if (!g_autostartLived && g_autostartAt && now - g_autostartAt >= kAutostartLivedAfterS) {
        g_autostartLived = true;
        if (!markGuardLived(contract::kBootGuard, bootId())) {
            alog("autostart guard: %s could not be updated (errno %d)", contract::kBootGuard, errno);
        }
    }
}

void resetGuardsWhenStable(long initTime) {
    if (!g_stableMarked && initTime && monoSeconds() - initTime >= kStableAfterS) {
        g_stableMarked = true;
        unlink(contract::kAppGuard);  // the HMI has been up 2 min with us: not a crash loop
        unlink(contract::kBootGuard);
        alog("stable for %ld s: crash and boot guards reset", kStableAfterS);
    }
}

// ---- start automatically (with a bootloop guard) --------------------------------------------------------------------
void serviceAutostart(long initTime) {
    if (g_autostartDone || !initTime || monoSeconds() - initTime < kAutostartDelayS) {
        return;
    }
    g_autostartDone = true;
    if (!autostartOn()) {
        return;
    }
    ServiceState d = readServiceState();
    if (d.pid != 0) {
        alog("autostart: service already running (pid %d)", d.pid);
        return;
    }
    if (!bootGuardAllows()) {
        return;
    }
    alog("autostart: launching the service");
    g_autostartAt = monoSeconds();
    launchService();
}

void forgetBootGuard() {
    unlink(contract::kBootGuard);
}

bool autostartOn() {
    return fileExists(contract::kAutostart);
}

// One of the menu's checkboxes changed: what it was, and what its file says now.
static void logToggle(const char* name, bool before, bool after) {
    alog("menu: %s %s -> %s", name, before ? "on" : "off", after ? "on" : "off");
}

void toggleAutostart() {
    bool on = autostartOn();
    setSwitch("autostart", contract::kAutostart, !on, "1\n");
    logToggle("start automatically", on, autostartOn());
}

bool usbCableOn() {
    return fileExists(contract::kUsb);
}

void toggleUsbCable() {
    bool on = usbCableOn();
    setSwitch("USB cable", contract::kUsb, !on, "");  // empty: every USB port, as `touch` leaves it
    logToggle("USB cable", on, usbCableOn());
}

bool phoneGpsOn() {
    return fileExists(contract::kPhoneGps);
}

void togglePhoneGps() {
    const bool on = phoneGpsOn();
    setSwitch("phone's GPS", contract::kPhoneGps, !on, "");  // empty, as `touch` leaves it
    logToggle("phone's GPS", on, phoneGpsOn());
}

bool phoneAudioOn() {
    return fileExists(contract::kPhoneAudio);
}

void togglePhoneAudio() {
    const bool on = phoneAudioOn();
    setSwitch("Android Auto sound", contract::kPhoneAudio, !on, "");  // empty, as `touch` leaves it
    logToggle("Android Auto sound", on, phoneAudioOn());
}

bool largerTextOn() {
    return fileExists(contract::kLargerText);
}

void toggleLargerText() {
    const bool on = largerTextOn();
    setSwitch("larger text", contract::kLargerText, !on, "");  // empty, as `touch` leaves it
    logToggle("larger text and icons", on, largerTextOn());
}

bool kombiCreateOn() {
    return fileExists(contract::kKombiMostCreate);
}

void toggleKombiCreate() {
    const bool on = kombiCreateOn();
    setSwitch("arrows without navigation", contract::kKombiMostCreate, !on, "");  // empty, as `touch` leaves it
    logToggle("arrows without navigation", on, kombiCreateOn());
}

bool clusterGuidanceOn() {
    return !fileExists(contract::kKombiNavOff);
}

void toggleClusterGuidance() {
    const bool on = clusterGuidanceOn();
    // Unticked: the file, empty as `touch` leaves it. Ticked: removed.
    setSwitch("guidance on the cluster", contract::kKombiNavOff, on, "");
    logToggle("guidance on the cluster", on, clusterGuidanceOn());
}

bool clusterGuidanceShown() {
    return !fileExists(contract::kKombiOff);
}

bool keepLogsOn() {
    return fileExists(contract::kMaintenance);
}

void toggleKeepLogs() {
    const bool on = keepLogsOn();
    if (on) {
        alog("menu: keep logs off: the app's log stops here");  // the last line, written while still on
    }
    setSwitch("keep logs", contract::kMaintenance, !on, "");
    if (!on) {
        alog("menu: keep logs on: the service's log starts with its next start");
    }
}

}  // namespace app
}  // namespace evo
