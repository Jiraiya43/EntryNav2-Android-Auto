// Copyright (c) 2026 Jiraiya43
// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The Assistant's microphone processed by the car (experimental, contract::kAssistantCarMic): echo cancellation and
// noise reduction from the car's own speech service, asked for the way BMW's CarPlay asks for Siri's.
//
// What the copy of the car's system shows (docs/MAINTENANCE.md, "Assistant microphone processed by the car"):
// - micin (/usr/local/bin/micin) serves SUP_ENT_MICROPHONE, MOST block 0xF9 instance 0x09 (CARPLAY's proxy is built
//   for instance 9), function 0x200 AUDIO_CTRL: StartResultAck [handle u16][type u8][ctrl u8][rate u8][channels u8]
//   [resolution u8], 7 bytes exactly, type 0 to 6, ctrl 0 stop, 1 start (2 and 3 pause and resume its uplink). It
//   checks nothing of the sender: its answer, ResultAck [handle][type][ctrl], goes back to whoever asked, ctrl 0xFF
//   when the scenario did not open.
// - Its table of scenarios (micin 0x39bd8, 7 entries): type 0 Handsfree_BT, 1 Handsfree_Siri (both through the
//   car's Bluetooth), 2 Handsfree_VoIP, 3 AmxServerRecognition (no mode of that name in the speech service's
//   natp.cfg), 4, 5 and 6 CarPlay's call, Siri and FaceTime. micin hands the scenario to the speech service (natp,
//   localhost:6010), which processes the car's microphone (echo cancellation against a reference channel, noise
//   reduction) and, for types 2 and 4 to 6, writes the result to the ALSA loopback stub_voip; its ALSA layer
//   (libintermediate_component.so, pseudo_voip_out) does so at 16 kHz mono 16 bits for type 2, at 44.1 kHz for
//   CarPlay's. pcm.proxy_voip_in, the loopback's other end, is fixed at 16 kHz mono 16 bits, Android Auto's
//   microphone format: type 2 fits it, and does not claim to be CarPlay.
// - A start while any scenario is open does nothing and still answers yes; a stop closes the open scenario only when
//   its type is the one named. A phone call through the car's Bluetooth opens its own (type 0, or 1 for the phone's
//   voice control) from btmtel's SUP_ENT_TELEPHONE DOWNLINK, block 0xF9 instance 0x06 function 0x200, Status
//   [id][on], type id - 1, rate 0x10, mono, 16 bits: while ours is open, that call would get no scenario at all.
//
// So, at each request of the phone's microphone (EvoMic's thread), nothing is asked during a call (iDrive's call
// status, or a DOWNLINK on), while CarPlay's routes are listed by the car's ConnectionMaster (an iPhone on CarPlay:
// its media, call, ring, Siri or Maps routes 0x315 to 0x31A, ours of the sound box aside), or after micin refused,
// did not answer within kAnswerMs, or gave no sound (EvoMic says so in release()): those keep mic1 until Android
// Auto restarts. Otherwise type 2 is started with the parameters micin itself uses for a downlink (rate 0x10, mono,
// 16 bits) and stopped when the microphone closes, and at once when a call begins. A DOWNLINK on seen while ours may
// have been open is answered, once ours is stopped, by the start micin then skipped (that call's type, same
// parameters): the call gets its scenario as if nothing had been asked; a start that comes after the call's own
// does nothing. A scenario of ours left by an earlier run (the service killed in a request) is stopped once at the
// start, when the loopback was free, no call is in progress and btmtel says no downlink is on.
//
// The messages go through the iDrive controller reader's vMOST connection (VmostPeer, as car_audio.hpp), on its
// thread; EvoMic's thread only sets what is wanted and reads the answer, under this object's lock, which calls nothing
// else while held. With the maintenance profile (keepLogs) each step is logged ([CarMic] lines); otherwise nothing:
// EvoMic writes one line per microphone session.
#ifndef ENTRY_AAD_PLATFORM_CAR_MIC_HPP
#define ENTRY_AAD_PLATFORM_CAR_MIC_HPP

#include <pthread.h>
#include <stddef.h>
#include <stdint.h>

#include <string>
#include <vector>

#include "vmost_client.hpp"

namespace evo {
namespace carmic {

const uint8_t kBlock = 0xF9;          // SUP_ENT_MICROPHONE and SUP_ENT_TELEPHONE share it
const uint8_t kMicInstance = 0x09;    // micin
const uint8_t kPhoneInstance = 0x06;  // btmtel
const uint16_t kAudioCtrlFkt = 0x200, kDownlinkFkt = 0x200;
const uint8_t kVoipType = 2;                      // Handsfree_VoIP: 16 kHz, out on the loopback
const uint8_t kStop = 0, kStart = 1;              // AUDIO_CTRL's ctrl
const uint8_t kRefusedCtrl = 0xFF;                // micin's answer when the scenario did not open
const uint8_t kRate = 0x10, kMono = 1, kS16 = 2;  // what micin passes for a downlink (and when none is given)
const uint8_t kDownlinkIds = 4;                   // DOWNLINK's id: 1 to 4, type id - 1; 0 none
// Our handles: CARPLAY's are 0xC3nn, sound through Android Auto's 0xEAnn.
const uint16_t kHandleBase = 0xEB00;

const uint32_t kTableAnswerMs = 500;  // the ConnectionMaster's table, read before each start
const uint32_t kAnswerMs = 1000;      // micin's answer to a start
const uint32_t kResendMs = 200;       // a request vmostd did not take is sent again after this
// After our stop is sent: a DOWNLINK on seen until its answer, or for this long, may have been skipped by micin.
const uint32_t kStopWindowMs = 2000;

// The ALSA capture that carries the processed microphone (/etc/asound.conf: plug on the loopback, 16 kHz S16 mono).
const char kProcessedPcm[] = "proxy_voip_in";

// What a request of the session came to.
enum Answer { kWaiting, kGranted, kRefused };

// A message for the car: a read (Get) or an AUDIO_CTRL request.
struct Request {
    uint8_t fblock, inst;
    uint16_t fkt;
    uint32_t op;
    uint8_t data[7];
    uint16_t len;
    int kind;  // what it is, for CarMic::notSent and the notes
};

}  // namespace carmic

class CarMic : public VmostPeer {
public:
    // CarPlay's routes as the sound box sees them (CarAudio::carPlayRoutes): which of 0x315..0x31A are ours it knows.
    enum Routes { kRoutesUnknown, kRoutesFree, kRoutesCarPlay };
    using RoutesQuery = Routes (*)(void* user);

    CarMic();
    ~CarMic();
    // Before the reader starts. The maintenance profile: each step logged.
    void keepLogs(bool on);
    // With the sound box running: its view of the ConnectionMaster's table, instead of a reading of our own.
    void useRoutesOf(RoutesQuery query, void* user);
    // iDrive's call status (ServiceApp's "call" command), any thread.
    void callChanged(bool inCall);

    // ---- the microphone's thread (EvoMic) ----
    // When the microphone starts, kProcessedPcm opened and closed fine: no one else uses the loopback, a scenario of
    // ours left by an earlier run may be stopped.
    void leftoverCheck();
    // A new request of the phone's microphone: may the processed microphone be asked for? Otherwise why, a whole
    // sentence for the session's line.
    bool mayAsk(const char*& why);
    // Ask for it: the table first, then the start, from the reader's next turn.
    void ask(uint32_t nowMs);
    // Where the request is; why, when refused (for this session, or until Android Auto restarts).
    carmic::Answer answer(const char*& why);
    // Taken back since it was granted (a call began, CarPlay's routes came, the link was lost): mic1 now, why.
    bool lost(const char*& why);
    // The session is done with it: stopped if it was started. failure, when the processed microphone failed (no
    // sound): kept off until Android Auto restarts, for that reason.
    void release(const char* failure, uint32_t nowMs);
    // Our stop is still to be sent or answered: micin's speech service may hold the car's capture until it is.
    bool givingBack() const;

    // ---- VmostPeer (the controller reader's thread) ----
    bool wants(const VmostMsgView& m) const override;
    void onMessage(const VmostMsgView& m) override;
    int dueInMs(uint32_t nowMs) const override;
    void tick(uint32_t nowMs, VmostPort& port) override;
    void finish(VmostPort& port) override;
    void connectionLost() override;

private:
    enum Phase { kIdle, kTable, kReady, kSent, kHeld, kDenied };
    enum Kind { kKindStart, kKindStop, kKindRepair, kKindLeftover, kKindTableGet, kKindDownlinkGet };

    // Under mu_.
    // The time and the car's state move the request on; routes, the sound box's, when looked is true.
    void advance(uint32_t nowMs, bool looked, Routes routes);
    bool pick(carmic::Request& r) const;  // what is to be sent, the most urgent first
    void sent(const carmic::Request& r, uint32_t nowMs);
    void notSent(const carmic::Request& r, uint32_t nowMs);
    void control(carmic::Request& r, uint8_t type, uint8_t ctrl) const;
    bool sessionOpen() const { return phase_ == kSent || phase_ == kHeld; }
    void refuse(const char* why, bool forRun);
    void takeBack(const char* why);  // the request's scenario stopped now: mic1 for the rest
    void downlink(uint8_t id, bool on);
    void table(const uint8_t* data, size_t len);
    void note(const char* fmt, ...) __attribute__((format(printf, 2, 3)));
    // Without mu_.
    void beginLink(VmostPort& port);
    void sendAll(uint32_t nowMs, VmostPort& port, bool closing);
    void logNotes();

    mutable pthread_mutex_t mu_;
    bool details_;
    RoutesQuery query_;
    void* queryUser_;
    // The link (reader's thread, read by the others under mu_).
    bool begun_, linkUp_, closing_;
    bool micShadow_, phoneShadow_, tableShadow_;
    // The car's state.
    bool inCall_;
    bool downlinkKnown_, downlinkOn_;
    uint8_t downlinkId_;
    bool tableKnown_, carPlayListed_;  // our own reading (without the sound box)
    bool tableDue_, tableAsked_;
    uint32_t tableAskedAt_;
    bool downlinkGetDue_;
    // The session.
    Phase phase_;
    const char* why_;
    bool lost_;
    bool off_;
    const char* offWhy_;
    uint32_t askedAt_, sentAt_;
    uint16_t startHandle_;
    // Requests and what micin may hold.
    uint16_t counter_;
    bool stopDue_;
    uint32_t sendAfter_;  // vmostd refused a request: nothing before this
    // A start of ours went out and no answer to a stop since (nor kStopWindowMs after it): micin may hold ours.
    bool mayBeOpen_;
    bool stopSent_;  // a stop went out since the last start
    uint32_t stopSentAt_;
    uint16_t stopHandle_;
    int repairType_;  // a downlink's type to start again once ours is stopped, -1 none
    bool leftoverWanted_, leftoverDone_;
    std::vector<std::string> notes_;
};

}  // namespace evo

#endif  // ENTRY_AAD_PLATFORM_CAR_MIC_HPP
