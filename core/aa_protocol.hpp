// Copyright (c) 2026 Jiraiya43
// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Android Auto wire constants: channel numbers, frame flags, message ids and the values this head unit sends.
#ifndef ENTRY_AAD_CORE_AA_PROTOCOL_HPP
#define ENTRY_AAD_CORE_AA_PROTOCOL_HPP

#include <stddef.h>
#include <stdint.h>

namespace aa {

// Channels as the service discovery numbers them (core/include/dhu_sdp.h, adapted by core/sdr_builder.cpp).
namespace channel {
const uint8_t kControl = 0;
const uint8_t kSensors = 1;
const uint8_t kVideoDisplay2 = 2;  // video of the template's two other displays: set up, never given the focus
const uint8_t kInputDisplay2 = 3;  // input sources of the template's two other displays: bound, nothing sent
const uint8_t kVideoDisplay1 = 4;
const uint8_t kInputDisplay1 = 5;
const uint8_t kVideo = 6;  // the main display, the only picture shown
const uint8_t kInput = 7;  // touchscreen and keys of the main display
const uint8_t kGuidanceAudio = 8;
const uint8_t kMediaAudio = 9;  // removed from the discovery, unless the car plays the phone's sound itself
const uint8_t kNavigation = 10;
const uint8_t kMediaStatus = 12;
const uint8_t kMicrophone = 14;

inline bool isAudioSink(unsigned ch) {
    return ch == kGuidanceAudio || ch == kMediaAudio;
}
// The streams the phone sends the car, where it holds at most kMaxUnacked media messages without an ack: the media
// sinks of the service discovery.
inline bool isMediaSink(unsigned ch) {
    return ch == kVideo || ch == kVideoDisplay2 || ch == kVideoDisplay1 || isAudioSink(ch);
}
inline bool isInput(unsigned ch) {
    return ch == kInputDisplay2 || ch == kInputDisplay1 || ch == kInput;
}
}  // namespace channel

// Frame: [channel][flags][u16 length], then a u32 total size on a FIRST fragment, then the payload.
namespace frame {
const size_t kHeaderSize = 4;
const size_t kTotalSizeSize = 4;
const size_t kMaxPayload = 0xFFFF;
const size_t kMaxMessage = 8u * 1024u * 1024u;  // reassembly bound: a lost LAST must not grow a buffer for ever
// The same for every channel together: each may hold a message being assembled, and 256 of them at kMaxMessage would
// pass the memory of the head unit. A phone fragments one video frame at a time, far under this.
const size_t kMaxPending = 12u * 1024u * 1024u;
// Before TLS is established only the version exchange and handshake travel: no peer may queue megabytes pre-auth.
const size_t kMaxPreTlsPending = 64u * 1024u;

// Low two bits: where the frame sits in its message.
const uint8_t kPositionMask = 0x03;
const uint8_t kMiddle = 0x00;
const uint8_t kFirst = 0x01;
const uint8_t kLast = 0x02;
const uint8_t kWhole = 0x03;
const uint8_t kChannelControl = 0x04;  // a control message (channel open) carried on a service channel
const uint8_t kEncrypted = 0x08;

const uint8_t kPlain = kWhole;                                    // 0x03
const uint8_t kSealed = kWhole | kEncrypted;                      // 0x0B
const uint8_t kSealedChannelControl = kSealed | kChannelControl;  // 0x0F
}  // namespace frame

// Message ids: the first two bytes of every message, big-endian. Each service numbers its own from 0x8000.
namespace msg {
// Control channel; the channel open pair travels on the channel being opened.
const uint16_t kVersionRequest = 0x0001;
const uint16_t kVersionResponse = 0x0002;
const uint16_t kTlsHandshake = 0x0003;
const uint16_t kAuthComplete = 0x0004;
const uint16_t kDiscoveryRequest = 0x0005;
const uint16_t kDiscoveryResponse = 0x0006;
const uint16_t kChannelOpenRequest = 0x0007;
const uint16_t kChannelOpenResponse = 0x0008;
const uint16_t kPingRequest = 0x000B;
const uint16_t kPingResponse = 0x000C;
const uint16_t kNavigationFocusRequest = 0x000D;
const uint16_t kNavigationFocusResponse = 0x000E;
const uint16_t kByeByeRequest = 0x000F;
const uint16_t kByeByeResponse = 0x0010;
const uint16_t kVoiceSessionRequest = 0x0011;
const uint16_t kAudioFocusRequest = 0x0012;
const uint16_t kAudioFocusResponse = 0x0013;

// Audio, video and microphone channels.
const uint16_t kMediaData = 0x0000;    // 8-byte timestamp, then the data
const uint16_t kMediaConfig = 0x0001;  // codec configuration (H.264 SPS/PPS)
const uint16_t kSetupRequest = 0x8000;
const uint16_t kStartIndication = 0x8001;
const uint16_t kStopIndication = 0x8002;
const uint16_t kSetupResponse = 0x8003;
const uint16_t kMediaAck = 0x8004;
const uint16_t kMicOpenRequest = 0x8005;
const uint16_t kMicOpenResponse = 0x8006;
const uint16_t kVideoFocusRequest = 0x8007;
const uint16_t kVideoFocusIndication = 0x8008;

// Sensor channel.
const uint16_t kSensorStartRequest = 0x8001;
const uint16_t kSensorStartResponse = 0x8002;
const uint16_t kSensorEvent = 0x8003;
const uint16_t kSensorError = 0x8004;

// Input channels.
const uint16_t kInputEvent = 0x8001;
const uint16_t kBindingRequest = 0x8002;
const uint16_t kBindingResponse = 0x8003;

// Navigation and media status channels: every id from here up belongs to the service.
const uint16_t kServiceFirst = 0x8000;
const uint16_t kGuidanceState = 0x8003;     // navigation: guidance active or not
const uint16_t kPlaybackState = 0x8001;     // media status: playing, paused...
const uint16_t kPlaybackMetadata = 0x8003;  // media status: the track's title, artist, album (media_metadata.hpp)
}  // namespace msg

// Values the head unit puts in its messages.
const uint16_t kVersionMajor = 1;
const uint16_t kVersionMinor = 6;
const uint32_t kStatusOk = 0;
const uint32_t kMediaStatusOk = 2;  // in a setup response
const uint32_t kMaxUnacked = 10;    // media frames the phone may send ahead of our acks

namespace sensor {
// Each a type, and the field of its data in a sensor event.
const uint32_t kLocation = 1;
const uint32_t kOdometer = 5;
const uint32_t kFuel = 6;
const uint32_t kParkingBrake = 7;
const uint32_t kGear = 8;
const uint32_t kNightMode = 10;
const uint32_t kEnvironment = 11;
const uint32_t kDrivingStatus = 13;
const uint32_t kDrivingUnrestricted = 0;
const uint32_t kDefaultPeriodMs = 1000;  // when the phone asks for location without a period
}  // namespace sensor

namespace focus {
// Video focus modes.
const uint32_t kProjected = 1;
const uint32_t kNative = 2;
// Audio focus: what the phone asks, what the head unit grants.
const uint32_t kAudioRelease = 4;
const uint32_t kAudioGain = 1;
const uint32_t kAudioLoss = 3;
// Navigation focus, asked by the phone and told by the head unit with the same two values.
const uint32_t kNavigationNative = 1;     // the car's own navigation guides
const uint32_t kNavigationProjected = 2;  // the phone's guidance
}  // namespace focus

// The phone's guidance state (msg::kGuidanceState, field 1); 3, rerouting, is still a guidance.
namespace guidance {
const uint32_t kActive = 1;
const uint32_t kInactive = 2;
}  // namespace guidance

// Sound through Android Auto: what the phone does on one of its audio streams, channel 8 (guidance, speech) or 9
// (media). kStart comes with the index of the configuration the phone chose among those the discovery offers, kData
// with s16le PCM (its timestamp removed), kStop with nothing.
enum class AudioEvent { kStart, kData, kStop };

// Sound through Android Auto: the rates the media sink (channel 9) offers, s16le stereo, by the index a start names
// (core/sdr_builder.cpp, offerMediaRates): 44.1 kHz first, the car's DSP rate and BMW's CarPlay's, then the
// template's 48 kHz for a phone that does not take it.
const uint32_t kMediaRates[] = {44100, 48000};
const size_t kMediaRateCount = sizeof(kMediaRates) / sizeof(kMediaRates[0]);

// Video message bodies: the codec configuration follows the id; data follows the id and an 8-byte timestamp.
const size_t kMessageIdSize = 2;
const size_t kTimestampedHeader = kMessageIdSize + 8;

// Which handler takes a message (tests/test_aa_messages.cpp).
enum class Route {
    kSensorStart,
    kMicrophoneOpen,
    kMicrophoneAck,
    kChannelOpen,
    kNavigationStatus,
    kPlaybackStatus,
    kSetup,
    kStart,
    kAudioStop,
    kInputBinding,
    kVideoFocusRequest,
    kVideoFocusNotice,
    kMedia,
    kControl,
    kOther,
};

// The order is the rule. First the services that reuse the media ids on their own channel: the generic media handling
// must not take them (taking a navigation 0x8007 for a video focus request made the phone drop the session as soon as
// guidance started, and reconnect). Then the media messages, on the media sinks only (elsewhere ids 0 and 1 are no
// media, and a media ack there would mean nothing to the phone); then the control channel.
inline Route routeOf(uint8_t ch, uint16_t id) {
    if (ch == channel::kSensors && id == msg::kSensorStartRequest) {
        return Route::kSensorStart;
    }
    if (ch == channel::kMicrophone && (id == msg::kMicOpenRequest || id == msg::kMediaAck)) {
        return id == msg::kMicOpenRequest ? Route::kMicrophoneOpen : Route::kMicrophoneAck;
    }
    if (id == msg::kChannelOpenRequest) {
        return Route::kChannelOpen;
    }
    if (id >= msg::kServiceFirst && (ch == channel::kNavigation || ch == channel::kMediaStatus)) {
        return ch == channel::kNavigation ? Route::kNavigationStatus : Route::kPlaybackStatus;
    }
    switch (id) {
        case msg::kSetupRequest:
            return Route::kSetup;
        case msg::kStartIndication:
            return Route::kStart;
        case msg::kStopIndication:  // also the binding request of the input channels
            if (channel::isAudioSink(ch)) {
                return Route::kAudioStop;
            }
            if (channel::isInput(ch)) {
                return Route::kInputBinding;
            }
            break;
        case msg::kVideoFocusRequest:
        case msg::kVideoFocusIndication:
            if (ch == channel::kVideo) {
                return id == msg::kVideoFocusRequest ? Route::kVideoFocusRequest : Route::kVideoFocusNotice;
            }
            break;
        case msg::kMediaData:
        case msg::kMediaConfig:
            if (channel::isMediaSink(ch)) {
                return Route::kMedia;
            }
            break;
        default:
            break;
    }
    return ch == channel::kControl ? Route::kControl : Route::kOther;
}

}  // namespace aa

#endif  // ENTRY_AAD_CORE_AA_PROTOCOL_HPP
