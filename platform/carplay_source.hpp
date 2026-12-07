// Copyright (c) 2026 Jiraiya43
// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// CarPlay's source as iDrive sees it, AuxiliaryInput 0x24/0x70, served by BMW's CARPLAY: read with sound through
// Android Auto (the box) only, while the car plays the phone's music on CarPlay's route.

// With the phone's music on 0x315 iDrive believes CarPlay plays, and its skip service (HmiMain3D CEntSkipService) sends
// the wheel's skips to CARPLAY on 0x24/0x70, never to us. vmostd gives a copy registration (shadow) only the reports
// of a block (OpType > 8: statuses, results, errors), never the requests other clients send to it (OpType <= 8 goes to
// the block's owner alone: vmostd's send-to-clients @0x1a95c checks the owners' bitmap for those, the copies' for the
// reports): iDrive's skip commands cannot be read here. What can be read is what CARPLAY says:
//   0xCC8 DeviceInfo2  Status [PosX][PosY] then records {DeviceNum, DeviceStatus, DeviceClass, DeviceType, name,
//                      serial} (libhmil6services CAuxIn_DeviceInfo2::readRecord @0x31758b). iDrive skips by
//                      iAP2PlaybackControl 0xCE0 (Start, one byte: 0x02/0x82 previous, 0x03/0x83 next) when record 0's
//                      class is valid (not 0, 1 or 0xFF: CDevMusicDatabase::isAuxIn_DeviceClassValid) and its type is
//                      8 (isiAP2Supported); otherwise by TrackInformation 0x434 Increment / Decrement (OpType 3 / 4,
//                      one ULong). CARPLAY writes class 2 and type 8 only once an iPhone opened its Bluetooth iAP.
//   0x434 TrackInformation  CARPLAY answers an Increment or a Decrement with its Status (its stub sends the status
//                      after the handler, CStbAuxiliaryInput::CTrackInformation::onIncomingMessage): such a status
//                      right after a wheel press tells that iDrive's skip reached CARPLAY. Its Start of 0xCE0 has no
//                      answer.
// One copy registration of 0x24/0x70 and one read (Get) each of 0x434 and 0xCC8, which open vmostd's filter for their
// statuses (evo_knob.hpp); CARPLAY answers a read to the head unit's address, so iDrive gets the same answers again.
// Logged: the copy and the reads (one line), record 0 of DeviceInfo2 (once: which way iDrive skips), and each
// TrackInformation status or error while the music is on the route, with how long after the rocker's last release (20
// lines a run). Nothing else is sent.
#ifndef ENTRY_AAD_PLATFORM_CARPLAY_SOURCE_HPP
#define ENTRY_AAD_PLATFORM_CARPLAY_SOURCE_HPP

#include <stddef.h>
#include <stdint.h>

#include "vmost_client.hpp"

namespace evo {

namespace carplay {

const uint8_t kFblock = 0x24, kInstance = 0x70;  // AuxiliaryInput, CARPLAY's instance
const uint16_t kTrackInformationFkt = 0x434;
const uint16_t kDeviceInfoFkt = 0xCC8;

// Record 0 of a DeviceInfo2 status, its first four bytes.
struct DeviceRecord {
    uint8_t number, status, cls, type;
};
// False when the status holds no whole record 0 (an empty array: no device ever).
inline bool readDeviceRecord(const uint8_t* data, size_t len, DeviceRecord& out) {
    if (!data || len < 6 || data[0] > 1) {  // [PosX][PosY]: the whole array (0) or its first record (1)
        return false;
    }
    out.number = data[2];
    out.status = data[3];
    out.cls = data[4];
    out.type = data[5];
    return true;
}
// iDrive's choice for this record: iAP2PlaybackControl (true) or TrackInformation (false).
inline bool iap2Skips(const DeviceRecord& r) {
    return r.cls != 0 && r.cls != 1 && r.cls != 0xFF && r.type == 8;
}

}  // namespace carplay

class CarPlaySource : public VmostPeer {
public:
    using MusicQuery = bool (*)(void* user);                    // CarAudio::musicOnRoute
    using ReleaseQuery = bool (*)(void* user, uint32_t* atMs);  // EvoKnob::rockerRelease

    CarPlaySource();
    // Before the reader starts.
    void setMusicQuery(MusicQuery q, void* user) {
        music_ = q;
        musicUser_ = user;
    }
    void setRockerRelease(ReleaseQuery q, void* user) {
        release_ = q;
        releaseUser_ = user;
    }

    // ---- VmostPeer (the controller reader's thread) ----
    bool wants(const VmostMsgView& m) const override;
    void onMessage(const VmostMsgView& m) override;
    int dueInMs(uint32_t nowMs) const override;
    void tick(uint32_t nowMs, VmostPort& port) override;
    void finish(VmostPort& port) override;
    void connectionLost() override;

private:
    bool musicOnRoute() const { return music_ && music_(musicUser_); }
    void logDevice(const VmostMsgView& m);
    void logTrackInformation(const VmostMsgView& m, uint32_t nowMs);

    MusicQuery music_;
    void* musicUser_;
    ReleaseQuery release_;
    void* releaseUser_;
    bool asked_;     // the copy and the reads, at the first tick
    bool shadowed_;  // the copy taken, until given back or the link lost
    bool deviceLogged_;
    unsigned trackLines_;
};

}  // namespace evo

#endif
