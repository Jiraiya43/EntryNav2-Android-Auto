// Copyright (c) 2026 Jiraiya43
// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Integration test of the SPP link against a fake Alps service on a PRIVATE D-Bus, never the HU bus.
#include <dbus/dbus.h>
#include <fcntl.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#include <atomic>
#include <chrono>
#include <mutex>
#include <thread>

#include "alps_spp.hpp"
#include "evo_log.hpp"
#include "evo_process.hpp"
#define CHECK(x)                                                 \
    do {                                                         \
        if (!(x)) {                                              \
            fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #x); \
            exit(1);                                             \
        }                                                        \
    } while (0)
namespace {
const char* const path = "/org/alps/evolution/hli";
const char* const spp = "org.alps.evo.SPP";
const char* const dm = "org.alps.evo.DM";
const uint8_t phone[] = {1, 2, 3, 4, 5, 6};
void sleepMs(int ms) {
    std::this_thread::sleep_for(std::chrono::milliseconds(ms));
}
class FakeAlps {
public:
    DBusConnection* conn;
    std::atomic<bool> active, suppressUuid, suppressConfig;
    std::atomic<int> uuidRequests, dataRequests, writes, reads, connectRequests;
    std::atomic<int> busyMs;  // what the stack is busy with before each of its confirmations
    uint8_t config;
    std::mutex mu;
    std::vector<uint8_t> sent, lastUuid;
    std::vector<uint64_t> connected;  // the functions of the connection requests, in order
    std::string connectError;         // the error that answers them; none: connected
    std::thread worker;
    FakeAlps()
        : conn(0),
          active(true),
          suppressUuid(false),
          suppressConfig(false),
          uuidRequests(0),
          dataRequests(0),
          writes(0),
          reads(0),
          connectRequests(0),
          busyMs(0),
          config(0) {
        DBusError e;
        dbus_error_init(&e);
        conn = dbus_bus_get_private(DBUS_BUS_SYSTEM, &e);
        CHECK(conn);
        // One daemon owns both names on the car (evo_genivi_bt).
        CHECK(dbus_bus_request_name(conn, "org.alps.evolution", DBUS_NAME_FLAG_DO_NOT_QUEUE, &e) ==
              DBUS_REQUEST_NAME_REPLY_PRIMARY_OWNER);
        CHECK(dbus_bus_request_name(conn, "org.bluez", DBUS_NAME_FLAG_DO_NOT_QUEUE, &e) ==
              DBUS_REQUEST_NAME_REPLY_PRIMARY_OWNER);
        worker = std::thread(&FakeAlps::loop, this);
    }
    ~FakeAlps() {
        active = false;
        worker.join();
        dbus_connection_close(conn);
        dbus_connection_unref(conn);
    }
    void send(DBusMessage* m) {
        CHECK(m);
        CHECK(dbus_connection_send(conn, m, 0));
        dbus_message_unref(m);
    }
    void status(const char* member, uint8_t instance, uint8_t value) {
        DBusMessage* m = dbus_message_new_signal(path, spp, member);
        CHECK(m);
        CHECK(dbus_message_append_args(m, DBUS_TYPE_BYTE, &instance, DBUS_TYPE_BYTE, &value, DBUS_TYPE_INVALID));
        send(m);
    }
    void ready(uint8_t instance) {
        DBusMessage* m = dbus_message_new_signal(path, spp, "BtApplSppSendInd");
        CHECK(m);
        CHECK(dbus_message_append_args(m, DBUS_TYPE_BYTE, &instance, DBUS_TYPE_INVALID));
        send(m);
    }
    void device(bool connecting, uint8_t instance, dbus_uint64_t function = 1, uint8_t statusCode = 0,
                uint8_t reason = 0, const uint8_t* address = phone) {
        DBusMessage* m =
            dbus_message_new_signal(path, dm, connecting ? "BtApplDeviceConnectInd" : "BtApplDeviceDisconnectInd");
        CHECK(m);
        const uint8_t* a = address;
        CHECK(dbus_message_append_args(m, DBUS_TYPE_BYTE, &statusCode, DBUS_TYPE_ARRAY, DBUS_TYPE_BYTE, &a, 6,
                                       DBUS_TYPE_INVALID));
        if (!connecting) {
            CHECK(dbus_message_append_args(m, DBUS_TYPE_BYTE, &reason, DBUS_TYPE_INVALID));
        }
        CHECK(dbus_message_append_args(m, DBUS_TYPE_UINT64, &function, DBUS_TYPE_BYTE, &instance, DBUS_TYPE_INVALID));
        send(m);
    }
    void data(uint8_t instance, const std::vector<uint8_t>& bytes, bool badLength = false) {
        DBusMessage* m = dbus_message_new_signal(path, spp, "BtApplSppDataInd");
        CHECK(m);
        dbus_uint16_t n = static_cast<dbus_uint16_t>(bytes.size() + (badLength ? 1 : 0));
        const uint8_t* p = bytes.empty() ? 0 : &bytes[0];
        CHECK(dbus_message_append_args(m, DBUS_TYPE_BYTE, &instance, DBUS_TYPE_UINT16, &n, DBUS_TYPE_ARRAY,
                                       DBUS_TYPE_BYTE, &p, static_cast<int>(bytes.size()), DBUS_TYPE_INVALID));
        send(m);
    }
    void configReply(uint8_t instance, dbus_uint16_t id) {
        uint8_t statusCode = 0;
        dbus_uint16_t len = 1;
        const uint8_t* p = &config;
        DBusMessage* m = dbus_message_new_signal(path, dm, "BtApplReadConfigurationCfm");
        CHECK(m);
        CHECK(dbus_message_append_args(m, DBUS_TYPE_BYTE, &statusCode, DBUS_TYPE_BYTE, &instance, DBUS_TYPE_UINT16, &id,
                                       DBUS_TYPE_UINT16, &len, DBUS_TYPE_ARRAY, DBUS_TYPE_BYTE, &p, 1,
                                       DBUS_TYPE_INVALID));
        send(m);
    }
    bool awaitCount(std::atomic<int>& value, int expected) {
        for (int i = 0; i < 400 && value < expected; ++i) {
            sleepMs(5);
        }
        return value == expected;
    }
    void loop() {
        while (active) {
            dbus_connection_read_write(conn, 0);
            DBusMessage* m;
            while ((m = dbus_connection_pop_message(conn)) != 0) {
                if (dbus_message_get_type(m) == DBUS_MESSAGE_TYPE_METHOD_CALL) {
                    handle(m);
                }
                dbus_message_unref(m);
            }
            sleepMs(1);  // The service thread alone performs IO; producers only queue messages.
        }
    }
    void handle(DBusMessage* m) {
        const char* member = dbus_message_get_member(m);
        CHECK(member);
        if (!strcmp(member, "Introspect")) {
            DBusMessage* r = dbus_message_new_method_return(m);
            const char* xml = "<node/>";
            CHECK(dbus_message_append_args(r, DBUS_TYPE_STRING, &xml, DBUS_TYPE_INVALID));
            send(r);
            return;
        }
        uint8_t instance;
        dbus_uint16_t len, id;
        const uint8_t* bytes;
        int n;
        if (!strcmp(member, "BtApplReadConfigurationReq")) {
            CHECK(dbus_message_get_args(m, 0, DBUS_TYPE_BYTE, &instance, DBUS_TYPE_UINT16, &id, DBUS_TYPE_INVALID));
            ++reads;
            if (!suppressConfig) {
                configReply(instance + 1, id);
                configReply(instance, id + 1);
                configReply(instance, id);
            }
        } else if (!strcmp(member, "BtApplSetConfigurationReq")) {
            CHECK(dbus_message_get_args(m, 0, DBUS_TYPE_BYTE, &instance, DBUS_TYPE_UINT16, &id, DBUS_TYPE_UINT16, &len,
                                        DBUS_TYPE_ARRAY, DBUS_TYPE_BYTE, &bytes, &n, DBUS_TYPE_INVALID));
            CHECK(id == 0x6203 && n == 1 && len == 1 && bytes[0] <= 1);
            ++writes;
            config = bytes[0];
            sleepMs(busyMs);
            if (suppressConfig) {
                return;
            }
            uint8_t statusCode = 0;
            DBusMessage* r = dbus_message_new_signal(path, dm, "BtApplSetConfigurationCfm");
            CHECK(dbus_message_append_args(r, DBUS_TYPE_BYTE, &statusCode, DBUS_TYPE_BYTE, &instance, DBUS_TYPE_UINT16,
                                           &id, DBUS_TYPE_INVALID));
            send(r);
        } else if (!strcmp(member, "Connect") || !strcmp(member, "ConnectProfile")) {
            // As the car's daemon registers them, on the phone's object; the audio by the identifier of its source.
            CHECK(dbus_message_has_path(m, "/org/bluez/hci1/dev_01_02_03_04_05_06"));
            const bool calls = !strcmp(member, "Connect");
            CHECK(dbus_message_has_interface(m, calls ? "org.bluez.HandsfreeGateway" : "org.bluez.Device"));
            CHECK(dbus_message_has_signature(m, calls ? "" : "s"));
            const char* profile = "";
            CHECK(calls || dbus_message_get_args(m, 0, DBUS_TYPE_STRING, &profile, DBUS_TYPE_INVALID));
            CHECK(calls || !strcmp(profile, "0000110a-0000-1000-8000-00805f9b34fb"));
            std::string error;
            {
                std::lock_guard<std::mutex> lock(mu);
                connected.push_back(calls ? 2 : 4);
                error = connectError;
            }
            send(error.empty() ? dbus_message_new_method_return(m) : dbus_message_new_error(m, error.c_str(), ""));
            ++connectRequests;
        } else if (!strcmp(member, "BtApplDeviceDisconnectReq")) {
            dbus_uint64_t function;
            CHECK(
                dbus_message_get_args(m, 0, DBUS_TYPE_UINT64, &function, DBUS_TYPE_BYTE, &instance, DBUS_TYPE_INVALID));
            CHECK(function == 1 && instance == 2);
            device(false, instance);
        } else {
            CHECK(dbus_message_has_interface(m, spp));
            CHECK(dbus_message_has_signature(m, "yqay"));
            CHECK(dbus_message_get_args(m, 0, DBUS_TYPE_BYTE, &instance, DBUS_TYPE_UINT16, &len, DBUS_TYPE_ARRAY,
                                        DBUS_TYPE_BYTE, &bytes, &n, DBUS_TYPE_INVALID));
            CHECK(n == len);
            if (!strcmp(member, "BtApplSppSetUuidReq")) {
                const uint8_t generic[] = {1, 0x11, 1, 1, 0x11, 1};
                CHECK((n == 34 && bytes[0] == 3 && bytes[17] == 3) || (n == 6 && !memcmp(bytes, generic, 6)));
                {
                    std::lock_guard<std::mutex> lock(mu);
                    lastUuid.assign(bytes, bytes + n);
                }
                ++uuidRequests;
                sleepMs(busyMs);
                if (!suppressUuid) {
                    status("BtApplSppSetUuidCfm", instance + 1, 9);
                    status("BtApplSppSetUuidCfm", instance, 0);
                }
            } else {
                CHECK(!strcmp(member, "BtApplSppDataReq"));
                CHECK(n > 0 && n <= 1024);
                {
                    std::lock_guard<std::mutex> lock(mu);
                    sent.insert(sent.end(), bytes, bytes + n);
                }
                ++dataRequests;  // tests control ACK/flow independently
            }
        }
    }
};
bool readable(int fd, int timeout = 1000) {
    pollfd p = {fd, POLLIN, 0};
    return poll(&p, 1, timeout) > 0;
}
std::vector<uint8_t> receive(int fd, size_t n) {
    std::vector<uint8_t> result(n);
    size_t offset = 0;
    while (offset < n) {
        CHECK(readable(fd));
        ssize_t got = read(fd, &result[offset], n - offset);
        CHECK(got > 0);
        offset += got;
    }
    return result;
}
}  // namespace
int main() {
    // Refuse to run unless the test runner explicitly supplies an isolated bus.
    CHECK(getenv("ENTRY_AAD_TEST_BUS") && !strcmp(getenv("ENTRY_AAD_TEST_BUS"), "1"));
    CHECK(getenv("DBUS_SESSION_BUS_ADDRESS") && getenv("DBUS_SYSTEM_BUS_ADDRESS"));
    CHECK(!strcmp(getenv("DBUS_SESSION_BUS_ADDRESS"), getenv("DBUS_SYSTEM_BUS_ADDRESS")));
    CHECK(dbus_threads_init_default());
    FakeAlps fake;
    if (const char* diagnostic = getenv("ENTRY_AAD_DIAGNOSTIC")) {
        std::string out;
        std::vector<std::string> args(1, "--bluetooth");
        CHECK(evo::runCommand(diagnostic, args, out, 5000));
        CHECK(out.find("instance=0 configuration=0x6203 value=0") != std::string::npos);
        CHECK(out.find("instance=1 configuration=0x6203 value=0") != std::string::npos);
        args[0] = "--monitor";
        args.push_back("1");
        std::thread signals([&] {
            std::vector<uint8_t> payload(4, 0x42);
            for (int i = 0; i < 5; ++i) {
                sleepMs(100);
                fake.data(1, payload);
            }
        });
        evo::CommandReport observed;
        bool observedOk = evo::runCommand(diagnostic, args, out, 3500, &observed);
        signals.join();
        CHECK(observedOk);
        CHECK(out.find("Watch over") != std::string::npos);
        CHECK(out.find("BtApplSppDataInd (yqay) instance=1") != std::string::npos);
        args.resize(1);
        args[0] = "--run";
        CHECK(!evo::runCommand(diagnostic, args, out));
        CHECK(fake.uuidRequests == 0 && fake.writes == 0 && fake.dataRequests == 0);
        puts("PASS evo-check: lecture/observation seules, duree bornee, mode actif refuse");
    }
    std::vector<uint8_t> bytes(4);
    bytes[0] = 0;
    bytes[1] = 0xff;
    bytes[2] = 0x80;
    bytes[3] = 1;
    {
        evo::AlpsSppLink monitor;
        monitor.setMonitorOnly(true);
        CHECK(monitor.start(2));
        CHECK(monitor.registerUuid(evo::kAaUuid, 200) == -1);
        CHECK(monitor.introspect(path) == "<node/>");
        std::vector<uint8_t> cfg;
        CHECK(monitor.readConfiguration(2, 0x6203, cfg, 1000));
        CHECK(cfg.size() == 1 && cfg[0] == 0);
        CHECK(!monitor.ensureDataInterface(true, 1000));
        CHECK(!monitor.setDataInterface(0, 1000));
        CHECK(!monitor.requestSppDisconnect());
        fake.device(true, 2);
        fake.data(2, bytes);
        CHECK(monitor.waitLink(50) == -1);
        monitor.keepPhoneAudio(true, evo::monoMs());
        fake.device(false, 0, 2, 0, 4);
        sleepMs(30);
        monitor.keepPhoneAudio(true, evo::monoMs() + 60000);
        sleepMs(30);
        CHECK(fake.uuidRequests == 0 && fake.dataRequests == 0 && fake.writes == 0 && fake.connectRequests == 0);
    }
    {
        evo::AlpsSppLink link;
        CHECK(link.start(2));
        CHECK(!link.ensureDataInterface(false, 1000));
        CHECK(fake.writes == 0);
        // Slot 2: the stack answers its reads with slot 0's value, so nothing is read, the write's status decides.
        const int readsBefore = fake.reads;
        CHECK(link.ensureDataInterface(true, 1000));
        CHECK(fake.writes == 1 && fake.reads == readsBefore && fake.config == 1);
        CHECK(link.registerUuid(evo::kAaUuid, 1000) == 0);
        fake.device(true, 1);
        fake.device(true, 2, 2);
        fake.device(true, 2, 1, 1);
        fake.data(2, bytes, true);
        CHECK(link.waitLink(100) == -1);
        fake.data(2, bytes);  // First DataInd also establishes a link; preserve bytes before waitLink.
        int fd = link.waitLink(1000);
        CHECK(fd >= 0);
        CHECK(link.waitLink(0) == -1);
        CHECK(receive(fd, bytes.size()) == bytes);
        std::vector<uint8_t> tx(2500);
        for (size_t i = 0; i < tx.size(); ++i) {
            tx[i] = static_cast<uint8_t>(i);
        }
        CHECK(write(fd, &tx[0], tx.size()) == static_cast<ssize_t>(tx.size()));
        CHECK(fake.awaitCount(fake.dataRequests, 1));
        fake.ready(3);
        fake.status("BtApplSppDataCfm", 2, 0);
        sleepMs(80);
        CHECK(fake.dataRequests == 1);
        fake.status("BtApplSppDataSendFcInd", 2, 1);
        fake.ready(2);
        sleepMs(80);
        CHECK(fake.dataRequests == 1);
        fake.ready(2);
        sleepMs(40);
        CHECK(fake.dataRequests == 1);  // SendInd cannot clear an FC pause.
        fake.status("BtApplSppDataSendFcInd", 2, 0);
        CHECK(fake.awaitCount(fake.dataRequests, 2));
        fake.ready(2);
        CHECK(fake.awaitCount(fake.dataRequests, 3));  // success may have no DataCfm
        fake.ready(2);
        {
            std::lock_guard<std::mutex> lock(fake.mu);
            CHECK(fake.sent == tx);
        }
        fake.device(false, 2, 2);
        sleepMs(40);
        CHECK(link.linkUp());  // A2DP is not SPP.
        fake.data(2, bytes);
        fake.device(false, 2);
        CHECK(receive(fd, bytes.size()) == bytes);
        CHECK(readable(fd));
        uint8_t v;
        CHECK(read(fd, &v, 1) == 0);
        CHECK(fcntl(fd, F_GETFD) >= 0);
        link.closeLink();
        CHECK(fcntl(fd, F_GETFD) == -1);
        fake.device(true, 2);
        int again = link.waitLink(1000);
        CHECK(again >= 0);
        link.interruptLink();
        CHECK(readable(again));
        CHECK(read(again, &v, 1) == 0);
        CHECK(fcntl(again, F_GETFD) >= 0);
        link.closeLink();
        CHECK(link.waitLink(20) == -1);
        const uint8_t generic[] = {1, 0x11, 1, 1, 0x11, 1};
        CHECK(link.registerUuidPayload(std::vector<uint8_t>(generic, generic + 6), 1000) == 0);
        uint8_t bmwInit[16], bmwRecv[16];
        CHECK(evo::parseUuid128("00000000-deca-fade-deca-deafdecacaff", bmwInit));
        CHECK(evo::parseUuid128("00000000-deca-fade-deca-deafdecacafe", bmwRecv));
        const std::vector<uint8_t> bmwPair = evo::buildSetUuidPayload(bmwInit, bmwRecv);
        CHECK(link.registerUuidPayload(bmwPair, 1000) == 0);
        {
            std::lock_guard<std::mutex> lock(fake.mu);
            CHECK(fake.lastUuid == bmwPair && fake.lastUuid[16] == 0xff && fake.lastUuid[33] == 0xfe);
        }
        int before = fake.uuidRequests;
        CHECK(link.registerUuidPayload(std::vector<uint8_t>(generic, generic + 5), 1000) == -1);
        CHECK(fake.uuidRequests == before);
        CHECK(link.setDataInterface(0, 1000));
        CHECK(fake.config == 0);
        CHECK(!link.setDataInterface(2, 1000));
        fake.device(true, 2);
        CHECK(link.waitLink(1000) >= 0);
        CHECK(link.requestSppDisconnect());
        for (int i = 0; i < 100 && link.linkUp(); ++i) {
            sleepMs(10);
        }
        CHECK(!link.linkUp());
        link.closeLink();
    }
    {
        // A slot the stack reads back (0 or 1): read, written, read back; nothing written when already 1.
        CHECK(evo::slotConfigurationReadable(0) && evo::slotConfigurationReadable(1));
        CHECK(!evo::slotConfigurationReadable(2) && !evo::slotConfigurationReadable(5));
        evo::AlpsSppLink link;
        CHECK(link.start(1));
        fake.config = 0;
        const int reads = fake.reads, writes = fake.writes;
        CHECK(link.ensureDataInterface(true, 1000));
        CHECK(fake.writes == writes + 1 && fake.reads == reads + 2 && fake.config == 1);
        CHECK(link.ensureDataInterface(true, 1000) && fake.writes == writes + 1 && fake.reads == reads + 3);
        CHECK(link.setDataInterface(0, 1000) && fake.config == 0 && fake.reads == reads + 4);
    }
    {
        // Late answers: the stack does one thing at a time, and answered nothing for 6 s on an X2 F39 (#530).
        CHECK(evo::kStackAnswerMs >= 3 * 6000);
        const int kUnanswered = evo::AlpsSppLink::kUnanswered;
        const uint8_t generic[] = {1, 0x11, 1, 1, 0x11, 1};
        const std::vector<uint8_t> other(generic, generic + 6);
        evo::AlpsSppLink link;
        CHECK(link.start(2));
        fake.busyMs = 300;
        CHECK(link.ensureDataInterface(true, 5000));
        const int first = fake.uuidRequests;
        CHECK(link.registerUuid(evo::kAaUuid, 80) == kUnanswered);
        // Nothing says which request an answer is for: other UUIDs are not sent before it came, the same ones are.
        CHECK(link.registerUuidPayload(other, 5000) == -1);
        CHECK(link.registerUuid(evo::kAaUuid, 5000) == 0);
        CHECK(link.registerUuidPayload(other, 5000) == -1);  // the second request's answer is still to come
        sleepMs(600);
        CHECK(fake.uuidRequests == first + 2);
        CHECK(link.registerUuidPayload(other, 5000) == 0 && fake.uuidRequests == first + 3);
        fake.busyMs = 0;
        // No answer at all, then a late one.
        fake.suppressUuid = true;
        CHECK(link.registerUuid(evo::kAaUuid, 80) == kUnanswered);
        int before = fake.uuidRequests;
        CHECK(link.registerUuidPayload(other, 80) == -1 && fake.uuidRequests == before);
        fake.status("BtApplSppSetUuidCfm", 2, 0);
        sleepMs(30);
        CHECK(link.registerUuidPayload(other, 80) == kUnanswered && fake.uuidRequests == before + 1);
        fake.suppressConfig = true;
        std::vector<uint8_t> cfg;
        CHECK(!link.readConfiguration(2, 0x6203, cfg, 80));
        int readBefore = fake.reads;
        fake.configReply(2, 0x6203);
        sleepMs(30);
        CHECK(!link.readConfiguration(2, 0x6203, cfg, 80));
        CHECK(fake.reads == readBefore);
    }
    for (int uuid = 0; uuid < 2; ++uuid) {
        // Asked to stop while the stack answers nothing: the wait ends there.
        std::atomic<int> stop(0);
        evo::AlpsSppLink link;
        link.setStop(&stop);
        CHECK(link.start(2));
        std::thread driver([&] {
            sleepMs(150);
            stop = 1;
        });
        const uint32_t asked = evo::monoMs();
        CHECK(uuid ? link.registerUuid(evo::kAaUuid, evo::kStackAnswerMs) != 0
                   : !link.ensureDataInterface(true, evo::kStackAnswerMs));
        const uint32_t waited = evo::monoMs() - asked;
        driver.join();
        CHECK(waited >= 100 && waited < 3000);
    }
    {
        evo::AlpsSppLink link;
        CHECK(link.start(2));
        fake.device(true, 2);
        int fd = link.waitLink(1000);
        CHECK(fd >= 0);
        CHECK(write(fd, &bytes[0], bytes.size()) == static_cast<ssize_t>(bytes.size()));
        CHECK(fake.awaitCount(fake.dataRequests, 4));
        fake.status("BtApplSppDataCfm", 2, 7);
        CHECK(readable(fd));
        uint8_t v;
        CHECK(read(fd, &v, 1) == 0);
        link.closeLink();
    }
    {
        evo::AlpsSppLink link;
        CHECK(link.start(2));
        std::atomic<int> result(-2);
        std::thread waiter([&] { result = link.waitLink(5000); });
        sleepMs(20);
        link.stop();
        waiter.join();
        CHECK(result == -1);
    }
    {
        evo::AlpsSppLink link;
        CHECK(link.start(2));
        fake.device(true, 2);
        int fd = link.waitLink(1000);
        CHECK(fd >= 0);
        CHECK(write(fd, &bytes[0], bytes.size()) == static_cast<ssize_t>(bytes.size()));
        CHECK(fake.awaitCount(fake.dataRequests, 5));
        fake.status("BtApplSppDataCfm", 2, 0);
        // An accepted request without SendInd must fail within a bounded time, not queue more writes.
        CHECK(readable(fd, 6500));
        uint8_t v;
        CHECK(read(fd, &v, 1) == 0);
        link.closeLink();
    }
    {
        evo::AlpsSppLink link;
        CHECK(link.start(2));
        fake.device(true, 2);
        int fd = link.waitLink(1000);
        CHECK(fd >= 0);
        std::vector<uint8_t> flood(60000, 0x42);
        for (int i = 0; i < 20; ++i) {
            fake.data(2, flood);
        }
        for (int i = 0; i < 400 && link.linkUp(); ++i) {
            sleepMs(5);
        }
        CHECK(!link.linkUp());
        CHECK(fcntl(fd, F_GETFD) >= 0);
        link.closeLink();
    }
    {
        // A phone that connects again while its previous link is still held (back in 0.1 s on a MINI F56, #88): by
        // its reader, which has not closed it yet, then by bytes still on their way to that reader. The new link opens
        // once the old one is closed, with what the phone sent meanwhile; a connection that goes before leaves none.
        evo::AlpsSppLink link;
        CHECK(link.start(2));
        fake.device(true, 2);
        int fd = link.waitLink(1000);
        CHECK(fd >= 0);
        fake.device(false, 2);
        CHECK(readable(fd));
        uint8_t v;
        CHECK(read(fd, &v, 1) == 0);  // the reader sees the end; its descriptor stays borrowed until closeLink
        fake.device(true, 2);
        fake.data(2, bytes);
        sleepMs(50);
        link.closeLink();
        int again = link.waitLink(1000);
        CHECK(again >= 0);
        CHECK(receive(again, bytes.size()) == bytes);
        // More than the socket takes, so that the old connection's last bytes are still queued when it goes.
        const std::vector<uint8_t> old(55000, 0x42);
        for (int i = 0; i < 5; ++i) {
            fake.data(2, old);
        }
        fake.device(false, 2);
        sleepMs(100);
        CHECK(link.linkUp());  // still delivering them
        std::vector<uint8_t> first(bytes.rbegin(), bytes.rend());
        fake.device(true, 2);
        fake.data(2, first);
        sleepMs(50);
        CHECK(receive(again, 5 * old.size()) == std::vector<uint8_t>(5 * old.size(), 0x42));
        CHECK(readable(again));
        CHECK(read(again, &v, 1) == 0);  // nothing of the new connection in the old stream
        link.closeLink();
        int third = link.waitLink(1000);
        CHECK(third >= 0);
        CHECK(receive(third, first.size()) == first);
        // The new connection goes before the old link is closed: nothing opens, the next one does.
        fake.device(false, 2);
        CHECK(readable(third));
        CHECK(read(third, &v, 1) == 0);
        fake.device(true, 2);
        fake.data(2, bytes);
        fake.device(false, 2);
        sleepMs(50);
        link.closeLink();
        CHECK(link.waitLink(100) == -1);
        fake.device(true, 2);
        int fourth = link.waitLink(1000);
        CHECK(fourth >= 0);
        fake.data(2, first);
        CHECK(receive(fourth, first.size()) == first);
        link.closeLink();
    }
    {
        // The phone's calls and audio dropped on their own while Android Auto runs (phone_audio_recall.hpp): the stack
        // is asked to connect them again, on the phone's object, 15 s after the drop and only while a session runs. A
        // drop the phone chose, or another device's, is left alone.
        evo::AlpsSppLink link;
        CHECK(link.start(5));
        fake.device(true, 5);  // the phone opens its Android Auto link: its address is the phone's
        int fd = link.waitLink(1000);
        CHECK(fd >= 0);
        const uint8_t other[] = {9, 8, 7, 6, 5, 4};
        uint32_t t0 = evo::monoMs();
        link.keepPhoneAudio(true, t0);
        fake.device(false, 0, 2, 0, 3);         // calls: exception, the phone left
        fake.device(false, 0, 4, 0, 4, other);  // another device's audio
        sleepMs(50);
        link.keepPhoneAudio(true, t0 + 14000);
        sleepMs(30);
        CHECK(fake.connectRequests == 0);
        link.keepPhoneAudio(true, t0 + 16000);
        CHECK(fake.awaitCount(fake.connectRequests, 1));
        link.keepPhoneAudio(true, t0 + 20000);  // the next one is 30 s later
        fake.device(true, 0, 2, 4);             // that request failed (the phone out of reach): no sign of the phone
        sleepMs(50);
        link.keepPhoneAudio(true, t0 + 45000);
        CHECK(fake.awaitCount(fake.connectRequests, 1));
        link.keepPhoneAudio(true, t0 + 46100);
        CHECK(fake.awaitCount(fake.connectRequests, 2));
        fake.device(true, 0, 2);  // back
        sleepMs(50);
        link.keepPhoneAudio(true, t0 + 200000);
        sleepMs(30);
        CHECK(fake.connectRequests == 2);
        {
            std::lock_guard<std::mutex> lock(fake.mu);
            CHECK(fake.connected.size() == 2 && fake.connected[0] == 2 && fake.connected[1] == 2);
        }
        // Dropped again, then the session ends before the request: nothing is asked for, not even in a new session.
        t0 = evo::monoMs();
        fake.device(false, 0, 4, 0, 4);
        sleepMs(50);
        link.keepPhoneAudio(false, t0 + 1000);
        link.keepPhoneAudio(true, t0 + 60000);
        sleepMs(30);
        CHECK(fake.connectRequests == 2);
        // Outside a session, a drop is not even noted.
        link.keepPhoneAudio(false, t0 + 61000);
        fake.device(false, 0, 2, 0, 4);
        sleepMs(50);
        link.keepPhoneAudio(true, t0 + 90000);
        sleepMs(30);
        CHECK(fake.connectRequests == 2);
        // Bluetooth turned off on the phone (calls and audio closed together by it), then on again: nothing asked
        // while it is away, the car's own failed try is no sign; the audio comes back by itself, the calls are asked
        // for 15 s later.
        t0 = evo::monoMs();
        fake.device(false, 0, 4, 0, 2);
        fake.device(false, 0, 2, 0, 2);
        fake.device(true, 0, 2, 4);
        sleepMs(50);
        link.keepPhoneAudio(true, t0 + 60000);
        sleepMs(30);
        CHECK(fake.connectRequests == 2);
        fake.device(true, 0, 4);
        sleepMs(50);
        const uint32_t back = evo::monoMs();
        link.keepPhoneAudio(true, back + 14000);
        sleepMs(30);
        CHECK(fake.connectRequests == 2);
        link.keepPhoneAudio(true, back + 16000);
        CHECK(fake.awaitCount(fake.connectRequests, 3));
        {
            std::lock_guard<std::mutex> lock(fake.mu);
            CHECK(fake.connected.size() == 3 && fake.connected[2] == 2);
        }
        // The audio dropped, asked for by the identifier of its source. A refused request is made again 30 s later; the
        // answer "already connected" (its connection was not seen) ends them.
        fake.device(true, 0, 2);
        sleepMs(50);
        t0 = evo::monoMs();
        fake.device(false, 0, 4, 0, 4);
        sleepMs(50);
        for (int i = 0; i < 2; ++i) {
            {
                std::lock_guard<std::mutex> lock(fake.mu);
                fake.connectError = i ? "org.bluez.Error.AlreadyConnected" : "org.bluez.Error.Failed";
            }
            link.keepPhoneAudio(true, t0 + 16000 + 31000 * i);
            CHECK(fake.awaitCount(fake.connectRequests, 4 + i));
            sleepMs(50);
        }
        link.keepPhoneAudio(true, t0 + 200000);
        sleepMs(30);
        CHECK(fake.connectRequests == 5);
        {
            std::lock_guard<std::mutex> lock(fake.mu);
            CHECK(fake.connected[3] == 4 && fake.connected[4] == 4);
        }
        link.closeLink();
    }
    {
        // Before any session, the car refuses the phone's Android Auto link (status 4): the phone's audio is asked for
        // 1 s later, again after a failure, no more once it is connected (phone_audio_start.hpp).
        evo::AlpsSppLink link;
        CHECK(link.start(5));
        fake.connectRequests = 0;
        {
            std::lock_guard<std::mutex> lock(fake.mu);
            fake.connected.clear();
            fake.connectError = "org.bluez.Error.Failed";
        }
        link.keepPhoneAudio(false, evo::monoMs());
        fake.device(true, 1, 1, 4);  // another serial link of the phone, refused too: not Android Auto's
        sleepMs(50);
        link.keepPhoneAudio(false, evo::monoMs() + 3000);
        sleepMs(30);
        CHECK(fake.connectRequests == 0);
        fake.device(true, 5, 1, 4);
        sleepMs(50);
        const uint32_t refused = evo::monoMs();
        link.keepPhoneAudio(false, refused + 500);
        sleepMs(30);
        CHECK(fake.connectRequests == 0);
        link.keepPhoneAudio(false, refused + 1000);
        CHECK(fake.awaitCount(fake.connectRequests, 1));
        sleepMs(50);
        {
            std::lock_guard<std::mutex> lock(fake.mu);
            CHECK(fake.connected.size() == 1 && fake.connected[0] == 4);
            fake.connectError.clear();
        }
        link.keepPhoneAudio(false, refused + 1250);  // 1.5 s after the failure, not before
        sleepMs(30);
        CHECK(fake.connectRequests == 1);
        link.keepPhoneAudio(false, refused + 3000);
        CHECK(fake.awaitCount(fake.connectRequests, 2));
        sleepMs(50);
        fake.device(true, 5, 1, 4);  // refused once more, the audio there: nothing
        sleepMs(50);
        link.keepPhoneAudio(false, refused + 9000);
        sleepMs(30);
        CHECK(fake.connectRequests == 2);
        fake.device(false, 0, 4, 0, 4);  // the audio is lost: the next refused link asks for it
        fake.device(true, 5, 1, 4);
        sleepMs(50);
        link.keepPhoneAudio(false, evo::monoMs() + 1000);
        CHECK(fake.awaitCount(fake.connectRequests, 3));
        fake.device(true, 5);  // the link opens: the rest is phone_audio_recall.hpp's
        CHECK(link.waitLink(1000) >= 0);
        link.closeLink();
    }
    {
        CHECK(evo::queryAlpsServiceUid() == static_cast<int>(getuid()));
        evo::AlpsSppLink link;
        CHECK(link.start(2));
        DBusError e;
        dbus_error_init(&e);
        CHECK(dbus_bus_release_name(fake.conn, "org.alps.evolution", &e) == DBUS_RELEASE_NAME_REPLY_RELEASED);
        for (int i = 0; i < 400 && link.running(); ++i) {
            sleepMs(5);
        }
        CHECK(!link.running());
        CHECK(link.waitLink(10) == -1);
        CHECK(evo::queryAlpsServiceUid() == -1);
        evo::AlpsSppLink unavailable;
        CHECK(!unavailable.start(2));
        unavailable.stop();
    }
    puts(
        "PASS D-Bus SPP: observation, signatures, instance/profil, HLI, flux, ACK, EOF, reconnexion pendant l'emprunt, "
        "appels et son du telephone redemandes, delais et arret");
    return 0;
}
