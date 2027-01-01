// Copyright (c) 2026 Jiraiya43
// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Android Auto Bluetooth SPP link over the car's Alps "Evolution" Bluetooth stack, through D-Bus.

// D-Bus interface of the Alps stack, as the BMW Bluetooth services use it:
//   service org.alps.evolution, object /org/alps/evolution/hli
//   org.alps.evo.SPP: BtApplSppSetUuidReq(y instance, q length, ay data)
//                     BtApplSppDataReq(y instance, q length, ay data)
//                     signals BtApplSppSetUuidCfm(y instance, y status), BtApplSppDataInd(y instance, q length, ay
//                     data), BtApplSppDataCfm(y instance, y status), BtApplSppSendInd(y instance),
//                     BtApplSppDataSendFcInd(y, y)
//   org.alps.evo.DM:  BtApplDeviceDisconnectReq(t function, y instance)
//                     signals BtApplDeviceConnectInd(y status, ay address, t function, y instance)
//                     BtApplDeviceDisconnectInd(y status, ay address, y reason, t function, y instance)
//   Functions: 1 SPP (on its instance), 2 calls (hands-free), 4 audio (streaming), 32 phonebook, 1024 messages; the
//   last four on instance 0. Disconnection reasons (btmbt): 1 the car, 2 the other side, 3 exception, 4 link loss.
//   Calls and audio are connected through the other face of the same daemon (evo_genivi_bt), as btmbt does: service
//   org.bluez, object /org/bluez/hci1/dev_<address>, org.bluez.HandsfreeGateway.Connect() for the calls and
//   org.bluez.Device.ConnectProfile(s UUID of the audio source) for the audio. The answer comes once connected, or is
//   an error: org.bluez.Error.AlreadyConnected, InProgress, Failed... Not org.alps.evo.DM's BtApplDeviceConnectReq:
//   it takes only serial links, the phonebook and messages, and refused both with status 3 (illegal parameter), 173
//   times out of 173 in the logs of several cars, while this service used it (0.13.0-rc.12 to 1.2.0-rc.9).
//   SetUuid data (as btmbt's CDBUSBluetoothSender::sendSPPBtApplSppSetUuidReq builds it):
//     [type][initiator UUID][type][UUID of the local SDP record], type 1/2/3 = 16/32/128-bit UUID
//   No virtual serial port: the kernel has no evo_bvd (bvd_tty), so the data goes through D-Bus.
//
// The link is handed to the core (wireless_setup) as a file descriptor: one end of a socketpair whose other end is
// served by the D-Bus thread (DataInd -> write, read -> DataReq).
#ifndef ENTRY_AAD_PLATFORM_ALPS_SPP_HPP
#define ENTRY_AAD_PLATFORM_ALPS_SPP_HPP

#include <stddef.h>
#include <stdint.h>

#include <atomic>
#include <string>
#include <vector>

namespace evo {

// Android Auto UUID the phone looks for in the car's SDP records.
static const char* const kAaUuid = "4de17a00-52cb-11e6-bdf4-0800200c9a66";

// How long a start waits for the stack to confirm a request. It answers within 0.35 s (49 starts in the logs kept), but
// does one thing at a time: on an X2 F39 it answered nothing for 5.5 s while the unit was starting, and for 6 s around
// a phone that walked away (#530). Given up after 2 s, Android Auto stayed off until the driver started it by hand.
const int kStackAnswerMs = 30000;

// "4de17a00-52cb-..." -> 16 big-endian bytes. false if the string is not a 128-bit UUID.
bool parseUuid128(const char* s, uint8_t out[16]);
// BtApplSppSetUuidReq payload: [3][initiator uuid][3][record uuid] (34 bytes for two 128-bit UUIDs).
std::vector<uint8_t> buildSetUuidPayload(const uint8_t initUuid[16], const uint8_t recUuid[16]);
// Whether BtApplReadConfigurationReq answers with this slot's own value. The Alps stack keeps one copy of each SPP
// setting per slot (id + 0x50 * slot, libevo_btappl.so configuration table) and gen_SetConfig writes that copy, but
// gen_GetConfig adds the offset for slot 1 only: slots 2 to 5 are answered with slot 0's value (seen on the car: the
// interface of slot 5 written to 1 read back as 0). There a write is confirmed by its own status, never read back.
inline bool slotConfigurationReadable(unsigned slot) {
    return slot <= 1;
}

// Queries the system D-Bus daemon for the UID owning org.alps.evolution (read-only). Returns >= 0 on success, -1 if
// unavailable. On EntryNav2, evo_genivi_bt owns org.alps.evolution on D-Bus while its sibling evo_hli_socket maps
// libevo_btappl.so under the same service user (btmbt); authenticating the UID pins SppSnapshotReader to that user.
int queryAlpsServiceUid();

class AlpsSppLink {
public:
    AlpsSppLink(const AlpsSppLink&) = delete;
    AlpsSppLink& operator=(const AlpsSppLink&) = delete;
    AlpsSppLink();
    ~AlpsSppLink();

    // The waits for the stack's confirmations end as soon as *stop is not 0 (the service asked to stop). Before
    // start().
    void setStop(const std::atomic<int>* stop);
    // Connects to the system bus, subscribes to the SPP/DM signals, starts the dispatch thread.
    bool start(uint8_t instance);
    void stop();

    // Publishes the UUID on the instance (BtApplSppSetUuidReq) and waits for BtApplSppSetUuidCfm.
    // Returns its status (0 expected), kUnanswered when it was sent and not answered in time, or -1 when it was not
    // sent. An answer does not say which request it is for: while one is due, only the same UUIDs are sent again.
    static const int kUnanswered = -2;
    int registerUuid(const char* uuid, int timeoutMs);
    // Exact, validated UUID pair for restoration (16/32/128-bit UUIDs).
    int registerUuidPayload(const std::vector<uint8_t>& payload, int timeoutMs);
    // Writes 0x6203, then reads it back where the stack can (slotConfigurationReadable).
    bool setDataInterface(uint8_t value, int timeoutMs);
    // Only this SPP instance (function=1); never disconnect all BMW profiles.
    bool requestSppDisconnect();
    // While a wireless session runs, asks the stack to connect again the calls or audio of the phone (the device whose
    // Android Auto link opened) that dropped on their own, when PhoneAudioRecall says (phone_audio_recall.hpp). Called
    // on every turn of the wireless loop, with whether a session runs and the monotonic time in ms. Nothing in monitor
    // mode.
    void keepPhoneAudio(bool sessionRunning, uint32_t nowMs);

    // Waits for the phone to open the link (DeviceConnectInd or first DataInd on our instance).
    // Returns a fd (read/write of a transparent byte stream), or -1 after timeoutMs.
    // The fd is borrowed: do not close() it; closeLink() closes it once I/O has ended.
    // A disconnection reads as EOF; the fd is never recycled under the reader. A connection that comes while the
    // previous link is still held (not closed yet, or its last bytes not read) opens once that link is closed, with
    // what the phone sent meanwhile.
    int waitLink(int timeoutMs);
    void closeLink();
    void interruptLink();  // wakes the reader (EOF) without closing its fd; then join, then closeLink/stop
    bool linkUp();

    // Monitor mode: logs SPP/DM metadata; refuses UUID registration, DataReq and configuration writes.
    // Explicit readConfiguration/introspect calls stay allowed (read-only).
    void setMonitorOnly(bool on);  // before start() only
    // Read-only call: BtApplReadConfigurationReq(instance, id) -> BtApplReadConfigurationCfm.
    bool readConfiguration(uint8_t instance, uint16_t id, std::vector<uint8_t>& out, int timeoutMs);
    // Standard D-Bus introspection (read-only).
    std::string introspect(const char* path);

    // Checks that configuration 0x6203 == 1. Writes it only when allowWrite is set, waits for the confirmation,
    // then reads the configuration back. Refused in monitor mode. On a slot the stack cannot read back
    // (slotConfigurationReadable), it is written to 1 and the write's confirmation is the proof.
    bool ensureDataInterface(bool allowWrite, int timeoutMs);

    bool running();

private:
    struct Impl;
    Impl* p_;
};

}  // namespace evo

#endif
