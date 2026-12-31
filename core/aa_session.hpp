// Copyright (c) 2026 Jiraiya43
// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Android Auto session on one phone connection: its thread, the channel handlers, and the car input for the phone.
#ifndef ENTRY_AAD_CORE_AA_SESSION_HPP
#define ENTRY_AAD_CORE_AA_SESSION_HPP

#include <pthread.h>
#include <stddef.h>
#include <stdint.h>

#include <atomic>

#include "aa_frame.hpp"
#include "aa_input.hpp"
#include "aa_messages.hpp"
#include "aa_tls.hpp"
#include "car_inbox.hpp"
#include "car_location.hpp"
#include "display_plan.hpp"
#include "keyframe_request.hpp"
#include "media_metadata.hpp"
#include "played_acks.hpp"
#include "sdr_builder.hpp"
#include "track_jump.hpp"

namespace aa {

// Callbacks run on the session thread, except where said: copy what is needed and return, never block.
// The session ended by itself (phone gone, silent, ByeBye); not after stop(). Possibly on the thread calling start().
using SessionEndedCallback = void (*)(void*);
// An H.264 access unit of the main display: media message count, data, phone timestamp.
using VideoFrameCallback = void (*)(uint32_t, const uint8_t*, size_t, uint64_t, void*);
// The H.264 codec configuration (SPS/PPS).
using CodecConfigCallback = void (*)(const uint8_t*, size_t, void*);
// The phone wants the screen (true) or gives it back to the car (false: its "exit to car" icon), and its reason.
using VideoFocusCallback = void (*)(bool, uint32_t, void*);
// The phone opens (Assistant, voice search) or closes the car microphone.
using MicRequestCallback = void (*)(bool, void*);
// The phone's Assistant starts (true) or ends (its voice session): it may open the microphone several times meanwhile.
using VoiceSessionCallback = void (*)(bool, void*);
// Navigation status (channel 10, ids from 0x8000): the message id, then its body.
using NavStatusCallback = void (*)(uint16_t, const uint8_t*, size_t, void*);
// The phone's track details (channel 12, 0x8003: title, artist, album; media_metadata.hpp), when they change: never
// twice the same in a row within a session; each session starts from none.
using MediaMetadataCallback = void (*)(const MediaMetadata&, void*);
// The phone's playback state (channel 12, 0x8001: 1 stopped, 2 playing, 3 paused), when it changes.
using PlaybackStateCallback = void (*)(uint32_t state, void*);
// A monotonic clock in microseconds, read on the session thread (setClock).
using MonotonicClock = uint64_t (*)(void*);
// Sound through Android Auto: what the phone does on one of its audio streams (AudioEvent, aa_protocol.hpp).
using AudioCallback = void (*)(uint8_t channel, AudioEvent event, uint32_t config, const uint8_t* pcm, size_t len,
                               void* user);
// Asked once per session, at its service discovery: true when the car takes the phone's sound itself.
using AudioPathQuery = bool (*)(void*);
// Sound through Android Auto: how much of a channel's sound the car's output was given and took (played, or dropped),
// in bytes, each count wrapping at 2^32, and the bytes a second of its format; false when the channel's messages are
// to be acked as they come.
using AudioTakenQuery = bool (*)(uint8_t channel, uint32_t* given, uint32_t* taken, uint32_t* perSecond, void* user);
// Asked at each service discovery, on the session thread: true and the fuel when the car told which it runs on.
using CarFuelQuery = bool (*)(FuelType* fuel, void* user);
// The phone starts guiding while the car's own navigation guides: true when the car stops its guidance for the phone's
// (asked, not done yet), false when it keeps it. On the session thread; must not block.
using CarGuidanceStop = bool (*)(void* user);

class AASession {
public:
    AASession();
    ~AASession();

    // Takes the socket and starts the session thread; a session still running is ended first, and its ended
    // callback runs. False when the thread could not start: the socket is closed.
    bool start(int client_fd);
    // Ends the session and joins its thread. The ended callback does not run.
    void stop();
    bool isActive() const { return running(); }
    // The longest time the phone sent nothing since the previous call, in milliseconds, and starts over. Any thread.
    // After 2 s of silence the head unit pings the phone, which answers at once: seconds here are a link that stalled.
    uint32_t takeLongestSilenceMs() { return longestSilenceMs_.exchange(0); }
    // Sound through Android Auto: the music's messages acked before the car took them (a second after they came),
    // since the previous call, and starts over. Any thread.
    uint32_t takeForcedAcks() { return forcedAcks_.exchange(0); }
    // The phone ended this session with ByeBye (the user left Android Auto), rather than going silent or breaking the
    // connection. Read by the ended callback; reset by start().
    bool phoneSaidGoodbye() const { return goodbye_.load(); }
    // The car gives the session up, as when the phone is gone (its video decoder stalled): the session ends once the
    // callback that calls this returns, or, called from another thread, with the phone's next message (a silent phone
    // is pinged after 2 s). Its ended callback runs, and phoneSaidGoodbye() stays false.
    void giveUp() { givenUp_ = true; }

    // Set before start().
    void setDisconnectCallback(SessionEndedCallback cb, void* user_data = nullptr);
    void setVideoFrameCallback(VideoFrameCallback cb, void* user_data = nullptr);
    void setCodecConfigCallback(CodecConfigCallback cb, void* user_data = nullptr);
    void setVideoFocusCallback(VideoFocusCallback cb, void* user_data = nullptr);
    void setMicRequestCallback(MicRequestCallback cb, void* user_data = nullptr);
    void setVoiceSessionCallback(VoiceSessionCallback cb, void* user_data = nullptr);
    void setNavStatusCallback(NavStatusCallback cb, void* user_data = nullptr);
    void setMediaMetadataCallback(MediaMetadataCallback cb, void* user_data = nullptr);
    void setPlaybackStateCallback(PlaybackStateCallback cb, void* user_data = nullptr);
    // For the tests, which move time themselves: a clock in place of CLOCK_MONOTONIC for everything the session times
    // (the phone's silence and our pings, the TLS deadline, keyframe requests, the car location's age, the timestamps
    // it sends). While it waits for the phone, the session then looks at it every lookMs instead of once a second.
    void setClock(MonotonicClock clock, void* user_data, int lookMs);
    // Sound through Android Auto. Without a query, or when it says no, the discovery keeps media and guidance on the
    // car's Bluetooth and the phone's audio streams only count; with its yes, the media and guidance sinks are
    // declared and their streams go to the callback. With `taken`, the music's messages are acked as the car plays
    // them (core/played_acks.hpp) instead of as they come, takenLeadMs ahead of what it took (PlayedAcks::leadMs), and
    // the phone is given a wider window for them.
    void setAudioPath(AudioPathQuery query, AudioCallback cb, void* user_data = nullptr,
                      AudioTakenQuery taken = nullptr, uint32_t takenLeadMs = 0);
    void setTouchForwarding(bool on) { inbox_.setTouchForwarding(on); }  // on by default; keys go either way
    // The program's version, announced to the phone as the head unit's software version; kept as given. None by
    // default: "0.0.0".
    void setSoftwareVersion(const char* version) { softwareVersion_ = version; }
    // The panel and the canvas asked of the phone for it (display_plan.hpp). The reference car's by default.
    void setDisplay(const DisplayPlan& display) { display_ = display; }
    // The maker announced to the phone, as iDrive is coded ("MINI"); kept by the caller. Null: "BMW".
    void setCarMake(const char* make) { carMake_ = make; }
    // The video frames the phone may send ahead of our acks (max_unacked of the video channel); kMaxUnacked by
    // default. A phone whose radio slows keeps that many frames waiting in front of its music on the one connection,
    // and encodes the next ones only as these are acked: fewer of them, and the music waits less behind them.
    void setVideoWindow(uint32_t frames) { videoWindow_ = frames; }
    // The driver's side as the car is coded. Left by default.
    void setCodedDriverSide(DriverPosition side) { codedSide_ = side; }
    // The model as the car is coded (its series, "G20"); kept by the caller. Null: "iDrive".
    void setCodedModel(const char* model) { codedModel_ = model; }
    // The id the phone files this car under, this installation's own (platform/vehicle_id.hpp); kept by the caller.
    // Null: the id every installation shared.
    void setVehicleId(const char* id) { vehicleId_ = id; }
    // The fuel as the car says it. Without a query, or when it says nothing: petrol.
    void setCarFuel(CarFuelQuery query, void* user_data) {
        carFuel_.fn = query;
        carFuel_.user = user_data;
    }
    // One guidance at a time the phone's way, as iDrive stops its own for CarPlay: asked once each time the phone
    // starts guiding (it asks the navigation focus PROJECTED, or its guidance state turns active) while the car's own
    // navigation guides. With the car's yes, the phone gets PROJECTED; without a stop, or with its no, NATIVE as before
    // (postCarGuidance).
    void setCarGuidanceStop(CarGuidanceStop stop, void* user_data) {
        carStop_.fn = stop;
        carStop_.user = user_data;
    }

    // Car input for the phone, from any thread: queued, then sent by the session thread.
    void postTouchEvent(const TouchEventOut& ev);
    void postKeyEvent(uint32_t keycode, bool down);       // Android key codes, as declared on the input channel
    void postRelativeEvent(uint32_t keycode, int delta);  // rotary steps (keycode 65536, ROTARY_CONTROLLER)
    // The car takes (false) or gives back (true) the screen: an unrequested video focus indication.
    void postVideoFocus(bool projected);
    // The decoder lost a video frame, or was replaced (newDecoder) and waits for a keyframe. Any thread; the session
    // asks the phone for one when it may (keyframe_request.hpp).
    void postKeyframeRequest(bool newDecoder = false);
    // The car's day or night, kept across sessions: a NIGHT_MODE event once the phone started that sensor.
    void postNightMode(bool night);
    // The car's own navigation guides (true) or not, kept across sessions: one guidance at a time. While it guides,
    // the phone's navigation focus requests are answered NATIVE, and a phone given the focus in this session is told
    // NATIVE once, unrequested; once it stops, the phone's next request is answered PROJECTED again. Never posted:
    // every request answered PROJECTED. A phone that starts guiding meanwhile may stop it (setCarGuidanceStop).
    void postCarGuidance(bool guiding);
    // The car's own navigation kept guiding through the stops asked for the phone's (setCarGuidanceStop): as when it
    // starts guiding, a phone holding the focus is told NATIVE once, unrequested, and its requests get NATIVE until its
    // guidance ends. Any thread.
    void postCarKeptGuidance();
    // The car's latest fix (monotonic capture time); an invalid one when the car's feed expired.
    void postCarLocation(const CarLocation& location);
    // The car's gear, parking brake, outside temperature, odometer and fuel as they are now (core/car_sensors.hpp),
    // kept across sessions. Each sensor the phone started gets its value on each change, a transient error while the
    // car gives none. The discovery declares those the car gave a value for since the program started.
    void postCarReadings(const CarReadings& readings);
    // Car microphone PCM, 16 kHz mono S16LE: sent while the phone keeps the microphone open, dropped otherwise.
    void postMicData(const uint8_t* pcm, size_t len);
    // Sound through Android Auto: the car took the sound back (another source chosen in iDrive), the phone is told it
    // lost the audio focus and pauses its media. Any thread; nothing is sent in a session that kept Bluetooth.
    void postAudioLoss();

private:
    template <typename Fn>
    struct Callback {
        Fn fn;
        void* user;
        Callback() : fn(nullptr), user(nullptr) {}
    };
    enum Received { kMessage, kNothing, kLost };

    // Lifecycle (aa_session.cpp). Only the session thread closes the socket; start() and stop() shut it down to
    // wake that thread, then join it. socketLock_ keeps that shutdown from racing with the close.
    static void* threadMain(void* self);
    void run();
    bool running() const;
    void setRunning(bool on);
    bool clearRunning();  // the previous value
    void interrupt();
    void closeSocket();
    void finish();
    void resetCounters();
    // The session's clock: setClock's, else CLOCK_MONOTONIC (aa_session.cpp).
    uint64_t nowUs() const;
    uint64_t nowMs() const;

    // The wire (aa_session.cpp).
    bool receiveExactly(uint8_t* to, size_t size);  // also sends the car's input when it is posted
    bool sendExactly(const uint8_t* data, size_t size);
    bool sendFrame(uint8_t channel, uint8_t flags, const uint8_t* payload, size_t size);
    bool sendPlain(uint8_t channel, const Message& message);
    bool sendSealed(uint8_t channel, const Message& message, uint8_t flags = frame::kSealed);
    bool askPhone(uint64_t silentMs);  // our own ping to a silent phone; false: not possible yet
    bool sendPlayedAcks();             // the music's acks due (core/played_acks.hpp); false when a send failed
    void flushPlayedAcks();            // all of them now: the music's stream stops or starts again
    Received receive(uint8_t& channel, Message& wire, Message& plain, Message& message);
    void notePlain(uint8_t channel, const Message& message, bool beforeTls);  // a clear message: logged once

    // Car input (aa_session.cpp).
    void sendCarInput();
    void sendCarFocus(FocusRequest focus);
    bool sendLocation();
    bool sendCarSensors();  // what the car's readings owe the sensors the phone started
    bool sendSensorEvent(uint32_t type);
    bool sendVideoFocus(bool projected, bool unrequested);
    bool sendNavigationFocus(bool projected);
    void onCarGuidance();      // the car's own navigation started or stopped guiding
    void onCarKeptGuidance();  // it kept guiding through the stops asked for the phone's
    // The phone's guidance starts or ends (its focus requests, its guidance state): true when a start just had the car
    // stop its own guidance.
    bool onPhoneGuidance(bool guides);
    void askKeyframe(bool newDecoder);

    // One handler per route (aa_channels.cpp); dispatch() is false when the session must end.
    bool dispatch(uint8_t channel, const Message& message);
    bool onControl(uint16_t id, const Message& message);
    void onVersion(const Message& message);
    bool onTlsHandshake(const Message& message);
    void onDiscovery();
    void onAudioFocus(const Message& message);
    void onNavigationFocus(const Message& message);
    void onByeBye(const Message& message);
    void onPing(const Message& message);
    void onChannelOpen(uint8_t channel);
    void onSensorStart(uint8_t channel, const Message& message);
    void onSetup(uint8_t channel);
    void onStart(uint8_t channel, const Message& message);
    void onMedia(uint8_t channel, uint16_t id, const Message& message);
    void ackDropped(const FrameHeader& header);  // a frame dropped or skipped: the media message it closes
    void onVideoFocusRequest(uint8_t channel, const Message& message);
    void onInputBinding(uint8_t channel);
    void onMicrophoneOpen(uint8_t channel, const Message& message);
    void onNavigationStatus(uint16_t id, const Message& message);
    void onPlaybackStatus(uint16_t id, const Message& message);

    pthread_mutex_t lifecycleLock_;  // start() and stop(), called from the accept and main threads
    mutable pthread_mutex_t socketLock_;
    int socket_;    // guarded by socketLock_
    bool running_;  // guarded by socketLock_
    pthread_t thread_;

    Callback<SessionEndedCallback> ended_;
    Callback<VideoFrameCallback> video_;
    Callback<CodecConfigCallback> codec_;
    Callback<VideoFocusCallback> focus_;
    Callback<MicRequestCallback> microphone_;
    Callback<VoiceSessionCallback> voiceSession_;
    Callback<NavStatusCallback> navigation_;
    Callback<MediaMetadataCallback> metadataCb_;
    Callback<PlaybackStateCallback> playbackCb_;
    Callback<MonotonicClock> clock_;
    int lookMs_;  // the longest wait on the phone's socket before the clock is read again
    Callback<AudioCallback> audio_;
    const char* softwareVersion_;
    const char* carMake_;
    uint32_t videoWindow_;
    DriverPosition codedSide_;
    const char* codedModel_;
    const char* vehicleId_;
    Callback<CarFuelQuery> carFuel_;
    Callback<CarGuidanceStop> carStop_;
    AudioPathQuery audioPath_;
    AudioTakenQuery audioTaken_;
    uint32_t audioLeadMs_;  // the lead of the acks that go with it
    DisplayPlan display_;

    CarInbox inbox_;
    std::atomic<uint32_t> longestSilenceMs_;
    std::atomic<uint32_t> forcedAcks_;
    std::atomic<bool> goodbye_;  // set on the session thread, read by the ended callback
    // Session thread only.
    uint64_t lastReceivedMs_;    // when the phone last sent anything, 0 before its first byte
    uint64_t connectedMs_;       // when the session thread started on this connection
    std::atomic<bool> givenUp_;  // giveUp() was called
    TlsClient tls_;
    MessageAssembler assembler_;
    bool videoReady_;   // the phone set the video channel up: a focus can go
    bool audioOverAa_;  // this session's discovery declared the media and guidance sinks (sound through Android Auto)
    bool projected_;    // the last video focus sent was FOCUSED
    // The last navigation focus told to the phone in this session (focus::kNavigation*), 0 before any.
    uint32_t navigationFocus_;
    bool phoneGuides_;  // the phone's guidance, as its navigation focus requests and guidance state say
    bool carYields_;    // the car stops its own guidance for this guidance of the phone's: the phone keeps PROJECTED
    KeyframeRequest keyframe_;
    PlayedAcks playedAcks_;        // the music's messages not acked yet (sound through Android Auto)
    unsigned unreadableInARow_;    // encrypted frames that did not decrypt since the last one that did
    bool sendBroken_;              // a send failed: nothing more goes out, the session ends (sendExactly)
    uint32_t mediaSessions_[256];  // per channel, the session id of its start indication, echoed in our acks
    uint32_t mediaMessages_;       // media messages received, every channel
    uint32_t audioMessages_[2];    // guidance (8), media (9)
    uint32_t microphoneChunks_;    // sent since the phone opened the microphone
    // Log throttles, per session.
    unsigned framesSeen_[256];
    unsigned keysLogged_, movesLogged_, navigationLogged_, compassLogged_, pings_;
    unsigned pingsAsked_, pingAnswers_;  // our own pings, and the phone's answers to them
    uint32_t playbackState_;
    MediaMetadata metadata_;               // the last track details handed to the callback, this session
    bool metadataRead_, metadataRefused_;  // each logged once a session, without their text
    // The phone's music jumping back or to another track just after a key sent to it (track_jump.hpp, #298): one
    // line each, kTrackJumpsLogged (aa_channels.cpp) at most a session.
    TrackJumpWatch trackJump_;
    unsigned trackJumpsLogged_;
    // Messages other than pings that came in clear after TLS (notePlain), and the first kinds of them (channel << 16
    // | id), each logged once.
    static const unsigned kPlainKindsLogged = 16;
    unsigned plainAfterTls_;
    unsigned refusedBeforeTls_;  // messages in clear before TLS, other than the handshake's: refused
    uint32_t plainKinds_[kPlainKindsLogged];
    unsigned plainKindCount_;
    bool plainKindsFull_;
    // This session took the phone's VersionResponse and started TLS with it: a second one is ignored.
    bool versionTaken_;
    // Reusable wire buffers (session thread only): drains the kernel TCP buffer in chunks instead of 4-byte header
    // syscalls, and avoids per-ack/per-input heap allocations on the Wi-Fi hot path.
    static const size_t kRxBufferSize = 32u * 1024u;
    static const size_t kMaxRetainedTx = 64u * 1024u;
    std::vector<uint8_t> rxBuf_;
    size_t rxPos_, rxEnd_;
    std::vector<uint8_t> txRecords_;
    std::vector<uint8_t> txFrame_;
};

}  // namespace aa

#endif  // ENTRY_AAD_CORE_AA_SESSION_HPP
