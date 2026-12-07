// Copyright (c) 2026 Jiraiya43
// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Is the BMW navigation guiding? One attribute getter on the HU session bus; and its stop, the one call that changes
// it.

// Lets the Android Auto arrows give way to BMW guidance (platform/kombi_nav.cpp, Arrows::start), and stops that
// guidance when the phone starts guiding, as iDrive stops it for CarPlay (Arrows::stopBmwGuidance).
#ifndef ENTRY_AAD_PLATFORM_EVO_BMW_GUIDANCE_HPP
#define ENTRY_AAD_PLATFORM_EVO_BMW_GUIDANCE_HPP

#include <string>

namespace evo {
namespace kombi {

// Initializes libdbus thread locking once (safe to call from main() before spawning threads).
void initBmwGuidanceThreading();
// 1 = BMW guidance active, 0 = not active, -1 = unknown (bus or navigation not available).
// May block up to 1.5 s. Call from one thread only; reconnects by itself.
int probeBmwGuidance();
// Stops the BMW guidance as iDrive's StopGuidance reaches the navigation: the navigation's own vMOST adapter turns that
// MOST request into this very call (libVMostAdapter.so, MostAdapterGuiding::onRG_StopGuidance_startResultAck), on the
// object probeBmwGuidance() reads: stopGuiding, no argument, answered without a value once the navigation's guidance
// controller is done. True when the navigation answered; false otherwise, `why` saying what happened. May block up to
// 3 s. Same thread as probeBmwGuidance().
bool stopBmwGuidance(std::string* why);
// Closes the private D-Bus connection on shutdown (call after the watcher thread has stopped).
void closeBmwGuidance();
// Host tests: another D-Bus address than the car's session bus.
void setGuidanceBusForTest(const char* address);

}  // namespace kombi
}  // namespace evo

#endif
