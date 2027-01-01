// Copyright (c) 2026 Jiraiya43
// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Sound through Android Auto: the car's audio routes the phone's media and guidance need, asked for as BMW's CarPlay
// asks for its own. Pure: the requests are sent by platform/car_audio.cpp. tests/test_audio_routes.cpp.
//
// What the copy of the car's system shows (docs/MAINTENANCE.md, "Android Auto sound"):
// - A sound output plays once the car's ConnectionMaster (MOST FBlock 0x03, instance 0; not on this unit's Linux) has
//   connected the source behind it to the speakers. iDrive picks a source by asking it to build that source's
//   connection (libhmiaudio CHmiAudioSink::callBuildHighSyncConnection), and CARPLAY asks for its own: 0x315 for its
//   media (pcm.entertainment, entertainment class), 0x31A for Maps' prompts (pcm.carplay_alt), each built when it
//   starts; 0x31A is given back after each prompt, 0x315 never: iDrive leaves CarPlay by building another source's
//   connection, which takes the place of 0x315.
// - BuildHighSyncConnection 0x053 and RemoveHighSyncConnection 0x054: StartResultAck, [handle u16][connection u16]
//   big-endian; the answer is ProcessingAck (0xA) while it works on it, then ResultAck (0xD) or ErrorAck (0x9), each
//   starting with the handle. HighSyncConnectionTableExt 0xC03, the connections built: its Status is [PosX][PosY], then
//   records {connection u16, status u8}; PosX 0 is the whole table.
// - libhmiaudio's table of sources (0x249a0: source, connection, class) says which connections are entertainment
//   sources (class 1, AC_ENT): kEntertainment below. 0x319 is source 0x86, class 5 (speech: isAudioSourceCarPlaySVS).
// - CARPLAY's table of streams (0x49e4a8) plays Siri (speechRecognition) on pcm.tts under 0x319, built with the same
//   BuildHighSyncConnection when Siri's speech starts (RcvAudioPrepare 0x1c664c, RcvModesChanged 0x1c5bf0) and removed
//   when it ends (RcvModesChanged 0x1c5adc).
//
// Here, each route follows what is wanted of it (the phone's music since its first sound; a prompt, its tail and what
// its output still plays), one request at a time:
// - At the service's start, the table is read once: no answer, an error, or a table where 0x315 or 0x31A already exist
//   (an iPhone on CarPlay) refuse sound through Android Auto for the service's life, and the phone keeps Bluetooth. A
//   session also keeps Bluetooth when the last table read shows CarPlay's routes held by someone else.
// - A service that is killed gives nothing back: its routes stay in the table, connected to nothing that plays, and
//   the next one would take them for an iPhone's (#521: no more sound through Android Auto until the unit restarts).
//   So what is to be given back is told at each step (toGiveBack; car_audio.cpp keeps it in a file), and the next
//   service is given it (leftToGiveBack): those of its routes the first table still lists are ours, and given back at
//   once, as at a stop.
// - In a car where the service serves CarPlay's source itself (carplay_source.hpp, setOwnSource), those routes are
//   nobody else's: iDrive builds 0x315 by itself as soon as the source is there, and it is asked for all the same,
//   given back, and left when iDrive builds it again. What the car refused before, having no source to connect, is
//   forgotten and the table read anew.
// - The music asks for 0x315: the table is read before, and once 0x315 is granted the one entertainment connection that
//   left the table is the source it took the place of. 0x315 stays while the music pauses, as CarPlay keeps it. While a
//   route is held the table is read every 3 s: 0x315 leaving it after it was listed, with a connection that was not
//   there (of any class, the prompts', the Assistant's 0x319 and ours aside), or within 5 s of the audio knob pressed,
//   is the driver's choice: another source picked in iDrive, the sound switched off; nothing is given back, the phone
//   is told it lost the sound. 0x315 leaving it with nothing new in its place is the car dropping it (its sound system
//   restarted, the engine stopped and started with Android Auto connected): asked again 2 s later, 3 times a session
//   at most, then the phone is told. Until it is asked, every table is compared the same way, the one read just before
//   included: a choice of the driver meanwhile, or no table at all, leaves it dropped and tells the phone. Asked again,
//   the source it took the place of stays the one built again at the end. A route not listed yet is not taken: the
//   table is read again, and a music route never listed within 10 s is given back.
// - One new connection is not the driver's: iDrive brings its last source back by itself once the phone's Bluetooth
//   audio is there, seconds after the phone came (#393: Bluetooth audio built 1 s after 0x315 was granted, 3 s into the
//   session, nothing touched, and the music stopped at each such start). Entertainment sources that appear in 0x315's
//   place within 30 s of the session's start, the driver having done nothing iDrive takes since Android Auto last took
//   the screen nor in the 5 s before (a key, the controller or a touch left to iDrive; the audio knob), are taken for
//   that, once a session: they count as there before, and 0x315 is asked again as when the car drops it. The source
//   built again at the end is then that one. A key sent to the phone is the phone's, whatever iDrive does with its
//   copy. What the service does not see (a favourite key, the wheel's source key, a spoken command) is the reason for
//   the 30 s and the once.
// - The first 0x315 since the service's start, when no table so far had an entertainment source, is given back as soon
//   as it is listed and asked again at once, its output closed meanwhile: about 0.6 s, once. It is for iDrive's track
//   menu, the one the steering wheel's thumbwheel opens on the cluster and the head-up display. iDrive tells that menu
//   what plays when its current player changes (CEntModeButtonService::alignModeHandler) or when a player comes or
//   goes. After a drive that ended on 0x315 it starts with CarPlay as the last source to bring back
//   (CHmiAudioSink::getPendingLUMSource): its current player is CarPlay's already, not playing, a first 0x315 changes
//   nothing, and the menu shows no track until something else does. Given back, no player is current, and 0x315 is a
//   change again. Read in HmiMain3D and libhmiaudio (202111011321), not measured in a car. What cars showed: on a G20,
//   Apple CarPlay and the phone's tracks where 0x315 took the place of a source, nothing in an 86 minute drive whose
//   first 0x315, 21 minutes after the start, took the place of none; on an X2 F39 (202402191339), the tracks after
//   one from nothing 53 s after the start, when players still come. Not in a car whose CarPlay source is the service's
//   own: iDrive has no CarPlay player there. It never costs the sound: a 0x315 the car keeps is played as it is, and a
//   second one refused is asked once more before the refusal counts. An entertainment source that came between the two
//   is the driver's pick, unless iDrive brought it back by itself.
// - Giving back waits for the route's output to be closed. 0x315: the source it took the place of is built again, as
//   when the driver picks it in iDrive; without one, 0x315 is removed. Then the table is read: a route still there is
//   removed again, 3 requests in all.
// - Each prompt asks for 0x31A, given back 1.5 s after the prompt's end, once its output has played what it was given.
// - The Assistant's voice comes on the same channel as the prompts (channel 8: the discovery has no other sink for
//   speech). A prompt that starts while the phone's microphone is open, or within kVoiceAnswerMs after it closed (the
//   answer), is taken for it and asks 0x319 instead, given back the same way: CarPlay's route for Siri, speech class.
//   Never during a call (iDrive's call status), nor while someone else holds 0x319: that voice takes 0x31A, as before.
//   A route held or being asked keeps the prompt that follows within its tail, whichever it is. The tail of 0x319 ends
//   early when the microphone cannot open because of it (microphoneBlocked).
// - The voice's route silences the radio, so it is kept while the driver speaks too: from the moment the car's capture
//   is open to the end of the phone's voice session, as CarPlay keeps Siri's. Given back between the Assistant's tone
//   and its answer, it let the radio play over the question (#530). Not before the capture is open: while 0x319 is in
//   the table the car's microphone is busy (19 times in 20 on a G20), but a capture opened first goes on under it (21
//   times in 21 there). So a question the Assistant asks back still costs the time to give 0x319 back, open the
//   capture and ask it again; a voice that starts meanwhile (the phone's tone, 0.1 to 0.3 s after it asked for the
//   microphone) takes 0x31A, or it would keep 0x319 and the capture closed until its end. A capture that fails under
//   0x319 ends this for the service's life. A session whose end never comes ends kConversationIdleMs after the
//   Assistant last spoke or listened, kConversationListenMs after it last spoke with the microphone left open.
// - 0x319 refused, never
//   answered, or its output (pcm.tts) never opening: 0x319 is not asked again for the service's life, the voice of the
//   moment goes on with 0x31A; sound through Android Auto is not refused for it. A 0x319 held when a call begins is
//   given back after its prompt, as any.
// - A ProcessingAck gives the request more time, 30 s at most. A route refused or never answered (a request vmostd
//   keeps refusing included) refuses sound through Android Auto for what follows (the next sessions keep Bluetooth);
//   the session that runs keeps going, its sound dropped. ErrorAck's code is not read: which codes mean a passing state
//   (a call) is not known on this car.
// - One refusal is the moment's, not the car's: nothing connected at all, an empty table, is the car's sound switched
//   off with the ignition while Android Auto stays connected (the reference car, twice: 0x315 left the table, which
//   emptied within 50 ms, and the build 2 s later was refused, 07 01 03 15; its 42 other builds, granted, all had
//   something in the table). So a refusal is judged by the tables that follow it: one read at once, one kJudgeMs later
//   (the connections go one by one), and whatever the car sends between them. One of them empty: the refusal does not
//   count, the next sound asks again; nor when the table read right before 0x315 was asked was empty, nor when the car
//   grants a route meanwhile. Otherwise it counts, as when no table comes. Meanwhile the phone was told it lost the
//   sound, a prompt was dropped, the Assistant's voice went on with 0x31A.
// - A build given up (the service stops while it is asked, or its answer came too late) is remembered until 30 s after
//   its sending: the ConnectionMaster may answer it after our removal, and a grant then is removed again.
// - With reporting on (the maintenance profile), each step of the exchange is noted as a short text for the service's
//   log (takeEvents): requests sent, answers and their delay, what 0x315 replaced, the giving back and its check, the
//   tables at the start, at each session and when they change while a route is held. Off, nothing is noted.
#ifndef ENTRY_AAD_PLATFORM_AUDIO_ROUTES_HPP
#define ENTRY_AAD_PLATFORM_AUDIO_ROUTES_HPP

#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#include <algorithm>
#include <string>
#include <vector>

namespace evo {
namespace audio {

// Who serves CarPlay's source, behind its routes (platform/carplay_source.hpp).
enum class SourceOwner { kNobodyYet, kCarPlay, kService };

const uint8_t kConnectionMasterFblock = 0x03, kConnectionMasterInstance = 0x00;
const uint16_t kBuildFkt = 0x053, kRemoveFkt = 0x054, kTableFkt = 0xC03;
// MOST operation types of these functions.
const uint32_t kOpGet = 0x1, kOpStartResultAck = 0x6, kOpErrorAck = 0x9, kOpProcessingAck = 0xA, kOpStatus = 0xC,
               kOpResultAck = 0xD, kOpError = 0xF;
const uint16_t kMediaConnection = 0x315;     // CarPlay's media, pcm.entertainment
const uint16_t kGuidanceConnection = 0x31A;  // CarPlay's prompts, pcm.carplay_alt
const uint16_t kSpeechConnection = 0x319;    // CarPlay's Siri, pcm.tts: the Assistant's voice
// iDrive's Bluetooth audio: a phone may pause its music when 0x315 takes its place (music_resume.hpp).
const uint16_t kBluetoothConnection = 0x0C7;
// iDrive's mute (source 0x59, class 3 in libhmiaudio's table): beside the others while the car is muted
// (mute_pause.hpp).
const uint16_t kMuteConnection = 0x008;
// Our requests' handles: CARPLAY's are 0xC3nn (GetSenderHandle), iDrive's low numbers; answers are told apart by them.
const uint16_t kHandleBase = 0xEA00;

const uint32_t kCheckMs = 5000;           // the table read at the start
const uint32_t kTableAnswerMs = 2000;     // a table read: its answer, before it is asked again
const uint32_t kMediaAnswerMs = 15000;    // CarPlay's 0x315 was seen granted after about 5 s
const uint32_t kGuidanceAnswerMs = 4000;  // a prompt's route, without ProcessingAck
const uint32_t kGiveBackAnswerMs = 5000;
const uint32_t kAnswerCapMs = 30000;    // what ProcessingAcks may stretch a request to, from its sending
const uint32_t kGuidanceTailMs = 1500;  // 0x31A kept after a prompt, for the next one
const uint32_t kLearnMs = 10000;        // after 0x315 is granted: to learn what it replaced, to see it listed
const uint32_t kHeldPollMs = 3000;      // the table read while a route is held
const uint32_t kRereadMs = 500;         // a route granted but not listed yet: the table read again after this
const uint32_t kResendMs = 500;         // vmostd did not take a request: sent again after this
const unsigned kGiveBackTries = 3;      // requests to give a route back, the first included
const uint32_t kReaskMs = 2000;         // the car dropped 0x315, no other source in its place: asked again after this
const unsigned kReasks = 3;             // so many times a session; past that, the phone is told it lost the sound
const uint32_t kKnobMs = 5000;          // 0x315 leaving the table this soon after the audio knob: the driver's doing
const uint32_t kRestoreMs = 30000;      // from a session's start: iDrive may bring its last source back by itself
const uint32_t kInputMs = 5000;         // a source listed this soon after the driver used iDrive may be their pick
const uint32_t kVoiceAnswerMs = 5000;   // after the microphone closed: a prompt starting this soon is the answer
const uint32_t kJudgeMs = 2000;         // after a refusal: the tables read say whether the car's sound is off
const uint32_t kConversationIdleMs = 30000;  // the Assistant neither speaks nor listens for so long: its end was missed
const uint32_t kConversationListenMs = 120000;  // the same when it listens and does not speak

// The entertainment connections of iDrive's sources (class 1, AC_ENT, in libhmiaudio's table at 0x249a0), CarPlay's
// 0x315 left out: the only ones the music's route can take the place of, so the only ones built again. A traffic
// announcement, a call or a BMW prompt leaving the table meanwhile is not the source that played.
const uint16_t kEntertainment[] = {
    0x001, 0x018, 0x01B, 0x020, 0x024, 0x027, 0x028, 0x04D, 0x050, 0x053, 0x062, 0x068, 0x071, 0x077, 0x07D, 0x080,
    0x086, 0x088, 0x089, 0x09A, 0x09D, 0x0A0, 0x0B4, 0x0B7, 0x0BB, 0x0BE, 0x0C1, 0x0C7, 0x0D0, 0x0DF, 0x0EA, 0x0ED,
    0x0F0, 0x0F3, 0x0F6, 0x0F9, 0x0FC, 0x0FD, 0x0FE, 0x100, 0x109, 0x10C, 0x110, 0x119, 0x11C, 0x122, 0x123, 0x150,
    0x153, 0x156, 0x159, 0x1B0, 0x1B3, 0x1D0, 0x1D3, 0x1D6, 0x200, 0x209, 0x20C, 0x220, 0x221, 0x2A0, 0x2A3, 0x2C1,
    0x2CA, 0x2CB, 0x2CC, 0x2CD, 0x300, 0x303, 0x30C, 0x30F, 0x312, 0x314, 0x316, 0x31D, 0x31F, 0x320, 0x330};

inline bool isEntertainment(uint16_t connection) {
    const uint16_t* end = kEntertainment + sizeof(kEntertainment) / sizeof(kEntertainment[0]);
    return std::binary_search(kEntertainment, end, connection);
}

// The connections of a HighSyncConnectionTableExt status that holds the whole table (PosX 0). False for anything else:
// a single record, a length that is not whole records.
inline bool parseConnectionTable(const uint8_t* data, size_t len, std::vector<uint16_t>& connections) {
    connections.clear();
    if (!data || len < 2 || data[0] != 0 || (len - 2) % 3 != 0) {
        return false;
    }
    for (size_t i = 2; i + 3 <= len; i += 3) {
        connections.push_back(static_cast<uint16_t>((data[i] << 8) | data[i + 1]));
    }
    return true;
}

// Connections as text ("315 001"): the log's tables, and what is to be given back, in its file.
inline std::string formatConnections(const std::vector<uint16_t>& connections) {
    std::string out;
    for (size_t i = 0; i < connections.size(); ++i) {
        char b[8];
        snprintf(b, sizeof(b), "%s%03x", out.empty() ? "" : " ", connections[i]);
        out += b;
    }
    return out;
}
inline std::vector<uint16_t> readConnections(const char* text) {
    std::vector<uint16_t> out;
    for (;;) {
        char* end = nullptr;
        const unsigned long c = strtoul(text, &end, 16);
        if (end == text || c > 0xFFFF) {
            return out;  // the end, or not such a list
        }
        out.push_back(static_cast<uint16_t>(c));
        text = end;
    }
}

// A request for the ConnectionMaster: a read of its table (Get, [PosX 0][PosY 0]) or a build or removal
// (StartResultAck, [handle][connection]).
struct RouteRequest {
    uint16_t fkt;
    uint32_t op;
    uint8_t data[4];
    uint16_t len;
};

// The switch to the phone's music, for the music it pauses (music_resume.hpp), and the car's mute (mute_pause.hpp).
struct MusicSwitch {
    unsigned asked;      // the times 0x315 was asked for, since the start
    bool fromBluetooth;  // the last time, Bluetooth audio was connected
    bool listed;         // it is the car's answer, and in its table without Bluetooth audio
    bool wanted;         // the phone's music goes there: false once refused, taken, lost or the session over
    bool muted;          // iDrive's mute is in the last table
};

class AudioRoutes {
public:
    enum Check { kChecking, kUsable, kRefused };

    AudioRoutes()
        : check_(kChecking),
          refusal_(nullptr),
          routeRefused_(false),
          begun_(false),
          checkSince_(0),
          tableWanted_(false),
          tableDueAt_(0),
          tableAsked_(false),
          tableAskedAt_(0),
          lastTableAsk_(0),
          sendHold_(false),
          sendHoldUntil_(0),
          closing_(false),
          ownSource_(false),
          session_(0),
          inSession_(false),
          lost_(false),
          mediaWanted_(false),
          mediaAsks_(0),
          haveBefore_(false),
          learnUntil_(0),
          learning_(false),
          previous_(0),
          keptPrevious_(0),
          menu_(kUntold),
          reasks_(0),
          reaskAt_(0),
          reasking_(false),
          judging_(nullptr),
          judgingSpeech_(nullptr),
          judgedAt_(0),
          judgedRead_(false),
          knobAt_(0),
          sessionAt_(0),
          restored_(false),
          driverInput_(false),
          driverAt_(0),
          promptOn_(false),
          releasing_(false),
          releaseAt_(0),
          guidanceBusy_(false),
          guidanceDropped_(false),
          mediaClosed_(true),
          guidanceClosed_(true),
          micOpen_(false),
          answering_(false),
          answerUntil_(0),
          micWaits_(false),
          voiceOn_(false),
          assistantOn_(false),
          captureOpen_(false),
          captureLost_(false),
          conversation_(false),
          talkedAt_(0),
          inCall_(false),
          speechRefusal_(nullptr),
          promptSpeech_(false),
          counter_(0),
          report_(false),
          noteNextTable_(false) {
        media_.connection = kMediaConnection;
        guidance_.connection = kGuidanceConnection;
        speech_.connection = kSpeechConnection;
    }

    // ---- inputs ----

    // What the service before this one was to give back when it was killed (its toGiveBack()). Before begin().
    void leftToGiveBack(const std::vector<uint16_t>& connections) { left_ = connections; }

    // The start check: the table is read, and must come within kCheckMs (once the ConnectionMaster can be reached).
    void begin(uint32_t nowMs) {
        if (!begun_) {
            begun_ = true;
            checkSince_ = nowMs;
            wantTable(nowMs);
        }
    }

    // CarPlay's source is the service's own, or no longer. Once it is, a refusal of CarPlay's routes from before counts
    // no more: the start check is made again.
    void setOwnSource(bool own, uint32_t nowMs) {
        if (own && !ownSource_) {
            judging_ = nullptr;
            if (check_ == kRefused && routeRefused_) {
                check_ = kChecking;
                refusal_ = nullptr;
                routeRefused_ = false;
                checkSince_ = nowMs;
                wantTable(nowMs);
            }
        }
        ownSource_ = own;
    }
    bool ownSource() const { return ownSource_; }

    // Sound through Android Auto is not possible on this car, or no longer: why (kept as given).
    void refuse(const char* why) {
        if (check_ != kRefused) {
            check_ = kRefused;
            refusal_ = why;
            routeRefused_ = false;
        }
    }

    // A session asks at its discovery: yes once the start check passed and while the last table read does not show
    // CarPlay's routes held by someone else (then why says so, for this session only). A fresh table is read for its
    // first sounds.
    bool sessionAsks(uint32_t nowMs, const char*& why) {
        ++session_;
        inSession_ = false;
        lost_ = false;
        reasks_ = 0;
        sessionAt_ = nowMs;
        restored_ = false;
        driverInput_ = false;  // what the driver did in iDrive before the phone came picks no source later
        // The microphone of a session that ended says nothing of this one's prompts.
        micOpen_ = answering_ = micWaits_ = false;
        assistantOn_ = captureOpen_ = conversation_ = false;
        why = nullptr;
        if (check_ != kUsable || closing_ || judging_) {
            return false;
        }
        wantTable(nowMs);
        noteNextTable_ = true;
        if (routesTaken()) {
            why = "CarPlay's sound routes are in use";
            return false;
        }
        inSession_ = true;
        return true;
    }

    // A message of the ConnectionMaster (a copy of its table, or the answer to one of our requests).
    void message(uint16_t fkt, uint32_t op, const uint8_t* data, size_t len, uint32_t nowMs) {
        if (fkt == kTableFkt) {
            if (op == kOpStatus && parseConnectionTable(data, len, table_)) {
                tableAsked_ = false;
                onTable(nowMs);
            } else if (op == kOpError && check_ == kChecking) {
                refuse("the car's ConnectionMaster refused to give its table");
            }
            return;
        }
        if ((fkt != kBuildFkt && fkt != kRemoveFkt) || len < 2 ||
            (op != kOpResultAck && op != kOpErrorAck && op != kOpProcessingAck)) {
            return;
        }
        const uint16_t handle = static_cast<uint16_t>((data[0] << 8) | data[1]);
        Route* r = waitingFor(handle);
        if (!r) {
            strayAnswer(handle, op, nowMs);
            return;
        }
        if (op == kOpProcessingAck) {
            // Still working on it: more time, as long as it keeps saying so, up to kAnswerCapMs from the sending.
            if (r->inFlight) {
                const uint32_t more = nowMs + r->allowMs;
                r->deadline = left(more, r->deadline) > 0 ? more : r->deadline;
                r->deadline = left(r->deadline, r->cap) > 0 ? r->cap : r->deadline;
                ++r->acks;
            }
            return;
        }
        answered(*r, op == kOpResultAck, codes(data, len), nowMs);
    }

    // The phone's music played its first sound since its stream started: its route is wanted.
    void mediaStarted(uint32_t /*nowMs*/) {
        if (inSession_ && usable()) {
            if (!mediaWanted_ && menu_ != kUntold) {
                menu_ = kTold;  // the music of another moment: the two takes were the last one's
            }
            mediaWanted_ = true;
            media_.session = session_;
        }
    }

    // A prompt starts: its route is wanted, or kept. Its output starts afresh (the caller clears what waited). A route
    // held or being asked keeps it; otherwise the Assistant's voice is for the speech route, when it may be asked.
    // While the phone's microphone waits for the car's, no prompt is: that route is what it waits for, or would be.
    void guidanceStarted(uint32_t nowMs) {
        releasing_ = false;
        if (inSession_ && usable()) {
            promptOn_ = true;
            voiceOn_ = voice(nowMs);
            const Route& now = promptRoute();
            if (micWaits_ || (now.phase != kAsking && now.phase != kHeld)) {
                promptSpeech_ = !micWaits_ && voiceOn_ && speechAllowed();
            }
            promptRoute().session = session_;
        }
    }

    // The phone's microphone opened (the Assistant listens) or closed: the prompts that start while it is open, or
    // within kVoiceAnswerMs after it closed, are the Assistant's voice.
    void microphone(bool open, uint32_t nowMs) {
        micWaits_ = false;
        talkedAt_ = nowMs;
        if (open) {
            micOpen_ = true;
            answering_ = false;
        } else if (micOpen_) {
            micOpen_ = false;
            captureOpen_ = false;
            answering_ = true;
            answerUntil_ = nowMs + kVoiceAnswerMs;
        }
    }

    // The phone's Assistant starts, or ends: its voice session.
    void assistant(bool on, uint32_t nowMs) {
        assistantOn_ = on;
        if (on) {
            converse(nowMs);
            return;
        }
        conversation_ = false;
        if (releasing_ && !reached(releaseAt_, nowMs)) {
            releaseAt_ = nowMs;  // no other voice follows: what the phone played may go on
        }
    }

    // The car's capture is open for the phone's microphone, or it failed.
    void capture(bool open, uint32_t nowMs) {
        captureOpen_ = open && micOpen_;
        micWaits_ = false;
        if (open) {
            converse(nowMs);
        } else {
            captureLost_ = captureLost_ || conversation_;
            conversation_ = false;
        }
    }

    // The phone wants the microphone and the car's capture is busy, told again as long as it is: the car keeps it so
    // while 0x319 is in its table (seen on a G20, #415 and #496). The tail of the Assistant's voice ends at once, or
    // the first words of the driver's answer are lost, and so does a conversation, until the capture is open again. A
    // capture that opens leaves the tail alone: a conversation with the microphone open keeps its route from one
    // sentence to the next.
    void microphoneBlocked(uint32_t nowMs) {
        if (!micOpen_) {
            return;
        }
        micWaits_ = true;
        conversation_ = false;
        if (promptSpeech_ && releasing_ && !reached(releaseAt_, nowMs)) {
            releaseAt_ = nowMs;
        }
    }

    // A phone call is on, or over (iDrive's call status): during one, the speech route is never asked.
    void callChanged(bool on) {
        inCall_ = on;
        conversation_ = conversation_ && !on;
    }

    // The prompts' output never opened on the speech route (pcm.tts): that route is not asked again, the prompt of the
    // moment goes on with 0x31A.
    void speechOutputFailed() { speechFallback("the car's speech output did not open"); }

    // A prompt ended: its route is kept kGuidanceTailMs more, for the next one, and until its output played it all.
    void guidanceStopped(uint32_t nowMs) {
        if (promptOn_) {
            promptOn_ = false;
            releasing_ = true;
            releaseAt_ = nowMs + kGuidanceTailMs;
        }
    }

    // The prompts' output still plays what it was given (sound waiting, or written within its latency).
    void guidanceDraining(bool busy) { guidanceBusy_ = busy; }

    // The outputs are closed: their routes may be given back without cutting a player that opens them next.
    void outputsClosed(bool media, bool guidance) {
        mediaClosed_ = media;
        guidanceClosed_ = guidance;
    }

    // The session ended: what is ours is given back, a snapshot before 0x315 goes no further.
    void sessionEnded(uint32_t /*nowMs*/) {
        inSession_ = false;
        lost_ = false;
        mediaWanted_ = false;
        reaskAt_ = 0;
        reasking_ = false;
        if (media_.phase == kIdle) {
            // Nothing held: in particular, a route the car dropped is not built again for the source it replaced.
            // Deliberate: the driver may have switched the sound off, and silence is safer than overriding that.
            keptPrevious_ = 0;
        }
        promptOn_ = releasing_ = false;
        assistantOn_ = captureOpen_ = conversation_ = micWaits_ = false;
        if (media_.phase == kSnapshot) {
            media_.phase = kIdle;
        }
    }

    // The car's sound output would not play: everything is given back and sound through Android Auto refused.
    void outputFailed(uint32_t nowMs) {
        if (media_.phase == kHeld || media_.phase == kAsking) {
            markLost(media_);  // the phone pauses: its music is no longer heard
        }
        refuse("the car's sound output did not open");
        mediaWanted_ = false;
        dropPrompt();
        (void)nowMs;
    }

    // The service stops: everything is given back, nothing more is asked. A route being asked is removed at once: the
    // ConnectionMaster handles requests in order, and a grant coming after the service is gone would leave it built.
    void closing(uint32_t nowMs) {
        closing_ = true;
        inSession_ = false;
        mediaWanted_ = false;
        reasking_ = false;
        promptOn_ = releasing_ = conversation_ = false;
        Route* routes[3] = {&media_, &guidance_, &speech_};
        for (Route* r : routes) {
            if (r->phase == kSnapshot) {
                r->phase = kIdle;
            } else if (r->phase == kAsking && r->toSend) {
                r->phase = kIdle;  // never sent: nothing to give back
                r->toSend = false;
            } else if (r->phase == kAsking) {
                abandon(*r);
                giveBack(*r, kRemoveFkt, r->connection, nowMs);
            }
        }
    }

    // The audio knob pressed: iDrive mutes, or switches the sound off. A dropped 0x315 waiting to be asked again is
    // left dropped, and one leaving the table within kKnobMs is not asked again.
    void audioButton(uint32_t nowMs) {
        knobAt_ = nowMs ? nowMs : 1;
        if (reasking_) {
            leaveDropped("the audio knob was pressed");
        }
    }

    // The driver did something iDrive takes: a key, the controller or a touch left to iDrive. A source that takes the
    // music's place after that may be the one they picked: it is theirs (ownSource).
    void driverInput(uint32_t nowMs) {
        driverInput_ = true;
        driverAt_ = nowMs ? nowMs : 1;
    }

    // Android Auto took the screen: the controller and the touchscreen are the phone's from now. What the driver did in
    // iDrive before (opening Android Auto, most of the time) picks no source after it, the last kInputMs aside: a
    // source picked just before the picture came is listed a moment later (it is built first, and the table may come
    // only by the reading every 3 s).
    void pictureShown() { driverInput_ = false; }

    // The vMOST link is gone: nothing can be sent any more. The music in progress is lost (the phone is told), the next
    // sessions keep Bluetooth; a route the car holds stays built, until the driver picks a source in iDrive or the next
    // service gives it back (toGiveBack).
    void linkLost(uint32_t nowMs) {
        if (media_.phase == kHeld || media_.phase == kAsking) {
            markLost(media_);
        }
        refuse("the vMOST link to the car was lost");
        note("vMOST link lost: nothing more can be asked");
        closing(nowMs);
    }

    // ---- outputs ----

    // The next request to send, one at a time; false when there is none now.
    bool nextRequest(uint32_t nowMs, RouteRequest& out) {
        expire(nowMs);
        reconcile(nowMs);
        if (sendHold_ && static_cast<int32_t>(nowMs - sendHoldUntil_) < 0) {
            return false;
        }
        sendHold_ = false;
        if (tableReady(nowMs)) {
            tableWanted_ = false;
            tableAsked_ = true;
            tableAskedAt_ = lastTableAsk_ = nowMs;
            out.fkt = kTableFkt;
            out.op = kOpGet;
            out.data[0] = out.data[1] = 0;
            out.len = 2;
            return true;
        }
        Route* routes[3] = {&media_, &guidance_, &speech_};
        for (Route* r : routes) {
            if (r->take(nowMs, out)) {
                noteSent(*r);
                return true;
            }
        }
        return false;
    }

    // vmostd did not take the request nextRequest gave: it is sent again kResendMs later.
    void notSent(const RouteRequest& request, uint32_t nowMs) {
        if (request.fkt == kTableFkt) {
            tableAsked_ = false;
            wantTable(nowMs);
        } else {
            const uint16_t handle = static_cast<uint16_t>((request.data[0] << 8) | request.data[1]);
            Route* r = waitingFor(handle);
            if (r) {
                r->inFlight = false;  // its time keeps running from its first asking (Route::askedAt)
                r->toSend = true;
            }
        }
        note("vmostd did not take the request (%s): again in %u ms",
             request.fkt == kTableFkt   ? "table read"
             : request.fkt == kBuildFkt ? "build"
                                        : "removal",
             static_cast<unsigned>(kResendMs));
        sendHold_ = true;
        sendHoldUntil_ = nowMs + kResendMs;
    }

    // How soon nextRequest() may have something, in milliseconds (100 at most: the reader's own pace): the very
    // conditions expire(), reconcile() and the sending act on.
    int dueInMs(uint32_t nowMs) const {
        int32_t due = 100;
        if (mediaAction(nowMs) != kNoAction || promptAction(guidance_, nowMs) != kNoAction ||
            promptAction(speech_, nowMs) != kNoAction) {
            due = 0;
        }
        const bool holding = sendHold_ && static_cast<int32_t>(nowMs - sendHoldUntil_) < 0;
        if (tableReady(nowMs) || media_.toSend || guidance_.toSend || speech_.toSend) {
            due = std::min(due, holding ? left(sendHoldUntil_, nowMs) : 0);
        } else if (tableWanted_) {
            const int32_t dueAt = left(tableDueAt_, nowMs);
            const int32_t reask = tableAsked_ ? left(tableAskedAt_ + kTableAnswerMs, nowMs) : dueAt;
            due = std::min(due, std::max(dueAt, reask));
        }
        if (check_ == kChecking && begun_) {
            due = std::min(due, left(checkSince_ + kCheckMs, nowMs));
        }
        if (media_.phase == kSnapshot) {
            due = std::min(due, left(media_.since + kTableAnswerMs, nowMs));
        }
        if (media_.phase == kIdle && mediaWanted_ && reaskAt_) {
            due = std::min(due, left(reaskAt_, nowMs));
        }
        if (learning_) {
            due = std::min(due, left(learnUntil_, nowMs));
        }
        if (judging_ || judgingSpeech_) {
            due = std::min(due, left(judgedRead_ ? judgedAt_ + kTableAnswerMs : judgedAt_, nowMs));
        }
        if (media_.phase == kHeld && !media_.seen) {
            due = std::min(due, left(media_.since + kLearnMs, nowMs));
        }
        if (anyHeld() && !tableWanted_) {
            due = std::min(due, left(lastTableAsk_ + kHeldPollMs, nowMs));
        }
        if (releasing_ && static_cast<int32_t>(nowMs - releaseAt_) < 0) {
            due = std::min(due, left(releaseAt_, nowMs));
        }
        const Route* routes[3] = {&media_, &guidance_, &speech_};
        for (const Route* r : routes) {
            if (r->inFlight) {
                due = std::min(due, left(r->deadline, nowMs));
            }
            if (r->toSend) {
                due = std::min(due, left(r->askedAt + r->allowMs, nowMs));
            }
            if (r->phase == kVerifying) {
                due = std::min(due, left(r->since + 2 * kTableAnswerMs, nowMs));
            }
        }
        for (size_t i = 0; i < strays_.size(); ++i) {
            due = std::min(due, left(strays_[i].until, nowMs));
        }
        return due > 0 ? due : 0;
    }

    Check check() const { return check_; }
    const char* refusal() const { return refusal_; }  // why, once refused
    bool begun() const { return begun_; }
    // The outputs may play: the route is the car's answer and still wanted. For the prompts', the route of the prompt
    // of the moment: 0x319 when promptOnSpeech() (its output pcm.tts), 0x31A otherwise (pcm.carplay_alt).
    bool mediaHeld() const { return media_.phase == kHeld && mediaWanted_ && menu_ != kTelling; }
    bool guidanceHeld() const { return promptRoute().phase == kHeld && (promptOn_ || releasing_); }
    bool promptOnSpeech() const { return promptSpeech_; }
    MusicSwitch musicSwitch() const {
        MusicSwitch s;
        s.asked = mediaAsks_;
        s.fromBluetooth = haveBefore_ && contains(before_, kBluetoothConnection);
        s.listed = media_.phase == kHeld && media_.seen && menu_ != kTelling && contains(table_, kMediaConnection) &&
                   !contains(table_, kBluetoothConnection);
        s.wanted = mediaWanted_;
        s.muted = contains(table_, kMuteConnection);
        return s;
    }
    // iDrive's mute in the last table. False when no table says: none read yet, emptied with the ignition, or no longer
    // followed (the sound given up, the link lost).
    bool carMute(bool& muted) const {
        muted = contains(table_, kMuteConnection);
        return check_ == kUsable && !table_.empty();
    }
    // Why the speech route is no longer asked (the Assistant's voice on 0x31A); null while it may be.
    const char* speechRefusal() const { return speechRefusal_; }
    // Once: the music's route was taken by another source, or the sound given up, in this session; the phone is told.
    bool takeLost() {
        const bool lost = lost_;
        lost_ = false;
        return lost;
    }
    // Nothing asked, held or being given back, no build given up still unanswered: the service may close.
    bool idle() const {
        return media_.phase == kIdle && guidance_.phase == kIdle && speech_.phase == kIdle && strays_.empty();
    }
    // What the car holds for us, or may: our routes asked, held or not yet seen gone, and the source 0x315 took the
    // place of. Should the service be killed now, the next one gives them back (leftToGiveBack). What the last one left
    // stays in it until the first table.
    std::vector<uint16_t> toGiveBack() const {
        std::vector<uint16_t> out(left_);
        const Route* routes[3] = {&media_, &guidance_, &speech_};
        for (const Route* r : routes) {
            bool mine = ours(*r);
            for (size_t i = 0; i < strays_.size(); ++i) {
                mine = mine || strays_[i].connection == r->connection;
            }
            if (mine) {
                out.push_back(r->connection);
            }
        }
        if (ours(media_) && replaced()) {
            out.push_back(replaced());
        }
        return out;
    }
    // The maintenance profile: each step noted for the service's log. Off by default.
    void setReporting(bool on) { report_ = on; }
    // The notes since the last call, oldest first.
    void takeEvents(std::vector<std::string>& out) {
        out.clear();
        out.swap(events_);
    }
    // Once: a prompt was dropped (not heard): what waits for the prompts' output is to go.
    bool takeGuidanceDropped() {
        const bool dropped = guidanceDropped_;
        guidanceDropped_ = false;
        return dropped;
    }
    // The source 0x315 took the place of, built again when it is given back; 0 when not known.
    uint16_t previousSource() const { return previous_; }

private:
    enum Phase { kIdle, kSnapshot, kAsking, kHeld, kGivingBack, kVerifying };
    enum Action { kNoAction, kAsk, kGiveBack, kRelease };
    // iDrive's track menu: no entertainment source in any table yet; the first 0x315, held only to be given back; the
    // second one, asked at once after it; nothing more to do for the menu.
    enum Menu { kUntold, kTelling, kRetaking, kTold };

    // One of the connections, and its one request in flight.
    struct Route {
        Phase phase;
        uint16_t connection;  // its own: 0x315, 0x31A or 0x319
        uint32_t since;       // the phase's start: the snapshot asked, the grant, the verification
        uint32_t askedAt;     // the request made (sent or not)
        uint32_t sentAt;      // and sent
        unsigned acks;        // ProcessingAcks since
        uint32_t allowMs;     // the time its answer is allowed, from its sending
        uint32_t deadline;    // the request's answer, once sent
        uint32_t cap;         // the latest a ProcessingAck may push the deadline to
        uint16_t handle;      // the request in flight
        bool inFlight;        // sent, its answer awaited
        bool toSend;          // a request waits to be sent
        uint16_t fkt;         // what it asks
        uint16_t target;      // of which connection
        bool seen;            // listed in a whole table since granted
        unsigned tries;       // requests sent to give it back
        unsigned session;     // the session that wanted it
        Route()
            : phase(kIdle),
              connection(0),
              since(0),
              askedAt(0),
              sentAt(0),
              acks(0),
              allowMs(0),
              deadline(0),
              cap(0),
              handle(0),
              inFlight(false),
              toSend(false),
              fkt(0),
              target(0),
              seen(false),
              tries(0),
              session(0) {}
        bool waiting(uint16_t h) const { return (inFlight || toSend) && handle == h; }
        bool take(uint32_t nowMs, RouteRequest& out) {
            if (!toSend) {
                return false;
            }
            toSend = false;
            inFlight = true;
            sentAt = nowMs;
            acks = 0;
            deadline = nowMs + allowMs;
            cap = nowMs + kAnswerCapMs;
            out.fkt = fkt;
            out.op = kOpStartResultAck;
            out.data[0] = static_cast<uint8_t>(handle >> 8);
            out.data[1] = static_cast<uint8_t>(handle);
            out.data[2] = static_cast<uint8_t>(target >> 8);
            out.data[3] = static_cast<uint8_t>(target);
            out.len = 4;
            return true;
        }
    };

    static int32_t left(uint32_t at, uint32_t nowMs) { return static_cast<int32_t>(at - nowMs); }
    static bool reached(uint32_t at, uint32_t nowMs) { return static_cast<int32_t>(nowMs - at) >= 0; }

    static bool contains(const std::vector<uint16_t>& table, uint16_t connection) {
        return std::find(table.begin(), table.end(), connection) != table.end();
    }
    // The route is ours in the car: asked, held, or being given back.
    static bool ours(const Route& r) { return r.phase != kIdle && r.phase != kSnapshot; }

    // One of CarPlay's routes is in the table, and may be someone else's: never when its source is ours.
    bool foreign(uint16_t connection) const { return !ownSource_ && contains(table_, connection); }
    // The source 0x315 took the place of: as learnt, then while it is asked for again in its place; 0 when not known.
    uint16_t replaced() const {
        if (previous_ || keptPrevious_) {
            return previous_ ? previous_ : keptPrevious_;
        }
        return media_.fkt == kBuildFkt && media_.target != kMediaConnection ? media_.target : 0;
    }
    // Someone else has CarPlay's routes: an iPhone.
    bool routesTaken() const {
        return (foreign(kMediaConnection) && !ours(media_)) || (foreign(kGuidanceConnection) && !ours(guidance_));
    }

    // CarPlay's routes themselves were refused, perhaps because nothing served their source (setOwnSource).
    void refuseRoutes(const char* why) {
        if (check_ != kRefused) {
            refuse(why);
            routeRefused_ = true;
        }
    }

    bool usable() const { return check_ == kUsable && !closing_; }

    // The route whose request has this handle, sent or to send.
    Route* waitingFor(uint16_t handle) {
        return media_.waiting(handle)      ? &media_
               : guidance_.waiting(handle) ? &guidance_
               : speech_.waiting(handle)   ? &speech_
                                           : nullptr;
    }
    bool anyHeld() const { return media_.phase == kHeld || guidance_.phase == kHeld || speech_.phase == kHeld; }

    // The prompts' route of the moment: 0x319 for the Assistant's voice, 0x31A otherwise.
    Route& promptRoute() { return promptSpeech_ ? speech_ : guidance_; }
    const Route& promptRoute() const { return promptSpeech_ ? speech_ : guidance_; }
    // A prompt starting now is the Assistant's voice: the microphone open, or closed less than kVoiceAnswerMs ago.
    bool voice(uint32_t nowMs) const { return micOpen_ || (answering_ && !reached(answerUntil_, nowMs)); }
    // 0x319 may be asked: never during a call, never again once it failed, nor while a refusal of it is judged.
    bool speechAllowed() const { return !inCall_ && !speechRefusal_ && !judgingSpeech_; }
    // 0x319 refused, not answered or not playing: not asked again; the prompt of the moment goes on with 0x31A.
    void speechFallback(const char* why) {
        if (!speechRefusal_) {
            speechRefusal_ = why;
            note("0x319 not asked again: %s; the Assistant's voice on 0x31a", why);
        }
        promptSpeech_ = false;
    }

    void markLost(const Route& r) {
        if (inSession_ && r.session == session_) {
            lost_ = true;
        }
    }

    void wantTable(uint32_t atMs) {
        if (!tableWanted_ || static_cast<int32_t>(atMs - tableDueAt_) < 0) {
            tableDueAt_ = atMs;
        }
        tableWanted_ = true;
    }
    bool tableReady(uint32_t nowMs) const {
        return tableWanted_ && reached(tableDueAt_, nowMs) &&
               (!tableAsked_ || reached(tableAskedAt_ + kTableAnswerMs, nowMs));
    }

    uint16_t nextHandle() {
        uint16_t h;
        do {
            h = static_cast<uint16_t>(kHandleBase | (counter_++ & 0xFF));
        } while (waitingFor(h) || stray(h) != strays_.size());
        return h;
    }

    // A build given up while it may still be answered.
    struct Stray {
        uint16_t handle;
        uint16_t connection;  // of which route
        uint32_t until;       // 30 s after its sending
    };
    Route& routeOf(uint16_t connection) {
        return connection == kMediaConnection ? media_ : connection == kSpeechConnection ? speech_ : guidance_;
    }
    size_t stray(uint16_t handle) const {
        size_t i = 0;
        while (i < strays_.size() && strays_[i].handle != handle) {
            ++i;
        }
        return i;
    }
    void abandon(const Route& r) {
        if (r.fkt == kBuildFkt) {
            Stray s = {r.handle, r.connection, r.cap};
            strays_.push_back(s);
        }
    }
    // The answer to a build given up: a grant built the route after we let it go, it is removed again.
    void strayAnswer(uint16_t handle, uint32_t op, uint32_t nowMs) {
        const size_t i = stray(handle);
        if (i == strays_.size() || op == kOpProcessingAck) {
            return;
        }
        Route& r = routeOf(strays_[i].connection);
        strays_.erase(strays_.begin() + static_cast<long>(i));
        note("build of 0x%03x given up (handle 0x%04x): %s", r.connection, handle,
             op == kOpResultAck ? "granted all the same, removed again" : "refused");
        if (op != kOpResultAck) {
            return;
        }
        if (r.phase == kIdle) {
            giveBack(r, kRemoveFkt, r.connection, nowMs);
        } else if ((r.phase == kGivingBack || r.phase == kVerifying) && r.tries >= kGiveBackTries) {
            r.tries = kGiveBackTries - 1;  // one more removal if the table still lists it
        }
    }

    // The Assistant is on and its microphone open: its route is wanted until its end.
    void converse(uint32_t nowMs) {
        if (conversation_ || !assistantOn_ || !captureOpen_ || captureLost_ || inCall_ || !inSession_ || !usable()) {
            return;
        }
        conversation_ = true;
        talkedAt_ = nowMs;
        const Route& now = promptRoute();
        if (now.phase != kAsking && now.phase != kHeld) {
            promptSpeech_ = speechAllowed();
        }
        promptRoute().session = session_;
    }

    // A prompt is not heard: its route is no longer wanted, what waits for its output goes.
    void dropPrompt() {
        promptOn_ = releasing_ = conversation_ = false;
        guidanceDropped_ = true;
    }

    // ---- the notes (maintenance profile) ----

    void note(const char* fmt, ...) {
        if (!report_ || events_.size() >= kMaxEvents) {
            return;
        }
        char text[160];
        va_list args;
        va_start(args, fmt);
        vsnprintf(text, sizeof(text), fmt, args);
        va_end(args);
        events_.push_back(text);
    }
    // An ErrorAck's bytes after the handle, as hex ("41 03"); none: "-".
    static std::string codes(const uint8_t* data, size_t len) {
        std::string out;
        for (size_t i = 2; i < len && i < 6; ++i) {
            char b[4];
            snprintf(b, sizeof(b), "%s%02x", out.empty() ? "" : " ", data[i]);
            out += b;
        }
        return out.empty() ? "-" : out;
    }
    static std::string list(const std::vector<uint16_t>& table) {
        return table.empty() ? "empty" : formatConnections(table);
    }
    void noteSent(const Route& r) {
        if (r.fkt == kBuildFkt && r.target == r.connection) {
            note("asks 0x%03x (handle 0x%04x)", r.connection, r.handle);
        } else if (r.fkt == kBuildFkt) {
            note("gives back 0x%03x: builds 0x%03x again (handle 0x%04x)", r.connection, r.target, r.handle);
        } else {
            note("gives back 0x%03x: removes it (handle 0x%04x, try %u of %u)%s", r.connection, r.handle, r.tries,
                 kGiveBackTries,
                 &r == &media_ && menu_ == kTelling ? ", asked again at once for iDrive's track menu" : "");
        }
    }

    static uint32_t answerMs(const Route& r) {
        const bool prompt = r.target == kGuidanceConnection || r.target == kSpeechConnection;
        return r.fkt == kBuildFkt && r.target == kMediaConnection ? kMediaAnswerMs
               : r.fkt == kBuildFkt && prompt                     ? kGuidanceAnswerMs
                                                                  : kGiveBackAnswerMs;
    }

    void request(Route& r, uint16_t fkt, uint16_t target, uint32_t nowMs) {
        r.fkt = fkt;
        r.target = target;
        r.handle = nextHandle();
        r.toSend = true;
        r.inFlight = false;
        r.askedAt = nowMs;
        r.allowMs = answerMs(r);
    }

    void askMedia(uint32_t nowMs) {
        ++mediaAsks_;
        request(media_, kBuildFkt, kMediaConnection, nowMs);
    }

    void giveBack(Route& r, uint16_t fkt, uint16_t target, uint32_t nowMs) {
        r.phase = kGivingBack;
        r.since = nowMs;
        r.tries = 1;
        request(r, fkt, target, nowMs);
    }

    // ---- what each route is to do now ----

    // A prompts' route (0x31A or 0x319) is wanted: it is the route of the prompt of the moment, of its tail, or of the
    // Assistant's conversation.
    bool promptWanted(const Route& r) const {
        return (promptOn_ || releasing_ || conversation_) && &r == &promptRoute();
    }

    Action mediaAction(uint32_t nowMs) const {
        if (media_.phase == kIdle && mediaWanted_ && (!reaskAt_ || reached(reaskAt_, nowMs))) {
            return kAsk;
        }
        const bool back = !mediaWanted_ || (menu_ == kTelling && media_.seen);
        if (media_.phase == kHeld && back && (closing_ || !learning_) && mediaClosed_) {
            return kGiveBack;
        }
        return kNoAction;
    }

    Action promptAction(const Route& r, uint32_t nowMs) const {
        if (releasing_ && reached(releaseAt_, nowMs) && !guidanceBusy_) {
            return kRelease;
        }
        if (r.phase == kIdle && promptWanted(r)) {
            return kAsk;
        }
        if (r.phase == kHeld && !promptWanted(r) && guidanceClosed_) {
            return kGiveBack;
        }
        return kNoAction;
    }

    // The speech route first: a voice it may not take now (a call, someone else holding 0x319) goes to 0x31A at once.
    void reconcilePrompt(Route& r, uint32_t nowMs) {
        switch (promptAction(r, nowMs)) {
            case kAsk:
                if (!usable() || !inSession_) {
                    dropPrompt();
                } else if (&r == &speech_ && (!speechAllowed() || foreign(kSpeechConnection))) {
                    promptSpeech_ = false;  // this voice with 0x31A, as before; the next one may have 0x319
                } else if (foreign(r.connection)) {
                    dropPrompt();  // not now: this prompt is not heard
                } else {
                    r.phase = kAsking;
                    request(r, kBuildFkt, r.connection, nowMs);
                }
                break;
            case kGiveBack:
                giveBack(r, kRemoveFkt, r.connection, nowMs);
                break;
            default:
                break;
        }
    }

    void reconcile(uint32_t nowMs) {
        switch (mediaAction(nowMs)) {
            case kAsk:
                reaskAt_ = 0;  // asked again: reasking_ holds until the table read first says nothing changed
                if (usable() && inSession_) {
                    media_.phase = kSnapshot;  // the table first: what 0x315 will take the place of
                    media_.since = nowMs;
                    haveBefore_ = false;
                    wantTable(nowMs);
                } else {
                    mediaWanted_ = false;
                }
                break;
            case kGiveBack: {
                learning_ = false;
                if (!previous_) {
                    previous_ = keptPrevious_;  // still being learnt after it was asked again
                }
                const bool rebuild = previous_ && !contains(table_, previous_);
                giveBack(media_, rebuild ? kBuildFkt : kRemoveFkt, rebuild ? previous_ : kMediaConnection, nowMs);
                previous_ = keptPrevious_ = 0;
                break;
            }
            default:
                break;
        }
        if (promptAction(guidance_, nowMs) == kRelease) {
            releasing_ = false;
            if (conversation_) {
                promptSpeech_ = speechAllowed();  // it began on a prompt's 0x31A, which has played its end
            }
        }
        reconcilePrompt(speech_, nowMs);
        reconcilePrompt(guidance_, nowMs);
    }

    void onTable(uint32_t nowMs) {
        if (check_ == kChecking || noteNextTable_) {
            note("table at %s: %s%s%s", check_ == kChecking ? "start" : "session start", list(table_).c_str(),
                 left_.empty() ? "" : "; left by the last service: ", formatConnections(left_).c_str());
            noteNextTable_ = false;
            noted_ = table_;
        } else if ((anyHeld() || reasking_) && table_ != noted_) {
            note("table changed: %s", list(table_).c_str());
            noted_ = table_;
        }
        adoptLeft(nowMs);
        if (check_ == kChecking) {
            if (routesTaken()) {
                refuseRoutes("CarPlay's sound routes are in use");
            } else {
                check_ = kUsable;
            }
        }
        if (judging_ || judgingSpeech_) {
            if (table_.empty()) {
                judging_ = judgingSpeech_ = nullptr;  // the car's sound is off: the next sound asks again
            } else if (reached(judgedAt_, nowMs)) {
                refusalCounts();
            }
        }
        if (menu_ == kUntold && std::any_of(table_.begin(), table_.end(), isEntertainment)) {
            menu_ = kTold;  // iDrive has a player of its own: 0x315 in its place is a change
        }
        const bool own = adoptOwnSource(nowMs);
        if (reasking_) {
            const char* why = driversChoice(nowMs);
            if (why) {
                leaveDropped(why);  // a choice of the driver while it waited: not taken back from them
            }
        }
        if (media_.phase == kSnapshot) {
            before_ = table_;
            haveBefore_ = true;
            if (!mediaWanted_) {
                media_.phase = kIdle;  // no longer wanted (the session ended): nothing asked
            } else if (foreign(kMediaConnection)) {
                media_.phase = kIdle;  // someone else holds CarPlay's media route: an iPhone came
                mediaWanted_ = false;
                markLost(media_);
            } else if (menu_ == kRetaking && pickedMeanwhile(nowMs)) {
                leaveDropped("another source took it");
            } else {
                media_.phase = kAsking;
                askMedia(nowMs);
                reasking_ = false;
            }
        }
        Route* routes[3] = {&media_, &guidance_, &speech_};
        for (Route* r : routes) {
            const bool listed = contains(table_, r->connection);
            if (r->phase == kHeld) {
                if (listed) {
                    r->seen = true;
                    if (r == &media_) {
                        heldTable_ = table_;
                    }
                } else if (r->seen && r == &media_ && mediaWanted_ && !driversChoice(nowMs) && reasks_ < kReasks) {
                    // The car dropped it, nothing new in its place but what iDrive brought back: asked again in a
                    // moment.
                    ++reasks_;
                    note("0x315 left the table, %s in its place: asked again in %u ms (%u of %u)",
                         own ? "the source iDrive brought back" : "no other source", static_cast<unsigned>(kReaskMs),
                         reasks_, kReasks);
                    r->phase = kIdle;
                    if (learning_) {
                        learnPrevious(nowMs);  // what this table tells of it, before it goes
                    }
                    learning_ = false;
                    keptPrevious_ = previous_ ? previous_ : keptPrevious_;
                    previous_ = 0;
                    reaskAt_ = nowMs + kReaskMs;
                    reasking_ = true;
                } else if (r->seen && r == &media_) {
                    r->phase = kIdle;
                    const char* why = driversChoice(nowMs);
                    leaveDropped(why ? why : mediaWanted_ ? "asked again 3 times already" : "no longer wanted");
                } else if (r->seen) {
                    // Another source took its place: the driver's choice, nothing to give back.
                    note("0x%03x left the table: another source took it", r->connection);
                    r->phase = kIdle;
                    if (r == &media_) {
                        learning_ = false;
                        previous_ = keptPrevious_ = 0;
                        mediaWanted_ = false;
                        markLost(media_);
                    } else if (r == &promptRoute()) {
                        dropPrompt();
                    }
                } else {
                    wantTable(nowMs + kRereadMs);  // granted, not listed yet: the table is read again
                }
            } else if (r->phase == kVerifying) {
                note(listed ? "0x%03x still listed after giving it back" : "0x%03x gone from the table", r->connection);
                const bool telling = r == &media_ && menu_ == kTelling && mediaWanted_;
                if (listed && telling) {
                    menu_ = kTold;  // the car keeps it: the music plays, iDrive's menu stays as it was
                    r->phase = kHeld;
                    heldTable_ = table_;
                } else if (listed && r->tries < kGiveBackTries) {
                    ++r->tries;
                    r->phase = kGivingBack;
                    request(*r, kRemoveFkt, r->connection, nowMs);
                } else {
                    r->phase = kIdle;
                    if (telling) {
                        menu_ = kRetaking;  // still wanted: asked again at once
                    }
                    if (listed && !ownSource_) {  // ours: iDrive built it again, the next session may ask
                        refuseRoutes("the car kept CarPlay's sound route");
                    }
                }
            }
        }
        if (media_.phase == kHeld && learning_) {
            learnPrevious(nowMs);
        }
    }

    // The first table: a route the last service left in it is ours, and not wanted: given back next, as at a stop, to
    // the source it had taken the place of. One that is not listed any more went when the driver picked a source, or
    // with the car's sound: nothing to give back.
    void adoptLeft(uint32_t nowMs) {
        if (left_.empty()) {
            return;
        }
        Route* routes[3] = {&media_, &guidance_, &speech_};
        for (Route* r : routes) {
            if (contains(left_, r->connection) && contains(table_, r->connection)) {
                r->phase = kHeld;
                r->since = nowMs;
            }
        }
        const std::vector<uint16_t>::const_iterator before = std::find_if(left_.begin(), left_.end(), isEntertainment);
        if (media_.phase == kHeld && before != left_.end()) {
            previous_ = *before;
        }
        left_.clear();
    }

    // The entertainment connections that left the table since 0x315 was asked: exactly one is the source it took the
    // place of.
    void learnPrevious(uint32_t nowMs) {
        std::vector<uint16_t> gone;
        for (size_t i = 0; i < before_.size(); ++i) {
            const uint16_t c = before_[i];
            if (isEntertainment(c) && !contains(table_, c)) {
                gone.push_back(c);
            }
        }
        if (gone.size() == 1) {
            previous_ = gone[0];
            learning_ = false;
            note("0x315 took the place of 0x%03x", previous_);
        } else if (gone.size() > 1 || reached(learnUntil_, nowMs)) {
            previous_ = 0;  // several, or none in time: not guessed
            learning_ = false;
            note("0x315: what it took the place of is not known (%u entertainment sources left)",
                 static_cast<unsigned>(gone.size()));
        }
    }

    // 0x315 gone from the table by the driver's doing, and why; null when not. A connection that was not there while
    // 0x315 was listed, of any class (a source picked in iDrive, entertainment or not), other than the prompts', the
    // Assistant's voice and ours; or the audio knob pressed within kKnobMs (the sound switched off).
    const char* driversChoice(uint32_t nowMs) const {
        if (knobPressed(nowMs)) {
            return "the audio knob was pressed";
        }
        for (size_t i = 0; i < table_.size(); ++i) {
            if (newcomer(table_[i])) {
                return "another source took it";
            }
        }
        return nullptr;
    }
    bool knobPressed(uint32_t nowMs) const { return knobAt_ && nowMs - knobAt_ <= kKnobMs; }
    // A connection that was not there while 0x315 was listed, the prompts', the Assistant's voice and ours aside.
    bool newcomer(uint16_t c) const {
        return c != kMediaConnection && c != kGuidanceConnection && c != kSpeechConnection && !contains(heldTable_, c);
    }
    // The connections that were not there while 0x315 was listed are iDrive's own doing, not the driver's: its last
    // source, brought back once the phone's Bluetooth audio is there (#393). Each an entertainment source, within
    // kRestoreMs of the session's start, the driver having done nothing iDrive takes since Android Auto last took the
    // screen nor within kInputMs, the audio knob not pressed within kKnobMs; once a session.
    bool ownSource(uint32_t nowMs) const {
        const bool driver = driverInput_ || (driverAt_ && nowMs - driverAt_ <= kInputMs) || knobPressed(nowMs);
        if (restored_ || !inSession_ || driver || nowMs - sessionAt_ > kRestoreMs) {
            return false;
        }
        bool any = false;
        for (size_t i = 0; i < table_.size(); ++i) {
            if (newcomer(table_[i])) {
                if (!isEntertainment(table_[i])) {
                    return false;
                }
                any = true;
            }
        }
        return any;
    }
    // Between the two takes of 0x315 for iDrive's track menu: an entertainment source came. The driver's pick, unless
    // it is iDrive's own (ownSource): 0x315 then takes its place, and it is built again at the end.
    bool pickedMeanwhile(uint32_t nowMs) {
        bool any = false;
        for (size_t i = 0; i < table_.size(); ++i) {
            any = any || (isEntertainment(table_[i]) && newcomer(table_[i]));
        }
        if (any && ownSource(nowMs)) {
            restored_ = true;
            return false;
        }
        return any;
    }
    // 0x315, wanted, just left the table or waits to be asked again, and iDrive's own source is in its place
    // (ownSource): from now that source counts as there before, so that 0x315 is asked again as when the car drops it.
    // True when this table was taken so.
    bool adoptOwnSource(uint32_t nowMs) {
        const bool gone = media_.phase == kHeld && media_.seen && !contains(table_, kMediaConnection);
        if (!(gone || reasking_) || !mediaWanted_ || !ownSource(nowMs)) {
            return false;
        }
        restored_ = true;
        for (size_t i = 0; i < table_.size(); ++i) {
            if (newcomer(table_[i])) {
                heldTable_.push_back(table_[i]);
            }
        }
        return true;
    }
    // 0x315, gone, is not asked for again: the phone is told it lost the sound. Nothing is built for the source it
    // replaced, now or at the end. Deliberate: the driver may have switched the sound off, and silence is safer than
    // overriding that.
    void leaveDropped(const char* why) {
        note("0x315 left the table, not asked again: %s", why);
        reasking_ = false;
        reaskAt_ = 0;
        if (media_.phase == kSnapshot) {
            media_.phase = kIdle;
        }
        learning_ = false;
        previous_ = keptPrevious_ = 0;
        mediaWanted_ = false;
        markLost(media_);
    }

    // No empty table since a route was refused: the car refuses it, for what follows.
    void refusalCounts() {
        if (judging_) {
            refuseRoutes(judging_);
        }
        if (judgingSpeech_) {
            speechFallback(judgingSpeech_);
        }
        judging_ = judgingSpeech_ = nullptr;
    }

    void answered(Route& r, bool granted, const std::string& code, uint32_t nowMs) {
        r.inFlight = false;
        r.toSend = false;
        const char* what = r.fkt == kBuildFkt && r.target == r.connection ? "build"
                           : r.fkt == kBuildFkt                           ? "rebuild"
                                                                          : "removal";
        if (granted) {
            note("%s of 0x%03x granted after %u ms, %u ProcessingAck", what, r.target,
                 static_cast<unsigned>(nowMs - r.sentAt), r.acks);
        } else {
            note("%s of 0x%03x refused after %u ms: ErrorAck %s%s", what, r.target,
                 static_cast<unsigned>(nowMs - r.sentAt), code.c_str(),
                 r.phase == kAsking && table_.empty() ? " (nothing connected in the last table)" : "");
        }
        if (r.phase == kAsking) {
            if (!granted && &r == &media_ && menu_ == kRetaking && mediaWanted_) {
                // The car had just granted it, and may still be busy with its removal: asked once more in a moment.
                menu_ = kTold;
                r.phase = kIdle;
                reaskAt_ = nowMs + kReaskMs;
                reasking_ = true;
                return;
            }
            if (!granted) {
                r.phase = kIdle;
                if (!judging_ && !judgingSpeech_) {
                    judgedAt_ = nowMs + kJudgeMs;  // refusals close together are judged as one
                    judgedRead_ = false;
                }
                if (&r == &media_) {
                    if (!haveBefore_ || !before_.empty()) {
                        judging_ = "the car refused its media route";
                    }
                    previous_ = keptPrevious_ = 0;  // what played before is not what the car connects next
                    mediaWanted_ = false;
                    markLost(media_);
                } else if (&r == &speech_) {
                    judgingSpeech_ = "the car refused its speech route";
                    promptSpeech_ = false;  // this voice goes on with 0x31A
                } else {
                    judging_ = "the car refused its guidance route";
                    dropPrompt();
                }
                wantTable(nowMs);
                return;
            }
            r.phase = kHeld;
            r.since = nowMs;
            r.seen = false;
            if (&r != &speech_) {
                judging_ = nullptr;  // the car connects sound: a refusal just before was the moment's
            }
            wantTable(nowMs);  // to see it listed, and what it took the place of
            if (&r == &media_) {
                previous_ = 0;
                menu_ = menu_ == kUntold && haveBefore_ && !ownSource_ ? kTelling : kTold;
                learning_ = haveBefore_ && menu_ != kTelling;  // the first one took the place of nothing
                learnUntil_ = nowMs + kLearnMs;
            }
        } else if (r.phase == kGivingBack) {
            // Done, refused or not: the table says whether it is still there.
            r.phase = kVerifying;
            r.since = nowMs;
            wantTable(nowMs);
        }
    }

    // Time limits: the start check, the snapshot before 0x315, answers that never came, a route never listed,
    // a verification without a table, the table while a route is held.
    void expire(uint32_t nowMs) {
        if (check_ == kChecking && begun_ && reached(checkSince_ + kCheckMs, nowMs)) {
            refuse("the car's ConnectionMaster did not answer");
        }
        if (judging_ || judgingSpeech_) {
            if (reached(judgedAt_ + kTableAnswerMs, nowMs)) {
                refusalCounts();  // no table at all says the car's sound is off
            } else if (!judgedRead_ && reached(judgedAt_, nowMs)) {
                judgedRead_ = true;
                wantTable(nowMs);  // even when the first read got no answer
            }
        }
        if (promptOn_ && voiceOn_) {
            talkedAt_ = nowMs;
        } else if (conversation_ &&
                   reached(talkedAt_ + (micOpen_ ? kConversationListenMs : kConversationIdleMs), nowMs)) {
            conversation_ = false;
        }
        if (media_.phase == kSnapshot && reached(media_.since + kTableAnswerMs, nowMs) && reasking_) {
            leaveDropped("no table to compare");  // asked again only once a table shows nothing changed
        }
        if (media_.phase == kSnapshot && reached(media_.since + kTableAnswerMs, nowMs)) {
            haveBefore_ = false;  // asked without knowing what it will take the place of
            media_.phase = mediaWanted_ ? kAsking : kIdle;
            if (mediaWanted_) {
                askMedia(nowMs);
            }
        }
        if (learning_ && reached(learnUntil_, nowMs)) {
            learnPrevious(nowMs);
        }
        if (media_.phase == kHeld && !media_.seen && reached(media_.since + kLearnMs, nowMs)) {
            // Granted but never listed: its taking by another source could not be seen. Given back.
            media_.seen = true;
            refuse("the car's table never listed its media route");
            mediaWanted_ = false;
            markLost(media_);
        }
        for (size_t i = 0; i < strays_.size();) {
            if (reached(strays_[i].until, nowMs)) {
                strays_.erase(strays_.begin() + static_cast<long>(i));
            } else {
                ++i;
            }
        }
        Route* routes[3] = {&media_, &guidance_, &speech_};
        for (Route* r : routes) {
            // Unanswered in time, or never taken by vmostd within that time.
            const bool late =
                (r->inFlight && reached(r->deadline, nowMs)) || (r->toSend && reached(r->askedAt + r->allowMs, nowMs));
            if (late) {
                const bool sent = r->inFlight;
                if (sent) {
                    note("0x%03x: no answer %u ms after the request, %u ProcessingAck", r->target,
                         static_cast<unsigned>(nowMs - r->sentAt), r->acks);
                } else {
                    note("0x%03x: vmostd never took the request", r->target);
                }
                r->inFlight = r->toSend = false;
                if (r->phase == kAsking) {
                    // A late grant would leave the route to us unknown: removed, whatever it was, and remembered.
                    if (r == &media_) {
                        refuseRoutes("the car did not answer for its media route");
                        mediaWanted_ = false;
                        markLost(media_);
                    } else if (r == &speech_) {
                        speechFallback("the car did not answer for its speech route");
                    } else {
                        refuseRoutes("the car did not answer for its guidance route");
                        dropPrompt();
                    }
                    if (sent) {
                        abandon(*r);
                        giveBack(*r, kRemoveFkt, r->connection, nowMs);
                    } else {
                        r->phase = kIdle;  // never sent: nothing to give back
                    }
                } else if (r->phase == kGivingBack) {
                    r->phase = kVerifying;  // unanswered: the table says whether it is still there
                    r->since = nowMs;
                    wantTable(nowMs);
                }
            }
            if (r->phase == kVerifying && reached(r->since + 2 * kTableAnswerMs, nowMs)) {
                // No table to tell: removed once more while tries remain, then left.
                note("0x%03x: no table after giving it back", r->connection);
                if (r->tries < kGiveBackTries) {
                    ++r->tries;
                    r->phase = kGivingBack;
                    request(*r, kRemoveFkt, r->connection, nowMs);
                } else {
                    r->phase = kIdle;
                    refuse("the car's ConnectionMaster stopped answering");
                }
            }
        }
        if (anyHeld() && !tableWanted_ && reached(lastTableAsk_ + kHeldPollMs, nowMs)) {
            wantTable(nowMs);
        }
    }

    Check check_;
    const char* refusal_;
    bool routeRefused_;  // refuseRoutes()
    bool begun_;
    uint32_t checkSince_;
    std::vector<uint16_t> left_;    // what a killed service left to give back, until the first table
    std::vector<uint16_t> table_;   // the last whole table seen
    std::vector<uint16_t> before_;  // the table before 0x315 was asked
    bool tableWanted_;              // a read of the table is to be sent, from tableDueAt_
    uint32_t tableDueAt_;
    bool tableAsked_;  // a read sent, not answered
    uint32_t tableAskedAt_;
    uint32_t lastTableAsk_;
    bool sendHold_;  // vmostd refused a request: nothing sent before sendHoldUntil_
    uint32_t sendHoldUntil_;
    bool closing_;
    bool ownSource_;    // CarPlay's source is the service's own
    unsigned session_;  // counts the sessions that asked
    bool inSession_;    // the current one declared the sinks
    bool lost_;
    bool mediaWanted_;    // the phone's music, since its first sound
    unsigned mediaAsks_;  // the times 0x315 was asked for
    bool haveBefore_;
    uint32_t learnUntil_;
    bool learning_;      // after the grant: finding out what 0x315 took the place of
    uint16_t previous_;  // that source's connection, 0 when not known
    // The car dropped 0x315 (no source in its place): the source learnt before, built again at the end if asking
    // again learns none; the times it was asked again in this session; when it is asked again, 0 when not waiting.
    uint16_t keptPrevious_;
    Menu menu_;
    unsigned reasks_;
    uint32_t reaskAt_;
    bool reasking_;              // dropped by the car, to be asked again: from the drop to the build sent
    const char* judging_;        // 0x315 or 0x31A refused, and why: the tables until judgedAt_ say if it counts
    const char* judgingSpeech_;  // the same for 0x319
    uint32_t judgedAt_;
    bool judgedRead_;                  // the table was asked at judgedAt_
    uint32_t knobAt_;                  // the audio knob last pressed, 0: never
    uint32_t sessionAt_;               // when the session asked
    bool restored_;                    // iDrive's own source was taken for it in this session: not twice
    bool driverInput_;                 // the driver did something iDrive takes since Android Auto last took the screen
    uint32_t driverAt_;                // and when they last did, 0: never
    std::vector<uint16_t> heldTable_;  // the last table that listed 0x315 while held
    bool promptOn_;                    // a prompt plays
    bool releasing_;                   // its tail: kept until releaseAt_, and while its output still plays
    uint32_t releaseAt_;
    bool guidanceBusy_;
    bool guidanceDropped_;               // a prompt was dropped since takeGuidanceDropped()
    bool mediaClosed_, guidanceClosed_;  // the outputs: a route is given back once its output is closed
    bool micOpen_;                       // the phone's microphone is open: the Assistant listens
    bool answering_;                     // it closed: a prompt starting before answerUntil_ is the Assistant's answer
    uint32_t answerUntil_;
    bool micWaits_;              // it waits for the car's capture, which is busy
    bool voiceOn_;               // the prompt of the moment began as the Assistant's voice
    bool assistantOn_;           // the phone's voice session
    bool captureOpen_;           // the car's capture, for the phone's microphone
    bool captureLost_;           // it failed during a conversation: no other one for the service's life
    bool conversation_;          // both: the voice's route is wanted until the voice session ends
    uint32_t talkedAt_;          // the last moment the Assistant spoke or listened
    bool inCall_;                // a phone call is on: the speech route is not asked
    const char* speechRefusal_;  // why 0x319 is no longer asked; null while it may be
    bool promptSpeech_;          // the prompt of the moment is on 0x319 (speech_), not 0x31A (guidance_)
    std::vector<Stray> strays_;  // builds given up, until their time is over
    unsigned counter_;
    static const size_t kMaxEvents = 64;  // notes kept between two takeEvents()
    bool report_;
    std::vector<std::string> events_;
    bool noteNextTable_;           // the next table is the session's
    std::vector<uint16_t> noted_;  // the last table noted
    Route media_;
    Route guidance_;
    Route speech_;
};

}  // namespace audio
}  // namespace evo

#endif  // ENTRY_AAD_PLATFORM_AUDIO_ROUTES_HPP
