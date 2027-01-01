// Copyright (c) 2026 Jiraiya43
// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// entry-aad service: Android Auto on the EntryNav2 head unit, wireless (from Bluetooth setup to the picture) or
// over a USB cable (--usb).

// This file reads the command line, wires the components and runs the main loop. The service's state and callbacks
// are in service_app, the picture's peeks in peek_timing, the Bluetooth half of a wireless start in wireless_loop,
// the USB half of a wired one in usb_loop.
// clang-format off
#include "alps_spp.hpp"
#include "car_brand.hpp"
#include "car_series.hpp"
#include "carplay_coding.hpp"
#include "driver_side.hpp"
#include "evo_ap.hpp"
#include "evo_video.hpp"
#include "evo_touch.hpp"
#include "evo_knob.hpp"
#include "evo_control.hpp"
#include "evo_spp_snapshot.hpp"
#include "spp_baseline.hpp"
#include "spp_advertisement.hpp"
#include "evo_log.hpp"
#include "evo_pill.hpp"
#include "evo_bmw_guidance.hpp"
#include "kombi_nav.hpp"
#include "evo_gps.hpp"
#include "idrive_language.hpp"
#include "car_heading.hpp"
#include "picture_load.hpp"
#include "service_app.hpp"
#include "service_contract.hpp"
#include "aa_session.hpp"
#include "tcp_server.hpp"
#include "usb_accessory.hpp"
#include "vehicle_id.hpp"
#include "crash_handler.hpp"
#include <atomic>
#include <csignal>
#include <cstdlib>
#include <cstring>
#include <unistd.h>
#include <cerrno>
// clang-format on

namespace {
// Set by the signal handler and by the iDrive app's "quit" (control thread), read by the main loop and the vMOST
// thread. A lock-free atomic may be stored from a signal handler, and is safe between threads (a volatile is not).
static_assert(ATOMIC_INT_LOCK_FREE == 2, "the stop flag is set from a signal handler: it must be lock-free");
std::atomic<int> quit(0);
void onSignal(int) {
    quit = 1;
}
// This car's fixed values, observed working on the car. There are no runtime settings.
const uint16_t kAaPort = 50000;  // TCP port told to the phone during the Bluetooth handshake
const unsigned kMaxLimitSeconds = 180;

// Unsigned number from a command-line argument (decimal or 0x hex), at most max.
bool parseNumber(const char* s, unsigned long max, unsigned long& out) {
    if (!s || !*s || *s == '-') {
        return false;
    }
    char* end;
    errno = 0;
    const unsigned long v = strtoul(s, &end, 0);
    if (errno || *end || v > max) {
        return false;
    }
    out = v;
    return true;
}
// What aa-supervisor hands over on the command line: the Alps state it saved, checked again before each step.
struct AlpsBaseline {
    const char* alpsPid;
    const char* alpsStart;
    const char* uuidPair;
};
bool alpsReady(evo::SppSnapshotReader& reader, unsigned instance, const AlpsBaseline& baseline) {
    const char* pid = baseline.alpsPid;
    const char* identity = baseline.alpsStart;
    const char* pair = baseline.uuidPair;
    char expected[32];
    snprintf(expected, sizeof(expected), "%d", reader.pid());
    evo::SppSlotSnapshot slot;
    bool ok = pid && identity && pair && evo::aaSlotAllowed(instance) && !strcmp(expected, pid) &&
              reader.identity() == identity && reader.read(instance, slot) && evo::snapshotMatchesBaseline(slot, pair);
    if (!ok) {
        ELOG("Main", "Alps state changed since aa-supervisor saved it: start refused");
    }
    return ok;
}
const unsigned kBmwAppsSlot = 0;  // BMW Apps' own SPP slot, left to it while Android Auto is on slot 5
// For the [WifiLink] lines: whether a phone holds BMW Apps' link. Only reads, through the snapshot reader.
bool readAppsSlot(void* user, evo::AppsSlot& out) {
    evo::SppSlotSnapshot slot;
    if (!static_cast<evo::SppSnapshotReader*>(user)->read(kBmwAppsSlot, slot)) {
        return false;
    }
    out.connected = slot.connected;
    out.state = slot.state;
    out.transport = slot.transportState;
    return true;
}
// The Bluetooth half of a wireless start: the SPP data interface, then the Android Auto UUID, each step checked
// against the Alps state aa-supervisor saved. False when the service must stop.
bool advertiseAndroidAuto(evo::ServiceApp& app, evo::SppSnapshotReader& alpsReader, unsigned instance,
                          const AlpsBaseline& baseline, bool configure, bool guarded) {
    app.bt.setStop(&quit);
    if (quit || !app.bt.start(instance) || !app.bt.ensureDataInterface(configure, evo::kStackAnswerMs)) {
        ELOG("Main", "SPP HLI not confirmed: check 0x6203 and the instance; no UUID registered");
        return false;
    }
    ELOG("Main", "SPP interface %u confirmed: 0x6203=1", instance);
    if (quit || (guarded && !alpsReady(alpsReader, instance, baseline))) {
        return false;
    }
    int status = app.bt.registerUuid(evo::kAaUuid, evo::kStackAnswerMs);
    if (status != 0) {
        ELOG("Main", "UUID registration failed (%d)", status);
        app.server.stop();
        app.session.stop();
        return false;
    }
    if (guarded) {
        evo::SppSlotSnapshot advertised;
        if (!alpsReader.read(instance, advertised) || advertised.uuidPayload != evo::androidAutoPair() ||
            advertised.transportUuidPayload != advertised.uuidPayload) {
            ELOG("Main", "Android Auto UUIDs not read back from Alps: stopping so that Bluetooth is restored");
            return false;
        }
    }
    ELOG("Main", "AA_SERVICE_READY: registration confirmed; waiting for the phone's Bluetooth link");
    ELOG("Main",
         "No Android Auto request? Turn the phone's Bluetooth off and on, then reconnect to the BMW without removing "
         "the pairing.");
    return true;
}
void usage(const char* argv0) {
    printf(
        "Usage: %s --monitor | --introspect | --run [options]\n"
        "  --monitor     watch SPP/DM; no UUID, DataReq or configuration change\n"
        "  --introspect  read the Alps API and the SPP configuration 0x6203\n"
        "  --run         register the Android Auto UUID and open the TCP server (50000)\n"
        "Options of --run, given by aa-supervisor:\n"
        "  --configure-spp        allow setting 0x6203 to 1 when needed\n"
        "  --spp-instance N       the Alps SPP slot aa-supervisor chose: 5, or 0 (default) where 5 is not started\n"
        "  --usb                  the phone comes over a USB cable: no Bluetooth, Wi-Fi or TCP server\n"
        "  --usb-port PORT        with --usb: the only USB port to watch (1-1, 3-1.2); every port otherwise\n"
        "  --no-video             no picture\n"
        "  --input forward|observe|off   controller and touchscreen to AA, only logged, or ignored\n"
        "  --service | --limit-seconds N (180 at most)\n"
        "  --alps-pid P --alps-start S --uuid-pair HEX   Alps state saved by aa-supervisor, checked before each step\n",
        argv0);
}

// The brand the iDrive app read in the car's coding (car_brand.hpp). Without the file (an older app), a BMW.
aa::CarBrand readCarBrand() {
    aa::CarBrand brand = aa::CarBrand::kBmw;
    FILE* f = fopen(evo::contract::kBrandFile, "re");
    char line[16] = {0};
    const bool read = f && fgets(line, sizeof(line), f) && aa::parseCarBrand(line, brand);
    if (f) {
        fclose(f);
    }
    if (!read) {
        ELOG("Main", "brand not read from %s: BMW", evo::contract::kBrandFile);
    }
    return brand;
}

// The driver's side the iDrive app read in the car's coding (driver_side.hpp). Without the file (an older app, or a
// coding that says nothing sure), left.
aa::DriverPosition readCodedDriverSide() {
    bool right = false;
    FILE* f = fopen(evo::contract::kDriverSideFile, "re");
    char line[16] = {0};
    const bool read = f && fgets(line, sizeof(line), f) && aa::parseDriverSide(line, right);
    if (f) {
        fclose(f);
    }
    if (read) {
        ELOG("Main", "driver side coded in the car: %s", aa::driverSideName(right));
    } else {
        ELOG("Main", "driver side not read from %s: left", evo::contract::kDriverSideFile);
    }
    return right ? aa::DriverPosition::kRight : aa::DriverPosition::kLeft;
}

// CARPLAY.service's condition (ConditionPathExists): written at the unit's start, with Wi-Fi only.
const char kCarPlayCondition[] = "/tmp/startup-mgr/wlan";

// Whether CarPlay is activated in this car, as the iDrive app read it (carplay_coding.hpp). Without the file (an older
// app), not known.
aa::CarPlayActivation readCarPlayActivation() {
    FILE* f = fopen(evo::contract::kCarPlayFile, "re");
    char line[16] = {0};
    const bool read = f && fgets(line, sizeof(line), f);
    if (f) {
        fclose(f);
    }
    return read ? aa::parseCarPlayActivation(line) : aa::CarPlayActivation::kUnknown;
}

// The series the iDrive app read in the car's coding (car_series.hpp), into out (6 bytes). Without the file (an older
// app, or a coding that says nothing sure), empty: "iDrive".
void readCarSeries(char* out) {
    out[0] = 0;
    FILE* f = fopen(evo::contract::kSeriesFile, "re");
    char line[16] = {0};
    const bool read = f && fgets(line, sizeof(line), f) && aa::parseCarSeries(line, out);
    if (f) {
        fclose(f);
    }
    if (read) {
        ELOG("Main", "series coded in the car: %s (told to the phone as its model)", out);
    } else {
        ELOG("Main", "series not read from %s: the phone is told iDrive", evo::contract::kSeriesFile);
    }
}
// iDrive's language as the iDrive app last read it (idrive_language.hpp), for the roundabout exit on the cluster. Read
// once the control channel is up: a change after that comes as a message, which the file never replaces. Without the
// file (an older app, or no language given yet), the exit is in English until the app gives one.
void readIdriveLanguage() {
    int language = aa::kLanguageUnknown;
    FILE* f = fopen(evo::contract::kLanguageFile, "re");
    char line[24] = {0};
    const bool read = f && fgets(line, sizeof(line), f) && aa::parseLanguage(line, language);
    if (f) {
        fclose(f);
    }
    if (read) {
        evo::ServiceApp::applyLanguage(language, true);
    } else {
        ELOG("Main",
             "iDrive language not read from %s: the cluster's roundabout exit in English until the app gives it",
             evo::contract::kLanguageFile);
    }
}
}  // namespace

int main(int argc, char** argv) {
    // No closeInheritedFds() here: libxsvideo opens /dev/kmsg in its constructor, before main(), and logs its errors
    // there; closing it would hand its number to our next socket. The supervisor, our only parent, already closed
    // what it inherited and opens nothing without close-on-exec.
    evo::kombi::initBmwGuidanceThreading();
    bool run = false, monitor = false, introspect = false, configure = false, video = true, service = false;
    bool usb = false;
    const char* usbPort = nullptr;
    const char* inputArg = nullptr;
    unsigned long limitSeconds = 0;
    unsigned long sppInstance = evo::kAaFallbackSlot;
    AlpsBaseline baseline = {nullptr, nullptr, nullptr};
    for (int i = 1; i < argc; ++i) {
        const char* value = i + 1 < argc ? argv[i + 1] : nullptr;
        if (!strcmp(argv[i], "--input") && value) {
            inputArg = value;
            ++i;
        } else if (!strcmp(argv[i], "--limit-seconds") && value) {
            if (!parseNumber(value, kMaxLimitSeconds, limitSeconds) || !limitSeconds) {
                usage(argv[0]);
                return 2;
            }
            ++i;
        } else if (!strcmp(argv[i], "--spp-instance") && value) {
            if (!parseNumber(value, evo::kAaSlot, sppInstance) || !evo::aaSlotAllowed(sppInstance)) {
                usage(argv[0]);
                return 2;
            }
            ++i;
        } else if (!strcmp(argv[i], "--alps-pid") && value) {
            baseline.alpsPid = value;
            ++i;
        } else if (!strcmp(argv[i], "--alps-start") && value) {
            baseline.alpsStart = value;
            ++i;
        } else if (!strcmp(argv[i], "--uuid-pair") && value) {
            baseline.uuidPair = value;
            ++i;
        } else if (!strcmp(argv[i], "--usb-port") && value) {
            usbPort = value;
            ++i;
        } else if (!strcmp(argv[i], "--usb")) {
            usb = true;
        } else if (!strcmp(argv[i], "--service")) {
            service = true;  // started by the iDrive app through aa-supervisor: no time limit, same safety checks
        } else if (!strcmp(argv[i], "--run")) {
            run = true;
        } else if (!strcmp(argv[i], "--monitor")) {
            monitor = true;
        } else if (!strcmp(argv[i], "--introspect")) {
            introspect = true;
        } else if (!strcmp(argv[i], "--configure-spp")) {
            configure = true;
        } else if (!strcmp(argv[i], "--no-video")) {
            video = false;
        } else {
            usage(argv[0]);
            return !strcmp(argv[i], "--help") ? 0 : 2;
        }
    }
    if (static_cast<int>(run) + monitor + introspect != 1 || (!run && (configure || !video || usb)) ||
        (usb && configure) || (usbPort && (!usb || !evo::validUsbPort(usbPort)))) {
        usage(argv[0]);
        return 2;
    }
    aa::installProcessGuards();
    // A crash must not leave an Android Auto arrow on the cluster: cancelled after the crash line is logged.
    aa::setFatalHook(evo::kombi::Arrows::onFatalSignal);
    signal(SIGINT, onSignal);
    signal(SIGTERM, onSignal);
    signal(SIGHUP, onSignal);
    const unsigned instance = static_cast<unsigned>(sppInstance);
    if (!run) {
        evo::AlpsSppLink bt;
        bt.setMonitorOnly(true);
        if (!bt.start(static_cast<uint8_t>(instance))) {
            return 1;
        }
        if (introspect) {
            std::string xml = bt.introspect("/org/alps/evolution/hli");
            printf("%s\n", xml.c_str());
            std::vector<uint8_t> cfg;
            bool ok = bt.readConfiguration(instance, 0x6203, cfg, 2000);
            if (ok && cfg.size() == 1) {
                ELOG("Main", "instance %u: spp_data_interface=%u", instance, cfg[0]);
            }
            return xml.empty() || !ok ? 1 : 0;
        }
        while (!quit && bt.running()) {
            usleep(100000);
        }
        return quit ? 0 : 1;
    }
    evo::InputMode input = evo::INPUT_OFF;
    if (!evo::parseInputMode(inputArg, input)) {
        ELOG("Main", "invalid --input (forward, observe or off)");
        return 2;
    }
    if (service && limitSeconds) {
        ELOG("Main", "--service and --limit-seconds cannot be combined");
        return 2;
    }
    const bool guarded = !usb && (limitSeconds || service);  // Alps baseline/child snapshot checks
    setenv("XDG_RUNTIME_DIR", "/run/system/0", 0);           // read by the Wayland library (picture, volume pill)
    // The panel's size, read from the compositor: the phone's canvas and the part of it that is shown follow it.
    aa::DisplayPlan display;
    if (video) {
        evo::EvoIlm ilm;
        uint32_t panelWidth = 0, panelHeight = 0;
        // Wireless: never the 1920x1080 canvas. Over the car's 2.4 GHz access point, a phone asked for it closed
        // the session at the video setup, and 1280x720 works (#180). A larger panel gets 1280x720 stretched.
        const uint32_t largestCanvas = usb ? 3 : 2;
        if (!ilm.screenSize(panelWidth, panelHeight) ||
            !aa::planDisplay(panelWidth, panelHeight, display, largestCanvas)) {
            ELOG("Main", "screen size unreadable or larger than 1920x1080 (%ux%u): no picture possible", panelWidth,
                 panelHeight);
            return 1;
        }
        ELOG("Main", "screen %ux%u: the phone is asked for %ux%u%s", display.width, display.height, display.canvasWidth,
             display.canvasHeight, display.reference() ? "" : " (a size not tried on the reference car)");
        if (display.scaled()) {
            ELOG("Main", "wireless: its top-left %ux%u is stretched to the panel, touches scaled by %.3f",
                 display.shownWidth, display.shownHeight, display.touchScale());
        }
    }
    const aa::CarBrand brand = readCarBrand();
    if (access(evo::contract::kLargerText, F_OK) == 0) {  // the menu's box; the [SDR] line says the density sent
        display.density = aa::DisplayPlan::kLargerDensity;
    }
    display.hiddenSide = aa::surroundSide(brand, display.shownWidth);
    if (display.hiddenSide) {
        ELOG("Main",
             "%s: the round surround hides %u columns on each side, the phone keeps its UI inside (%ux%u, touches "
             "shifted by %u)",
             aa::brandName(brand), display.hiddenSide, display.phoneWidth(), display.phoneHeight(),
             display.leftInset());
    }
    evo::ServiceApp app(kAaPort, video, &quit);
    app.videoConfig.setDisplay(display.canvasWidth, display.canvasHeight, display.width, display.height,
                               display.shownWidth, display.shownHeight);
    app.videoConfig.holdCloseFrames = true;  // pairs come over USB too: 12 to 40 % of the pictures on an F20
    app.session.setDisplay(display);
    app.session.setCarMake(aa::brandName(brand));
    app.session.setCodedDriverSide(readCodedDriverSide());
    static char series[6];  // kept for the session's whole life
    readCarSeries(series);
    app.session.setCodedModel(series[0] ? series : nullptr);
    // This installation's own id for the phone, drawn at the first start and kept; none kept, the shared one.
    static char vehicleId[evo::kVehicleIdSize];  // kept for the session's whole life
    const bool ownId = evo::loadVehicleId(evo::contract::kVehicleIdFile, vehicleId) != evo::VehicleIdOrigin::kNone;
    app.session.setVehicleId(ownId ? vehicleId : nullptr);
    app.usbPort = usbPort ? usbPort : "";
    app.session.setTouchForwarding(input == evo::INPUT_FORWARD);
    app.session.setCarFuel(evo::CarVehicle::fuelQuery, &app.vehicle);  // its engine type
    app.session.setSoftwareVersion(ENTRY_AAD_VERSION);                 // the file VERSION, given by the Makefile
    // Declared after app: destroyed (and joined) before the session their callbacks post to.
    evo::EvoTouch touch;
    touch.setPhoneDisplay(display.leftInset(), display.phoneWidth(), display.phoneHeight(), display.touchScale());
    evo::EvoKnob knob;
    evo::EvoControl control;
    const bool logsKept = access(evo::contract::kMaintenance, F_OK) == 0;
    // The menu's "Sound through Android Auto (experimental)" box. Unticked: nothing of car_audio runs.
    const bool phoneAudio = access(evo::contract::kPhoneAudio, F_OK) == 0;
    const char* const media = phoneAudio
                                  ? "media over Android Auto once the car allows it, else the BMW Bluetooth source"
                                  : "media over the BMW Bluetooth source";
    if (usb) {
        ELOG("Main", "USB cable: no Bluetooth change, no Wi-Fi, no TCP server; %s", media);
    } else {
        std::string source;
        if (!evo::loadAccessPoint(app.ap, source)) {
            ELOG("Main", "car hotspot (wlan0) or its credentials unavailable");
            return 1;
        }
        app.server.setHotspotAddress(app.ap.ip);  // listening address and the subnet a phone must come from
        app.session.setVideoWindow(evo::kWirelessVideoWindow);
        if (logsKept) {
            app.wifiLink.enable("wlan0");  // the Wi-Fi link's quality goes into them
        }
        ELOG("Main", "access point read from %s; TCP %s:%u; %s", source.c_str(), app.ap.ip.c_str(),
             static_cast<unsigned>(kAaPort), media);
    }
    app.server.setConnectionCallback(evo::ServiceApp::connected, &app);
    app.session.setDisconnectCallback(evo::ServiceApp::ended, &app);
    app.session.setVideoFrameCallback(evo::ServiceApp::frame, &app);
    app.session.setCodecConfigCallback(evo::ServiceApp::codec, &app);
    app.session.setVideoFocusCallback(evo::ServiceApp::videoFocus, &app);
    app.session.setMicRequestCallback(evo::ServiceApp::micRequest, &app);
    app.session.setVoiceSessionCallback(evo::ServiceApp::voiceSession, &app);
    // Optional: without it the Assistant just hears nothing.
    app.mic.start(evo::ServiceApp::micData, &app, evo::ServiceApp::micBusy, evo::ServiceApp::micCapture);
    app.session.setNavStatusCallback(evo::ServiceApp::navStatus, &app);
    app.session.setMediaMetadataCallback(evo::ServiceApp::mediaMetadata, &app);
    app.session.setCarGuidanceStop(evo::ServiceApp::bmwGuidanceStop, &app);  // the phone's guidance stops the BMW's
    if (phoneAudio) {
        // Each session asks whether the car takes the phone's sound; without the box, never: Bluetooth, as always.
        app.carAudio.setUsb(usb);  // how far behind the phone the music plays
        app.session.setAudioPath(evo::CarAudio::pathQuery, evo::CarAudio::onAudio, &app.carAudio,
                                 evo::CarAudio::takenQuery, app.carAudio.ackLeadMs());
        app.session.setPlaybackStateCallback(evo::CarAudio::onPlaybackState, &app.carAudio);
        app.carAudio.setPlay(evo::ServiceApp::playMusic, &app);
        if (input == evo::INPUT_OFF) {
            app.carAudio.refuseStart("the iDrive controller's vMOST reader does not run (--input off)");
        }
    }
    app.kombi.attachMost(&app.kombiMost);  // F-series: the cluster's MOST fields, through the controller reader
    app.kombiOffers.open();                // the KOMBI's port as it announces it; unreadable: the G20's 30502
    app.kombi.attachOffers(&app.kombiOffers);
    // HUD/cluster arrows; the BMW navigation wins over them, and its guidance stops for the phone's
    // (bmw-guidance-keep).
    app.kombi.start(evo::kombi::probeBmwGuidance, evo::kombi::stopBmwGuidance);
    evo::CarGpsReader carGps;
    evo::CarGpsFeed gpsFeed;
    gpsFeed.keepLogs(logsKept);  // the wheel speed's changes, one line each
    gpsFeed.logSource(evo::codedNavigationVariant());
    aa::HeadingHold heading;  // the compass: the course of those fixes, kept while the car stands still
    bool headingNoted = false;
    app.session.postCarLocation(carGps.poll(aa::locationClockMs()));
    if (!usb && !app.server.start()) {
        return 1;
    }
    evo::SppSnapshotReader alpsReader;
    if (guarded) {
        unsigned long expectedAlpsPid = 0;
        bool opened = false;
        if (baseline.alpsPid && parseNumber(baseline.alpsPid, 0x7fffffffUL, expectedAlpsPid)) {
            opened = alpsReader.open(static_cast<int>(expectedAlpsPid));
        } else {
            const int alpsUid = evo::queryAlpsServiceUid();  // as the supervisor's openAlps: that user, else all
            opened = alpsUid >= 0 && alpsReader.open(0, alpsUid);
            if (!opened) {
                alpsReader.close();
                opened = alpsReader.open();
            }
        }
        if (!opened || !alpsReady(alpsReader, instance, baseline)) {
            return 1;
        }
    }
    if (guarded && instance != kBmwAppsSlot) {
        app.wifiLink.setAppsProbe(readAppsSlot, &alpsReader);  // same thread as the refreshes that use the reader
    }
    if (input != evo::INPUT_OFF) {
        app.knob = &knob;  // before the control thread, which reads it ("call" command)
    }
    // The state file is read by the iDrive app (hmiapp/).
    if (service &&
        !control.start(evo::contract::kControlName, evo::contract::kStateFile, evo::ServiceApp::command, &app)) {
        return 1;
    }
    readIdriveLanguage();  // after the control channel: a change from now on comes as "language <n>"
    if (usb) {
        ELOG("Main", "AA_SERVICE_READY: waiting for an Android phone on %s%s", usbPort ? "USB port " : "a USB port",
             usbPort ? usbPort : "");
    } else if (!advertiseAndroidAuto(app, alpsReader, instance, baseline, configure, guarded)) {
        return 1;
    }
    if (input != evo::INPUT_OFF) {
        ELOG("Main",
             "inputs %s: touchscreen UDP 30567 and controller vMOST E5 (nothing sent to iDrive or the controller)",
             evo::inputModeName(input));
        // Optional: a failure leaves the projection running without that input.
        touch.setIdriveInputCallback(evo::ServiceApp::idriveInput, &app);
        if (!touch.start(input, evo::ServiceApp::touchEvent, &app)) {
            ELOG("Main", "touchscreen unavailable for this run");
        }
        ELOG(
            "Main",
            "volume: pill over AA with each level received (picture dimmed %u ms only without the pill); driving mode: "
            "picture aside %u ms after %u ms; NAV/MAP/MEDIA/COM = AA apps, MENU/OPTION = iDrive",
            evo::kVolumePeekMs, evo::kDriveModeShowMs, evo::kDriveModeDelayMs);
        if (video && !app.pill.start(evo::kPillSurfaceId, app.videoConfig.layerId, app.videoConfig.displayWidth,
                                     app.videoConfig.displayHeight)) {
            ELOG("Main", "volume pill not started: the volume dims the picture");
        }
        knob.setVolumeCallback(evo::ServiceApp::volumeEvent, &app);
        knob.setVolumeLevelCallback(evo::ServiceApp::volumeLevel, &app);
        knob.setAudioButtonCallback(evo::ServiceApp::audioButton, &app);
        knob.setHardKeyCallback(evo::ServiceApp::hardKey, &app);
        knob.setIdriveInputCallback(evo::ServiceApp::idriveInput, &app);
        knob.setAppKeyCallback(evo::ServiceApp::appKey, &app);
        knob.setMediaCallback(evo::ServiceApp::mediaKey, &app);
        {
            // The car's key coding, read by the iDrive app inside iDrive (controller_layout.hpp). Without it (an older
            // app), the G-style table.
            FILE* f = fopen(evo::contract::kControllerFile, "re");
            char line[128] = {0};
            aa::ControllerCoding coding = aa::defaultControllerCoding();
            if (f && fgets(line, sizeof(line), f) && aa::parseControllerCoding(line, coding)) {
                knob.setCoding(coding);
            } else {
                ELOG("Main", "controller coding not read from %s: G-style keys", evo::contract::kControllerFile);
            }
            if (f) {
                fclose(f);
            }
        }
        {
            FILE* f = fopen(evo::contract::kDayNightFile, "re");
            int v = 0;  // written by the iDrive app (CDS)
            if (f) {
                if (fscanf(f, "daynight %d", &v) == 1) {
                    app.applyDayNight(v, "last known state");
                }
                fclose(f);
            }
        }
        knob.addPeer(&app.kombiMost);
        app.carAudio.keepLogs(logsKept);  // the maintenance profile: the exchange with the car step by step
        app.carAudio.keepRoutes(evo::contract::kSoundRoutesFile);  // for the next service, should this one be killed
        // The source behind the sound's routes: CARPLAY's, or the service's where nobody serves it.
        app.carAudio.setSource(evo::CarPlaySource::owner, &app.carPlaySource);
        if (phoneAudio && app.carAudio.start(evo::ServiceApp::audioLoss, &app)) {
            const aa::CarPlayActivation carPlay = readCarPlayActivation();
            const bool unitStartsCarPlay = access(kCarPlayCondition, F_OK) == 0;
            app.carPlaySource.setCarPlay(carPlay, unitStartsCarPlay);
            app.awaitsSound = carPlay == aa::CarPlayActivation::kOff ||
                              (carPlay == aa::CarPlayActivation::kUnknown && unitStartsCarPlay);
            knob.addPeer(&app.carAudio);  // the car's routes for the phone's sound, asked on the same connection
            // The wheel's tracks, while it plays; its thumbwheel too where iDrive has no player for this music.
            knob.setTrackKeys(evo::CarAudio::musicOnRoute, &app.carAudio, carPlay == aa::CarPlayActivation::kOff);
            // What CARPLAY tells iDrive while the music is on its route: which way iDrive skips, and its answers.
            app.carPlaySource.setMusicQuery(evo::CarAudio::musicOnRoute, &app.carAudio);
            app.carPlaySource.setRockerRelease(evo::EvoKnob::rockerRelease, &knob);
            // The phone's track details on iDrive's CarPlay source: the cluster's list and the head-up display.
            app.carPlaySource.showTrackDetails(true);
            knob.addPeer(&app.carPlaySource);
        }
        // The car's engine type, gear, parking brake, odometer, outside temperature and tank for the phone, and its
        // wheel speed where the car's position goes to the phone.
        static_assert(evo::EvoKnob::kMaxPeers >= 4,
                      "the cluster's fields, the sound's routes, CarPlay's source and the vehicle block");
        app.vehicle.readWheelSpeed(evo::carGpsPresent());
        app.vehicle.keepLogs(logsKept);  // the maintenance profile: a line at each change of a reading
        knob.addPeer(&app.vehicle);
        if (!knob.start(input, evo::ServiceApp::knobEvent, &app)) {
            ELOG("Main", "controller unavailable for this run");
        }
    }
    app.markReady();
    pthread_t phones;  // the wireless loop, or the USB one
    if (pthread_create(&phones, nullptr, usb ? evo::ServiceApp::usb : evo::ServiceApp::wireless, &app) != 0) {
        app.server.stop();
        app.session.stop();
        return 1;
    }
    bool failed = false;
    const uint32_t startedMs = evo::monoMs();
    bool paceRunning = false;  // logs kept: the phone's longest silence and the frame gaps, every 10 s of a session
    evo::PictureLoad picture;  // a video on the phone's picture, whose frames wait for their sound at a standstill
    bool stillSeen = false;    // the car standing still, as the last turn saw it
    unsigned inputsSeen = 0;   // ServiceApp::phoneInputs at the last turn
    uint32_t paceMs = 0;
    evo::AdvertisementSchedule advertisement(service ? 60000 : 0);
    while (!quit) {
        if (limitSeconds && evo::monoMs() - startedMs >= limitSeconds * 1000) {
            break;
        }
        const aa::CarLocation fix = gpsFeed.next(carGps, app.vehicle.wheelSpeed());
        app.session.postCarLocation(fix);
        // Nothing known without the controller reader, the compass included: it needs the gear.
        app.session.postCarReadings(heading.apply(fix, gpsFeed.holding(), app.vehicle.readings()));
        if (heading.known() && !headingNoted) {
            headingNoted = true;
            ELOG("GPS", "compass: the car's heading known (its course driving forward, kept while it stands still)");
        }
        const evo::ServiceApp::Turn turn = app.turn(service);
        failed = turn.failed;
        // Inputs reach the phone only while its picture covers the screen; otherwise they stay with iDrive.
        const bool owned = input == evo::INPUT_FORWARD && turn.shown && turn.pictureUp;
        touch.setPictureStarted(turn.pictureStarted);
        touch.setOwned(owned);
        knob.setOwned(owned);
        app.carAudio.screenOwned(owned);
        if (turn.focusMsg && turn.active) {
            app.session.postVideoFocus(turn.focusMsg == 1);
        }
        // One guidance at a time, as iDrive keeps it with CarPlay: while the BMW navigation guides (the arrows' watch),
        // the phone's navigation focus is the car's and iDrive's map key stays with iDrive. A BMW guidance stopped for
        // the phone's ends there too: the key goes back to the phone, as iDrive's goes back to CarPlay's maps.
        const bool bmwGuides = app.kombi.bmwGuiding();
        knob.setMapToIdrive(bmwGuides);
        app.session.postCarGuidance(bmwGuides);
        if (app.kombi.takeBmwKept()) {
            app.session.postCarKeptGuidance();
        }
        app.wifiLink.turn(evo::monoMs(), turn.active);
        if (phoneAudio) {
            // A video's frames come out with their sound, on the phone's clock, while the car stands still: in park,
            // the parking brake on, or its wheels at 0 at a red light (platform/music_clock.hpp,
            // platform/picture_delay.hpp). A map in motion weighs as much, and is shown as it comes. What the picture
            // weighs is counted again when the car stops and when it moves off: a map that scrolled is no video once
            // the car stands still, where it hardly weighs, and a video watched at a red light is one after 3 s.
            if (!turn.active) {
                app.pictureWaits = false;
                picture.reset();
            } else {
                const uint32_t nowMs = evo::monoMs();
                const bool still = app.carStill();  // each turn: the gear, the brake and the wheels change
                if (still != stillSeen) {
                    stillSeen = still;
                    picture.restart(nowMs);
                }
                const unsigned inputs = app.phoneInputs.load();
                if (inputs != inputsSeen) {
                    inputsSeen = inputs;
                    picture.input(nowMs);
                }
                picture.add(nowMs, app.videoBytes.load());
                app.pictureWaits = picture.video() && still;
            }
        }
        if (logsKept) {
            // Wireless or USB: how long the phone went without sending anything. It pings and reports its media
            // every second while it projects, so several seconds here are a link that stalled, whatever the cause.
            // Then the video frames that came right behind the previous one, and how many were held (Wi-Fi only):
            // whether this car gets them in pairs (FrameGap).
            const uint32_t nowMs = evo::monoMs();
            if (!turn.active) {
                paceRunning = false;
            } else if (!paceRunning) {
                paceRunning = true;
                paceMs = nowMs;
                app.session.takeLongestSilenceMs();  // the start of the session is not a silence
                app.video.takeFrameGaps();
            } else if (nowMs - paceMs >= 10000) {
                const evo::FrameGapStats gaps = app.video.takeFrameGaps();
                // With the sound box, the music's acks the car gave before playing it (core/played_acks.hpp), and the
                // times its output ran dry while it played (evo_audio_out.hpp); and whether the phone was told to
                // play on since the last line (music_resume.hpp).
                char music[440] = "";
                if (phoneAudio) {
                    // The music's clock (platform/music_clock.hpp): heard that late of its time, its speed, its latency
                    // and the late messages kept, the silence put in and the sound dropped by the output, its places
                    // moved to the stamps, its jumps and starts; and the frames of a video held for their sound
                    // (platform/picture_delay.hpp).
                    const evo::MusicClockStats c = app.carAudio.clockStats();
                    unsigned silenceMs = 0, silences = 0, droppedMs = 0, drops = 0;
                    app.carAudio.takeTimed(silenceMs, silences, droppedMs, drops);
                    char clock[200] = "clock: the music not stamped";
                    if (c.unusable) {
                        snprintf(clock, sizeof(clock), "clock: the music's stamps unusable");
                    } else if (c.stamped) {
                        snprintf(
                            clock, sizeof(clock),
                            "clock %+d ms %+d ppm, latency %d ms (%u kept late), silence %u ms (%u), dropped %u ms "
                            "(%u), moved %u, jumps %u, starts %u, exact %u",
                            c.errorMs, c.speedPpm, c.latencyMs, c.kept, silenceMs, silences, droppedMs, drops, c.nudges,
                            c.jumps, c.starts, c.exacts);
                    }
                    unsigned held = 0, waiting = 0;
                    uint32_t longestMs = 0;
                    app.pictureDelay.take(held, longestMs, waiting);
                    char late[112] = "";
                    if (picture.video() || held) {
                        snprintf(late, sizeof(late), ", a video%s: %u frame(s) held, %u ms at most%s",
                                 app.pictureWaits.load() || held ? "" : " (the car not standing still)", held,
                                 longestMs,
                                 c.pictures == 1   ? ", on the music's clock"
                                 : c.pictures == 2 ? ", on their own"
                                                   : "");
                    }
                    if (c.floorsKnown) {
                        const size_t at = strlen(late);
                        snprintf(late + at, sizeof(late) - at, "; floors %d ms apart", c.floorsApartMs);
                    }
                    snprintf(music, sizeof(music), "; music: %u acked by force, %u cut(s)%s; %s; picture %u kB/s%s",
                             app.session.takeForcedAcks(), app.carAudio.takeMusicCuts(),
                             app.carAudio.takeResumed() ? ", played on after Bluetooth" : "", clock,
                             picture.lastSecond() / 1000, late);
                }
                ELOG("Session",
                     "in %u s: the phone's longest silence %u ms; video: %u frames, %u within %u ms of the previous "
                     "one, %u held (longest %u ms)%s",
                     (nowMs - paceMs + 500) / 1000, app.session.takeLongestSilenceMs(), gaps.frames, gaps.early,
                     evo::kFrameGapMs, gaps.held, gaps.longestHoldMs, music);
                paceMs = nowMs;
            }
        }
        if (service) {
            // 1: on screen; 2: connected and aside, waiting for the iDrive app's "show" (hmiapp/service_state.hpp).
            control.writeState(turn.active ? "connected" : "connecting", turn.onScreen ? 1 : (turn.asks ? 2 : 0));
        }
        if (failed) {
            break;
        }
        if (guarded && turn.idleForAdvert && advertisement.due(evo::monoMs() - startedMs)) {
            failed = !app.refreshAdvertisementIfIdle(service, alpsReader, instance);
            if (failed) {
                break;
            }
        }
        usleep(100000);
    }
    app.requestStop();
    app.bt.interruptLink();
    pthread_join(phones, nullptr);
    touch.setOwned(false);
    knob.setOwned(false);
    touch.stop();
    knob.stop();        // UDP 30567 back to iDrive, vMOST copies deregistered, before the session goes
    app.pill.stop();    // nothing calls show() any more
    control.stop();     // state file removed: the iDrive app shows "Android Auto" again
    app.server.stop();  // join the accept thread before stopping its last session
    app.session.stop();
    app.pictureDelay.stop();  // before the decoder it feeds
    app.carAudio.stop();      // after the reader gave the car's routes back (knob.stop) and the session posting to it
    app.video.stop();
    app.kombi.stop();
    evo::kombi::closeBmwGuidance();
    app.bt.stop();
    if (input != evo::INPUT_OFF) {
        touch.summary();
        knob.summary();
        app.vehicle.summary();
    }
    bool firstFrame = app.video.firstFrameSeen();
    ELOG("Main",
         "summary: spp_links=%u wpp_reply=%u wifi_accepted=%u tcp_connections=%u usb_connections=%u "
         "h264_frames=%u compositor_frame_callback=%u",
         app.sppLinks, app.wppReply ? 1 : 0, app.wppAccepted ? 1 : 0, app.tcpLinks, app.usbLinks,
         app.videoFrames.load(), firstFrame ? 1 : 0);
    if (!firstFrame && limitSeconds) {
        ELOG("Main", "summary: NO FRAME CALLBACK FROM THE COMPOSITOR; see the steps above");
    }
    return failed ? 1 : (limitSeconds && video && !firstFrame ? 2 : 0);
}
