// Copyright (c) 2026 Jiraiya43
// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Sound through Android Auto (experimental, the menu's box, contract::kPhoneAudio): the phone's media and guidance
// played by the car the way BMW's CarPlay plays its own, instead of over the car's Bluetooth.
//
// The phone's media goes to the ALSA output "entertainment", its prompts to "carplay_alt" (evo_audio_out.hpp), each
// heard once the car's ConnectionMaster has connected CarPlay's route behind it (audio_routes.hpp): 0x315 for the
// media, 0x31A for a prompt. The Assistant's voice, on the prompts' channel during a microphone session and the answer
// that follows, goes to "tts" under 0x319, Siri's route, with 0x31A as before when 0x319 cannot be had (a call, a
// refusal). Those requests go through the iDrive controller reader's vMOST connection (VmostPeer, as the F-series
// cluster's fields): with the box unticked, or without that reader, nothing of this runs.
//
// The phone sends its music at 48 kHz, the one configuration the discovery offers (aa::kMediaRate): a start that names
// another is not played. The car's DSP runs at 44.1 kHz: the service converts the music itself
// (core/rate_converter.hpp) and the output opens at 44.1 kHz, as BMW's CarPlay writes its own, instead of leaving it
// to the plug's linear interpolation.
//
// The phone's music is acked as the media output plays it (takenQuery, core/played_acks.hpp): the phone keeps a lead
// and its window of messages ahead of the car's clock instead of running on its own, in bytes of the output's format,
// and its prompts are acked as they come.
//
// Bluetooth stays the fallback: a session's discovery declares the media and guidance sinks only once the start check
// passed (the car's libasound loads; the ConnectionMaster gave its table, CarPlay's routes not in use), when the last
// table read does not show CarPlay's routes held, and when something answers the car for CarPlay's AuxiliaryInput
// source behind both routes at that moment: BMW's CARPLAY, or the service itself where nobody does
// (carplay_source.hpp). A route refused or never answered, an output that never opens, or the vMOST link lost refuses
// it for the next sessions; the session that runs goes on, its sound dropped, and the phone is told it lost the sound
// so that it pauses (0x319 aside: its voice goes to 0x31A). The reason is logged once per service run, and a reason
// that holds for one session only (nothing serving the source yet, CarPlay's routes held) once too. In the maintenance
// profile (keepLogs), the exchange with the ConnectionMaster is logged step by step, and the outputs' opening and
// closing; otherwise nothing more than those refusal lines. Calls stay on Bluetooth (HFP): nothing here touches them.
//
// A service that is killed leaves its routes in the car's table, where the next one would take them for an iPhone's on
// CarPlay and keep Bluetooth until the unit restarts (#521). So the routes the car holds for it are kept in a small
// file in memory (keepRoutes), written before the request that asks for one goes and removed once the last is seen
// gone; a service that finds it gives them back first. Not seen: an iPhone that took CarPlay's route since then, whose
// sound is cut once when Android Auto starts.
#ifndef ENTRY_AAD_PLATFORM_CAR_AUDIO_HPP
#define ENTRY_AAD_PLATFORM_CAR_AUDIO_HPP

#include <pthread.h>
#include <stddef.h>
#include <stdint.h>

#include <atomic>
#include <vector>

#include "aa_protocol.hpp"
#include "audio_routes.hpp"
#include "evo_audio_out.hpp"
#include "music_clock.hpp"
#include "music_resume.hpp"
#include "mute_pause.hpp"
#include "played_acks.hpp"
#include "rate_converter.hpp"
#include "vmost_client.hpp"

namespace evo {

// The car's outputs, as BMW's CarPlay names them in the HU's /etc/asound.conf: plugs on the DSP's 44.1 kHz channels.
const char kMediaPcm[] = "entertainment";   // plug on the DSP's channels 0 and 1
const char kGuidancePcm[] = "carplay_alt";  // plug on its channel 6, mono
const char kVoicePcm[] = "tts";             // plug on its channel 5, mono: Siri's, under 0x319
// The phone's formats, as the discovery template offers them: media aa::kMediaRate (48 kHz) stereo, guidance its
// configurations 0 (16 kHz) and 1 (48 kHz), mono. s16le.
const unsigned kMediaChannels = 2;
const unsigned kGuidanceRates[] = {16000, 48000};
// The car's DSP rate: the media output's.
const unsigned kCarRate = 44100;
// What may wait before its route is granted or the output plays: 2 s of music (the music clock's most; the room for
// the acks' lead and the phone's window is kept beyond it), 4 s of prompt (older sound is dropped rather than played
// late).
const unsigned kMediaWaitMs = 2000, kGuidanceWaitMs = 4000;
// The lead the music's acks give the phone (core/played_acks.hpp) at its most: the music clock's latency above its
// base is added to it (takenQuery), so that it is the same whatever the base. The music's queue keeps room for it and
// for the phone's whole window.
const unsigned kMediaLeadMostMs =
    static_cast<unsigned>(MusicClock::kLatencyMostUs / 1000) - aa::PlayedAcks::kUnderLatencyMs;
// The music of a phone that stamps it (all those seen) is placed on the phone's clock (platform/music_clock.hpp, as
// CarPlay plays its sound): heard 0.8 s after the quickest way through the unit's own Wi-Fi, 0.2 s over USB (setUsb),
// more for a while after sound came late, silence where its sound is missing, its speed following the phone's clock;
// and while the phone's picture is a video and the car stands still, the picture is shown on that clock too, with its
// sound (platform/picture_delay.hpp). A pause, a skip or a new track is heard that much later. Music that is not
// stamped is gathered this long before it starts playing, what covers a stall of the Wi-Fi link (evo_audio_out.hpp),
// and plays as it comes.
const unsigned kMediaGatherMs = 1000;
// The video frames a phone on the Wi-Fi may send ahead of our acks (AASession::setVideoWindow; 10 otherwise). In a
// car, while the phone's radio rate fell for a second or two, its music came 0.3 to 1.8 s late behind the frames
// waiting in front of it, 25 times in 16 min of video: with fewer frames in flight, the music waits less.
const uint32_t kWirelessVideoWindow = 3;
// The service stops: the outputs' closing awaited this long, then the routes given back within kFinishMs.
const uint32_t kCloseWaitMs = 500;
const uint32_t kFinishMs = audio::kGiveBackAnswerMs + 1000;

class CarAudio : public VmostPeer {
public:
    // The phone is to be told it lost the sound (it pauses its media): AASession::postAudioLoss.
    using LossCallback = void (*)(void* user);
    // The phone is to be told to play its music on, or to pause it (the "play" and "pause" keys, never the toggle).
    using PlayCallback = void (*)(bool play, void* user);
    using SourceQuery = audio::SourceOwner (*)(void* user);  // CarPlaySource::owner

    CarAudio();
    ~CarAudio();

    // Who serves CarPlay's source. Before start(); without it, taken for CARPLAY's.
    void setSource(SourceQuery q, void* user) {
        source_ = q;
        sourceUser_ = user;
    }
    // At the service's start, with the box ticked: the car's libasound loaded, and the outputs' threads started. False
    // otherwise, the reason kept for the session's question.
    bool start(LossCallback loss, void* user);
    // The music paused by the switch from the car's Bluetooth audio plays on (music_resume.hpp); it pauses while the
    // car is muted (mute_pause.hpp). Before start().
    void setPlay(PlayCallback play, void* user) {
        play_ = play;
        playUser_ = user;
    }
    // Sound through Android Auto cannot run in this service (no vMOST reader): why, kept as given.
    void refuseStart(const char* why);
    // The maintenance profile: the exchange with the car logged step by step. Before start().
    void keepLogs(bool on) { details_ = on; }
    // The file that tells the next service which routes the car holds, should this one be killed (gone at power-up, as
    // the car's table is). Before start(); without it nothing is kept, and nothing given back for the last one.
    void keepRoutes(const char* file) { routesFile_ = file; }
    // The phone's link: USB (a cable or a wireless dongle), or the unit's own Wi-Fi (the default). The music clock's
    // base latency, and the acks' lead, follow it. Before start() and any session.
    void setUsb(bool usb) { clock_ = MusicClock(MusicClock::latencyFor(usb)); }
    // The lead of the music's acks for that link: for AASession::setAudioPath, with takenQuery.
    uint32_t ackLeadMs() const { return aa::PlayedAcks::leadMs(static_cast<uint32_t>(clock_.baseUs() / 1000)); }
    // After the vMOST reader stopped (its finish() gave the routes back): the outputs' threads end.
    void stop();

    // ---- the session (session thread) ----
    // What pathQuery() would say no longer waits for the car's first answers (any thread).
    bool settled();
    // AASession's AudioPathQuery: true once the start check passed, nothing refused it since, the last table read
    // shows CarPlay's routes free and their source is served, by a running CARPLAY or by the service. Says why when it
    // answers no (not while the car's first answer is awaited): once for the service run, once for a reason of this
    // session only.
    static bool pathQuery(void* self);
    // AASession's AudioCallback.
    static void onAudio(uint8_t channel, aa::AudioEvent event, uint32_t config, const uint8_t* pcm, size_t len,
                        void* self);
    // AASession's AudioTakenQuery: the media output's counts and format; false for the prompts, acked as they come.
    static bool takenQuery(uint8_t channel, uint32_t* given, uint32_t* taken, uint32_t* perSecond, void* self);
    // AASession's PlaybackStateCallback: the phone's music plays, is paused or stopped.
    static void onPlaybackState(uint32_t state, void* self);
    void sessionEnded();
    // The phone's Assistant starts or ends; the car's capture opened for it, or failed: from the one to the other its
    // route is kept, the radio silent (AudioRoutes::assistant).
    void assistant(bool on);
    void capture(bool open);
    // The phone's microphone opened or closed (the Assistant): the voice that follows is for the speech route.
    void microphone(bool open);

    // ---- any thread ----
    // The car's capture is busy while the phone wants the microphone (EvoMic, at each try): the Assistant's route is
    // not kept after its voice.
    void microphoneBlocked();
    // iDrive's call status (ServiceApp's "call" command): no speech route during a call.
    void callChanged(bool inCall);
    // The driver did something iDrive takes: a key, the controller or a touch left to iDrive (EvoKnob, EvoTouch). A
    // source that takes the music's place right after the phone came is then theirs, not iDrive's last one brought
    // back.
    void driverInput();
    // The driver did something the phone gets: a touch, a key, the controller. Its music is theirs from here.
    void phoneInput();
    // Android Auto has the screen, or not (the main loop, at each turn): taking it ends what driverInput() said.
    void screenOwned(bool owned);
    // The music's cuts since the last call (EvoAudioOut::takeCuts): for the [Session] line.
    unsigned takeMusicCuts() { return media_.takeCuts(); }
    // The times the phone was told to play on after a switch from Bluetooth, since the last call: the same line.
    unsigned takeResumed() { return resumed_.exchange(0); }
    // A picture of the phone stamped ptsUs, read now: true with dueMs (monoMs()) when it should wait to come out with
    // its sound (the music placed on the phone's clock and played by the car). Every picture, so that the clock knows
    // the picture's floor and stamps before a video. The session thread, as the music.
    bool pictureDue(uint64_t ptsUs, uint32_t& dueMs);
    // The music clock's figures, and the silence put in and the sound dropped by the output since the last call: for
    // the [Session] line. Any thread.
    MusicClockStats clockStats();
    void takeTimed(unsigned& silenceMs, unsigned& silences, unsigned& droppedMs, unsigned& drops) {
        media_.takeTimed(silenceMs, silences, droppedMs, drops);
    }

    // ---- VmostPeer (the controller reader's thread) ----
    bool wants(const VmostMsgView& m) const override;
    void onMessage(const VmostMsgView& m) override;
    int dueInMs(uint32_t nowMs) const override;
    void tick(uint32_t nowMs, VmostPort& port) override;
    void finish(VmostPort& port) override;
    void connectionLost() override;
    // EvoKnob's TrackKeysQuery (the same thread): the car plays the phone's music now, its route held. iDrive then
    // hands the wheel's track rocker to CarPlay's source, which has no phone: the rocker goes to the phone instead.
    static bool musicOnRoute(void* self);
    // The audio knob pressed (EvoKnob, through ServiceApp; the same thread): iDrive mutes or switches the sound off.
    // The music's route leaving the car's table soon after is the driver's doing: it is not asked for again.
    void audioButton();
    // Whether the car is muted, as its own table has it. False when not known: none of this runs, or no table now.
    bool carMute(bool& muted) const;

    // Tests: where the processes are looked for (a folder like /proc); the outputs' played bytes.
    static void setCarForTest(const char* procDir);
    unsigned long long playedForTest(bool media) { return media ? media_.played() : guidance_.played(); }

private:
    audio::SourceOwner sourceOwner() const { return source_ ? source_(sourceUser_) : audio::SourceOwner::kCarPlay; }
    void logRefusal(const char* why);
    void logSessionRefusal(const char* why);
    bool send(uint32_t nowMs, VmostPort& port);  // what the routes ask; false when vmostd took one not
    void readLeftRoutes();                       // keepRoutes' file, as the last service left it
    void writeHeldRoutes(const std::vector<uint16_t>& toGiveBack);  // and as this one would leave it now
    void sync(uint32_t nowMs);    // the outputs follow the routes, the routes know the outputs
    void report(uint32_t nowMs);  // the phone told of a loss, to play on or to pause; a refusal said, the steps logged
    void logDetails();            // the routes' notes and the outputs' changes (maintenance profile)

    mutable pthread_mutex_t mu_;
    audio::AudioRoutes routes_;  // under mu_
    audio::MusicResume resume_;  // under mu_
    audio::MutePause mute_;      // under mu_
    EvoAudioOut media_;
    EvoAudioOut guidance_;  // the prompts': on carplay_alt, or tts while the prompt of the moment is on 0x319
    LossCallback loss_;
    void* lossUser_;
    PlayCallback play_;
    void* playUser_;
    std::atomic<unsigned> resumed_;
    SourceQuery source_;
    void* sourceUser_;
    bool started_;
    uint32_t startMs_;
    const char* startRefusal_;
    std::atomic<bool> refusalLogged_, sessionRefusalLogged_;
    bool details_;                        // the maintenance profile
    std::atomic<unsigned> mediaRate_;     // the music output's rate, for the log
    std::atomic<unsigned> guidanceRate_;  // the prompts' rate, for the log
    bool screenOwned_;                    // under mu_: Android Auto had the screen at the main loop's last turn
    // The reader's thread only.
    bool mediaWasOpen_, guidanceWasOpen_;
    const char* guidanceOpenOn_;          // the prompts' output opened on that ALSA output
    bool shadowAsked_;                    // the copy of the ConnectionMaster's messages was asked for
    bool shadowed_;                       // and vmostd took it
    const char* routesFile_;              // keepRoutes; null: none
    std::vector<uint16_t> routesInFile_;  // what it says
    // The session's thread only.
    bool mediaStream_;                // the phone's media stream is started
    bool mediaAsked_;                 // its route was asked for since, at its first sound
    bool mediaUnknown_;               // its start named a configuration the discovery did not offer: not played
    aa::RateConverter converter_;     // the music to the car's 44.1 kHz
    std::vector<uint8_t> converted_;  // what it gave for the message of the moment
    std::atomic<unsigned> clipped_;   // samples it clipped, for the log
    // The music and the picture on the phone's clock. Taken by the session thread; clockMu_ for the main loop's
    // figures.
    MusicClock clock_;
    bool clocked_;  // the music output plays the stamped music at its time (gather 0), not as it comes
    mutable pthread_mutex_t clockMu_;
};

}  // namespace evo

#endif  // ENTRY_AAD_PLATFORM_CAR_AUDIO_HPP
