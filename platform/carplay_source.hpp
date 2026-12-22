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
// lines a run).
//
// The track's details on iDrive's CarPlay source (showTrackDetails: the service always shows them): one more read (Get)
// of CurrentAudioFileInfo 0xC9D at the start, then, while the phone's music is on the route, the phone's title, artist
// and album sent as CARPLAY sends them (audio_file_info.hpp: a Status of 0x24/0x70 0xC9D to 0xFFFF), at each new track
// and at most once a second; sent again 100 ms after CARPLAY's own status replaced it (a second after the last at the
// soonest). Once the music leaves the route, the session ends or Android Auto stops, one read of 0xC9D asks CARPLAY for
// its own again (CARPLAY answers a read with its status: iDrive gets it back). Logged without the texts: one line per
// track (50 a run), CARPLAY's statuses by their header (5), each read asked back (10).
#ifndef ENTRY_AAD_PLATFORM_CARPLAY_SOURCE_HPP
#define ENTRY_AAD_PLATFORM_CARPLAY_SOURCE_HPP

#include <pthread.h>
#include <stddef.h>
#include <stdint.h>

#include <atomic>
#include <vector>

#include "audio_file_info.hpp"
#include "media_metadata.hpp"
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

    // The source is ours, registered in a car where CARPLAY does not run (CarAudio::setSourceReady); any thread.
    static bool ownSourceRegistered(void* self) {
        return self && static_cast<const CarPlaySource*>(self)->ownRegistered_.load();
    }

    CarPlaySource();
    ~CarPlaySource();
    // Before the reader starts. Whether BMW's CARPLAY runs (CarAudio::carPlayRunning): when it does not, the source is
    // ours, and the car's requests for its sound are answered here. Never ours without this query.
    void setCarPlayQuery(bool (*runs)()) { carPlayRuns_ = runs; }
    void setMusicQuery(MusicQuery q, void* user) {
        music_ = q;
        musicUser_ = user;
    }
    void setRockerRelease(ReleaseQuery q, void* user) {
        release_ = q;
        releaseUser_ = user;
    }
    // The track's details on iDrive's CarPlay source, before the reader starts (the service: always). Off by default.
    void showTrackDetails(bool on) { titles_ = on; }
    // The phone's track details, when they change (the session thread): shown while the music is on the route.
    void setTrack(const aa::MediaMetadata& m);
    // The session ended (its thread): its details forgotten, CARPLAY's own asked back if ours were shown.
    void sessionEnded();

    // ---- VmostPeer (the controller reader's thread) ----
    bool wants(const VmostMsgView& m) const override;
    void onMessage(const VmostMsgView& m) override;
    int dueInMs(uint32_t nowMs) const override;
    void tick(uint32_t nowMs, VmostPort& port) override;
    void finish(VmostPort& port) override;
    void connectionLost() override;

private:
    CarPlaySource(const CarPlaySource&);
    CarPlaySource& operator=(const CarPlaySource&);
    bool musicOnRoute() const { return music_ && music_(musicUser_); }
    void logDevice(const VmostMsgView& m);
    void logTrackInformation(const VmostMsgView& m, uint32_t nowMs);
    void onAudioFileInfo(const VmostMsgView& m);
    void showTrack(uint32_t nowMs, VmostPort& port);
    void askBack(VmostPort& port, const char* why);
    void copy(VmostPort& port);
    bool claim(VmostPort& port);
    void release(VmostPort& port);
    void forgetOwn();
    void checkOwner(uint32_t nowMs, VmostPort& port);
    void expireStreams();
    void handleOwnRequest(const VmostMsgView& m);
    void handleStreamManager(const VmostMsgView& m);
    void queueReply(uint16_t addr, uint8_t fblock, uint8_t inst, uint16_t fkt, uint32_t op, const uint8_t* data,
                    size_t len);
    void queueOwnError(uint16_t addr, uint16_t fkt, uint8_t code, int info);
    void queueAllocated(uint16_t addr, uint8_t nr);
    void flushPending(VmostPort& port);

    struct PendingOut {
        uint16_t addr;
        uint8_t fblock;
        uint8_t inst;
        uint16_t fkt;
        uint32_t op;
        std::vector<uint8_t> data;
    };
    struct AuxChannel {
        enum State { kFree, kAllocating, kAllocated, kDeallocating };
        State state;
        uint16_t asker;
        uint32_t sinceMs;  // its request to the stream manager
        std::vector<uint8_t> channels;
        AuxChannel() : state(kFree), asker(0), sinceMs(0) {}
    };

    MusicQuery music_;
    void* musicUser_;
    ReleaseQuery release_;
    void* releaseUser_;
    bool (*carPlayRuns_)();
    bool asked_;      // the copy and the reads, at the first tick
    bool shadowed_;   // the copy taken, until given back or the link lost
    bool ownSource_;  // 24.70 registered directly when BMW's CARPLAY is not present
    bool streamShadowed_;
    std::atomic<bool> ownRegistered_;
    bool claimRefused_, absentBefore_;
    uint32_t checkAtMs_, nowMs_;
    AuxChannel aux_[9];
    std::vector<PendingOut> pendingOut_;
    bool deviceLogged_;
    unsigned trackLines_;
    // The track's details. Set before the reader starts.
    bool titles_;
    // Written by the session thread, read by the reader's: the phone's details, a count of their changes (each
    // session's end one too), and a session's end not yet handled.
    pthread_mutex_t mu_;
    aa::MediaMetadata track_;
    bool haveTrack_;
    unsigned trackGen_;
    bool endedPending_;
    // The reader's thread only.
    bool shown_;  // ours sent, not asked back since: what iDrive has, unless CARPLAY replaced it
    unsigned shownGen_, loggedGen_;
    std::vector<uint8_t> sent_;  // the last Status's data, to tell CARPLAY's own from ours
    bool anySent_;
    uint32_t lastSentMs_;
    bool resendWanted_;
    bool replaced_;  // CARPLAY's own replaced ours: the next tick sets when ours goes again
    uint32_t resendAtMs_;
    unsigned titleLines_, foreignLines_, backLines_;
};

}  // namespace evo

#endif
