// Copyright (c) 2026 Jiraiya43
// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// iDrive controller, keys and volume (MOST, read through vMOST) to Android Auto.

// Observed on the car: FBlock 0xE5 (the controller) is shadowed by HmiMain3D (instances 03 and 05) and NavStartup
// (01); one pair can be shadowed by dozens of clients. We register as a shadow too (a copy of the controller's Status
// messages): nothing is ever sent to the controller and iDrive keeps receiving everything.
// libvmostclient.so.1 is loaded at run time (platform/vmost_client.hpp) and kept until the process exits.
// Decoding: platform/evo_ccs.hpp (instance 03, functions C46/C47/C4F; older controllers: instance 01, C10/C20).
//
// A shadow registration alone receives no message: vmostd.conf sets EnableFunctionBasedFiltering=true, and vmostd
// only forwards a status message (OpType > 8) to a client once bit (FBlock + low byte of the function) & 0xFF of that
// client's filter is set. vmostd sets that bit, before routing, when the client sends a request (OpType <= 8) on that
// function. So we send a plain read (Get, OpType 1) of C46/C47/C4F to E5.03: no Notification.Set/Clear, no
// controller setting changed; iDrive receives the status reply too.
//
// A car with the older controller (a BMW i3: its only E5 message was E5.01 function C30, let through by the filter
// bit the steering wheel phone button's read had set) never answers those reads, and its C10/C20 status messages
// stayed filtered out. When CCS35up stays silent, the same plain read is sent for C10 and C20 on E5.01
// (aa::CcsProtocol, evo_ccs.hpp); a car that answers on CCS35up is sent nothing more.
//
// The connection is lent to other users (VmostPeer), in the order added: the F-series cluster's guidance fields
// (kombi_most.hpp), with sound through Android Auto the car's audio routes (car_audio.hpp) and CarPlay's source
// (carplay_source.hpp), and the car's wheel speed, engine type and readings for the phone's sensors (car_vehicle.hpp).
// Their messages go to them, they tick on this thread, and they say when they have a call to send, so the wait may be
// shorter.
#ifndef ENTRY_AAD_PLATFORM_EVO_KNOB_HPP
#define ENTRY_AAD_PLATFORM_EVO_KNOB_HPP

#include <pthread.h>
#include <stddef.h>
#include <stdint.h>

#include <atomic>

#include "evo_ccs.hpp"
#include "input_mode.hpp"
#include "thumbwheel.hpp"
#include "track_key_gate.hpp"
#include "vmost_client.hpp"
#include "volume_state.hpp"

namespace evo {

// Controller keys as with CarPlay (configureHardKeys, evo_knob.cpp).
void configureHardKeys(aa::CcsDecoder& d);
// Android Auto keys that open one of its apps (AAK_TEL / AAK_NAVIGATION / AAK_MEDIA).
bool isAppKey(uint32_t keycode);
// Keys sent to Android Auto that iDrive also acts on underneath, Android Auto keeping the screen: the app keys (iDrive
// opens its own navigation, media or phone screen), BACK and tilt left (iDrive walks back its history, to our menu or
// to the screen an app key opened: seen on an F30, Android Auto then stepped aside, #43).
bool keepsAndroidAuto(uint32_t keycode);

// CCS35up PushButtonsState (C47/C4F), one byte per key, as HmiMain3D reads it (CDevCCS35up::pushbuttonsToKeycodeAction
// and getButtonActivity): 0 released, 1 pressed, 2/3 long press, 4 finger resting on the touch-sensitive key (iDrive:
// "not pressed"), 7 no information. The core decoder takes any non-zero byte as a press, so merely touching a key
// fired it (observed on the car). Normalised before the decoder: 1/2/3 -> 1, 0/4 -> 0, any other value -> the key's
// previous normalised value. prev holds that state (n <= 8).
void normalizePushButtons(const uint8_t* in, size_t n, uint8_t* prev, uint8_t* out);

// Steering wheel telephone button, ControlElementsMFL 0x15.02 (libhmil6services CPxyControlElementsMFL::init:
// 0x400 TelephoneButton, 0x401 AudioVolumeButton, 0x511 SearchSwitch1, 0x512 PTTButton1, 0x513 SpecialFunction).
// Status = 1 byte: 0 released, 1 pressed, 3 no information. Returns 1 / 0, or -1 otherwise.
const uint16_t kMflTelephoneFkt = kWheelPhoneFkt;
int decodeTelephoneButton(const VmostMsgView& m);

// Steering wheel track rocker, ControlElementsMFL 0x15.02 fkt 0x511 SearchSwitch1. Status = one byte read in 0..3
// (libhmil6services CPxyControlElementsMFL::CSearchSwitch1::onIncomingMessage): 0 released, 1 down, 2 up, 3 no
// information. Returns that value, or -1 for anything else: iDrive's own read takes 0..3 only (readSvcUByte with a
// maximum of 3), so a byte above 3 skips nothing in iDrive either.
const uint16_t kMflSearchFkt = 0x511;
int decodeSearchSwitch(const VmostMsgView& m);

// The other inputs iDrive's skip service and its steering wheel controller read (HmiMain3D CEntSkipService::init,
// CHmiControlElementsMFLController::init), read once with the track keys only, so that a car whose track buttons are
// not 0x511 shows what they are: on the wheel 0x512 PTTButton1, 0x513 SpecialFunctionButton, 0xC30 RotarySteps and
// 0xC31 RotaryPress (its thumbwheel, and the track buttons of a MINI: thumbwheel.hpp); on the centre console 0x15.0C
// 0xC07 PushButtonSkip, one byte 0..3 as the rocker (CPxyCECenterStack::CPushButtonSkip::onIncomingMessage, same
// maximum of 3), 1 and 2 its two buttons.
const uint16_t kMflOtherFkts[] = {kWheelVoiceFkt, kWheelModeFkt, kWheelStepsFkt, kWheelPressFkt};
const uint16_t kSkipButtonFkt = 0xC07;

// The track rocker as iDrive's skip service reads it (HmiMain3D CEntSkipService::onSearchSwitch1): the track changes
// when the rocker comes back to 0, the way it was pushed (down: the previous track, up: the next); held kLongPressMs,
// iDrive seeks instead (searchDownLong / searchUpLong) and changes no track; a status that says nothing (3) cancels
// the push; a status equal to the last one is ignored. Seeking is not done here: a long push changes nothing.
class TrackRocker {
public:
    static const uint32_t kLongPressMs = 1000;  // iDrive's own long-press timer

    TrackRocker() : last_(0), since_(0), releasedAt_(0), released_(false) {}
    // A status of the rocker (decodeSearchSwitch): the key for the phone, 0 for none.
    uint32_t status(int state, uint32_t nowMs) {
        if (state < 0 || state == last_) {
            return 0;
        }
        const int pushed = last_;
        last_ = state;
        if (state == 1 || state == 2) {
            since_ = nowMs;
            return 0;
        }
        if (state == 0 && (pushed == 1 || pushed == 2)) {
            releasedAt_ = nowMs;
            released_ = true;
            if (nowMs - since_ < kLongPressMs) {
                return pushed == 2 ? aa::AAK_MEDIA_NEXT : aa::AAK_MEDIA_PREVIOUS;
            }
        }
        return 0;
    }
    // When the rocker last came back from a push, short or long: false before the first.
    bool lastRelease(uint32_t* atMs) const {
        if (released_ && atMs) {
            *atMs = releasedAt_;
        }
        return released_;
    }

private:
    int last_;             // the last status, 0 at first
    uint32_t since_;       // when the rocker was pushed
    uint32_t releasedAt_;  // when it last came back from a push
    bool released_;
};

// Volume buttons, as HmiMain3D's CDevVolumeControl reads them (libhmil6services):
//   CECenterStack       MOST 0x15 instance 0x0C fkt 0xC01 AudioVolumeButtonCS, Status: AudioVolume(0..3), Steps
//   ControlElementsMFL  MOST 0x15 instance 0x02 fkt 0x401 AudioVolumeButton,   Status: UWord, AudioVolume, Steps
// AudioVolume 1 / 2 = one direction each (HMI table 03 02 01), 0 and 3 = nothing. Returns 1 for a volume step.
const uint8_t kVolumeFblock = 0x15, kVolumeCsInstance = 0x0C, kVolumeMflInstance = 0x02;
const uint16_t kVolumeCsFkt = 0xC01, kVolumeMflFkt = 0x401;
int decodeVolumeButton(const VmostMsgView& m, unsigned* steps);

// Volume level, read where HmiMain3D's own volume bar reads it: CHmiVolumeIndicatorService watches CPxyAudioMaster
// instance 0, whose init binds fkt 0xC08 (libhmil6services). Array property (volume_state.hpp): Status = PosX, PosY,
// then records of value, min, max, one byte each (e.g. 01 00 LEVEL 00 MAX). Only the front display's record, the
// first one (PosX 0: the whole array, its first record; PosX 1: that record alone).
//
// The AudioMaster refuses a read of it: every service log we have (the F45 of #288 and every other car, at each start,
// 40 s or 18 minutes after the unit woke up alike) shows the Get of record 1 answered three times with error 0x03,
// "FktID not available". Neither the moment, the instance nor the parameters are the cause: iDrive's proxy looks the
// AudioMaster up at exactly 20.00 in the registry (libhmiservices CSvcProxyManager::processCentralRegistry, through
// CSvcFBlockInfoArray::find), and its own CVisibleVolumeIndicator::get writes the same two bytes (writeSvcPosXY). But
// HmiMain3D never calls that get: it subscribes, CVisibleVolumeIndicator::setNotification, and the framework sends
// MOST's Notification.Set (fkt 0x001, SetFunction, this unit's address, 0xC08: CSvcFunctionProxy::sendSetNotification
// -> CPxyBase::CNotification::set), which it expects answered by the property's Status, then one at each change.
// Without a Status 16 s later it sends it again, the wait doubled up to 64 s (CSvcFunctionProxy::
// onNotificationTimeout). The level that came "at the first turn of the knob" was such a Status, sent to this unit for
// iDrive and copied to us once vmostd's filter was open.
//
// So we subscribe the same way, with this unit's address (vmostOwnAddrGet): the AudioMaster already sends 0xC08 to that
// address (iDrive's subscription), so nothing new is asked of it; the Status that answers reaches iDrive too, which
// only refreshes its bar's values with it (CHmiVolumeIndicatorService::onVisibleVolumeIndicatorChange: the bar opens on
// a volume key, not on a Status). vmostd opens our filter for 0xC08 on that Set as it does on a Get. Nothing is ever
// cleared: a Notification.Clear would end iDrive's subscription, the address being the same. Without this unit's
// address, the Get of before, which opens the filter: the level comes at its first change.
const uint8_t kAudioMasterFblock = 0x20, kAudioMasterInstance = 0x00;
const uint16_t kVolumeLevelFkt = 0xC08;
bool decodeVolumeLevel(const VmostMsgView& m, VolumeLevel& out);

// When the volume level is asked for again, as iDrive's proxies send their Notification.Set again (above), kMaxSends
// in all (the read of before, without this unit's address, counts as one): a first wait of kFirstWaitMs, then twice as
// long. A Status of the level ends it. Past the last send without one, the level comes at its first change, as before.
// Knob thread only; monotonic milliseconds, compared across the wrap.
class NotificationRetry {
public:
    static const uint32_t kFirstWaitMs = 16000;
    static const unsigned kMaxSends = 3;

    NotificationRetry() : sends_(0), sentMs_(0), over_(false) {}
    void sent(uint32_t nowMs) {
        ++sends_;
        sentMs_ = nowMs;
    }
    void answered() { over_ = true; }
    bool due(uint32_t nowMs) const {
        return sends_ && !over_ && sends_ < kMaxSends && nowMs - sentMs_ >= kFirstWaitMs << (sends_ - 1);
    }
    unsigned sends() const { return sends_; }
    bool over() const { return over_; }

private:
    unsigned sends_;
    uint32_t sentMs_;
    bool over_;
};

// The audio knob's push button (CECenterStack 0x15.0C, fkt 0xC04 PushButtonAudio, bound by CPxyCECenterStack::init):
// Status = one enum byte, 1 pressed. iDrive mutes or unmutes on the press. Returns 1 for a press.
const uint16_t kAudioButtonFkt = 0xC04;
int decodeAudioButton(const VmostMsgView& m);

class EvoKnob : private VmostPort {
public:
    using Callback = void (*)(const aa::CcsEvent&, void*);
    EvoKnob();
    ~EvoKnob();
    bool start(InputMode mode, Callback cb, void* user);
    // The car's coding, read by the iDrive app (controller_layout.hpp): which key each button is. Before start().
    void setCoding(const aa::ControllerCoding& coding);
    // Another user of the connection (VmostPeer), kMaxPeers at most; false beyond. Before start().
    static const int kMaxPeers = 4;
    bool addPeer(VmostPeer* peer) {
        if (!peer || nPeers_ >= kMaxPeers) {
            return false;
        }
        peers_[nPeers_++] = peer;
        return true;
    }
    void setOwned(bool owned);  // keys are forwarded only while the Android Auto picture shows
    using VolumeCallback = void (*)(unsigned int, void*);
    void setVolumeCallback(VolumeCallback cb, void* user) {
        volCb_ = cb;
        volUser_ = user;
    }
    // vmostd copies us what the AudioMaster tells iDrive about the volume level (its copy accepted): without it no
    // level ever comes. The knob thread only: the volume callback reads it.
    bool levelsCopied() const { return levelRegistered_; }
    // Hard key left to iDrive (keycode 0 after configureHardKeys), on key-down: name = MENU, COM, MEDIA, NAV...
    using HardKeyCallback = void (*)(const char*, void*);
    void setHardKeyCallback(HardKeyCallback cb, void* user) {
        keyCb_ = cb;
        keyUser_ = user;
    }
    // Anything of the controller left to iDrive, hard keys included: a key pressed, a turn, a push or a tilt while the
    // Android Auto picture is not on screen. The driver is then using iDrive's own menus. Called on the vMOST thread.
    using IdriveInputCallback = void (*)(void*);
    void setIdriveInputCallback(IdriveInputCallback cb, void* user) {
        idriveCb_ = cb;
        idriveUser_ = user;
    }
    // A key sent to Android Auto that iDrive also acts on (keepsAndroidAuto: NAV, MEDIA, COM, BACK, tilt left, and the
    // steering wheel phone), on key-down: iDrive switches screens too (it gets every key), so the caller keeps Android
    // Auto up and brings iDrive back.
    void setAppKeyCallback(HardKeyCallback cb, void* user) {
        appKeyCb_ = cb;
        appKeyUser_ = user;
    }
    // The wheel's track rocker for the phone's music, while `playing` says the car plays it (sound through Android
    // Auto: then iDrive's own skip goes to CarPlay's source, which has no phone). Not set, or false: the rocker stays
    // with iDrive (Bluetooth audio: it skips there). Before start(): its status is read only then.
    // thumbwheel: the wheel's thumbwheel too, on the same terms, where iDrive has no track selection for this music
    // (thumbwheel.hpp). Elsewhere it is only logged: a key sent here as well as iDrive's choice (idriveSkip) would skip
    // twice, or skip before the driver has chosen.
    using TrackKeysQuery = bool (*)(void*);
    void setTrackKeys(TrackKeysQuery playing, void* user, bool thumbwheel = false) {
        trackQuery_ = playing;
        trackUser_ = user;
        thumbwheelOurs_ = thumbwheel;
    }
    // When the wheel's track rocker last came back from a push (TrackRocker::lastRelease), for a peer's log: false
    // before the first. The knob thread only, as the peers' calls are. self: the EvoKnob.
    static bool rockerRelease(void* self, uint32_t* atMs);
    // iDrive's own skip decision ("skip next|prev" from the iDrive app's hook), on the control thread:
    // the next or previous track for the phone on the rocker's terms (input forwarded, the track keys on, the music on
    // the car's route), through the gate both share (track_key_gate.hpp): the same press is never sent twice, and the
    // rocker sends nothing more once this has sent a key.
    void idriveSkip(bool next);
    // The steering wheel's voice key pressed with Android Auto on screen (the app's hook, "voice"), on the
    // control thread: the phone's Assistant, as a press and a release of its key SEARCH, while the input goes to
    // Android Auto and no call runs (the phone's keys are iDrive's then). One line each, capped.
    void voiceKey();
    // Raw MEDIA state even while Android Auto is hidden; 7 cancels a gesture after another input.
    using MediaCallback = void (*)(unsigned, void*);
    void setMediaCallback(MediaCallback cb, void* user) {
        mediaCb_ = cb;
        mediaUser_ = user;
    }
    // Each volume level the car reports (any source: knob, steering wheel, iDrive). Called on the vMOST thread.
    using VolumeLevelCallback = void (*)(const VolumeLevel&, void*);
    void setVolumeLevelCallback(VolumeLevelCallback cb, void* user) {
        levelCb_ = cb;
        levelUser_ = user;
    }
    // The audio knob pressed (iDrive mutes or unmutes). Called on the vMOST thread.
    using AudioButtonCallback = void (*)(void*);
    void setAudioButtonCallback(AudioButtonCallback cb, void* user) {
        audioButtonCb_ = cb;
        audioButtonUser_ = user;
    }
    // During a phone call (iDrive's call screen) COM and the steering wheel phone button stay with iDrive.
    void setPhoneToIdrive(bool v) { phoneToIdrive_ = v; }
    // While the BMW navigation guides, iDrive's map key (MAP on a G controller, NAV on an F one: mapKeySlot) stays with
    // iDrive, as iDrive keeps it from CarPlay then: its map, not the phone's navigation. Any thread.
    void setMapToIdrive(bool v) { mapToIdrive_ = v; }
    void stop();
    void summary() const;
    void onMessage(const VmostMsgView& m);  // called from the vMOST callback, on our thread
    // PC tests only: decoding/forwarding without vmostd (start() is never called).
    void attachForTest(InputMode mode, Callback cb, void* user) {
        mode_ = mode;
        cb_ = cb;
        user_ = user;
    }
    // PC tests only: what the knob thread does each poll turn while the picture is hidden.
    void pollTurnForTest() {
        if (!owned_) {
            releaseHeldKeys("picture gone");
        }
    }
    aa::CcsProtocol::Kind protocol() const { return protocol_.kind(); }

private:
    // VmostPort, for the peer
    int send(VmostMsgOut& m) override;
    int shadow(uint8_t fblock, uint8_t inst, bool on) override;
    int registerBlock(uint8_t fblock, uint8_t inst, bool on) override;
    void pump(int ms) override;
    bool linked() override { return vmost_.linked(); }
    bool canFlush() override { return vmost_.canFlush(); }
    int flush(uint16_t addr, uint8_t fblock, uint8_t inst, uint16_t fkt) override;

    static void* threadMain(void* self);
    void run();
    bool load();
    bool dropped();
    // Reads C10 and C20 on E5.01 once, which opens vmostd's filter for the older controller protocol.
    void readOlderProtocol();
    // Asks the AudioMaster for the volume level as iDrive does (kVolumeLevelFkt above), or reads it as before without
    // this unit's address. One line each time, NotificationRetry::kMaxSends at most.
    void askLevel();
    InputMode mode_;
    Callback cb_;
    void* user_;
    pthread_t thread_;
    bool started_;
    std::atomic<bool> running_, owned_;
    VmostClient vmost_;
    bool connected_;
    int fd_;
    VmostPeer* peers_[kMaxPeers];
    int nPeers_;
    unsigned gets_;
    uint8_t registered_[4];
    int nRegistered_;
    uint8_t volRegistered_[2];
    int nVolRegistered_;
    VolumeCallback volCb_;
    VolumeLevelCallback levelCb_;
    void* levelUser_;
    AudioButtonCallback audioButtonCb_;
    void* audioButtonUser_;
    bool levelRegistered_;
    unsigned levels_;
    NotificationRetry levelAsk_;  // knob thread only
    uint8_t levelAskData_[5];     // the Notification.Set's bytes, until the library took them
    bool levelRefusalLogged_;     // knob thread only
    HardKeyCallback keyCb_;
    void* keyUser_;
    IdriveInputCallback idriveCb_;
    void* idriveUser_;
    void* volUser_;
    HardKeyCallback appKeyCb_;
    void* appKeyUser_;
    MediaCallback mediaCb_;
    void* mediaUser_;
    std::atomic<bool> phoneToIdrive_;
    std::atomic<bool> mapToIdrive_;
    const char* mapKey_;  // the slot name of iDrive's map key on this car's controller (setCoding)
    bool telDown_;
    TrackKeysQuery trackQuery_;
    void* trackUser_;
    bool thumbwheelOurs_;
    TrackRocker rocker_;     // knob thread only
    Thumbwheel thumbwheel_;  // likewise
    // With the track keys only, capped per run: the rocker's statuses, the wheel's errors, its other functions, the
    // keys held back and the centre console's skip buttons. Knob thread only.
    unsigned rockerStatuses_, wheelErrors_, wheelOthers_, rockerUnsent_, skipButtons_;
    bool rockerMuteLogged_;  // knob thread only
    // The track keys' sources (the wheel on this thread, iDrive's decision on the control thread): the gate,
    // and the keys sent to the phone, under gateMu_; mode_, cb_ and user_ set under it too.
    pthread_mutex_t gateMu_;
    TrackKeyGate gate_;
    unsigned idriveSent_, idriveUnsent_;  // the control thread's lines, capped per run
    unsigned voiceLogs_;                  // likewise, for the voice key
    void logWheel(const VmostMsgView& m);
    // Why the wheel's track keys are not the phone's now, nullptr when they are.
    const char* trackKeysOff() const;
    // A track key from the wheel, through the gate; sinceMs: how long ago iDrive's decision sent the same.
    TrackKeyGate::Verdict sendTrackKey(TrackKeyGate::Source source, uint32_t key, const char* what, uint32_t* sinceMs);
    // The other skip inputs' reads (kMflOtherFkts, kSkipButtonFkt), with the track keys only: one line.
    void readOtherSkipInputs();
    uint8_t pushPrev_[8];
    unsigned volumeSteps_;
    aa::CcsDecoder decoder_;
    aa::CcsProtocol protocol_;  // knob thread only
    bool otherProtocolLogged_;
    void observeMedia(const VmostMsgView& m);
    void forwardKey(uint32_t keycode, const char* what);
    // Keys whose press reached Android Auto: their release always follows, even once the picture is gone (camera,
    // popup, driving mode, menu), or the phone would keep them down. Knob thread only.
    void releaseHeldKeys(const char* why);
    bool takeHeld(uint32_t keycode);
    uint32_t held_[16];
    int nHeld_;
    unsigned messages_, e5_, events_, sent_, rawLogged_;
};

}  // namespace evo

#endif
