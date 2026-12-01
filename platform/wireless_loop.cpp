// Copyright (c) 2026 Jiraiya43
// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The Bluetooth half of a wireless start (see wireless_loop.hpp).
#include "wireless_loop.hpp"

#include <unistd.h>

#include "alps_spp.hpp"
#include "evo_log.hpp"

namespace evo {

void runWirelessLoop(AlpsSppLink& bt, const aa::ApInfo& ap, uint16_t port, WirelessHost& host) {
    const int kPeekMs = 300;  // a MyBMW link speaks first: nothing is written into it
    // The phone's calls and audio over Bluetooth that drop on their own during a session are asked for again
    // (phone_audio_recall.hpp): on every turn, whatever the loop is waiting for.
    const auto keepPhoneAudio = [&bt, &host]() { bt.keepPhoneAudio(host.projectionBusy(), monoMs()); };
    // A phone that knows the car's Wi-Fi joins by itself once its Bluetooth is up: the beacon is rebuilt ahead of it.
    if (!host.stopRequested()) {
        host.prepareAccessPoint();
    }
    while (!host.stopRequested() && bt.running()) {
        int fd = bt.waitLink(250);
        keepPhoneAudio();
        if (fd < 0) {
            continue;
        }
        // Credentials are captured from the live AP at startup, never from the saved car report.
        aa::WirelessSetup setup(fd, ap, port, kPeekMs);
        // Lifecycle guard: a link that comes up while a phone connection is prepared or its session runs must not
        // restart that projection: no WifiStartRequest goes into it. On this car the phone opens one about every
        // 12 s during a session; it is listened to, so the log says what the phone expects there. A link that stopped
        // while listened to, closed or found to be the BMW app's (its BCL header, already read: a handshake's own
        // listen would not see it again), is closed with nothing written, as a handshake leaves a BMW app link.
        bool open = true;
        if (host.projectionBusy()) {
            const uint32_t sinceMs = monoMs();
            while (open && host.projectionBusy() && !host.stopRequested() && bt.linkUp()) {
                open = setup.listen(100);
                keepPhoneAudio();
            }
            ELOG("WirelessLoop", "Bluetooth link back while Android Auto runs: %u message(s) from the phone in %u ms%s",
                 setup.heard(), monoMs() - sinceMs, open ? "" : "; closed, or not Android Auto's: nothing written");
        }
        if (!open || host.stopRequested() || !bt.linkUp()) {
            bt.closeLink();
            continue;
        }
        host.sppLinkOpened();
        ELOG("WirelessLoop", "SPP link open; starting the WPP exchange");
        bool ok = false;
        if (!host.stopRequested()) {
            host.prepareAccessPoint();
            ok = setup.handshake(10000);
        }
        host.handshakeEnded(setup.spokeWireless(), ok);
        if (ok) {
            ELOG("WirelessLoop", "WPP accepted; waiting for TCP on port %u", port);
            // A phone that keeps this link after its session was lost (Wi-Fi stalled 5 s) waits forever: seen on a
            // MINI F56 with a Galaxy Z Fold, back in 2 s once the link was closed by a manual restart. So the link is
            // closed as soon as a session is lost while nothing else runs; a phone already back over Wi-Fi is left
            // alone, and a ByeBye (the user left Android Auto) is not a loss. Closed by the Bluetooth stack, as the
            // supervisor's stop does (BtApplDeviceDisconnectReq): closeLink() alone only closes our end, and the
            // phone, which never sees it, went on waiting (back in 70 s, or not at all, on the same F56 with
            // 0.13.0-rc.7).
            unsigned lost = host.lostSessions();
            while (!host.stopRequested() && bt.linkUp() && setup.serve(1000)) {
                keepPhoneAudio();
                const unsigned now = host.lostSessions();
                if (now == lost) {
                    continue;
                }
                if (host.projectionBusy()) {
                    lost = now;  // replaced by a new connection already
                    continue;
                }
                const bool asked = bt.requestSppDisconnect();
                ELOG("WirelessLoop", "session lost while the phone kept this Bluetooth link: %s",
                     asked ? "the Bluetooth stack is asked to drop it, the phone starts again"
                           : "drop request not sent to the Bluetooth stack, closed on our side only");
                break;
            }
        }
        bt.closeLink();  // owns fd; no close(fd) in the caller
    }
}

}  // namespace evo
