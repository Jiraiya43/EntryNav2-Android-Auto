// Copyright (c) 2026 Jiraiya43
// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The Assistant's microphone processed by the car: micin's scenario asked for and given back over vMOST (see
// car_mic.hpp).
#include "car_mic.hpp"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include <algorithm>

#include "audio_routes.hpp"
#include "evo_log.hpp"

namespace evo {

using namespace carmic;

namespace {

// Why a request was refused or taken back, for the session's line (EvoMic).
const char kInCall[] = "a phone call is in progress";
const char kDownlinkOn[] = "a call or the phone's voice control holds the car's microphone service";
const char kCallBegan[] = "a call or the phone's voice control took the car's microphone service";
const char kCarPlay[] = "CarPlay's routes are in use (an iPhone on CarPlay)";
const char kNoTable[] = "the car's connection table did not come";
const char kBoxNoTable[] = "the Android Auto sound box has not read the car's connection table yet";
const char kNotTaken[] = "vmostd did not take the request";
const char kStopping[] = "Android Auto is stopping";
const char kLinkLost[] = "the vMOST link was lost";
const char kNoLink[] = "the controller reader's vMOST connection is not up";
const char kNotAsked[] = "not asked";
// These keep the processed microphone off until Android Auto restarts.
const char kRefusedRun[] = "micin refused the scenario (off until Android Auto restarts)";
const char kSilentRun[] = "micin did not answer within 1 s (off until Android Auto restarts)";
const char kNoMicCopy[] = "vmostd refused a copy of micin's messages (off until Android Auto restarts)";
const char kNoPhoneCopy[] = "vmostd refused a copy of btmtel's downlink (off until Android Auto restarts)";
const char kNoTableCopy[] =
    "vmostd refused a copy of the ConnectionMaster's messages (off until Android Auto restarts)";

const size_t kMaxNotes = 64;

int32_t left(uint32_t at, uint32_t nowMs) {
    return static_cast<int32_t>(at - nowMs);
}
bool reached(uint32_t at, uint32_t nowMs) {
    return left(at, nowMs) <= 0;
}
uint16_t handleOf(const uint8_t* data) {
    return static_cast<uint16_t>((data[0] << 8) | data[1]);
}

}  // namespace

CarMic::CarMic()
    : details_(false),
      query_(nullptr),
      queryUser_(nullptr),
      begun_(false),
      linkUp_(false),
      closing_(false),
      micShadow_(false),
      phoneShadow_(false),
      tableShadow_(false),
      inCall_(false),
      downlinkKnown_(false),
      downlinkOn_(false),
      downlinkId_(0),
      tableKnown_(false),
      carPlayListed_(false),
      tableDue_(false),
      tableAsked_(false),
      tableAskedAt_(0),
      downlinkGetDue_(false),
      phase_(kIdle),
      why_(nullptr),
      lost_(false),
      off_(false),
      offWhy_(nullptr),
      askedAt_(0),
      sentAt_(0),
      startHandle_(0),
      counter_(0),
      stopDue_(false),
      sendAfter_(0),
      mayBeOpen_(false),
      stopSent_(false),
      stopSentAt_(0),
      stopHandle_(0),
      repairType_(-1),
      leftoverWanted_(false),
      leftoverDone_(false) {
    pthread_mutex_init(&mu_, nullptr);
}

CarMic::~CarMic() {
    pthread_mutex_destroy(&mu_);
}

void CarMic::keepLogs(bool on) {
    pthread_mutex_lock(&mu_);
    details_ = on;
    pthread_mutex_unlock(&mu_);
}

void CarMic::useRoutesOf(RoutesQuery query, void* user) {
    pthread_mutex_lock(&mu_);
    query_ = query;
    queryUser_ = user;
    pthread_mutex_unlock(&mu_);
}

void CarMic::callChanged(bool inCall) {
    pthread_mutex_lock(&mu_);
    inCall_ = inCall;
    if (inCall && sessionOpen() && !lost_) {
        takeBack(kCallBegan);  // a request not started yet is refused at the reader's next turn (advance)
    }
    pthread_mutex_unlock(&mu_);
}

// ---- the microphone's thread ----

void CarMic::leftoverCheck() {
    pthread_mutex_lock(&mu_);
    if (!leftoverDone_ && phase_ == kIdle && !mayBeOpen_) {
        leftoverWanted_ = true;
    }
    pthread_mutex_unlock(&mu_);
}

bool CarMic::mayAsk(const char*& why) {
    pthread_mutex_lock(&mu_);
    why = off_          ? offWhy_
          : closing_    ? kStopping
          : !linkUp_    ? kNoLink
          : inCall_     ? kInCall
          : downlinkOn_ ? kDownlinkOn
                        : nullptr;
    pthread_mutex_unlock(&mu_);
    return !why;
}

void CarMic::ask(uint32_t nowMs) {
    pthread_mutex_lock(&mu_);
    phase_ = kTable;
    why_ = nullptr;
    lost_ = false;
    askedAt_ = nowMs;
    if (!query_) {
        tableDue_ = true;  // read again for this request: its answer decides
        tableAsked_ = false;
    }
    leftoverWanted_ = false;  // our own start and stop take care of type 2 from now on
    pthread_mutex_unlock(&mu_);
}

Answer CarMic::answer(const char*& why) {
    pthread_mutex_lock(&mu_);
    const Answer a = phase_ == kHeld                        ? carmic::kGranted
                     : phase_ == kDenied || phase_ == kIdle ? carmic::kRefused
                                                            : carmic::kWaiting;
    why = why_ ? why_ : a == carmic::kRefused ? kNotAsked : nullptr;
    pthread_mutex_unlock(&mu_);
    return a;
}

bool CarMic::lost(const char*& why) {
    pthread_mutex_lock(&mu_);
    const bool gone = lost_;
    why = why_;
    pthread_mutex_unlock(&mu_);
    return gone;
}

bool CarMic::givingBack() const {
    pthread_mutex_lock(&mu_);
    const bool pending = linkUp_ && (stopDue_ || (stopSent_ && mayBeOpen_));
    pthread_mutex_unlock(&mu_);
    return pending;
}

void CarMic::release(const char* failure, uint32_t nowMs) {
    pthread_mutex_lock(&mu_);
    if (sessionOpen() && !lost_) {
        stopDue_ = true;
    }
    if (phase_ == kTable) {
        tableDue_ = false;  // not read for a request that is over
    }
    if (failure && !off_) {
        off_ = true;
        offWhy_ = failure;
        note("off until Android Auto restarts: %s", failure);
    }
    if (phase_ != kIdle) {
        note("given back after %u ms", static_cast<unsigned>(nowMs - askedAt_));
    }
    phase_ = kIdle;
    why_ = nullptr;
    lost_ = false;
    pthread_mutex_unlock(&mu_);
}

// ---- under mu_ ----

void CarMic::refuse(const char* why, bool forRun) {
    phase_ = kDenied;
    why_ = why;
    tableDue_ = false;  // no table to read for it any more
    if (forRun && !off_) {
        off_ = true;
        offWhy_ = why;
    }
    note("refused: %s", why);
}

void CarMic::takeBack(const char* why) {
    if (phase_ == kSent) {
        phase_ = kDenied;  // not granted yet: the request ends here
    } else {
        lost_ = true;
    }
    why_ = why;
    stopDue_ = true;
    note("taken back: %s", why);
}

void CarMic::downlink(uint8_t id, bool on) {
    downlinkKnown_ = true;
    downlinkOn_ = on && id >= 1 && id <= kDownlinkIds;
    downlinkId_ = id;
    note("btmtel's downlink %u %s", static_cast<unsigned>(id), on ? "on" : "off");
    if (!downlinkOn_) {
        if (repairType_ >= 0 && repairType_ + 1 == id) {
            repairType_ = -1;  // over before its start went out again
        }
        return;
    }
    if (mayBeOpen_) {
        // micin may have skipped it for ours: once ours is stopped, it is started again with what micin would use.
        if (sessionOpen() && !lost_) {
            takeBack(kCallBegan);
        }
        repairType_ = id - 1;
    }
}

void CarMic::table(const uint8_t* data, size_t len) {
    std::vector<uint16_t> t;
    if (!audio::parseConnectionTable(data, len, t)) {
        return;
    }
    tableKnown_ = true;
    tableAsked_ = false;
    carPlayListed_ = false;
    for (size_t i = 0; i < sizeof(audio::kCarPlayConnections) / sizeof(audio::kCarPlayConnections[0]); ++i) {
        carPlayListed_ = carPlayListed_ || std::find(t.begin(), t.end(), audio::kCarPlayConnections[i]) != t.end();
    }
    if (carPlayListed_ && sessionOpen() && !lost_) {
        takeBack(kCarPlay);
    }
}

void CarMic::advance(uint32_t nowMs, bool looked, Routes routes) {
    if ((phase_ == kTable || phase_ == kReady) && (inCall_ || downlinkOn_)) {
        refuse(inCall_ ? kInCall : kDownlinkOn, false);  // came after the microphone's thread looked (mayAsk)
    }
    if (phase_ == kTable) {
        if (query_) {
            if (!looked) {
                // asked after this turn looked at the sound box's table: the next turn does
            } else if (routes == kRoutesCarPlay) {
                refuse(kCarPlay, false);
            } else if (routes == kRoutesUnknown) {
                refuse(kBoxNoTable, false);
            } else {
                phase_ = kReady;
            }
        } else if (!tableDue_ && !tableAsked_ && tableKnown_) {
            if (carPlayListed_) {
                refuse(kCarPlay, false);
            } else {
                phase_ = kReady;
            }
        } else if (tableAsked_ && reached(tableAskedAt_ + kTableAnswerMs, nowMs)) {
            tableAsked_ = false;
            refuse(kNoTable, false);
        } else if (tableDue_ && reached(askedAt_ + kTableAnswerMs, nowMs)) {
            tableDue_ = false;
            refuse(kNotTaken, false);
        }
    }
    if (phase_ == kReady && reached(askedAt_ + kTableAnswerMs + kAnswerMs, nowMs)) {
        refuse(kNotTaken, false);
    }
    if (phase_ == kSent && reached(sentAt_ + kAnswerMs, nowMs)) {
        refuse(kSilentRun, true);
        stopDue_ = true;  // it may still open it
    }
    if (phase_ == kHeld && !lost_ && looked && routes == kRoutesCarPlay) {
        takeBack(kCarPlay);
    }
    if (mayBeOpen_ && stopSent_ && reached(stopSentAt_ + kStopWindowMs, nowMs)) {
        mayBeOpen_ = false;
        note("stop not answered within %u ms", static_cast<unsigned>(kStopWindowMs));
    }
}

void CarMic::control(Request& r, uint8_t type, uint8_t ctrl) const {
    const uint16_t handle = static_cast<uint16_t>(kHandleBase | (counter_ & 0xFF));
    r.fblock = kBlock;
    r.inst = kMicInstance;
    r.fkt = kAudioCtrlFkt;
    r.op = audio::kOpStartResultAck;
    r.data[0] = static_cast<uint8_t>(handle >> 8);
    r.data[1] = static_cast<uint8_t>(handle);
    r.data[2] = type;
    r.data[3] = ctrl;
    // A start carries the format micin passes for a downlink; a stop nothing, as CARPLAY's.
    const bool start = ctrl == kStart;
    r.data[4] = start ? kRate : 0;
    r.data[5] = start ? kMono : 0;
    r.data[6] = start ? kS16 : 0;
    r.len = 7;
}

bool CarMic::pick(Request& r) const {
    memset(&r, 0, sizeof(r));
    if (!linkUp_) {
        return false;
    }
    if (stopDue_) {
        control(r, kVoipType, kStop);
        r.kind = kKindStop;
    } else if (repairType_ >= 0 && stopSent_ && downlinkOn_ && downlinkId_ == repairType_ + 1) {
        control(r, static_cast<uint8_t>(repairType_), kStart);
        r.kind = kKindRepair;
    } else if (tableDue_ && tableShadow_) {
        r.fblock = audio::kConnectionMasterFblock;
        r.inst = audio::kConnectionMasterInstance;
        r.fkt = audio::kTableFkt;
        r.op = audio::kOpGet;
        r.len = 2;  // [PosX 0][PosY 0]: the whole table
        r.kind = kKindTableGet;
    } else if (downlinkGetDue_) {
        r.fblock = kBlock;
        r.inst = kPhoneInstance;
        r.fkt = kDownlinkFkt;
        r.op = audio::kOpGet;
        r.kind = kKindDownlinkGet;
    } else if (phase_ == kReady) {
        control(r, kVoipType, kStart);
        r.kind = kKindStart;
    } else if (leftoverWanted_ && downlinkKnown_ && !downlinkOn_ && !inCall_ && phase_ == kIdle && !mayBeOpen_) {
        control(r, kVoipType, kStop);
        r.kind = kKindLeftover;
    } else {
        return false;
    }
    return true;
}

// A request went out: what it changes, checked against what the other threads did while it was being sent.
void CarMic::sent(const Request& r, uint32_t nowMs) {
    const uint16_t handle = handleOf(r.data);
    if (r.fkt == kAudioCtrlFkt && r.inst == kMicInstance) {
        ++counter_;
    }
    switch (r.kind) {
        case kKindStop:
        case kKindLeftover:
            // A stop, of ours or of what an earlier run may have left: a downlink seen until it is answered may
            // have been skipped.
            stopDue_ = r.kind == kKindStop ? false : stopDue_;
            leftoverWanted_ = r.kind == kKindLeftover ? false : leftoverWanted_;
            leftoverDone_ = leftoverDone_ || r.kind == kKindLeftover;
            mayBeOpen_ = true;
            stopSent_ = true;
            stopSentAt_ = nowMs;
            stopHandle_ = handle;
            note("%s sent (0x%04X)", r.kind == kKindStop ? "stop" : "stop of a scenario an earlier run may have left",
                 handle);
            break;
        case kKindRepair:
            if (repairType_ == r.data[2]) {
                repairType_ = -1;
            }
            note("the downlink's scenario (type %u) asked again (0x%04X)", static_cast<unsigned>(r.data[2]), handle);
            break;
        case kKindTableGet:
            tableDue_ = false;
            tableAsked_ = true;
            tableAskedAt_ = nowMs;
            break;
        case kKindDownlinkGet:
            downlinkGetDue_ = false;
            break;
        case kKindStart:
            mayBeOpen_ = true;
            stopSent_ = false;
            if (phase_ == kReady) {
                phase_ = kSent;
                sentAt_ = nowMs;
                startHandle_ = handle;
            } else {
                stopDue_ = true;  // the request ended while it was being sent: stopped at once
            }
            note("start sent (0x%04X)", handle);
            break;
        default:
            break;
    }
}

void CarMic::notSent(const Request& r, uint32_t nowMs) {
    sendAfter_ = nowMs + kResendMs;
    note("0x%02X.%02X.%03X not taken by vmostd: again in %u ms", r.fblock, r.inst, r.fkt,
         static_cast<unsigned>(kResendMs));
}

void CarMic::note(const char* fmt, ...) {
    if (!details_ || notes_.size() >= kMaxNotes) {
        return;
    }
    char text[160];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(text, sizeof(text), fmt, ap);
    va_end(ap);
    notes_.push_back(text);
}

// ---- without mu_ ----

// The requests due, one at a time: decided under the lock, sent without it (the library may call back), then
// recorded under it.
void CarMic::sendAll(uint32_t nowMs, VmostPort& port, bool closing) {
    for (int i = 0; i < 8; ++i) {
        Request r;
        pthread_mutex_lock(&mu_);
        const bool any = (closing || reached(sendAfter_, nowMs)) && pick(r);
        pthread_mutex_unlock(&mu_);
        if (!any) {
            return;
        }
        VmostMsgOut m;
        memset(&m, 0, sizeof(m));
        m.addr = 0xFFFF;  // resolved by vmostd
        m.fblock = r.fblock;
        m.inst = r.inst;
        m.fkt = r.fkt;
        m.op = r.op;
        m.len = r.len;
        m.data = r.data;
        const bool ok = port.send(m) == 0;
        pthread_mutex_lock(&mu_);
        if (ok) {
            sent(r, nowMs);
        } else {
            notSent(r, nowMs);
        }
        pthread_mutex_unlock(&mu_);
        if (!ok) {
            return;
        }
    }
}

void CarMic::logNotes() {
    std::vector<std::string> notes;
    pthread_mutex_lock(&mu_);
    notes.swap(notes_);
    pthread_mutex_unlock(&mu_);
    for (size_t i = 0; i < notes.size(); ++i) {
        ELOG("CarMic", "%s", notes[i].c_str());
    }
}

void CarMic::beginLink(VmostPort& port) {
    pthread_mutex_lock(&mu_);
    const bool ownTable = !query_;
    pthread_mutex_unlock(&mu_);
    // Copies of micin's answers, of btmtel's downlink and, without the sound box, of the ConnectionMaster's table;
    // our requests on their functions open vmostd's filter for them.
    const bool mic = port.shadow(kBlock, kMicInstance, true) == 0;
    const bool phone = port.shadow(kBlock, kPhoneInstance, true) == 0;
    const bool table =
        ownTable && port.shadow(audio::kConnectionMasterFblock, audio::kConnectionMasterInstance, true) == 0;
    pthread_mutex_lock(&mu_);
    begun_ = true;
    micShadow_ = mic;
    phoneShadow_ = phone;
    tableShadow_ = table;
    const char* why = !mic ? kNoMicCopy : !phone ? kNoPhoneCopy : ownTable && !table ? kNoTableCopy : nullptr;
    if (why) {
        off_ = true;
        offWhy_ = why;
    } else {
        linkUp_ = true;
        downlinkGetDue_ = true;  // what btmtel holds now
    }
    note("copies: micin %s, btmtel %s, %s", mic ? "on" : "refused", phone ? "on" : "refused",
         !ownTable ? "the table from the sound box"
         : table   ? "the table on"
                   : "the table refused");
    pthread_mutex_unlock(&mu_);
}

// ---- VmostPeer ----

bool CarMic::wants(const VmostMsgView& m) const {
    if (m.fblock == kBlock) {
        return m.inst == kMicInstance || m.inst == kPhoneInstance;
    }
    return tableShadow_ && m.fblock == audio::kConnectionMasterFblock && m.inst == audio::kConnectionMasterInstance;
}

void CarMic::onMessage(const VmostMsgView& m) {
    const uint32_t now = monoMs();
    pthread_mutex_lock(&mu_);
    if (m.fblock == kBlock && m.inst == kMicInstance && m.fkt == kAudioCtrlFkt && m.len >= 2 &&
        (m.op == audio::kOpResultAck || m.op == audio::kOpErrorAck)) {
        const uint16_t handle = handleOf(m.data);
        const bool ack = m.op == audio::kOpResultAck && m.len >= 4;
        if (phase_ == kSent && handle == startHandle_) {
            if (ack && m.data[2] == kVoipType && m.data[3] == kStart) {
                phase_ = kHeld;
                note("micin started the scenario in %u ms", static_cast<unsigned>(now - sentAt_));
            } else {
                // 0xFF or an ErrorAck: nothing opened (micin forgets the scenario itself), nothing to stop.
                note("micin answered the start with %s %02X", ack ? "ResultAck" : "ErrorAck", ack ? m.data[3] : 0);
                mayBeOpen_ = false;
                refuse(kRefusedRun, true);
            }
        } else if (stopSent_ && handle == stopHandle_) {
            mayBeOpen_ = false;
            note("micin answered the stop in %u ms", static_cast<unsigned>(now - stopSentAt_));
        } else if ((handle & 0xFF00) == kHandleBase) {
            note("micin answered 0x%04X late", handle);
        }
    } else if (m.fblock == kBlock && m.inst == kPhoneInstance && m.fkt == kDownlinkFkt && m.op == audio::kOpStatus &&
               m.len >= 2) {
        downlink(m.data[0], m.data[1] != 0);
    } else if (tableShadow_ && m.fblock == audio::kConnectionMasterFblock && m.fkt == audio::kTableFkt) {
        if (m.op == audio::kOpStatus) {
            table(m.data, m.len);
        } else if (m.op == audio::kOpError) {
            tableAsked_ = false;
            if (phase_ == kTable) {
                refuse(kNoTable, false);
            }
        }
    }
    pthread_mutex_unlock(&mu_);
}

int CarMic::dueInMs(uint32_t nowMs) const {
    pthread_mutex_lock(&mu_);
    int32_t due = 100;
    if (!begun_ || (query_ && phase_ == kTable)) {
        due = 0;  // the copies to ask for, or the sound box's table to look at
    } else {
        Request r;
        const bool deadlines[4] = {linkUp_ && pick(r), tableAsked_, phase_ == kSent, mayBeOpen_ && stopSent_};
        const uint32_t at[4] = {sendAfter_, tableAskedAt_ + kTableAnswerMs, sentAt_ + kAnswerMs,
                                stopSentAt_ + kStopWindowMs};
        for (size_t i = 0; i < 4; ++i) {
            if (deadlines[i]) {
                due = std::min(due, std::max(left(at[i], nowMs), static_cast<int32_t>(0)));
            }
        }
    }
    pthread_mutex_unlock(&mu_);
    return static_cast<int>(due);
}

void CarMic::tick(uint32_t nowMs, VmostPort& port) {
    pthread_mutex_lock(&mu_);
    const bool first = !begun_;
    const RoutesQuery query = query_;
    void* const user = queryUser_;
    const bool look = query && (phase_ == kTable || (phase_ == kHeld && !lost_));
    pthread_mutex_unlock(&mu_);
    if (first) {
        beginLink(port);
    }
    const Routes routes = look ? query(user) : kRoutesUnknown;  // the sound box's lock, ours not held
    pthread_mutex_lock(&mu_);
    advance(nowMs, look, routes);
    pthread_mutex_unlock(&mu_);
    sendAll(nowMs, port, false);
    logNotes();
}

void CarMic::finish(VmostPort& port) {
    const uint32_t start = monoMs();
    pthread_mutex_lock(&mu_);
    closing_ = true;
    if (phase_ == kTable || phase_ == kReady) {
        refuse(kStopping, false);
    } else if (sessionOpen() && !lost_) {
        takeBack(kStopping);
    }
    leftoverWanted_ = false;
    pthread_mutex_unlock(&mu_);
    // Our stop, and a downlink's scenario to ask again, before the connection closes: a send vmostd refuses is tried
    // again while the connection holds, for a second at most.
    for (;;) {
        sendAll(monoMs(), port, true);
        pthread_mutex_lock(&mu_);
        const bool pending = linkUp_ && (stopDue_ || (repairType_ >= 0 && downlinkOn_));
        pthread_mutex_unlock(&mu_);
        if (!pending || !port.linked() || monoMs() - start >= 1000) {
            break;
        }
        port.pump(static_cast<int>(kResendMs));
    }
    pthread_mutex_lock(&mu_);
    const bool mic = micShadow_, phone = phoneShadow_, table = tableShadow_;
    micShadow_ = phoneShadow_ = tableShadow_ = false;
    linkUp_ = false;
    pthread_mutex_unlock(&mu_);
    if (port.linked()) {
        if (mic) {
            port.shadow(kBlock, kMicInstance, false);
        }
        if (phone) {
            port.shadow(kBlock, kPhoneInstance, false);
        }
        if (table) {
            port.shadow(audio::kConnectionMasterFblock, audio::kConnectionMasterInstance, false);
        }
    }
    logNotes();
}

void CarMic::connectionLost() {
    pthread_mutex_lock(&mu_);
    if (phase_ == kTable || phase_ == kReady) {
        refuse(kLinkLost, false);
    } else if (sessionOpen() && !lost_) {
        takeBack(kLinkLost);
    }
    // Nothing can be sent any more: a scenario still open is stopped at the next start (leftoverCheck).
    linkUp_ = false;
    stopDue_ = false;
    repairType_ = -1;
    leftoverWanted_ = false;
    micShadow_ = phoneShadow_ = tableShadow_ = false;
    pthread_mutex_unlock(&mu_);
    logNotes();
}

}  // namespace evo
