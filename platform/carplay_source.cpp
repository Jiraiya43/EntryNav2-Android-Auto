// Copyright (c) 2026 Jiraiya43
// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// CarPlay's source as iDrive sees it, read for the log (carplay_source.hpp).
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
    return m.fblock == carplay::kFblock && m.inst == carplay::kInstance;
}

void CarPlaySource::onMessage(const VmostMsgView& m) {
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

int CarPlaySource::dueInMs(uint32_t nowMs) const {
    if (!asked_ || replaced_) {
        return 0;
    }
    if (resendWanted_) {
        const int32_t left = static_cast<int32_t>(resendAtMs_ - nowMs);
        return left < 0 ? 0 : left > 1000 ? 1000 : static_cast<int>(left);
    }
    return 1000;
}

void CarPlaySource::tick(uint32_t nowMs, VmostPort& port) {
    if (asked_) {
        if (titles_ && shadowed_) {
            showTrack(nowMs, port);
        }
        return;
    }
    asked_ = true;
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
    ELOG("CarPlay", "copy of CarPlay's source 24.70: %s (%d); read (Get) 0x434 %s (%d), 0xcc8 %s (%d)",
         shadowed_ ? "OK" : "refused", sr, sendResult(tr), tr, sendResult(dr), dr);
    if (titles_) {
        int ar = -1;
        if (shadowed_) {
            static const uint8_t none[1] = {0};
            VmostMsgOut m;
            buildVmostGet(m, carplay::kFblock, carplay::kInstance, carplay::kCurrentAudioFileInfoFkt, none);
            ar = port.send(m);
        }
        ELOG("CarPlay",
             "the track's details on iDrive's CarPlay source (experimental): on; read (Get) 0xc9d %s (%d), shown while "
             "the phone's music is on the car's route",
             sendResult(ar), ar);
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
    if (shadowed_ && port.linked()) {
        port.shadow(carplay::kFblock, carplay::kInstance, false);
    }
    shadowed_ = false;
}

void CarPlaySource::connectionLost() {
    shadowed_ = false;  // gone with the link
    shown_ = false;
}

}  // namespace evo
