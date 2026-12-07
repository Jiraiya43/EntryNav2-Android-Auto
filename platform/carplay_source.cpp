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
      trackLines_(0) {}

bool CarPlaySource::wants(const VmostMsgView& m) const {
    return m.fblock == carplay::kFblock && m.inst == carplay::kInstance;
}

void CarPlaySource::onMessage(const VmostMsgView& m) {
    if (m.fkt == carplay::kDeviceInfoFkt) {
        logDevice(m);
    } else if (m.fkt == carplay::kTrackInformationFkt) {
        logTrackInformation(m, monoMs());
    }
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

int CarPlaySource::dueInMs(uint32_t) const {
    return asked_ ? 1000 : 0;
}

void CarPlaySource::tick(uint32_t, VmostPort& port) {
    if (asked_) {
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
}

void CarPlaySource::finish(VmostPort& port) {
    if (shadowed_ && port.linked()) {
        port.shadow(carplay::kFblock, carplay::kInstance, false);
    }
    shadowed_ = false;
}

void CarPlaySource::connectionLost() {
    shadowed_ = false;  // gone with the link
}

}  // namespace evo
