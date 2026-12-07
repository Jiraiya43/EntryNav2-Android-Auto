// Copyright (c) 2026 Jiraiya43
// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Tests platform/evo_bmw_guidance.cpp against a fake BMW navigation on a private session bus (dbus-run-session).

// Checks the exact destination, path, interface and member observed on the car, the boolean reply, and that every
// other outcome is "unknown" and never "active". The stop: the whole method call the navigation's vMOST adapter makes
// for iDrive's StopGuidance (stopGuiding, no argument, an answer awaited), true only when the navigation answers.
#include <assert.h>
#include <dbus/dbus.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <string>

#include "evo_bmw_guidance.hpp"

namespace {
volatile int g_mode = 0;  // 0 false, 1 true, 2 wrong reply type, 3 error
volatile int g_calls = 0;
volatile int g_stopMode = 0;  // 0 answered, 1 an error
volatile int g_stops = 0;
volatile bool g_quit = false;
volatile bool g_ready = false;

// What a stop must be, as GuidingDBusProxy::stopGuiding sends it (libBusinessLogicCommonAPI.so): a method call to the
// navigation's guiding object, member "stopGuiding", signature "", no body, an answer awaited. The serial and the
// sender are the bus's.
void checkStop(DBusMessage* m) {
    assert(dbus_message_get_type(m) == DBUS_MESSAGE_TYPE_METHOD_CALL);
    assert(!strcmp(dbus_message_get_destination(m), "com.bmw.navigation.guiding.Guiding.MainInstance"));
    assert(!strcmp(dbus_message_get_signature(m), ""));
    DBusMessageIter it;
    assert(!dbus_message_iter_init(m, &it));
    assert(!dbus_message_get_no_reply(m));
}

void* fakeNavigation(void*) {
    DBusError e;
    dbus_error_init(&e);
    DBusConnection* c = dbus_bus_get_private(DBUS_BUS_SESSION, &e);
    assert(c);
    dbus_connection_set_exit_on_disconnect(c, FALSE);
    assert(dbus_bus_request_name(c, "com.bmw.navigation.guiding.Guiding.MainInstance", 0, &e) ==
           DBUS_REQUEST_NAME_REPLY_PRIMARY_OWNER);
    g_ready = true;
    while (!g_quit && dbus_connection_read_write(c, 50)) {
        DBusMessage* m;
        while ((m = dbus_connection_pop_message(c)) != 0) {
            if (dbus_message_get_type(m) == DBUS_MESSAGE_TYPE_METHOD_CALL) {
                assert(!strcmp(dbus_message_get_path(m), "/com/bmw/navigation/guiding/Guiding/MainInstance"));
                assert(!strcmp(dbus_message_get_interface(m), "com.bmw.navigation.guiding.Guiding"));
                DBusMessage* r;
                if (!strcmp(dbus_message_get_member(m), "stopGuiding")) {
                    checkStop(m);
                    ++g_stops;
                    r = g_stopMode == 1 ? dbus_message_new_error(m, "org.freedesktop.DBus.Error.Failed", "test")
                                        : dbus_message_new_method_return(m);
                } else {
                    assert(!strcmp(dbus_message_get_member(m), "getGuidanceActiveAttribute"));
                    ++g_calls;
                    if (g_mode == 3) {
                        r = dbus_message_new_error(m, "org.freedesktop.DBus.Error.Failed", "test");
                    } else {
                        r = dbus_message_new_method_return(m);
                        if (g_mode == 2) {
                            dbus_int32_t i = 1;
                            dbus_message_append_args(r, DBUS_TYPE_INT32, &i, DBUS_TYPE_INVALID);
                        } else {
                            dbus_bool_t v = g_mode == 1;
                            dbus_message_append_args(r, DBUS_TYPE_BOOLEAN, &v, DBUS_TYPE_INVALID);
                        }
                    }
                }
                dbus_connection_send(c, r, 0);
                dbus_connection_flush(c);
                dbus_message_unref(r);
            }
            dbus_message_unref(m);
        }
    }
    dbus_connection_close(c);
    dbus_connection_unref(c);
    return 0;
}
}  // namespace

int main() {
    const char* bus = getenv("DBUS_SESSION_BUS_ADDRESS");
    assert(bus && *bus);
    dbus_threads_init_default();
    std::string why;

    evo::kombi::setGuidanceBusForTest("unix:path=/nonexistent/session_bus");
    assert(evo::kombi::probeBmwGuidance() == -1);  // no bus: unknown
    assert(!evo::kombi::stopBmwGuidance(&why) && why == "no session bus");

    evo::kombi::setGuidanceBusForTest(bus);
    assert(evo::kombi::probeBmwGuidance() == -1);  // no navigation on the bus: unknown
    why.clear();
    assert(!evo::kombi::stopBmwGuidance(&why) && why == "org.freedesktop.DBus.Error.ServiceUnknown");

    pthread_t t;
    assert(pthread_create(&t, 0, fakeNavigation, 0) == 0);
    while (!g_ready) {
        usleep(10000);
    }

    g_mode = 0;
    assert(evo::kombi::probeBmwGuidance() == 0);
    g_mode = 1;
    assert(evo::kombi::probeBmwGuidance() == 1);
    g_mode = 2;
    assert(evo::kombi::probeBmwGuidance() == -1);  // unexpected reply: unknown, never active
    g_mode = 3;
    assert(evo::kombi::probeBmwGuidance() == -1);
    g_mode = 0;
    assert(evo::kombi::probeBmwGuidance() == 0);  // same connection keeps working
    assert(g_calls == 5);

    why.clear();
    assert(evo::kombi::stopBmwGuidance(&why) && why.empty() && g_stops == 1);  // answered
    g_stopMode = 1;
    assert(!evo::kombi::stopBmwGuidance(&why) && why == "org.freedesktop.DBus.Error.Failed" && g_stops == 2);
    g_stopMode = 0;
    assert(evo::kombi::stopBmwGuidance(0) && g_stops == 3);       // without a reason asked
    assert(evo::kombi::probeBmwGuidance() == 0 && g_calls == 6);  // the probe goes on on the same connection

    g_quit = true;
    pthread_join(t, 0);
    evo::kombi::closeBmwGuidance();
    puts(
        "PASS BMW guidance probe (exact names, boolean reply, unknown on anything else) and stop (stopGuiding, no "
        "argument, answer awaited; false with the reason otherwise)");
    return 0;
}
