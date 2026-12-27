// Copyright (c) 2026 Jiraiya43
// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The car's vMOST client library, loaded at run time: its functions, vmostd's socket and the message layout.

// libvmostclient.so.1 is loaded with dlopen. The functions used:
//   vmostConnect(cb, user, 0)            no GLib thread: the caller runs vmostProcessMessages itself
//   vmostFblockShadowRegister(fb, inst)  / Deregister; vmostFileDescriptorGet(&fd); vmostDisconnect()
//   vmostMostMsgSend(msg)                a message laid out as VmostMsgOut
//   vmostOwnAddrGet(&addr)               this unit's address on the ring, when the library has it (optional)
//   vmostMostPacketizerFlush(addr, fb, inst, fkt, op)  the messages sent on channel 2, out as one packet (optional)
//   cb(msg, user); msg: +0 u16 address, +2 u8 FBlock, +3 u8 instance, +4 u16 function, +8 u32 OpType,
//                       +12 u16 length, +16 data pointer (the library sets it to msg+0x18).
// vmostConnect retries forever when the daemon's socket is missing: load() never opens the library without one.
// Users: the controller and volume reader (evo_knob), which lends its connection to the cluster's guidance fields
// (kombi_most), the hotspot request (evo_wlan), and the clean ECU reset (evo_reboot).
//
// When the connection breaks, the car's library (libvmostclient.so.1.6.0, read in the copy of the car's system, then
// run under QEMU with its own glibc 2.15 and GLib) does this:
//   - a read or a write that fails calls its own vmostDisconnect: in vmostProcessMessages, in vmostMostMsgSend, in the
//     packetizer's flush, and in the exchange a (de)registration waits on;
//   - vmostDisconnect (and disconnectFromServer under it) never looks whether it is still connected: each call closes
//     the socket again and frees the message queue again. A second one aborts in glibc (free(): invalid pointer):
//     seen 12 times in car logs of 0.13.0-rc.10, when vmostd stopped before the service as the car switched off;
//   - vmostFblockShadowRegister and vmostFblockShadowDeregister do not look either: once disconnected, they write on
//     the closed socket, fail, and so disconnect a second time;
//   - vmostMostMsgSend, vmostProcessMessages and the packetizer's flush do look: 26 without a connection, nothing done;
//   - it exports its state as a data symbol, 'connected' (4 bytes): 1 from vmostConnect, 0 once disconnected.
// So VmostClient reads 'connected' too, when the library has it, and calls disconnect, register and deregister only
// while the library still holds its connection, once for disconnect; it says once when it skips one. Its users see a
// connection the library dropped itself through linked(), as a lost connection. Without 'connected', as before.
#ifndef ENTRY_AAD_PLATFORM_VMOST_CLIENT_HPP
#define ENTRY_AAD_PLATFORM_VMOST_CLIENT_HPP

#include <stddef.h>
#include <stdint.h>

#include <string>

namespace evo {

// MOST operation types used by this program.
const uint32_t kMostOpSet = 0x0, kMostOpGet = 0x1, kMostOpStartResultAck = 0x6, kMostOpStatus = 0xC;

// A received message, read from the structure the callback gets.
struct VmostMsgView {
    uint16_t addr;
    uint8_t fblock;
    uint8_t inst;
    uint16_t fkt;
    uint32_t op;
    uint16_t len;
    const uint8_t* data;
};
// Defensive read of the structure the callback receives.
bool parseVmostMsg(const void* msg, VmostMsgView& out);

// Message sent: same layout as a received one, 24 bytes on 32-bit ARM, as vmostctl builds it.
struct VmostMsgOut {
    uint16_t addr;  // 0xFFFF: address resolved by vmostd/IMC (the filter bit is set before routing)
    uint8_t fblock, inst;
    uint16_t fkt, reserved;
    uint32_t op;  // 1 = Get
    uint16_t len, reserved2;
    const uint8_t* data;
    uint32_t channel;  // 0, as vmostctl; kMostPacketChannel
};
// The messages of this channel wait in vmostd's packetizer until a flush sends them as one packet: how the BMW
// navigation talks to an F-series cluster (kombi_most.hpp). As read in vmostd, not measured: without a flush, they
// leave by themselves after about 200 ms.
const uint32_t kMostPacketChannel = 2;
// Read-only request (Get, OpType 1). data/len: its parameters (none for a plain property).
void buildVmostGet(VmostMsgOut& m, uint8_t fblock, uint8_t inst, uint16_t fkt, const uint8_t* data, uint16_t len = 0);

// MOST's Notification function, which every function block has: a device asks a block for a property's Status
// messages, sent to its own address from then on, the first one in answer (the volume level, evo_knob.hpp).
const uint16_t kMostFktNotification = 0x001;
// Notification.Set with SetFunction for one property: [1, the device's address (2 bytes), the property (2 bytes)], as
// iDrive's own proxies build it (libhmiservices.so CPxyBase::CNotification::set, from CSvcFunctionProxy::
// sendSetNotification) and as vmostd reads it to open its filter for that property. data holds the 5 bytes until sent.
void buildVmostNotificationSet(VmostMsgOut& m, uint8_t fblock, uint8_t inst, uint16_t device, uint16_t fkt,
                               uint8_t (&data)[5]);
// An address a device can have on the ring: not 0, not 0xFFFF (none), not a group or the broadcast (0x0300 to 0x03FF).
inline bool isMostNodeAddress(uint16_t a) {
    return a != 0 && a != 0xFFFF && (a < 0x0300 || a > 0x03FF);
}

// The library and every function this program calls, which the compatibility check looks for (aa-supervisor --compat).
const char kVmostLibrary[] = "libvmostclient.so.1";
const char* const kVmostFunctions[] = {
    "vmostConnect",           "vmostFblockShadowRegister", "vmostFblockShadowDeregister",
    "vmostFileDescriptorGet", "vmostProcessMessages",      "vmostDisconnect",
    "vmostMostMsgSend"};
const size_t kVmostFunctionCount = sizeof(kVmostFunctions) / sizeof(kVmostFunctions[0]);

using VmostCallback = void (*)(void* msg, void* user);

// The library's state, read by VmostClient when it is there (top of this file).
const char kVmostConnectedSymbol[] = "connected";
// This unit's own address on the ring, as BMW's own vMOST framework reads it when it connects (libvmostcpp.so
// VMOSTDispatcher::connect): vmostOwnAddrGet(&address), an exchange with vmostd like a registration, 0 when answered.
// Optional, so not in kVmostFunctions: without it, the volume level comes as before (evo_knob.hpp).
const char kVmostOwnAddressFunction[] = "vmostOwnAddrGet";
// Optional too: without it, the cluster is only sent single messages.
const char kVmostFlushFunction[] = "vmostMostPacketizerFlush";
// And these: a block served by us. vmostd hands its owner the requests made to it, and refuses a second owner.
const char kVmostBlockRegisterFunction[] = "vmostFblockRegister";
const char kVmostBlockDeregisterFunction[] = "vmostFblockDeregister";

// libvmostclient with its functions resolved. The library keeps static state and GLib objects: only a short session
// unloads it (evo_wlan); the controller reader keeps it until the process exits. Nothing is unloaded on destruction.
class VmostClient {
public:
    enum Load { kLoaded, kNoDaemon, kNoLibrary, kNoSymbols };
    // What the library's send and read return without a connection; register and deregister return it too once
    // VmostClient no longer calls them.
    enum { kNotConnected = 26 };
    VmostClient();
    // vmostd's socket first, then the library, then every function of kVmostFunctions, then 'connected' (optional).
    // On kNoLibrary, error() holds the loader's message. Anything but kLoaded leaves the library closed.
    Load load();
    const std::string& error() const { return error_; }
    void unload();
    bool loaded() const { return lib_ != nullptr; }

    // The library's functions: as they are, except register, deregister, own address and disconnect (top of this
    // file).
    int connect(VmostCallback cb, void* user, int flags);
    int shadowRegister(uint8_t fblock, uint8_t inst);
    int shadowDeregister(uint8_t fblock, uint8_t inst);
    // kVmostBlockRegisterFunction and its reverse; kNoFunction when the library lacks them.
    int blockRegister(uint8_t fblock, uint8_t inst);
    int blockDeregister(uint8_t fblock, uint8_t inst);
    // kVmostOwnAddressFunction, only while the library holds its connection, as a registration; kNoFunction when the
    // library lacks it. *addr is set only on 0.
    enum { kNoFunction = -1 };
    int ownAddress(uint16_t* addr);
    int fileDescriptorGet(int* fd);
    int processMessages();
    int send(void* msg);
    // kVmostFlushFunction: the messages waiting for that device's block, out as one packet of this function, a Set
    // (OpType 0). 0 when vmostd took it; kNoFunction when the library lacks it.
    bool canFlush() const { return flush_ != nullptr; }
    int packetizerFlush(uint16_t addr, uint8_t fblock, uint8_t inst, uint16_t fkt);
    // Once after a connect, and only while the library still holds its connection: 0 without calling it otherwise.
    int disconnect();
    // From a successful connect until disconnect, or until the library dropped the connection itself (its 'connected'
    // back to 0, after a failed read or write). Without 'connected', only the first.
    bool linked() const;

private:
    // linked(), or says once why the library's what is not called.
    bool usable(const char* what);
    int (*connect_)(VmostCallback, void*, int);
    int (*shadowRegister_)(uint8_t, uint8_t);
    int (*shadowDeregister_)(uint8_t, uint8_t);
    int (*fileDescriptorGet_)(int*);
    int (*processMessages_)();
    int (*disconnect_)();
    int (*send_)(void*);
    int (*ownAddress_)(uint16_t*);                                  // optional, or null
    int (*blockRegister_)(uint8_t, uint8_t);                        // optional, or null
    int (*blockDeregister_)(uint8_t, uint8_t);                      // optional, or null
    int (*flush_)(uint16_t, uint8_t, uint8_t, uint16_t, uint32_t);  // optional, or null
    const volatile int* libraryConnected_;                          // the library's 'connected', or null
    bool open_;                                                     // between a successful connect() and disconnect()
    bool skipNoted_;                                                // once per connection
    void* lib_;
    std::string error_;
};

// Host tests: a fake vmostd socket and client library instead of the car's.
void setVmostForTest(const char* socketPath, const char* library);

// The controller reader's connection, lent to another user of the bus (the cluster's guidance fields,
// platform/kombi_most.hpp): the service keeps a single vmostd connection, on the controller reader's thread.
// Once the library has dropped the connection, send and shadow return VmostClient::kNotConnected without writing
// anything, pump returns at once, and the reader stops before its next turn: connectionLost instead of finish.
class VmostPort {
public:
    virtual ~VmostPort() {}
    virtual int send(VmostMsgOut& m) = 0;  // 0: handed to vmostd
    virtual int shadow(uint8_t fblock, uint8_t inst, bool on) = 0;
    // A block of our own, or given back (VmostClient::blockRegister); 0: done.
    virtual int registerBlock(uint8_t fblock, uint8_t inst, bool on) {
        (void)fblock;
        (void)inst;
        (void)on;
        return VmostClient::kNoFunction;
    }
    virtual void pump(int ms) = 0;          // reads what arrives for that long; only when the reader is closing
    virtual bool linked() { return true; }  // the connection still holds (a refused send may be tried again)
    // vmostd's packetizer (VmostClient::packetizerFlush); without it, nothing may be sent on kMostPacketChannel.
    virtual bool canFlush() { return false; }
    virtual int flush(uint16_t addr, uint8_t fblock, uint8_t inst, uint16_t fkt) {
        (void)addr;
        (void)fblock;
        (void)inst;
        (void)fkt;
        return VmostClient::kNoFunction;
    }
};

// That other user. All calls on the controller reader's thread.
class VmostPeer {
public:
    virtual ~VmostPeer() {}
    virtual bool wants(const VmostMsgView& m) const = 0;  // a message for it, not for the controller reader
    virtual void onMessage(const VmostMsgView& m) = 0;
    virtual int dueInMs(uint32_t nowMs) const = 0;  // how soon tick() has work; the reader waits 100 ms at most
    virtual void tick(uint32_t nowMs, VmostPort& port) = 0;
    // What it owes for the messages it got, sent while another peer's finish() pumps: tick() no longer comes then.
    virtual void answer(uint32_t nowMs, VmostPort& port) {
        (void)nowMs;
        (void)port;
    }
    virtual void finish(VmostPort& port) = 0;  // the connection closes right after
    virtual void connectionLost() {}           // instead of finish: the connection is gone, nothing can be sent
};

}  // namespace evo

#endif
