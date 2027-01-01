// Copyright (c) 2026 Jiraiya43
// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The entry-aad service's state and callbacks: phone session, video, inputs, iDrive app commands, picture peeks.

// platform/main.cpp builds one ServiceApp, wires its callbacks to the components and runs the main loop, which calls
// turn() every 100 ms. Threads: the main loop, the TCP accept thread (connected), the session thread (frames, focus,
// microphone, navigation, ended), the vMOST thread (keys, volume), the control thread (command) and the wireless loop
// or, with a USB cable, the USB loop (usbPhoneReady).
#ifndef ENTRY_AAD_PLATFORM_SERVICE_APP_HPP
#define ENTRY_AAD_PLATFORM_SERVICE_APP_HPP

#include <pthread.h>
#include <stddef.h>
#include <stdint.h>

#include <atomic>
#include <string>

#include "aa_session.hpp"
#include "alps_spp.hpp"
#include "car_audio.hpp"
#include "car_vehicle.hpp"
#include "carplay_source.hpp"
#include "evo_control.hpp"
#include "evo_knob.hpp"
#include "evo_mic.hpp"
#include "evo_pill.hpp"
#include "evo_video.hpp"
#include "kombi_most.hpp"
#include "kombi_nav.hpp"
#include "media_recall.hpp"
#include "peek_timing.hpp"
#include "picture_delay.hpp"
#include "tcp_server.hpp"
#include "usb_loop.hpp"
#include "volume_state.hpp"
#include "wifi_link.hpp"
#include "wireless_loop.hpp"
#include "wireless_setup.hpp"

namespace evo {

class SppSnapshotReader;

class ServiceApp : public WirelessHost, public UsbHost {
public:
    // What one turn of the main loop decided, for the inputs, the iDrive app and the loop itself.
    struct Turn {
        bool failed;          // the wireless or USB loop has ended: the service stops
        bool active;          // an Android Auto session runs
        bool onScreen;        // what the iDrive app is told (peeks included)
        bool asks;            // connected, and aside until the iDrive app says "show" (it is told that too)
        bool shown;           // the picture is on screen, not stepped aside
        bool pictureUp;       // the compositor shows our surface
        bool pictureStarted;  // the first picture has arrived
        int focusMsg;         // 1 tell the phone FOCUSED, 2 NATIVE, 0 nothing (after the inputs took their turn)
        bool idleForAdvert;   // nothing connected or being prepared: the advertisement may be refreshed
    };

    // port: the TCP port told to the phone. quit: the main loop's flag, set by the "quit" command (control thread) and
    // by the signal handler, read by the main loop and the vMOST thread: a lock-free atomic, not a volatile.
    ServiceApp(uint16_t port, bool videoEnabled, std::atomic<int>* quit);
    ~ServiceApp();

    // ---- main loop ----
    void markReady();    // callbacks may now start a projection
    void requestStop();  // the wireless loop and new connections stop
    // Session, focus and peeks into what shows: the video layer, its opacity, the pill. Holds videoMu while
    // LayerManagerControl runs. service: started by the iDrive app (aa-supervisor --service).
    Turn turn(bool service);
    // Registers the Android Auto UUID again on its SPP slot while nothing is connected (refreshAdvertisement). False
    // when that failed and the service must stop.
    bool refreshAdvertisementIfIdle(bool service, SppSnapshotReader& reader, unsigned slot);
    // Car day/night (CDS vehicle.dayNightChangeOver via the iDrive app): 1 day, 2 night, 0 no change, 3 invalid.
    void applyDayNight(int v, const char* src);
    // iDrive's language (CDS vehicle.language via the iDrive app, idrive_language.hpp), for the roundabout exit the
    // cluster's arrows write: from the control thread, or from the file at start (atStart), which never replaces a
    // language the app told since. Logged when it changes, a few times a run.
    static void applyLanguage(int v, bool atStart);

    // ---- callbacks, user = this ----
    static void frame(uint32_t, const uint8_t* data, size_t len, uint64_t pts, void* user);
    // A frame at its time (PictureDelay's sink), on the session thread or on PictureDelay's.
    static void shownFrame(const uint8_t* data, size_t len, uint64_t pts, void* user);
    static void codec(const uint8_t* data, size_t len, void* user);
    static void touchEvent(const aa::TouchEventOut& ev, void* user);
    static void volumeEvent(unsigned steps, void* user);
    static void volumeLevel(const VolumeLevel& level, void* user);
    static void audioButton(void* user);
    static void idriveInput(void* user);  // the driver uses iDrive's own menus (the controller's or the touch thread)
    static void hardKey(const char* name, void* user);
    static void knobEvent(const aa::CcsEvent& ev, void* user);
    static void appKey(const char* name, void* user);
    static void mediaKey(unsigned state, void* user);
    static void command(const ControlCommand& c, void* user);
    static void videoFocus(bool projected, uint32_t reason, void* user);
    static void micRequest(bool open, void* user);
    static void micData(const uint8_t* pcm, size_t len, void* user);
    static void micBusy(void* user);
    static void micCapture(bool open, void* user);
    static void voiceSession(bool on, void* user);
    static void navStatus(uint16_t msgId, const uint8_t* body, size_t len, void* user);
    static void mediaMetadata(const aa::MediaMetadata& m, void* user);  // the session thread: to CarPlay's source
    static bool bmwGuidanceStop(void* user);  // the phone starts guiding while the BMW navigation guides
    static void audioLoss(void* user);        // sound through Android Auto: the car took the sound back (vMOST thread)
    // The same: the phone's music, paused by the switch to it, plays on; paused while the car is muted, then played on.
    static void playMusic(bool play, void* user);
    static void ended(void* user);
    static void connected(int fd, void* user);
    // A session that starts before the car's first answers about the sound has it over Bluetooth to its end: where who
    // serves CarPlay's source is not known yet (awaitsSound), they are waited for, kSoundWaitMs at most.
    static const uint32_t kSoundWaitMs = 5000;
    void awaitSound();
    static void* wireless(void* user);  // thread: runWirelessLoop, then the failure the main loop sees
    static void* usb(void* user);       // thread: runUsbLoop on usbPort, then the same

    // ---- WirelessHost ----
    bool stopRequested() override;
    bool projectionBusy() override;
    void sppLinkOpened() override;
    void prepareAccessPoint() override;
    void handshakeEnded(bool spoke, bool accepted) override;
    unsigned lostSessions() override;

    // ---- UsbHost (stopRequested and projectionBusy are shared) ----
    void usbPhoneReady(int fd) override;

    // ---- components, wired by main() ----
    EvoKnob* knob;  // phone keys during a call; set by main() before the control thread starts
    AlpsSppLink bt;
    EvoVideo video;
    CarAudio
        carAudio;  // sound through Android Auto (the box); declared first: destroyed after the session posting to it
    CarPlaySource carPlaySource;  // CarPlay's source as iDrive sees it (the box), on the controller reader
    CarVehicle vehicle;  // the car's speed and readings (controller reader); destroyed after the session asking it
    aa::AASession session;
    EvoMic mic;                        // car mic for the Assistant (stopped before the session it posts to)
    evo::kombi::MostHud kombiMost;     // F-series cluster over MOST, on the controller reader (destroyed after kombi)
    evo::kombi::OfferTap kombiOffers;  // the KOMBI's announced guidance port (destroyed after kombi)
    evo::kombi::Arrows kombi;          // AA turn-by-turn -> HUD/cluster arrows, SOME/IP 0xB006 to the KOMBI
    aa::TcpServer server;
    aa::ApInfo ap;
    EvoVideoConfig videoConfig;
    uint16_t port;
    std::string usbPort;  // USB mode: the one port to watch, or empty for all; set by main()
    bool videoEnabled;
    // Who serves the sound's source is told within seconds of the start, and phones wait for it (main()).
    bool awaitsSound;

    // ---- state ----
    // mu: state flags only, held briefly (the vMOST, session and control threads take it). videoMu: the picture's
    // LayerManagerControl runs and video restarts, which can last seconds; only the main loop, connected() (always
    // after connectMu) and the session thread that replaces a decoder take it, never while holding mu.
    pthread_mutex_t mu, connectMu, videoMu;
    bool stopping, wirelessDone, focus, ready, tcpPreparing;
    bool reverse;                 // service: reverse gear from the iDrive app hides the picture (camera)
    bool parkAssist;              // service: park assist owns the screen (iDrive app, "pdc 1"): picture hidden
    bool inCall;                  // MEDIA recall never covers iDrive's call screen
    MediaDoublePress mediaPress;  // under mu, fed by the existing vMOST reader
    bool awaitShow;    // service: the iDrive app asked ("await") that a phone that connects waits aside for its "show"
    bool asking;       // service: such a session, not shown yet
    int pendingFocus;  // service: 1 tell the phone FOCUSED, 2 NATIVE (sent from the main loop)
    PeekTiming peek;   // under mu
    VolumeState volume;  // under mu
    EvoPill pill;
    WifiLinkLog wifiLink;  // the Wi-Fi link's quality, logged while a wireless session runs
    unsigned sppLinks, tcpLinks, usbLinks;
    std::atomic<unsigned> videoFrames;  // counted on the session thread without mu
    std::atomic<unsigned> videoBytes;   // the picture's weight (platform/picture_load.hpp), wrapping
    // While the phone's picture is a video and the car stands still (the main loop says so: pictureWaits), its frames
    // wait as long as the music does (platform/picture_delay.hpp). The decoder gave up on a frame handed over late:
    // the session thread replaces it at its next frame, or ends the session (replaceDecoder).
    PictureDelay pictureDelay;
    std::atomic<bool> pictureWaits;
    // The driver's inputs sent to the phone, counted: its screens then move, and are no video (PictureLoad::input).
    std::atomic<unsigned> phoneInputs;
    void phoneInput() {
        ++phoneInputs;
        pictureWaits = false;  // at once, the main loop's turn comes up to 100 ms later
        carAudio.phoneInput();
    }
    std::atomic<bool> decoderStalled;
    bool decoderReplaced;        // in this session, last at decoderReplacedMs; the session thread's
    uint32_t decoderReplacedMs;  // (both set while no session runs otherwise)
    uint32_t blackSinceMs;       // the main loop's: last time a replaced decoder was not waiting for its keyframe
    // In park, the parking brake on, or the wheels at 0 (a red light in drive), as the car's last statuses say
    // (CarVehicle): where a video may be watched. The wheel speed is read only in a car with BMW's GPS (main.cpp:
    // readWheelSpeed); without it, park or the brake. Any thread.
    bool carStill() const;
    bool wppReply, wppAccepted;
    bool projectionOverUsb;  // the last session came over USB (its loss is not the wireless loop's business)
    unsigned lostWireless;   // wireless sessions ended without ByeBye, and connections refused for 802.11n (#203)
    unsigned htRebuilds;     // beacon rebuilds in a row for a phone on 802.11n; under connectMu

private:
    // A phone connection, from the TCP listener or the USB loop: the video is made ready and the session starts.
    void startProjection(int fd, bool overUsb);
    bool replaceDecoder(const uint8_t* data, size_t len, uint64_t pts);
    void showVolume(const VolumeState::Shown& shown);
    // True when the access point's beacon was just rebuilt because a station is on 802.11n: this connection is refused.
    bool phoneMustRejoin();

    std::atomic<int>* quit_;
};

}  // namespace evo

#endif
