// Copyright (c) 2026 Jiraiya43
// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// CarPlay's source as iDrive sees it: read where CARPLAY serves it, served where nobody does (carplay_source.hpp).
#include "carplay_source.hpp"

#include <stdio.h>
#include <string.h>

#include "evo_log.hpp"

namespace evo {

namespace {

const unsigned kTrackLinesMax = 20;
const unsigned kTitleLinesMax = 50;    // one per track
const unsigned kForeignLinesMax = 5;   // CARPLAY's own CurrentAudioFileInfo statuses
const unsigned kBackLinesMax = 10;     // CARPLAY's own asked back
const uint32_t kTitleEveryMs = 1000;   // one Status a second at most
const uint32_t kReplaceAfterMs = 100;  // ours again after CARPLAY's own replaced it
// The source is never ours before the unit has been up for kBootMs (CARPLAY may still be starting), nor before the
// first reads had kAnswerMs to be answered.
const uint32_t kBootMs = 60000;
const uint32_t kAnswerMs = 2000;
const uint32_t kStreamAnswerMs = 3000;  // the stream manager's answer awaited this long
const uint32_t kGiveBackMs = 1000;      // at the stop, all of its answers

const uint8_t kStreamManagerFblock = 0xF3;
const uint8_t kStreamManagerInst = 0x08;
const uint16_t kFktAllocate = 0x101;
const uint16_t kFktDeAllocate = 0x102;
const uint16_t kFktSourceActivity = 0x103;
const uint16_t kFktRequestConnection = 0xCE5;
const uint16_t kFktStreamAllocate = 0x200;
const uint16_t kFktStreamDeAllocate = 0x201;
const uint32_t kMostOpStartResult = 0x2;
const uint32_t kMostOpResultAck = 0xD;
const uint32_t kMostOpErrorAck = 0x9;
const uint32_t kMostOpError = 0xF;
const uint8_t kErrorBusy = 0x40;
const uint8_t kSources = 9;
const uint8_t kAuxWidth[kSources] = {4, 4, 4, 2, 2, 4, 2, 4, 4};

const char* sendResult(int rc) {
    return rc == 0 ? "sent" : "not sent";
}

}  // namespace

CarPlaySource::CarPlaySource()
    : music_(nullptr),
      musicUser_(nullptr),
      release_(nullptr),
      releaseUser_(nullptr),
      asked_(false),
      shadowed_(false),
      readSent_(false),
      answered_(false),
      claimed_(false),
      ownSource_(false),
      closing_(false),
      ownRegistered_(false),
      blockAnswered_(false),
      readAtMs_(0),
      nowMs_(0),
      deviceLogged_(false),
      trackLines_(0),
      titles_(false),
      haveTrack_(false),
      trackGen_(0),
      endedPending_(false),
      shown_(false),
      shownGen_(0),
      loggedGen_(0),
      anySent_(false),
      lastSentMs_(0),
      resendWanted_(false),
      replaced_(false),
      resendAtMs_(0),
      titleLines_(0),
      foreignLines_(0),
      backLines_(0) {
    pthread_mutex_init(&mu_, nullptr);
}

CarPlaySource::~CarPlaySource() {
    pthread_mutex_destroy(&mu_);
}

void CarPlaySource::setTrack(const aa::MediaMetadata& m) {
    if (!titles_) {
        return;
    }
    pthread_mutex_lock(&mu_);
    track_ = m;
    haveTrack_ = !m.title.empty() || !m.artist.empty() || !m.album.empty();
    ++trackGen_;
    pthread_mutex_unlock(&mu_);
}

void CarPlaySource::sessionEnded() {
    if (!titles_) {
        return;
    }
    pthread_mutex_lock(&mu_);
    track_ = aa::MediaMetadata();
    haveTrack_ = false;
    ++trackGen_;
    endedPending_ = true;
    pthread_mutex_unlock(&mu_);
}

bool CarPlaySource::wants(const VmostMsgView& m) const {
    if (m.fblock == carplay::kFblock && m.inst == carplay::kInstance) {
        return true;
    }
    return ownSource_ && m.fblock == kStreamManagerFblock && m.inst == kStreamManagerInst && m.op > 0x8 &&
           (m.fkt == kFktStreamAllocate || m.fkt == kFktStreamDeAllocate);
}

void CarPlaySource::onMessage(const VmostMsgView& m) {
    if (ownSource_ && m.fblock == kStreamManagerFblock && m.inst == kStreamManagerInst) {
        handleStreamManager(m);
        return;
    }
    if (ownSource_ && m.op <= 0x8) {
        handleOwnRequest(m);
        return;
    }
    if (m.op > 0x8) {
        answered_ = true;  // a report: someone serves the source
        blockAnswered_.store(true);
    }
    if (m.fkt == carplay::kDeviceInfoFkt) {
        logDevice(m);
    } else if (m.fkt == carplay::kTrackInformationFkt) {
        logTrackInformation(m, monoMs());
    } else if (m.fkt == carplay::kCurrentAudioFileInfoFkt) {
        onAudioFileInfo(m);
    }
}

// CARPLAY's own track details (its status, or an error to a read): ours sent again soon (at the next tick) when they
// replaced ours while the music is on the route. Logged by their header only: the position and ResultData, never the
// texts.
void CarPlaySource::onAudioFileInfo(const VmostMsgView& m) {
    if (!titles_ || (m.op != 0xC && m.op != 0xF)) {
        return;
    }
    if (m.op == 0xC && shown_ && m.data && m.len == sent_.size() && memcmp(m.data, sent_.data(), m.len) == 0) {
        return;  // ours, as vmostd hands it to every reader of the function
    }
    const bool replace = m.op == 0xC && shown_ && musicOnRoute();
    if (replace) {
        replaced_ = true;
    }
    if (foreignLines_ >= kForeignLinesMax) {
        return;
    }
    ++foreignLines_;
    if (m.op == 0xF) {
        ELOG("CarPlay", "its track details (24.70 0xc9d): error 0x%02x",
             m.data && m.len ? static_cast<unsigned>(m.data[0]) : 0u);
        return;
    }
    char header[96] = "unreadable";
    const unsigned n = m.data && m.len >= 3 ? m.data[2] : 0;
    if (m.data && m.len >= 3 && n <= 16 && 3u + n <= m.len) {
        int at = snprintf(header, sizeof(header), "position %u, result data",
                          static_cast<unsigned>(m.data[0] << 8 | m.data[1]));
        for (unsigned i = 0; i < n && at > 0 && at < static_cast<int>(sizeof(header)) - 3; ++i) {
            at += snprintf(header + at, sizeof(header) - static_cast<size_t>(at), " %02x", m.data[3 + i]);
        }
    }
    ELOG("CarPlay", "its track details (24.70 0xc9d status), %u byte(s), %s: %s", static_cast<unsigned>(m.len), header,
         replace  ? "they replaced ours, sent again"
         : shown_ ? "ours kept (the music is not on the route)"
                  : "ours not shown");
}

// Once: which way iDrive sends its skips to CARPLAY, from the device record CARPLAY gives it.
void CarPlaySource::logDevice(const VmostMsgView& m) {
    if (deviceLogged_ || (m.op != 0xC && m.op != 0xF)) {
        return;
    }
    deviceLogged_ = true;
    carplay::DeviceRecord r;
    if (m.op == 0xF) {
        ELOG("CarPlay", "its device record (24.70 0xcc8): error 0x%02x to the read",
             m.data && m.len ? static_cast<unsigned>(m.data[0]) : 0u);
    } else if (!carplay::readDeviceRecord(m.data, m.len, r)) {
        ELOG("CarPlay",
             "its device record (24.70 0xcc8): none (%u byte(s)): iDrive's skips go to CARPLAY as TrackInformation "
             "0x434 increment and decrement",
             static_cast<unsigned>(m.len));
    } else {
        ELOG("CarPlay",
             "its device record (24.70 0xcc8): class %u, type %u, status %u: iDrive's skips go to CARPLAY as %s", r.cls,
             r.type, r.status,
             carplay::iap2Skips(r) ? "iAP2PlaybackControl 0xce0 (no answer)"
                                   : "TrackInformation 0x434 increment and decrement");
    }
}

// While the phone's music is on the route: CARPLAY's TrackInformation statuses and errors, the answers to iDrive's
// skips among them, with the time since the rocker's last release.
void CarPlaySource::logTrackInformation(const VmostMsgView& m, uint32_t nowMs) {
    if ((m.op != 0xC && m.op != 0xF) || !musicOnRoute() || trackLines_ >= kTrackLinesMax) {
        return;
    }
    ++trackLines_;
    char bytes[3 * 8 + 1] = "";
    for (unsigned i = 0; m.data && i < m.len && i < 8; ++i) {
        snprintf(bytes + 3 * i, sizeof(bytes) - 3 * i, " %02x", m.data[i]);
    }
    uint32_t at = 0;
    char when[48] = "no rocker release yet";
    if (release_ && release_(releaseUser_, &at)) {
        snprintf(when, sizeof(when), "%u ms after the rocker's last release", static_cast<unsigned>(nowMs - at));
    }
    ELOG("CarPlay", "TrackInformation 24.70 0x434: %s, %u byte(s)%s%s, %s", m.op == 0xF ? "error" : "status",
         static_cast<unsigned>(m.len), m.len ? ":" : "", bytes, when);
}

void CarPlaySource::queueReply(uint16_t addr, uint8_t fblock, uint8_t inst, uint16_t fkt, uint32_t op,
                               const uint8_t* data, size_t len) {
    PendingOut p;
    p.addr = addr;
    p.fblock = fblock;
    p.inst = inst;
    p.fkt = fkt;
    p.op = op;
    if (data && len) {
        p.data.assign(data, data + len);
    }
    pendingOut_.push_back(p);
}

void CarPlaySource::queueOwnError(uint16_t addr, uint16_t fkt, uint8_t code, int info) {
    uint8_t d[2] = {code, static_cast<uint8_t>(info & 0xFF)};
    queueReply(addr, carplay::kFblock, carplay::kInstance, fkt, kMostOpError, d, info >= 0 ? 2 : 1);
}

void CarPlaySource::queueAllocated(uint16_t addr, uint8_t nr) {
    std::vector<uint8_t> d;
    d.push_back(nr);
    d.push_back(0);
    const std::vector<uint8_t>& ch = aux_[nr - 1].channels;
    d.insert(d.end(), ch.begin(), ch.end());
    queueReply(addr, carplay::kFblock, carplay::kInstance, kFktAllocate, kMostOpStatus, d.data(), d.size());
}

void CarPlaySource::handleOwnRequest(const VmostMsgView& m) {
    if (m.fkt == kFktRequestConnection && m.op == kMostOpStartResultAck && m.len >= 7) {
        const uint8_t yes[5] = {m.data[0], m.data[1], m.data[2], m.data[3], 1};
        queueReply(m.addr, carplay::kFblock, carplay::kInstance, m.fkt, kMostOpResultAck, yes, sizeof(yes));
        return;
    }
    const bool sourceFkt = m.fkt == kFktAllocate || m.fkt == kFktDeAllocate || m.fkt == kFktSourceActivity;
    if (sourceFkt && m.op == 0x2) {
        if (m.len < (m.fkt == kFktSourceActivity ? 2 : 1)) {
            queueOwnError(m.addr, m.fkt, 0x05, -1);
            return;
        }
        const uint8_t nr = m.data[0];
        if (nr < 1 || nr > kSources) {
            queueOwnError(m.addr, m.fkt, 0x06, nr);
            return;
        }
        AuxChannel& s = aux_[nr - 1];
        if (m.fkt == kFktAllocate) {
            if (closing_ || (s.state != AuxChannel::kFree && s.state != AuxChannel::kAllocated)) {
                queueOwnError(m.addr, kFktAllocate, kErrorBusy, 0);
            } else if (s.state == AuxChannel::kAllocated) {
                queueAllocated(m.addr, nr);
            } else {
                const uint8_t d[4] = {carplay::kFblock, carplay::kInstance, nr, kAuxWidth[nr - 1]};
                s.state = AuxChannel::kAllocating;
                s.sinceMs = nowMs_;
                s.asker = m.addr;
                queueReply(0xFFFF, kStreamManagerFblock, kStreamManagerInst, kFktStreamAllocate, kMostOpStartResult, d,
                           sizeof(d));
            }
        } else if (m.fkt == kFktDeAllocate) {
            if (s.state == AuxChannel::kFree) {
                queueReply(m.addr, carplay::kFblock, carplay::kInstance, kFktDeAllocate, kMostOpStatus, &nr, 1);
            } else if (s.state == AuxChannel::kAllocated) {
                giveChannelsBack(nr, m.addr);
            } else if (s.state == AuxChannel::kDeallocating && !s.asker) {
                s.asker = m.addr;  // already on their way back, at the stop: told once they are
            } else {
                queueOwnError(m.addr, kFktDeAllocate, kErrorBusy, 0);  // never lost: asked again once it answered
            }
        } else {
            queueReply(m.addr, carplay::kFblock, carplay::kInstance, kFktSourceActivity, kMostOpStatus, m.data, 2);
        }
        return;
    }
    const uint8_t code = sourceFkt ? 0x04 : 0x03;
    if (m.op >= kMostOpStartResultAck && m.len >= 2) {
        const uint8_t d[3] = {m.data[0], m.data[1], code};
        queueReply(m.addr, carplay::kFblock, carplay::kInstance, m.fkt, kMostOpErrorAck, d, sizeof(d));
    } else {
        queueOwnError(m.addr, m.fkt, code, -1);
    }
}

void CarPlaySource::handleStreamManager(const VmostMsgView& m) {
    if (m.len < 3 || m.data[0] != carplay::kFblock || m.data[1] != carplay::kInstance || m.data[2] < 1 ||
        m.data[2] > kSources) {
        return;
    }
    const uint8_t nr = m.data[2];
    AuxChannel& s = aux_[nr - 1];
    if (m.fkt == kFktStreamAllocate && s.state == AuxChannel::kAllocating) {
        if (m.op == kMostOpStatus && m.len > 4) {
            size_t n = m.len - 4;
            if (n > 8) {
                n = 8;
            }
            s.channels.assign(m.data + 4, m.data + 4 + n);
            s.state = AuxChannel::kAllocated;
            queueAllocated(s.asker, nr);
        } else if (m.op == kMostOpStatus || m.op == kMostOpError) {
            s.state = AuxChannel::kFree;
            queueOwnError(s.asker, kFktAllocate, kErrorBusy, 0);
        }
    } else if (m.fkt == kFktStreamDeAllocate && s.state == AuxChannel::kDeallocating &&
               (m.op == kMostOpStatus || m.op == kMostOpError)) {
        s.state = AuxChannel::kFree;
        s.channels.clear();
        if (s.asker) {
            queueReply(s.asker, carplay::kFblock, carplay::kInstance, kFktDeAllocate, kMostOpStatus, &nr, 1);
        }
    }
}

void CarPlaySource::flushPending(VmostPort& port) {
    for (size_t i = 0; i < pendingOut_.size(); ++i) {
        const PendingOut& p = pendingOut_[i];
        VmostMsgOut out;
        out.addr = p.addr;
        out.fblock = p.fblock;
        out.inst = p.inst;
        out.fkt = p.fkt;
        out.reserved = 0;
        out.op = p.op;
        out.len = static_cast<uint16_t>(p.data.size());
        out.reserved2 = 0;
        out.data = p.data.empty() ? nullptr : p.data.data();
        out.channel = 0;
        port.send(out);
    }
    pendingOut_.clear();
}

int CarPlaySource::dueInMs(uint32_t nowMs) const {
    if (!asked_ || replaced_ || !pendingOut_.empty()) {
        return 0;
    }
    if (resendWanted_) {
        const int32_t left = static_cast<int32_t>(resendAtMs_ - nowMs);
        return left < 0 ? 0 : left > 1000 ? 1000 : static_cast<int>(left);
    }
    return 1000;
}

void CarPlaySource::tick(uint32_t nowMs, VmostPort& port) {
    answer(nowMs, port);
    if (!asked_) {
        asked_ = true;
        readAtMs_ = nowMs;
        copy(port, nullptr);
        return;
    }
    if (unserved(nowMs)) {
        claim(port);
    }
    if (titles_ && shadowed_) {
        showTrack(nowMs, port);
    }
}

// What the car and the stream manager are owed now.
void CarPlaySource::answer(uint32_t nowMs, VmostPort& port) {
    nowMs_ = nowMs;
    expireStreams(false);
    flushPending(port);
}

// Nobody serves the source, as far as can be told: the reads went, nothing came since, the unit is up for long enough.
bool CarPlaySource::unserved(uint32_t nowMs) const {
    return !claimed_ && readSent_ && !answered_ && nowMs >= kBootMs && nowMs - readAtMs_ >= kAnswerMs;
}

// The source registered as ours instead of the copy, once a run. vmostd refuses when another program owns it; without
// the stream manager's answers it is of no use, and given back. The copy is taken again then.
void CarPlaySource::claim(VmostPort& port) {
    claimed_ = true;
    port.shadow(carplay::kFblock, carplay::kInstance, false);
    shadowed_ = shown_ = false;
    const int br = port.registerBlock(carplay::kFblock, carplay::kInstance, true);
    const int mr = br == 0 ? port.shadow(kStreamManagerFblock, kStreamManagerInst, true) : -1;
    if (br == 0 && mr == 0) {
        ownSource_ = true;
        ownRegistered_.store(true);
        ELOG("CarPlay",
             "copy of CarPlay's source 24.70: given back, nobody answered there: the source is ours (%d), with a copy "
             "of f3.08 (%d)",
             br, mr);
        return;
    }
    char why[64];
    if (br == 0) {
        port.registerBlock(carplay::kFblock, carplay::kInstance, false);
        snprintf(why, sizeof(why), "copy of f3.08 refused (%d)", mr);
    } else {
        snprintf(why, sizeof(why), "registration refused (%d)", br);
    }
    copy(port, why);
}

// Android Auto stops with the source ours: the car's last requests answered and the channels given back to the stream
// manager, kGiveBackMs at most, then the source.
void CarPlaySource::release(VmostPort& port) {
    if (!ownSource_) {
        return;
    }
    closing_ = true;
    const uint32_t start = monoMs();
    for (bool read = false; port.linked(); read = true) {
        for (uint8_t nr = 1; nr <= kSources; ++nr) {
            if (aux_[nr - 1].state == AuxChannel::kAllocated) {
                giveChannelsBack(nr, 0);
            }
        }
        flushPending(port);
        if ((read && !streamsPending()) || monoMs() - start >= kGiveBackMs) {
            break;
        }
        port.pump(20);
    }
    if (port.linked()) {
        expireStreams(true);  // who still waits is told
        flushPending(port);
        port.registerBlock(carplay::kFblock, carplay::kInstance, false);
        port.shadow(kStreamManagerFblock, kStreamManagerInst, false);
    }
    forgetOwn();
}

void CarPlaySource::forgetOwn() {
    ownSource_ = false;
    ownRegistered_.store(false);
    pendingOut_.clear();
    for (AuxChannel& s : aux_) {
        s = AuxChannel();
    }
}

bool CarPlaySource::streamsPending() const {
    for (const AuxChannel& s : aux_) {
        if (s.state != AuxChannel::kFree) {
            return true;
        }
    }
    return false;
}

// A source's channels back to the stream manager; the asker told once it answered.
void CarPlaySource::giveChannelsBack(uint8_t nr, uint16_t asker) {
    AuxChannel& s = aux_[nr - 1];
    std::vector<uint8_t> d;
    d.push_back(carplay::kFblock);
    d.push_back(carplay::kInstance);
    d.push_back(nr);
    d.insert(d.end(), s.channels.begin(), s.channels.end());
    s.state = AuxChannel::kDeallocating;
    s.sinceMs = nowMs_;
    s.asker = asker;
    queueReply(0xFFFF, kStreamManagerFblock, kStreamManagerInst, kFktStreamDeAllocate, kMostOpStartResult, d.data(),
               d.size());
}

// The stream manager never answered (all: is no longer waited for): the asker gets an error (or its channels are taken
// as gone), and may ask again.
void CarPlaySource::expireStreams(bool all) {
    for (uint8_t nr = 1; nr <= kSources; ++nr) {
        AuxChannel& s = aux_[nr - 1];
        const bool allocating = s.state == AuxChannel::kAllocating;
        if ((!allocating && s.state != AuxChannel::kDeallocating) || (!all && nowMs_ - s.sinceMs < kStreamAnswerMs)) {
            continue;
        }
        s.state = AuxChannel::kFree;
        s.channels.clear();
        if (allocating) {
            queueOwnError(s.asker, kFktAllocate, kErrorBusy, 0);
        } else if (s.asker) {
            queueReply(s.asker, carplay::kFblock, carplay::kInstance, kFktDeAllocate, kMostOpStatus, &nr, 1);
        }
    }
}

// A copy of what CARPLAY says, and what it said last. notOurs: taken again, the source not ours for that reason.
void CarPlaySource::copy(VmostPort& port, const char* notOurs) {
    const int sr = port.shadow(carplay::kFblock, carplay::kInstance, true);
    shadowed_ = sr == 0;
    int tr = -1, dr = -1;
    if (shadowed_) {
        static const uint8_t none[1] = {0};
        VmostMsgOut m;
        buildVmostGet(m, carplay::kFblock, carplay::kInstance, carplay::kTrackInformationFkt, none);
        tr = port.send(m);
        static const uint8_t wholeArray[2] = {0x00, 0x00};  // [PosX][PosY]: every record
        buildVmostGet(m, carplay::kFblock, carplay::kInstance, carplay::kDeviceInfoFkt, wholeArray, sizeof(wholeArray));
        dr = port.send(m);
    }
    readSent_ = tr == 0 || dr == 0;
    ELOG("CarPlay", "copy of CarPlay's source 24.70: %s (%d); read (Get) 0x434 %s (%d), 0xcc8 %s (%d)%s%s",
         shadowed_ ? "OK" : "refused", sr, sendResult(tr), tr, sendResult(dr), dr,
         notOurs ? "; nobody answered there, not ours: " : "", notOurs ? notOurs : "");
    if (titles_) {
        int ar = -1;
        if (shadowed_) {
            static const uint8_t none[1] = {0};
            VmostMsgOut m;
            buildVmostGet(m, carplay::kFblock, carplay::kInstance, carplay::kCurrentAudioFileInfoFkt, none);
            ar = port.send(m);
        }
        if (!notOurs) {
            ELOG("CarPlay",
                 "the track's details on iDrive's CarPlay source: on; read (Get) 0xc9d %s (%d), shown while "
                 "the phone's music is on the car's route",
                 sendResult(ar), ar);
        }
    }
}

// The phone's track on iDrive's CarPlay source while its music is on the route; CARPLAY's own asked back once it is
// not, or the session ended.
void CarPlaySource::showTrack(uint32_t nowMs, VmostPort& port) {
    if (replaced_) {  // CARPLAY's own replaced ours: ours again in 100 ms, a second after the last at the soonest
        replaced_ = false;
        const uint32_t soon = nowMs + kReplaceAfterMs, allowed = lastSentMs_ + kTitleEveryMs;
        resendAtMs_ = static_cast<int32_t>(allowed - soon) > 0 ? allowed : soon;
        resendWanted_ = true;
    }
    const bool music = musicOnRoute();
    pthread_mutex_lock(&mu_);
    const bool ended = endedPending_;
    endedPending_ = false;
    const bool have = haveTrack_;
    const unsigned gen = trackGen_;
    const bool due =
        music && have &&
        (!shown_ || gen != shownGen_ || (resendWanted_ && static_cast<int32_t>(nowMs - resendAtMs_) >= 0)) &&
        (!anySent_ || nowMs - lastSentMs_ >= kTitleEveryMs);
    aa::MediaMetadata track;
    if (due) {
        track = track_;
    }
    pthread_mutex_unlock(&mu_);
    if (shown_ && (ended || !music)) {
        askBack(port, ended ? "the session ended" : "the music left the car's route");
    }
    if (!due) {
        return;
    }
    carplay::TrackUnits units;
    const std::vector<uint8_t> data = carplay::currentAudioFileInfo(track.title, track.artist, track.album, &units);
    VmostMsgOut m;
    buildVmostGet(m, carplay::kFblock, carplay::kInstance, carplay::kCurrentAudioFileInfoFkt, data.data(),
                  static_cast<uint16_t>(data.size()));
    m.op = kMostOpStatus;
    const int rc = port.send(m);
    anySent_ = true;
    lastSentMs_ = nowMs;
    resendWanted_ = false;
    if (rc == 0) {
        sent_ = data;
        shown_ = true;
        shownGen_ = gen;
    }
    if (gen != loggedGen_ && titleLines_ < kTitleLinesMax) {
        loggedGen_ = gen;
        ++titleLines_;
        ELOG("CarPlay",
             "track details %s to iDrive as CarPlay's (24.70 0xc9d status, %u bytes): title, artist and album of %u, "
             "%u and %u characters",
             rc == 0 ? "sent" : "not sent", static_cast<unsigned>(data.size()), static_cast<unsigned>(units.title),
             static_cast<unsigned>(units.artist), static_cast<unsigned>(units.album));
    }
}

// One read of CurrentAudioFileInfo: CARPLAY answers with its own status, which iDrive gets too.
void CarPlaySource::askBack(VmostPort& port, const char* why) {
    static const uint8_t none[1] = {0};
    VmostMsgOut m;
    buildVmostGet(m, carplay::kFblock, carplay::kInstance, carplay::kCurrentAudioFileInfoFkt, none);
    const int rc = port.send(m);
    shown_ = false;
    resendWanted_ = replaced_ = false;
    sent_.clear();
    if (backLines_ < kBackLinesMax) {
        ++backLines_;
        ELOG("CarPlay", "CarPlay's own track details asked back (Get 24.70 0xc9d) %s (%d): %s", sendResult(rc), rc,
             why);
    }
}

void CarPlaySource::finish(VmostPort& port) {
    if (shown_ && port.linked()) {
        askBack(port, "Android Auto stops");
    }
    release(port);
    if (shadowed_ && port.linked()) {
        port.shadow(carplay::kFblock, carplay::kInstance, false);
    }
    shadowed_ = false;
}

void CarPlaySource::connectionLost() {
    forgetOwn();
    shadowed_ = false;  // gone with the link
    shown_ = false;
}

}  // namespace evo
