// Copyright (c) 2026 Jiraiya43
// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Asks the BMW navigation over D-Bus whether it is guiding, and stops its guidance (one method call each).
#include "evo_bmw_guidance.hpp"

#include <dbus/dbus.h>
#include <pthread.h>

#include <cstdlib>
#include <string>

namespace evo {
namespace kombi {

namespace {
// Names, path and the "b" reply as observed on the car's session bus (traffic and introspection). The navigation's
// vMOST adapter reaches the same object at "local:com.bmw.navigation.guiding.Guiding:
// com.bmw.navigation.guiding.Guiding.MainInstance"; its stopGuiding takes and returns nothing (introspection in
// libBusinessLogicCommonAPI.so, GuidingDBusProxy::stopGuiding: member "stopGuiding", signature "").
const char* const kDest = "com.bmw.navigation.guiding.Guiding.MainInstance";
const char* const kPath = "/com/bmw/navigation/guiding/Guiding/MainInstance";
const char* const kIface = "com.bmw.navigation.guiding.Guiding";
const char* const kGetter = "getGuidanceActiveAttribute";
const char* const kStop = "stopGuiding";
const char* const kSessionBus = "unix:path=/tmp/session_bus_socket";
const int kTimeoutMs = 1500;
// The navigation answers stopGuiding once its guidance controller has stopped (GuidingHMIAdapter::stopGuiding hands the
// answer to it), not at once.
const int kStopTimeoutMs = 3000;
std::string g_bus;  // empty on the car: its session bus

pthread_once_t g_threadsOnce = PTHREAD_ONCE_INIT;
void initThreadsOnce() {
    dbus_threads_init_default();
}

DBusConnection* g_conn = nullptr;

void closeBus() {
    if (!g_conn) {
        return;
    }
    dbus_connection_close(g_conn);
    dbus_connection_unref(g_conn);
    g_conn = nullptr;
}

void drainQueued() {
    if (!g_conn) {
        return;
    }
    while (DBusMessage* queued = dbus_connection_pop_message(g_conn)) {
        dbus_message_unref(queued);
    }
}

bool openBus() {
    if (g_conn && dbus_connection_get_is_connected(g_conn)) {
        return true;
    }
    closeBus();
    DBusError e;
    dbus_error_init(&e);
    g_conn = dbus_connection_open_private(g_bus.empty() ? kSessionBus : g_bus.c_str(), &e);
    if (g_conn) {
        // Set before dbus_bus_register so an immediate disconnect never terminates the daemon.
        dbus_connection_set_exit_on_disconnect(g_conn, FALSE);
        if (!dbus_bus_register(g_conn, &e)) {
            closeBus();
        }
    }
    dbus_error_free(&e);
    if (!g_conn) {
        return false;
    }
    drainQueued();
    return true;
}

// One method call without arguments on the navigation's guiding object, its answer waited for: the reply, or null and
// what happened in `why` (an error's name: the navigation's refusal, no navigation on the bus, no answer in time).
DBusMessage* callNavigation(const char* member, int timeoutMs, std::string* why) {
    pthread_once(&g_threadsOnce, initThreadsOnce);
    if (!openBus()) {
        *why = "no session bus";
        return nullptr;
    }
    DBusMessage* m = dbus_message_new_method_call(kDest, kPath, kIface, member);
    if (!m) {
        *why = "no memory";
        return nullptr;
    }
    DBusError e;
    dbus_error_init(&e);
    DBusMessage* r = dbus_connection_send_with_reply_and_block(g_conn, m, timeoutMs, &e);
    dbus_message_unref(m);
    if (!r) {
        *why = dbus_error_is_set(&e) && e.name ? e.name : "no answer";
    }
    dbus_error_free(&e);
    drainQueued();
    return r;
}
}  // namespace

void initBmwGuidanceThreading() {
    pthread_once(&g_threadsOnce, initThreadsOnce);
}

void closeBmwGuidance() {
    closeBus();
}

void setGuidanceBusForTest(const char* address) {
    closeBus();
    g_bus = address ? address : "";
}

int probeBmwGuidance() {
    std::string why;
    DBusMessage* r = callNavigation(kGetter, kTimeoutMs, &why);
    if (!r) {
        return -1;
    }
    int result = -1;
    DBusMessageIter it;
    if (dbus_message_iter_init(r, &it) && dbus_message_iter_get_arg_type(&it) == DBUS_TYPE_BOOLEAN) {
        dbus_bool_t v = FALSE;
        dbus_message_iter_get_basic(&it, &v);
        result = v ? 1 : 0;
    }
    dbus_message_unref(r);
    return result;
}

bool stopBmwGuidance(std::string* why) {
    std::string unused;
    DBusMessage* r = callNavigation(kStop, kStopTimeoutMs, why ? why : &unused);
    if (!r) {
        return false;
    }
    dbus_message_unref(r);
    return true;
}

}  // namespace kombi
}  // namespace evo
