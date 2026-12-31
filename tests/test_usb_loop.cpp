// Copyright (c) 2026 Jiraiya43
// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The USB loop on a fake bus: a phone is switched and handed over, a stale accessory is reset first, other devices
// are left alone, a held interface is never taken, and resets are counted.
#include <sys/socket.h>

#include <atomic>

#include "usb_accessory.hpp"
#include "usb_fakes.hpp"
#include "usb_loop.hpp"

namespace {

std::vector<fake::Phone*> g_phones;
int g_kernelLog = -1;  // the next loop's, which takes it
int kernelLog() {
    const int fd = g_kernelLog;
    g_kernelLog = -1;
    return fd;
}

std::atomic<unsigned> g_refused(0);  // opens of a device that is no phone of the test

// The phone at that address, while the bus has it there. One that was unplugged, or whose port another one took, is
// gone, though the loop may just have listed it: opened all the same, it moved back onto the bus.
evo::UsbDevice* openFake(unsigned bus, unsigned address) {
    for (size_t i = 0; i < g_phones.size(); ++i) {
        fake::Phone& phone = *g_phones[i];
        evo::UsbPhone now;
        if (phone.busNumber == bus && phone.address == address && phone.bus &&
            evo::readUsbDevice(phone.bus->root.c_str(), phone.port, now) && now.address == address) {
            return new fake::Device(phone);
        }
    }
    ++g_refused;
    errno = ENOENT;
    return nullptr;
}

struct Host : evo::UsbHost {
    std::atomic<bool> stop, busy;
    std::atomic<int> fd;
    std::atomic<unsigned> handed, turns;
    Host() : stop(false), busy(false), fd(-1), handed(0), turns(0) {}
    bool stopRequested() override { return stop; }
    bool projectionBusy() override {
        ++turns;
        return busy;
    }
    void usbPhoneReady(int socket) override {
        fd = socket;
        busy = true;
        ++handed;
    }
    // The session ends: it closes its socket.
    void endSession() {
        close(fd);
        fd = -1;
        busy = false;
    }
};

struct Run {
    Host host;
    evo::UsbLoopSetup setup;
    pthread_t thread;
    explicit Run(const fake::Bus& bus, const char* port = "", unsigned heldRestMs = 60000, unsigned turnMs = 50) {
        setup.sysfs = bus.root.c_str();
        setup.port = port;
        setup.open = openFake;
        setup.kernelLog = kernelLog;
        setup.heldRestMs = heldRestMs;
        setup.turnMs = turnMs;
        setup.afterResetMs = 100;
        setup.returnMs = 200;
        g_refused = 0;
        CHECK(pthread_create(&thread, nullptr, main, this) == 0);
    }
    static void* main(void* self) {
        Run* run = static_cast<Run*>(self);
        evo::runUsbLoop(run->setup, run->host);
        return nullptr;
    }
    void end() {
        host.stop = true;
        pthread_join(thread, nullptr);
        if (host.fd >= 0) {
            close(host.fd);
        }
    }
    bool handed(unsigned count) {
        return fake::within(4000, [&]() { return host.handed == count; });
    }
    void waitTurns(unsigned count) {
        const unsigned before = host.turns;
        CHECK(fake::within(4000, [&]() { return host.turns - before >= count; }));
    }
};

void temporaryVersionFailure(int reply) {
    fake::Bus bus;
    fake::Phone phone;
    phone.probeFailures = 3;
    phone.probeFailureResult = reply;
    g_phones.assign(1, &phone);
    phone.plug(bus, "1-1");
    Run run(bus);
    CHECK(run.handed(1));
    CHECK(phone.count(&fake::Phone::protocolAsked) == 4 && phone.count(&fake::Phone::started) == 1);
    run.end();
}

void versionRetriesAreBounded(int reply) {
    fake::Bus bus;
    fake::Phone phone;
    phone.probeFailures = 100;
    phone.probeFailureResult = reply;
    g_phones.assign(1, &phone);
    phone.plug(bus, "1-1");
    Run run(bus);
    CHECK(fake::within(2000, [&]() { return phone.count(&fake::Phone::protocolAsked) == 4; }));
    run.waitTurns(2);
    CHECK(phone.count(&fake::Phone::protocolAsked) == 4 && phone.count(&fake::Phone::started) == 0);
    CHECK(phone.count(&fake::Phone::resets) == 0 && run.host.handed == 0);
    run.end();
}

void phonePluggedIn() {
    fake::Bus bus;
    fake::Phone phone;
    g_phones.assign(1, &phone);
    bus.device("1-1", 1, 9, 0x0781, 0x5567, 0, 8);  // a USB stick next to it
    phone.plug(bus, "1-2");
    Run run(bus);
    CHECK(run.handed(1));
    CHECK(phone.count(&fake::Phone::started) == 1 && phone.count(&fake::Phone::claims) == 1 &&
          phone.count(&fake::Phone::resets) == 0 && g_refused == 0);
    // The socket is the phone: bytes both ways.
    const uint8_t frame[] = {0, 3, 0, 2, 0xab, 0xcd};
    CHECK(send(run.host.fd, frame, sizeof(frame), 0) == sizeof(frame));
    CHECK(fake::within(2000, [&]() { return phone.received().size() == 1; }));
    phone.say(std::vector<uint8_t>(5, 0x42));
    uint8_t got[5];
    CHECK(recv(run.host.fd, got, sizeof(got), MSG_WAITALL) == 5 && got[4] == 0x42);
    // The session ends while the phone stays plugged in: its accessory mode is stale, so it is reset and asked again.
    run.host.endSession();
    CHECK(run.handed(2));
    CHECK(phone.count(&fake::Phone::resets) == 1 && phone.count(&fake::Phone::started) == 2);
    // The service stops: the phone is taken out of accessory mode.
    run.end();
    CHECK(phone.count(&fake::Phone::resets) == 2 && phone.count(&fake::Phone::releases) == 2);
    evo::UsbPhone now;
    CHECK(evo::readUsbDevice(bus.root.c_str(), "1-2", now) && !now.accessory);
}

// Left in accessory mode by an earlier service, or switched by the car: nobody listens on the phone.
void staleAccessory() {
    fake::Bus bus;
    fake::Phone phone;
    g_phones.assign(1, &phone);
    phone.plug(bus, "3-1", true);
    Run run(bus);
    CHECK(run.handed(1));
    CHECK(phone.count(&fake::Phone::resets) == 1 && phone.count(&fake::Phone::started) == 1);
    run.end();
}

void otherDevices() {
    fake::Bus bus;
    fake::Phone gadget;  // a vendor interface, but no Android
    gadget.android = false;
    gadget.vendor = 0x1234;
    g_phones.assign(1, &gadget);
    gadget.plug(bus, "1-1");
    bus.device("1-2", 1, 20, 0x05ac, 0x12a8, 0, 6);  // iPhone
    bus.device("1-3", 1, 21, 0x0424, 0x2514, 9, 9);  // hub
    bus.device("1-4", 1, 22, 0x0781, 0x5567, 0, 8);  // USB stick
    Run run(bus);
    CHECK(fake::within(4000, [&]() { return gadget.count(&fake::Phone::protocolAsked) == 1; }));
    run.waitTurns(12);
    run.end();
    // Asked once whether it is an Android phone, then never again; the others were never opened.
    CHECK(gadget.protocolAsked == 1 && gadget.opens == 1 && gadget.started == 0 && gadget.resets == 0);
    CHECK(g_refused == 0 && run.host.handed == 0);
}

void onePortOnly() {
    fake::Bus bus;
    fake::Phone phone;
    g_phones.assign(1, &phone);
    phone.plug(bus, "1-2");
    Run run(bus, "1-1");
    run.waitTurns(8);
    run.end();
    CHECK(phone.opens == 0 && run.host.handed == 0);
}

// Another program holds the accessory (EBUSY): it is never taken from it, and after 3 resets the phone is left
// alone, for a while (heldTriedAgain). Another claim error (EIO) is handled the same way, for good.
void heldInterface() {
    {
        fake::Bus bus;
        fake::Phone phone;
        phone.held = true;
        g_phones.assign(1, &phone);
        phone.plug(bus, "1-1");
        Run run(bus);
        CHECK(fake::within(15000, [&]() { return phone.count(&fake::Phone::claims) == 40; }));
        run.waitTurns(2);
        const unsigned started = phone.count(&fake::Phone::started);
        run.waitTurns(30);
        CHECK(phone.count(&fake::Phone::resets) == 3 && phone.count(&fake::Phone::started) == started);
        CHECK(run.host.handed == 0 && phone.count(&fake::Phone::releases) == 0);
        run.end();
    }
    {
        fake::Bus bus;
        fake::Phone phone;
        phone.claimErrno = EIO;
        g_phones.assign(1, &phone);
        phone.plug(bus, "1-1");
        Run run(bus, "", 100);
        CHECK(fake::within(15000, [&]() { return phone.count(&fake::Phone::claims) == 40; }));
        run.waitTurns(2);
        const unsigned started = phone.count(&fake::Phone::started);
        run.waitTurns(20);
        CHECK(phone.count(&fake::Phone::resets) == 3 && phone.count(&fake::Phone::started) == started);
        CHECK(run.host.handed == 0 && phone.count(&fake::Phone::releases) == 0);
        run.end();
    }
}

// The car's own USB service keeps the phone through the resets, as after a drop (#473): tried again after a rest, and
// used once it lets it go. Kept for good, it is left alone after 4 rests, until it is plugged in again.
void heldTriedAgain() {
    {
        fake::Bus bus;
        fake::Phone phone;
        phone.held = true;
        g_phones.assign(1, &phone);
        phone.plug(bus, "1-1");
        Run run(bus, "", 1000, 20);
        CHECK(fake::within(10000, [&]() { return phone.count(&fake::Phone::claims) == 40; }));
        run.waitTurns(3);
        const unsigned opens = phone.count(&fake::Phone::opens);
        phone.set(&fake::Phone::held, false);
        run.waitTurns(10);
        CHECK(phone.count(&fake::Phone::opens) == opens && run.host.handed == 0);  // at rest
        CHECK(run.handed(1) && phone.count(&fake::Phone::resets) == 4 && phone.count(&fake::Phone::releases) == 0);
        run.end();
    }
    {
        fake::Bus bus;
        fake::Phone phone;
        phone.held = true;
        g_phones.assign(1, &phone);
        phone.plug(bus, "1-1");
        Run run(bus, "", 100, 10);
        CHECK(fake::within(30000, [&]() { return phone.count(&fake::Phone::resets) == 15; }));
        run.waitTurns(100);
        CHECK(phone.count(&fake::Phone::resets) == 15 && run.host.handed == 0);
        // Plugged in again: every try allowed.
        phone.set(&fake::Phone::held, false);
        bus.remove("1-1");
        phone.address = 90;
        phone.plug(bus, "1-1");
        CHECK(run.handed(1) && phone.count(&fake::Phone::resets) == 15);
        run.end();
    }
}

// A phone that takes the request to start as an accessory but never becomes one: asked 5 times, then left alone until
// it is plugged in again, without a reset. Before, it was asked again after each wait, for ever.
void neverSwitches() {
    fake::Bus bus;
    fake::Phone phone;
    phone.staysPut = true;
    g_phones.assign(1, &phone);
    phone.plug(bus, "1-1");
    Run run(bus);
    CHECK(fake::within(5000, [&]() { return phone.count(&fake::Phone::started) == 5; }));
    run.waitTurns(20);
    CHECK(phone.count(&fake::Phone::started) == 5 && phone.count(&fake::Phone::resets) == 0 && run.host.handed == 0);
    // Plugged in again, at another address: asked again, and this time it switches.
    phone.set(&fake::Phone::staysPut, false);
    bus.remove("1-1");
    phone.address = 30;
    phone.plug(bus, "1-1");
    CHECK(run.handed(1) && phone.count(&fake::Phone::started) == 6);
    run.end();
}

void quickReplugAfterResetLimit() {
    fake::Bus bus;
    fake::Phone held, replacement;
    held.held = true;
    replacement.address = 40;
    g_phones.clear();
    g_phones.push_back(&held);
    g_phones.push_back(&replacement);
    held.plug(bus, "1-1");
    Run run(bus);
    CHECK(fake::within(10000, [&]() { return held.count(&fake::Phone::claims) == 40; }));
    run.waitTurns(2);  // the last held interface reaches the reset limit
    CHECK(held.count(&fake::Phone::resets) == 3 && run.host.handed == 0);
    const unsigned opens = held.count(&fake::Phone::opens);
    run.waitTurns(6);
    CHECK(held.count(&fake::Phone::opens) == opens);
    replacement.plug(bus, "1-1", true);
    CHECK(run.handed(1));
    CHECK(replacement.count(&fake::Phone::resets) == 1 && replacement.count(&fake::Phone::started) == 1);
    run.end();
}

void resetLimitIsPerPort() {
    fake::Bus bus;
    fake::Phone first, second;
    first.held = second.held = true;
    second.address = 40;
    g_phones.clear();
    g_phones.push_back(&first);
    g_phones.push_back(&second);
    first.plug(bus, "1-1");
    Run run(bus);
    CHECK(fake::within(10000, [&]() { return first.count(&fake::Phone::claims) == 40; }));
    run.waitTurns(2);
    second.plug(bus, "1-2", true);
    CHECK(fake::within(4000, [&]() { return second.count(&fake::Phone::resets) >= 1; }));
    CHECK(first.count(&fake::Phone::resets) == 3);
    run.end();
}

// A session is running (wired or not): the bus is not touched.
void busyService() {
    fake::Bus bus;
    fake::Phone phone;
    g_phones.assign(1, &phone);
    phone.plug(bus, "1-1");
    Run* run = new Run(bus);
    CHECK(run->handed(1));
    fake::Phone second;
    second.address = 40;
    g_phones.push_back(&second);
    second.plug(bus, "1-2");
    usleep(400000);
    CHECK(second.opens == 0);
    run->end();
    delete run;
}

// The kernel's errors while the phone comes back are in the line that starts Android Auto, its ordinary words are not.
void kernelInTheStartLine() {
    fake::Bus bus;
    fake::Phone phone;
    fake::Kernel kernel;
    g_kernelLog = kernel.reader;
    kernel.says("usb 1-2: USB disconnect, device number 7");
    kernel.says("usb 1-2: device descriptor read/64, error -71");
    kernel.says("usb 1-2: new high-speed USB device number 8 using xhci_hcd");
    g_phones.assign(1, &phone);
    phone.plug(bus, "1-2");
    fake::LogCapture lines;
    Run run(bus);
    CHECK(run.handed(1));
    run.end();
    CHECK(lines.stop().find(") in accessory mode: starting Android Auto; the kernel meanwhile: "
                            "\"usb 1-2: device descriptor read/64, error -71\"\n") != std::string::npos);
}

}  // namespace

int main() {
    setvbuf(stdout, nullptr, _IOLBF, 0);
    const int sink = open("/dev/null", O_WRONLY);  // the loop's own log lines
    const int console = dup(1);
    CHECK(sink >= 0 && console >= 0 && dup2(sink, 1) >= 0);
    phonePluggedIn();
    staleAccessory();
    temporaryVersionFailure(-ETIMEDOUT);
    temporaryVersionFailure(0);
    temporaryVersionFailure(1);
    versionRetriesAreBounded(-ETIMEDOUT);
    versionRetriesAreBounded(1);
    otherDevices();
    onePortOnly();
    heldInterface();
    heldTriedAgain();
    neverSwitches();
    quickReplugAfterResetLimit();
    resetLimitIsPerPort();
    busyService();
    kernelInTheStartLine();
    fflush(stdout);
    dup2(console, 1);
    puts(
        "PASS USB loop: switch and hand-over, stale accessory reset, other devices untouched, one port, held "
        "interface and its rests, a phone that never switches left alone, busy service, the kernel's errors "
        "in the start's line");
    return 0;
}
