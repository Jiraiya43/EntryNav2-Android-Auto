// Copyright (c) 2026 Jiraiya43
// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The session's message handlers, one per route of core/aa_protocol.hpp, grouped by channel.
#include <cstdio>

#include "aa_protocol.hpp"
#include "aa_session.hpp"
#include "crash_handler.hpp"
#include "dhu_sdp.h"
#include "sdr_builder.hpp"

namespace aa {
namespace {

const unsigned kPingsLogged = 5;  // then one in kPingsLogEvery
const unsigned kPingsLogEvery = 300;
const unsigned kNavigationLogEvery = 50;
const unsigned kMediaLogEvery = 900;  // a frame every 30 s: the kept log lasts a drive
const unsigned kAudioLoggedFirst = 3;
const unsigned kAudioLogEvery = 500;
const unsigned kTrackJumpsLogged = 16;  // per session

int signedOrMinusOne(uint32_t value) {
    return value == kNoField ? -1 : static_cast<int>(value);
}

uint64_t bigEndian64(const uint8_t* bytes) {
    uint64_t value = 0;
    for (int i = 0; i < 8; ++i) {
        value = (value << 8) | bytes[i];
    }
    return value;
}

const uint8_t* bodyOf(const Message& message) {
    return message.size() > kMessageIdSize ? &message[kMessageIdSize] : nullptr;
}

size_t bodySize(const Message& message) {
    return message.size() > kMessageIdSize ? message.size() - kMessageIdSize : 0;
}

// The phone's music jumping just after a key sent to it (track_jump.hpp), told with that key: a skip the car never
// asked for then shows what came before it (#298). Never the track's text.
void logTrackJump(const TrackJump& jump, unsigned& logged) {
    if (logged >= kTrackJumpsLogged) {
        return;
    }
    ++logged;
    char what[64], held[32];
    if (jump.trackChanged) {
        snprintf(what, sizeof(what), "%s",
                 jump.toTrackBefore ? "went back to the track before" : "went to another track");
    } else {
        snprintf(what, sizeof(what), "went back in its track from %u s to %u s", jump.fromS, jump.toS);
    }
    if (jump.heldMs >= 0) {
        snprintf(held, sizeof(held), "released after %d ms", static_cast<int>(jump.heldMs));
    } else {
        snprintf(held, sizeof(held), "still held");
    }
    printf("[AASession] media status ch12: the phone's music %s, %u ms after the car pressed key %u for it (%s)\n",
           what, jump.afterPressMs, jump.keycode, held);
}

}  // namespace

bool AASession::dispatch(uint8_t channel, const Message& message) {
    const uint16_t id = messageId(message);
    g_trail.stage = kTrailHandler;
    g_trail.message = id;
    switch (routeOf(channel, id)) {
        case Route::kSensorStart:
            onSensorStart(channel, message);
            break;
        case Route::kMicrophoneOpen:
            onMicrophoneOpen(channel, message);
            break;
        case Route::kMicrophoneAck:  // acks for our microphone audio: nothing to do
            break;
        case Route::kChannelOpen:
            onChannelOpen(channel);
            break;
        case Route::kNavigationStatus:
            onNavigationStatus(id, message);
            break;
        case Route::kPlaybackStatus:
            onPlaybackStatus(id, message);
            break;
        case Route::kSetup:
            onSetup(channel);
            break;
        case Route::kStart:
            onStart(channel, message);
            break;
        case Route::kAudioStop:
            printf("[AASession] >>> Received AV STOP_INDICATION on Channel %u.\n", channel);
            if (channel == channel::kMediaAudio) {
                flushPlayedAcks();  // what the phone sent is acked: nothing comes until the stream starts again
            }
            if (audioOverAa_ && audio_.fn) {
                audio_.fn(channel, AudioEvent::kStop, 0, nullptr, 0, audio_.user);
            }
            break;
        case Route::kInputBinding:
            onInputBinding(channel);
            break;
        case Route::kVideoFocusRequest:
            onVideoFocusRequest(channel, message);
            break;
        case Route::kVideoFocusNotice:
            printf("[AASession] >>> Received VideoFocusIndication on Channel %u.\n", channel);
            break;
        case Route::kMedia:
            onMedia(channel, id, message);
            break;
        case Route::kControl:
            return onControl(id, message);
        case Route::kOther:
            printf("[AASession] Channel %u Message: ID=0x%04X, Len=%u\n", channel, id,
                   static_cast<unsigned>(message.size()));
            break;
    }
    return true;
}

// ---- control channel ----------------------------------------------------------------------------------------------

bool AASession::onControl(uint16_t id, const Message& message) {
    switch (id) {
        case msg::kVersionResponse:
            onVersion(message);
            break;
        case msg::kTlsHandshake:
            return onTlsHandshake(message);
        case msg::kDiscoveryRequest:
            onDiscovery();
            break;
        case msg::kAudioFocusRequest:
            onAudioFocus(message);
            break;
        case msg::kNavigationFocusRequest:
            onNavigationFocus(message);
            break;
        case msg::kVoiceSessionRequest: {
            const uint32_t type = bodyField(message, 1);
            const bool start = type == 1, stop = type == 2;
            printf("[AASession] >>> VoiceSessionRequest: %s\n", start ? "START" : stop ? "STOP" : "?");
            if ((start || stop) && voiceSession_.fn) {
                voiceSession_.fn(start, voiceSession_.user);
            }
            break;
        }
        case msg::kByeByeRequest:
            onByeBye(message);
            return false;
        case msg::kPingRequest:
            onPing(message);
            break;
        case msg::kPingResponse:  // to our own ping: like any data, it already reset the silence
            if (pingAnswers_++ < kPingsLogged || pingAnswers_ % kPingsLogEvery == 0) {
                printf("[AASession] >>> PingResponse %u to ours\n", pingAnswers_);
            }
            break;
        default:
            printf("[AASession] Control Message RX: ID=0x%04X, Len=%u\n", id, static_cast<unsigned>(message.size()));
            break;
    }
    return true;
}

// The phone answered our version request: TLS starts, the head unit speaking first. Once per session: another answer
// would start TLS again, under the phone's own handshake or its established session.
void AASession::onVersion(const Message& message) {
    if (message.size() < 8) {
        return;
    }
    if (versionTaken_) {
        printf("[AASession] another VersionResponse from the phone: ignored, TLS goes on\n");
        return;
    }
    versionTaken_ = true;
    printf("[AASession] >>> VersionResponse: Major=%u, Minor=%u, Status=%u\n", (message[2] << 8) | message[3],
           (message[4] << 8) | message[5], (message[6] << 8) | message[7]);
    std::vector<uint8_t> hello;
    if (tls_.start() && tls_.hello(hello)) {
        sendPlain(channel::kControl, message::tlsHandshake(hello));
        printf("[AASession] Sent TLS ClientHello with the head unit certificate.\n");
    }
}

// False when the handshake failed for good: nothing can be sealed or decrypted any more, the session ends.
bool AASession::onTlsHandshake(const Message& message) {
    if (message.size() < kMessageIdSize + 1) {
        printf("[AASession] Ignoring empty SSL handshake message.\n");
        return true;
    }
    if (tls_.established()) {
        // Its bytes would wait in front of the next encrypted frame and break TLS there; AuthComplete went already.
        printf("[AASession] SSL handshake message after TLS was established (%u bytes): ignored\n",
               static_cast<unsigned>(bodySize(message)));
        return true;
    }
    printf("[AASession] >>> Received SSL Handshake from phone (%u bytes)\n", static_cast<unsigned>(bodySize(message)));
    std::vector<uint8_t> answer;
    tls_.handshake(bodyOf(message), bodySize(message), answer);
    if (!answer.empty()) {
        sendPlain(channel::kControl, message::tlsHandshake(answer));
        printf("[AASession] Sent TLS Handshake response (%u bytes).\n", static_cast<unsigned>(answer.size()));
    }
    if (tls_.broken()) {
        printf("[AASession] TLS handshake failed: session ends.\n");
        return false;
    }
    if (tls_.established()) {
        // Full reassembly bound now that the peer finished TLS; AuthComplete goes in clear, as every head unit sends.
        assembler_.setMaxPending(frame::kMaxPending);
        printf("[AASession] >>> TLS Handshake Complete! Sending AuthCompleteNotification...\n");
        sendPlain(channel::kControl, message::authComplete());
        printf("[AASession] >>> Awaiting ServiceDiscoveryRequest from phone...\n");
    }
    return true;
}

// The description of this car: Google's Desktop Head Unit template, adapted by core/sdr_builder.cpp. Whether the car
// takes the phone's sound is asked here, once: the phone keeps what it is told for the whole session. So is the fuel
// the car says it runs on.
void AASession::onDiscovery() {
    printf("[AASession] >>> Received ServiceDiscoveryRequest from phone! Sending ServiceDiscoveryResponse...\n");
    audioOverAa_ = audioPath_ && audioPath_(audio_.user);
    FuelType carFuel = FuelType::kUnleaded;
    const bool fuelKnown = carFuel_.fn && carFuel_.fn(&carFuel, carFuel_.user);
    const Message response = message::discoveryResponse(buildCarServiceDiscovery(
        kDhuSdpProtobuf, kDhuSdpProtobufLen, softwareVersion_, display_, carMake_, codedSide_, codedModel_,
        audioOverAa_, fuelKnown ? &carFuel : nullptr, inbox_.carSensorsGiven(), vehicleId_));
    if (sendSealed(channel::kControl, response)) {
        printf("[AASession] >>> Sent ServiceDiscoveryResponse (%u bytes)\n", static_cast<unsigned>(response.size()));
    }
}

// Asked 1 GAIN, 2 GAIN_TRANSIENT, 3 GAIN_NAVI (guidance prompts) or 4 RELEASE: RELEASE gets LOSS, the rest GAIN.
// Answering RELEASE with NONE left the phone without a clean end of each guidance prompt.
void AASession::onAudioFocus(const Message& message) {
    const uint32_t asked = bodyField(message, 1);
    const uint32_t granted = asked == focus::kAudioRelease ? focus::kAudioLoss : focus::kAudioGain;
    printf("[AASession] >>> AudioFocusRequest (request=%d): AudioFocusResponse(state=%u)\n", signedOrMinusOne(asked),
           granted);
    sendSealed(channel::kControl, message::audioFocusResponse(granted));
}

// Maps asks when guidance starts and ends; without an answer it never gets it. Granted PROJECTED, whatever it asks:
// this head unit runs no guidance of its own. NATIVE only while the car's own navigation guides (postCarGuidance): one
// guidance at a time, as iDrive keeps it with CarPlay; unless the car stops its guidance for the phone's, which the
// phone's PROJECTED starts (setCarGuidanceStop).
void AASession::onNavigationFocus(const Message& message) {
    const uint32_t asked = bodyField(message, 1);
    if (asked == focus::kNavigationProjected || asked == focus::kNavigationNative) {
        onPhoneGuidance(asked == focus::kNavigationProjected);
    }
    const bool carGuides = inbox_.carGuides();
    const bool projected = !carGuides || carYields_;
    const bool sent = sendNavigationFocus(projected);
    printf("[AASession] >>> NavigationFocusRequest (type=%d) -> NavigationFocusResponse(%s) %s\n",
           signedOrMinusOne(asked),
           !carGuides  ? "PROJECTED"
           : projected ? "PROJECTED, the car's navigation stops guiding for the phone's"
                       : "NATIVE, the car's navigation guides",
           sent ? "sent" : "SEND FAILED");
}

// The phone ends the session: answered, then the session ends here. Left unanswered while waiting for the phone to
// close, the phone was seen sending ByeBye right after the discovery and reconnecting every 3 s.
void AASession::onByeBye(const Message& message) {
    const uint32_t reason = bodyField(message, 1);
    goodbye_.store(true);  // before the session ends: the ended callback reads it
    const bool sent = sendSealed(channel::kControl, message::byeByeResponse());
    printf("[AASession] >>> ByeByeRequest (reason=%d%s, %u media messages): ByeByeResponse %s, ending the session\n",
           signedOrMinusOne(reason), reason == 1 ? " = quit" : "", mediaMessages_, sent ? "sent" : "SEND FAILED");
}

void AASession::onPing(const Message& message) {
    if (pings_++ < kPingsLogged || pings_ % kPingsLogEvery == 0) {
        printf("[AASession] >>> PingRequest %u, PingResponse sent\n", pings_);
    }
    sendPlain(channel::kControl, message::pingResponse(message));  // in clear, whatever the request
}

// Sent by the phone on the channel it opens, and answered there.
void AASession::onChannelOpen(uint8_t channel) {
    printf("[AASession] >>> ChannelOpenRequest on Channel %u: ChannelOpenResponse (SUCCESS)\n", channel);
    sendSealed(channel, message::channelOpenResponse(), frame::kSealedChannelControl);
}

// ---- sensor channel -----------------------------------------------------------------------------------------------

void AASession::onSensorStart(uint8_t channel, const Message& message) {
    const uint32_t type = bodyField(message, 1);
    printf("[AASession] >>> SensorStartRequest (type=%u)\n", type);
    sendSealed(channel, message::sensorStartResponse(true));
    if (type == sensor::kNightMode) {
        inbox_.startNightMode();
    }
    if (type == sensor::kLocation) {
        const uint32_t periodMs = bodyField(message, 2);
        inbox_.startLocation(periodMs == kNoField ? sensor::kDefaultPeriodMs : periodMs);
        printf("[AASession] location: the phone subscribed to the car's position\n");
    }
    if (inbox_.startCarSensor(type)) {
        printf("[AASession] %s: the phone subscribed to the car's reading\n", carSensorName(type));
    }
    if (type != kNoField) {
        sendSensorEvent(type);
    }
}

// ---- audio and video channels -------------------------------------------------------------------------------------

// Only the main display gets the focus: focusing every display of the template makes the phone encode several
// H.264 streams, and only channel 6 is shown.
// The music acked as the car plays it gets the wider window that goes with it (PlayedAcks::kWindow).
void AASession::onSetup(uint8_t channel) {
    printf("[AASession] >>> AV SETUP_REQUEST on Channel %u: SETUP_RESPONSE%s\n", channel,
           channel == channel::kVideo ? " and VIDEO_FOCUS" : "");
    const uint32_t window = channel == channel::kMediaAudio && audioOverAa_ && audioTaken_
                                ? PlayedAcks::kWindow
                                : (channel == channel::kVideo ? videoWindow_ : kMaxUnacked);
    if (sendSealed(channel, message::setupResponse(window))) {
        printf("[AASession] >>> Sent AV SETUP_RESPONSE on Channel %u (max_unacked=%u)!\n", channel, window);
    }
    if (channel == channel::kVideo) {
        sendVideoFocus(true, false);
        videoReady_ = true;
        keyframe_.videoStarted(nowMs());
        const FocusRequest deferred = inbox_.takeFocus();
        if (deferred != kFocusNone && (deferred == kFocusProjected) != projected_) {
            sendCarFocus(deferred);
        }
    }
}

// Our acks must carry the session id of the channel's start indication. It is 0 the first time (video, media), but a
// stream stopped and started again (guidance, Assistant) gets a new one, and acks with 0 then fill the phone's window
// of unacked messages: the stream stalls.
void AASession::onStart(uint8_t channel, const Message& message) {
    if (channel == channel::kMediaAudio) {
        flushPlayedAcks();  // with the session id of the stream they came on
    }
    const uint32_t session = bodyField(message, 1);
    if (session != kNoField) {
        mediaSessions_[channel] = session;
    }
    printf("[AASession] >>> AV START_INDICATION on Channel %u (session %u)\n", channel,
           session == kNoField ? 0u : session);
    if (audioOverAa_ && audio_.fn && channel::isAudioSink(channel)) {
        const uint32_t config = bodyField(message, 2);  // the index of the configuration the phone took
        audio_.fn(channel, AudioEvent::kStart, config == kNoField ? 0 : config, nullptr, 0, audio_.user);
    }
}

// Media of any channel: counted, video handed to the callbacks, everything acked. The phone counts each media message
// it sends against its window of kMaxUnacked until acked, whether the head unit could use it or not: video cut too
// short to hold a picture is acked too, or it would hold a slot of that window for the rest of the session. The music
// played by the car (sound through Android Auto, with its output's counts) is acked as the car plays it instead
// (PlayedAcks, sendPlayedAcks); the prompts as they come, as their route may keep them waiting a few seconds.
void AASession::onMedia(uint8_t channel, uint16_t id, const Message& message) {
    bool acked = true;  // as it comes
    ++mediaMessages_;
    if (mediaMessages_ % kMediaLogEvery == 1) {
        printf("[AASession] >>> Streaming Media Frame %u on Channel %u (%u bytes)\n", mediaMessages_, channel,
               static_cast<unsigned>(message.size()));
    }
    if (channel::isAudioSink(channel) && id == msg::kMediaData) {
        // 8-byte timestamp, then s16le PCM: counted, and played by the car when this session's discovery declared the
        // sinks (sound through Android Auto); otherwise sound plays over the car's Bluetooth and it is only counted.
        if (message.size() > kTimestampedHeader) {
            if (audioOverAa_ && audio_.fn) {
                // The phone's stamp of the message, in ms on 32 bits (platform/music_clock.hpp).
                const uint32_t stampMs = static_cast<uint32_t>(bigEndian64(&message[kMessageIdSize]) / 1000);
                audio_.fn(channel, AudioEvent::kData, stampMs, &message[kTimestampedHeader],
                          message.size() - kTimestampedHeader, audio_.user);
                uint32_t given = 0, taken = 0, perSecond = 0;
                if (channel == channel::kMediaAudio && audioTaken_ &&
                    audioTaken_(channel, &given, &taken, &perSecond, audio_.user)) {
                    playedAcks_.add(given, static_cast<uint32_t>(nowMs()));
                    sendPlayedAcks();  // within the lead already: acked at once
                    acked = false;
                }
            }
            uint32_t& count = audioMessages_[channel == channel::kMediaAudio ? 1 : 0];
            ++count;
            if (count <= kAudioLoggedFirst || count % kAudioLogEvery == 0) {
                printf("[AASession] audio %s frame #%u: %u bytes PCM, pts=%llu\n",
                       channel == channel::kMediaAudio ? "media(ch9)" : "speech(ch8)", count,
                       static_cast<unsigned>(message.size() - kTimestampedHeader),
                       static_cast<unsigned long long>(bigEndian64(&message[kMessageIdSize])));
            }
        }
    } else if (channel == channel::kVideo) {
        // Cut at the protocol's offsets, never by scanning: a timestamp can hold 00 00 01 and look like a start code.
        const size_t offset = id == msg::kMediaConfig ? kMessageIdSize : kTimestampedHeader;
        if (message.size() <= offset) {
            // Too short to carry any picture: no callback, but acked below like every other media message.
            printf("[AASession] Dropping truncated/empty video message 0x%04X (%u bytes).\n", id,
                   static_cast<unsigned>(message.size()));
        } else if (id == msg::kMediaConfig) {
            const size_t configBytes = message.size() - offset;
            printf("[AASession] >>> Received H.264 SPS/PPS codec config (%u bytes)!\n",
                   static_cast<unsigned>(configBytes));
            if (codec_.fn) {
                codec_.fn(&message[offset], configBytes, codec_.user);
            }
        } else if (video_.fn) {
            // The callback owns the decoder feed, SPS/PPS before the next IDR included.
            g_trail.stage = kTrailVideo;
            video_.fn(mediaMessages_, &message[offset], message.size() - offset, bigEndian64(&message[kMessageIdSize]),
                      video_.user);
            g_trail.stage = kTrailHandler;
        }
    }
    if (acked) {
        sendSealed(channel, message::mediaAck(mediaSessions_[channel]));
    }
}

// A message the phone sent on one of its streams, but lost on the way (a fragment that did not decrypt, a reassembly
// that failed): acked once, as onMedia acks those it gets, so that the phone's window does not shrink by one for good;
// ten such losses would stop the stream. The ack goes with the LAST fragment, which closes the message and keeps its
// position in the clear header even when it does not decrypt. On these streams the phone fragments only media: its
// other messages there are a few bytes. A whole frame that did not decrypt is not acked: it may have been one of them.
void AASession::ackDropped(const FrameHeader& header) {
    if (header.position() != frame::kLast || !channel::isMediaSink(header.channel)) {
        return;
    }
    const bool sent = sendSealed(header.channel, message::mediaAck(mediaSessions_[header.channel]));
    printf("[AASession] media message lost on the way, acked on channel %u %s\n", header.channel,
           sent ? "sent" : "SEND FAILED");
}

// The phone's "exit to car" icon asks for the native screen; the same answer is given and the callback hides the
// picture. A request for the projection is granted the same way.
void AASession::onVideoFocusRequest(uint8_t channel, const Message& message) {
    const uint32_t mode = bodyField(message, 2);
    const uint32_t reason = bodyField(message, 3);
    const bool projected = mode != focus::kNative;
    printf("[AASession] >>> VideoFocusRequest on Channel %u: mode=%u (%s) reason=%u\n", channel, mode,
           projected ? "projected" : "native / exit to car", reason);
    sendVideoFocus(projected, false);
    if (focus_.fn) {
        focus_.fn(projected, reason, focus_.user);
    }
}

// ---- input channels -----------------------------------------------------------------------------------------------

// Accepted even with touch forwarding off: keys, the microphone wake-up and the video focus share channel 7, and the
// phone waits for this answer.
void AASession::onInputBinding(uint8_t channel) {
    printf("[AASession] >>> Input BindingRequest on Channel %u: accepting.\n", channel);
    sendSealed(channel, message::bindingResponse());
    if (channel == channel::kInput) {
        inbox_.bindInput();
        printf("[AASession] Touch forwarding armed.\n");
    }
}

// ---- microphone channel -------------------------------------------------------------------------------------------

// {1 open, 2 noise reduction, 3 echo cancellation, 4 max unacked}
void AASession::onMicrophoneOpen(uint8_t channel, const Message& message) {
    const bool open = bodyField(message, 1) == 1;
    printf("[AASession] >>> Microphone %s request (max_unacked=%d)\n", open ? "OPEN" : "CLOSE",
           signedOrMinusOne(bodyField(message, 4)));
    inbox_.setMicrophoneOpen(open);
    if (open) {
        microphoneChunks_ = 0;
        sendSealed(channel, message::micOpenResponse());
    }
    if (microphone_.fn) {
        microphone_.fn(open, microphone_.user);
    }
}

// ---- status channels ----------------------------------------------------------------------------------------------

// Guidance state, next turn, distance...: nothing is answered, all goes to the callback (the cluster arrows). The
// guidance state also starts or ends the phone's guidance: a start that stops the car's own gives a phone told NATIVE
// its focus back, unrequested.
void AASession::onNavigationStatus(uint16_t id, const Message& message) {
    const uint32_t state = id == msg::kGuidanceState ? bodyField(message, 1) : kNoField;
    if ((navigationLogged_++ % kNavigationLogEvery) == 0 || id == msg::kGuidanceState) {
        printf("[AASession] nav status ch10: msg 0x%04X (%u bytes)%s\n", id, static_cast<unsigned>(message.size()),
               id != msg::kGuidanceState    ? ""
               : state == guidance::kActive ? " guidance ACTIVE"
                                            : " guidance inactive");
    }
    if ((state == guidance::kActive || state == guidance::kInactive) && onPhoneGuidance(state == guidance::kActive) &&
        navigationFocus_ == focus::kNavigationNative) {
        const bool sent = sendNavigationFocus(true);
        printf("[AASession] the phone guides, the car's navigation stops guiding for it: navigation focus %s\n",
               sent ? "PROJECTED, told to the phone unrequested" : "PROJECTED, SEND FAILED");
    }
    if (navigation_.fn) {
        navigation_.fn(id, bodyOf(message), bodySize(message), navigation_.user);
    }
}

// Playback state and position every second, track metadata and album art: only changes of state are logged, and a jump
// of the music just after a key the car sent (logTrackJump). The track details go to their callback when they change
// (from none at the start of each session); their text is never logged.
void AASession::onPlaybackStatus(uint16_t id, const Message& message) {
    if (id == msg::kPlaybackMetadata) {
        MediaMetadata m;
        if (!decodeMediaMetadata(bodyOf(message), bodySize(message), m)) {
            if (!metadataRefused_) {
                metadataRefused_ = true;
                printf("[AASession] media status ch12: track details (msg 0x8003, %u bytes) not read\n",
                       static_cast<unsigned>(bodySize(message)));
            }
            return;
        }
        if (!metadataRead_) {
            metadataRead_ = true;
            printf("[AASession] media status ch12: track details (msg 0x8003) read\n");
        }
        if (m == metadata_) {
            return;
        }
        metadata_ = m;
        TrackJump jump = TrackJump();
        if (trackJump_.track(m, nowMs(), jump)) {
            logTrackJump(jump, trackJumpsLogged_);
        }
        if (metadataCb_.fn) {
            metadataCb_.fn(m, metadataCb_.user);
        }
        return;
    }
    if (id != msg::kPlaybackState) {
        return;
    }
    const uint32_t state = bodyField(message, 1);
    if (state != playbackState_) {
        playbackState_ = state;
        printf("[AASession] media status ch12: state %u\n", state);
        if (playbackCb_.fn && state != kNoField) {
            playbackCb_.fn(state, playbackCb_.user);
        }
    }
    const uint32_t seconds = bodyField(message, 3);  // the position in the track
    TrackJump jump = TrackJump();
    if (seconds != kNoField && trackJump_.position(seconds, nowMs(), jump)) {
        logTrackJump(jump, trackJumpsLogged_);
    }
}

}  // namespace aa
