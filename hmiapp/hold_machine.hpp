// Copyright (c) 2026 Jiraiya43
// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Keeps iDrive on the app's blank state while Android Auto is on screen ("hold"), and decides when it steps aside.
//
// Android Auto is drawn in its own layer above iDrive, but the knob and the keys still act on whatever iDrive shows
// underneath. While Android Auto is on screen, iDrive must therefore sit on state 13, an inert blank state of the app,
// the way native CarPlay holds its own. Event 52 asks for it, event 51 opens the app's menu, event 50 the iDrive main
// menu (hmiapp/EntryAad.xml). What the machine does, case by case:
// - Open row, entry button: "show" and event 52 at once, not at the next status poll.
// - Android Auto comes up by itself (start automatically, phone reconnected, double MEDIA): over our menu, event 52;
//   during a call, event 52 over iDrive's call screen; over one of iDrive's own screens, where event 52 can be refused,
//   our menu first (event 51), whose focus asks for event 52 at once. After the first refused menu, our own popup
//   (below) and event 52 under it; then up to 2 more menu tries a second apart, then event 52 once.
// - A phone connects: the service keeps Android Auto aside and says so (it was told "await" when it started). Our
//   menu is asked for (event 51) once a second; its focus sends "show" and event 52, so iDrive is on our pages
//   before Android Auto shows.
// - iDrive refuses: it performs no focus event of an app while one of its own popups is the topmost one
//   (CFocusEvent::isCurrentlyAllowed in HmiMain3D: the event answers 215 and does nothing else, it is not even
//   counted). Seen on the car, opened but not started: refused for as long as no key was pressed (64 s, until
//   MENU). Nothing tells an app when that ends, and the answer itself is dropped before it reaches the app. So
//   after one refusal the app opens its own empty popup (popupEvent 53, what RHMI gives an app to come to the
//   front: iDrive lets an app's focus event through when the topmost popup is an app's), asks for the blank
//   state under it a second later, closes it and sends "show". Should iDrive refuse even that, Android Auto
//   is on screen without the hold: the touchscreen is the phone's, the knob also reaches the iDrive screen
//   underneath, and our menu is asked for once a second until it opens (event 52 then).
//   Why iDrive refuses at a phone's arrival (measured in a car, G20 on 202111011321, December 2026): iDrive keeps the
//   last app the driver was on and the pages of it he left (its last user mode, CRhmiLUMHandler), and refills that
//   record from the driver's profile at the end of its start-up. While it holds pages of ours from the last drive,
//   what we ask for is hung under them, which are not open, and nothing opens: no answer, no trace. On the reference
//   car a phone's arrival was refused 31 times out of 36 on the Media/Radio list and once out of 24 on the main menu,
//   and the refusals ended only when iDrive moved to one of its own screens. So the third request of a refusal, then
//   one in five, one in thirty past the first minute, asks for one of iDrive's own screens instead of our menu: its
//   main menu (event 50), or its Media/Radio list (event 54) when it shows its main menu already; our menu opened at
//   the next request each time (3 refusals out of 3). Nothing of ours passes while iDrive's message page (Check
//   Control, screen 681) shows. Our popup cannot pass every iDrive popup either: iDrive gives an app's popup activity
//   type 10, 11, 12 or 15 (priority 10 in EntryAad.xml is type 10, CAbstractPopupHmiState::openPopup), and its table
//   (CHmiPopupService::ms_priority) puts none of them above its own types 0, 1, 3, 4, 6 and 13.
// - Shown without the hold, Android Auto steps aside for the camera or park assist: iDrive still refuses our pages
//   when the picture comes back (12 times out of 12 on that car), so our menu is asked for once a second again,
//   without our popup and the other tries. With the blank state shown before them, iDrive gives it the focus back
//   by itself (19 times out of 20).
// - Our own popup is never left open for anything else: closed as soon as the blank state shows or has the focus, our
//   menu has the focus, Android Auto is asked to the front, a call or the camera comes up (opened again once they are
//   gone), and never taken for an iDrive popup over the blank state.
// - A service that did not wait (an older one) shows Android Auto by itself: the same events, then the same
//   asking without the hold.
// - BACK or tilt to our menu: event 52 at once (at most every 300 ms), and at each poll while the menu keeps the focus;
//   at most 8 events 52 until the blank state shows again.
// - Focus given back to the blank state: the hold worked, its tries start over (a focus lost and given back without
//   "visible" used them up for good, and the next BACK left the menu under Android Auto).
// - iDrive popup: the blank state stays visible but loses the focus. Android Auto steps aside for it ("popup 1", then
//   "popup 0" when it closes, hmiapp/popup_peek.hpp), and no event 52 is fired over it however long it stays. The
//   service brings the picture back by itself after kPopupShowMs (platform/peek_timing.hpp) over a popup still open.
// - Driving mode change: iDrive keeps its own display over the blank state. Its focus loss is not fought for 15 s, then
//   event 52 every two polls without focus.
// - Hard key (MENU, MEDIA, NAV, COM, MAP, OPTION): iDrive left the blank state. Confirmed on a second poll within 3 s,
//   Android Auto steps aside ("hide"), the way MENU leaves native CarPlay; the Android Auto entry brings it back.
// - iDrive's FM station page (screen 523) instead, with no key left to iDrive in the last 6 s (the service's file):
//   iDrive raised it by itself, the tuner following the station to another frequency (#138, X1 F48 once moving, up to
//   about 20 times a drive). Event 52 at the first poll, no step aside; at most 4 times in 10 s, past that the hard
//   key step aside above. The same for its Media/Radio list (screen 20): iDrive opens it by itself 10 to 20 ms
//   after the car grants CarPlay's music route, 0x315 (platform/car_audio.hpp), 3 times out of 3 on an F20 when another
//   source or none was playing. That route only exists with the "Android Auto sound" box ticked: without it, the list
//   is a screen like any other. Only those screens, seen in a car's log: any other iDrive screen without a key (a
//   warning, BMW navigation) still makes Android Auto step aside.
// - MEDIA over the blank state: iDrive opens its short list of audio sources (screen 2026: FM, Bluetooth audio...) as a
//   popup, and the blank state stays visible under it, so no "left the blank state" comes. MEDIA is Android Auto's
//   there: the picture stays, our own popup is opened over that list as soon as the blank state loses the focus, event
//   52 asked under it a second later and our popup closed. Should iDrive's list still be there kSourceListS later, it
//   is a popup like any other: Android Auto steps aside, so that the knob never drives a list the driver does not see.
//   Tried in a car (F20), our popup then opened at the next poll.
// - NAV, MEDIA or COM opened an Android Auto app, or BACK / tilt left went to it (the service wrote its app key file
//   within the last 2 s): iDrive switched to its own screen underneath, or went back to the one NAV / MEDIA / COM
//   opened, event 52 at once so the knob does not act on that hidden screen.
// - Android Auto steps aside by itself (exit icon, signal lost) over the blank state: event 50 (iDrive main menu), or
//   event 51 when OPTION opened iDrive's option panel over it. Nothing in reverse or after a hard key.
// - iDrive ignores that event 51 for as long as its option panel is open (seen on a MINI F54, the same software as the
//   BMWs, #137): BACK, tilt left or a touch at the left edge then close the panel and give the focus back to the blank
//   state, with nothing on it. Android Auto is asked to the front at that moment ("show"), as when iDrive goes back to
//   the blank state by itself; event 51 instead if the session is gone meanwhile. Our menu taking the focus (event 51
//   performed) or a choice in the panel (the blank state hidden) cancels it. Not during a call or in reverse.
// - Open row, but Android Auto never came up (session dropped): after 3 s on the blank state, event 51 (menu back).
// - iDrive back on the blank state by itself while Android Auto is minimized (BACK walks its history): "show", like
//   CarPlay.
// - Reverse gear: the camera wins. No popup peek, no "show", no hard key step aside, no app key hold, no event 52
//   for a lost focus. After reverse, keep the picture aside until our app regains focus or the driver chooses
//   Android Auto, with a timeout.
// - Park assist (sensors.PDCStatus 1, also opened by its button without reverse): the same, the service told
//   "pdc 1" hides the picture, "pdc 0" when it ends brings it back. It stays on a while after reverse: the
//   driver choosing Android Auto meanwhile (Open row, entry button) keeps it until park assist changes (#26). So
//   does its view closing out of reverse (BACK, or by itself): iDrive gives the focus back to the blank state (#88).
//   Park assist ending out of reverse ends the wait after reverse too: the gear held back goes at once (#393).
// - Phone call: iDrive raises its call screen (508, "Active calls") as a popup over the blank state, under Android
//   Auto's picture: the knob then drives both, and a press meant for Android Auto hung up (F20, 4 presses out of 4,
//   the call over 1.8 s later). Our own popup is opened over it as soon as the blank state loses the focus: iDrive's
//   popup table (CHmiPopupService::ms_priority) closes a popup of type 8, the call screen's, when one of type 10,
//   ours, opens (CHmiStateTreeNodePopupRoot::addChild). The call itself goes on. Event 52 under our popup, then it is
//   closed. Should iDrive's call screen still be there kSourceListS later, or come more than kCallBacksMax times in one
//   call, Android Auto steps aside for it, as for any popup. The same at once when a key was left to iDrive in the last
//   6 s: COM, the driver asked for that screen. Closing it was tried in a car (F20), these limits on PC only.
//   iDrive's other screens during a call are not fought; when the call ends, event 52 within 10 s.
// - Service (re)started, or phone connected: it is told the call, the gear and park assist again (started in
//   reverse, Android Auto would come up over the camera).
// - Android Auto's picture on top (pictureOnTop): the service says it is on screen (the reverse gear and park assist
//   already left out) and the machine does not keep it aside for an iDrive popup. The service shows its picture by
//   the same messages (platform/service_app.cpp, Turn::shown), and on the units that share the touchscreen's port it
//   gives the port back to iDrive when it does not (platform/main.cpp). On the units that keep the port, the app
//   switches iDrive's touch with it (hmiapp/idrive_touch.hpp): HoldIo::pictureBack comes before every message that may
//   bring the picture back ("show", "popup 0", the gear out of reverse, "pdc 0"), and before the service's limit for a
//   popup, so that iDrive's touch is off before the picture shows.
//
// Pure: no BMW call, no file, no clock. Events and the time come in; iDrive events, control messages and log lines go
// out through HoldIo. Every time is in seconds since the head unit started (hmiapp/mono_clock.hpp), never the date:
// the car sets its date from the GPS, which would stretch or cut the delays below. Single-threaded (the app thread).
// tests/test_hold_machine.cpp.
#ifndef ENTRY_AAD_HMIAPP_HOLD_MACHINE_HPP
#define ENTRY_AAD_HMIAPP_HOLD_MACHINE_HPP

#include <stdint.h>

#include "../platform/peek_timing.hpp"
#include "popup_peek.hpp"
#include "service_state.hpp"

namespace evo {
namespace app {

const int kReverseGear = 2;      // driving.gear
const int kGearUnknown = -1000;  // no driving.gear value received yet
const int kParkAssistOn = 1;     // sensors.PDCStatus
const int kPdcUnknown = -1000;   // no sensors.PDCStatus value received yet
const int kScreenUnknown = -1;   // hmi.graphicalContext: no screen since the blank state last showed
const int kMainMenuScreen = 3;   // hmi.graphicalContext: iDrive's main menu
// The requests of a refusal made for one of iDrive's own screens instead of our menu (see the top of this file): the
// kNativeAskFirst-th, then one in kNativeAskOften for the next kNativeAskEarly requests, one in kNativeAskSeldom past
// them (iDrive's start-up may not be over at the first; its message page lets nothing through while it shows).
const int kNativeAskFirst = 3, kNativeAskOften = 5, kNativeAskEarly = 60, kNativeAskSeldom = 30;
// hmi.graphicalContext visibleContext of iDrive's FM station page (LT_Button_Ent_Radio_StationEntry), the one iDrive
// raises by itself when the tuner follows the station (#138, X1 F48; the same number on NBT Evo). Its saved stations
// page (1325 on NBT Evo) has not been seen on EntryNav2.
const int kRadioStationScreen = 523;
const int kMediaListScreen = 20;     // iDrive's Media/Radio list, raised by itself when the music route is built
const int kCallScreen = 508;         // iDrive's call screen, a popup (CActiveCallsPopupActivity): hang up, mute...
const int kSourceListScreen = 2026;  // the short list of audio sources the MEDIA key opens over a media screen (F20)

// What the machine does and reads: the app (iDrive, the service's control port, files, app.log), a recorder in tests.
class HoldIo {
public:
    virtual void triggerEvent(unsigned event) = 0;  // a focusEvent of EntryAad.xml: 50, 51, 52 or 54
    virtual void ownPopup(bool open) = 0;           // the app's empty popup (popupEvent 53)
    virtual void send(const char* message) = 0;     // a control message to the service ("show", "hide", ...)
    virtual void log(const char* line) = 0;         // one line of the app's log
    // Read only when a decision needs them, at that moment: the service's state (reading it may ask its control port),
    // and the app key file the service writes when NAV / MEDIA / COM opened an Android Auto app, or BACK / tilt left
    // went to it.
    virtual ServiceState readService() = 0;
    // How long ago the file was written, from its date: negative when the car's date moved back since, an age the
    // machine then takes as unknown, not recent. False: no app key file.
    virtual bool appKeyAge(long* seconds) = 0;
    virtual void removeAppKey() = 0;
    virtual bool hardKeyAge(long* seconds) = 0;  // the same for the file of the last key left to iDrive
    virtual bool phoneAudioOn() = 0;             // the menu's "Android Auto sound" box is ticked
    // Android Auto's picture may come back on screen: told just before the message that can bring it back, and only
    // when nothing the machine knows of keeps it aside (pictureKeptAside).
    virtual void pictureBack() = 0;

protected:
    // Never deleted through this interface: no virtual destructor, so the app's instance has nothing to run at exit
    // inside HmiMain3D.
    ~HoldIo() = default;
};

class HoldMachine {
public:
    static const int kMaxHoldTries = 8;      // events 52 until the blank state shows again
    static const int kMenuRouteTries = 3;    // events 51 to reach it through our menu
    static const int kDriveModeQuietS = 15;  // after a driving mode change, its display's focus loss is not fought
    static const int kAppKeyS = 2;           // an app key file this recent means NAV / MEDIA / COM was just pressed
    static const int kCallEndS = 10;         // a call that ended this recently takes iDrive back to the blank state
    static const int kCameraWaitS = 15;      // fall back if iDrive never restores focus to our blank state
    static const int kRefusedGraceS = 3;     // a picture back this soon after the camera comes back from the camera
    static const long kMenuRefireMs = 300;   // our menu's focus fires event 52 at most this often
    static const int kHardKeyS = 6;          // a key left to iDrive this recently explains the screen iDrive opens
    static const int kRadioBacksMax = 4;     // those screens won back per window; past that, the hard key step aside
    static const int kRadioWindowS = 10;
    static const int kCallBacksMax = 4;  // iDrive's call screen closed per call; past that, Android Auto steps aside
    static const int kSourceListS = 2;   // iDrive's list or call screen still there this long after event 52: aside
    // An iDrive popup still open this long: the service is about to bring the picture back over it (kPopupShowMs),
    // and the machine no longer keeps it aside. A few seconds early, polls being a second apart at best.
    static const int kPopupAsideS = static_cast<int>(kPopupShowMs / 1000) - 5;

    explicit HoldMachine(HoldIo& io);

    // ---- the car (CDS properties) ----
    void callChanged(bool inCall, long now);  // after each update of either phone line
    // True if the caller should forward the gear now; otherwise the hold sends it when the camera lets go.
    bool gearChanged(int gear, long now);
    void pdcChanged(int status);      // sensors.PDCStatus
    void driveModeChanged(long now);  // a real change between two valid driving modes
    void screenChanged(int screen);   // hmi.graphicalContext visibleContext, the iDrive screen shown

    // ---- the app's own requests ----
    void showAndHold(const char* why, long now);  // Open row, entry button: Android Auto to the front, blank at once
    void requestShow();  // Android Auto to the front; the overlay that follows is new and held at the next poll

    // ---- iDrive's focus on the app's states ----
    void aaFocus(bool focused, long now);                                   // the blank state
    void aaVisible(bool visible, long now);                                 // the blank state
    void menuFocus(unsigned state, bool focused, long now, int64_t nowMs);  // the menu or Help; nowMs: milliseconds

    // ---- the status poll, every second, with the service's state just read ----
    // First: tells a (re)started service, or one whose phone just connected, the call and the gear.
    void tellService(const ServiceState& service);
    // Then, once the menu rows are up to date: the hold itself.
    void poll(const ServiceState& service, long now);

    bool holding() const { return holding_; }
    // The blank state is shown: iDrive gives the focus to one of our states at a time, the last one to take it wins,
    // so a notification that never came for the other one cannot leave a stale flag behind.
    bool blankShown() const { return aaVisible_ && !menuFocused_; }
    bool popupPeek() const { return popup_.active(); }
    // Park assist shows its view, and the driver has not chosen Android Auto over it.
    bool parkAssistOwns() const { return pdc_ == kParkAssistOn && !parkDismissed_; }
    // The reverse camera or the park assist view is up: nothing is done over it.
    bool cameraWins() const { return gear_ == kReverseGear || gearPending_ || parkAssistOwns(); }
    // Android Auto's picture is aside for an iDrive popup over the blank state ("popup 1" sent), until "popup 0" or
    // kPopupAsideS.
    bool popupAside() const { return popup_.active() && !popupLapsed_; }
    // The service was told to keep Android Auto's picture aside for one of iDrive's screens over the blank state: the
    // camera or park assist's view ("gear 2", "pdc 1"), or a popup ("popup 1").
    bool pictureKeptAside() const { return cameraWins() || popupAside(); }
    // Android Auto's picture covers the screen as far as the app knows: the service says it is on screen (its state
    // just read) and nothing above keeps it aside.
    bool pictureOnTop(const ServiceState& service) const { return service.onScreen() && !pictureKeptAside(); }

private:
    void fireHold(const char* why, long now);
    void holdViaMenu(const char* why, long now);
    void openOwnPopup(const char* why);
    void askUnderOwnPopup(long now);
    void closeOwnPopup();
    void dropOwnPopup();
    bool appKeyRecent();
    bool keepForAppKey(const char* why, long now);
    bool hardKeyRecent(const char* what, bool log);
    bool winBackRaisedScreen(long now);
    // iDrive still shows it as far as the app knows: no other screen reported since. Unknown (the blank state showed
    // under it, without the focus) counts as still there.
    bool stillShows(int screen) const { return screen_ == screen || screen_ == kScreenUnknown; }
    bool listCovers() const;
    bool openOverSourceList(long now);
    bool closeSourceList(bool overlay, long now);
    bool callCovers() const;
    void openOverCallScreen(long now);
    void keepCallScreen();
    bool closeCallScreen(bool overlay, long now);
    void backFromOptionPanel();
    void flushGear(const char* why);
    void leaveParkAssist(const char* why);
    void updatePopupPeek(bool covered, bool overlay, long now);
    void letPictureBack();
    void beginWait(long now);
    void askWithoutHold(long now);
    void bringIdrive(const ServiceState& service, long now);
    void say(const char* fmt, ...) __attribute__((format(printf, 2, 3)));

    HoldIo& io_;
    PopupPeek popup_;
    long popupSince_;   // when "popup 1" was sent
    bool popupLapsed_;  // that popup is still open after kPopupAsideS

    // iDrive's focus
    bool menuFocused_;  // our menu (state 10) or its Help page (12) has the focus
    bool aaVisible_;    // the blank state is visible
    bool aaFocused_;    // the blank state has the focus

    // The hold
    bool holding_;        // Android Auto is (or is coming) on screen: iDrive is kept on the blank state
    bool hideSent_;       // the service was asked to step aside (hard key, or iDrive never showed the blank state)
    bool aaSeen_;         // the blank state was seen since the last event 51 or 52
    bool holdGaveUp_;     // Android Auto stepped aside because iDrive never showed the blank state
    bool prevOverlay_;    // Android Auto was on screen at the previous poll
    long holdTime_;       // last event 51 or 52
    long holdShownAt_;    // when showAndHold asked for the blank state before Android Auto confirmed
    int holdTries_;       // events 52 since the blank state last showed
    int menuRouteTries_;  // events 51 since the blank state last showed
    bool popupTried_;     // our own popup was opened for it since the blank state last showed
    int unfocusedPolls_;  // polls with the blank state shown but unfocused
    long leftSeen_;       // first poll that saw iDrive away from the blank state (hard key), 0: none
    int64_t menuHoldMs_;  // last event 52 fired by our menu's focus
    bool optionPanel_;    // Android Auto stepped aside for iDrive's option panel: its event 51 may have been ignored

    // Android Auto aside until iDrive opens our menu
    bool waiting_;
    bool unheld_;      // Android Auto is shown although iDrive refused our pages: they are still asked for
    bool popupOpen_;   // our own popup is open, for the blank state to be asked for under it
    bool underPopup_;  // the blank state was asked for under it: no popup peek until it gets the focus
    long waitSince_;   // when the wait began (a call or the reverse gear start it again)
    long askedAt_;     // last event 51 fired for it, 0: none yet
    int asks_;         // events 51 fired for it
    int nativeAsks_;   // ... of them, events for one of iDrive's own screens instead (50 or 54)
    // iDrive was refusing our pages when Android Auto stepped aside for the camera or park assist: the last poll that
    // saw them on, 0: it was not
    long refusedAside_;

    // The car
    bool inCall_;
    long callEnd_;  // when the last call ended, 0: handled
    int gear_;
    bool reverseHeld_;  // the reverse camera interrupted Android Auto
    bool gearPending_;  // the service still sees reverse until the camera lets go
    long gearPendingSince_;
    int pdc_;             // sensors.PDCStatus, kPdcUnknown before the first value
    bool parkDismissed_;  // the driver chose Android Auto during this park assist
    long driveModeAt_;    // last driving mode change, 0: none
    int screen_;          // iDrive screen reported since the blank state last showed, kScreenUnknown: none
    int radioBacks_;      // screens iDrive raised by itself won back since radioSince_
    long radioSince_;     // first of them in the current window, 0: none
    // iDrive's list of sources over the blank state (closeSourceList): untouched, our popup opened over it, event 52
    // asked under our popup.
    enum SourceList { kListNone, kListCovered, kListAsked };
    SourceList sourceList_;
    long sourceListAt_;  // when that step was taken
    // iDrive's call screen under Android Auto (closeCallScreen): untouched, our popup opened over it, event 52 asked
    // under our popup, or left on top with Android Auto aside.
    enum CallScreen { kCallNone, kCallCovered, kCallAsked, kCallKept };
    CallScreen callScreen_;
    long callScreenAt_;     // when that step was taken
    int callBacks_;         // times it was closed during this call
    bool callScreenAgain_;  // 508 reported again while our popup was open or event 52 was asked under it

    // The service, as told about the car
    int servicePid_;
    char prevState_[24];
};

}  // namespace app
}  // namespace evo

#endif
