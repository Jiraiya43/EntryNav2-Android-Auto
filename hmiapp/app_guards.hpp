// Copyright (c) 2026 Jiraiya43
// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// What keeps the app from harming iDrive, and the automatic start they protect. Files in /var/local/data/AA:
//   app.disable   present: the app stays off (iDrive starts without it)
//   app-guard     crash guard: one line per load of the app; 3 loads within 15 minutes whose run ended within 30 s
//                 (an HMI crash loop), or that iDrive restarted from within the same start of the unit, and the app
//                 refuses to start until they are 15 minutes old. A load followed by 30 s of running no longer counts:
//                 a parked car wakes the unit for about a minute at a time (#261). Removed once the HMI has been up
//                 2 minutes with it.
//   autostart     present: Android Auto starts by itself 10 s after iDrive
//   usb           present: Android Auto over a USB cable instead of wireless (docs/USB.md)
//   gps-telephone present: the phone keeps its own GPS, the car's position is not offered to it (platform/evo_gps.hpp)
//   android-auto-sound  present: the car plays the phone's media and guidance itself, when it allows it (experimental,
//                 platform/car_audio.hpp); absent: over the car's Bluetooth, as always
//   larger-text   present: Android Auto draws its text and icons larger (density 160, not 140: core/display_plan.hpp)
//   kombi-nav-off present: the menu's "Guidance on the cluster" box is unticked, nothing of the navigation is sent
//                 to the cluster or the head-up display (platform/kombi_nav.hpp)
//   kombi-off     present (set over SSH): nothing is sent to the cluster or the head-up display, and that box is
//                 not shown in the menu
//   kombi-most-create  present: on an F series without BMW navigation, the service may create the MOST cluster's
//                 guidance fields itself (experimental, platform/kombi_most.hpp)
//   bootguard     the automatic starts of the last 15 minutes not followed by 15 s of running (or of this start of the
//                 unit); at 3, the automatic start is skipped (Start in the menu still works). Removed by a manual
//                 start and once the HMI has been up 2 minutes.
#ifndef ENTRY_AAD_HMIAPP_APP_GUARDS_HPP
#define ENTRY_AAD_HMIAPP_APP_GUARDS_HPP

namespace evo {
namespace app {

// When iDrive creates the app; each logs why it keeps the app off.
bool appDisabled();       // app.disable is present
bool crashGuardAllows();  // counts this load; false after 3 counted loads within 15 minutes (app-guard above)

// Once per status poll, initTime being when onInit ran on the monotonic clock (mono_clock.hpp), 0 before: the car's
// date can move back hours after iDrive starts, which held these delays back as long (#86).
void markRunLived(long initTime);           // 30 s after onInit, 15 s after the automatic start: lines lived
void resetGuardsWhenStable(long initTime);  // 2 minutes up: not a crash loop
void serviceAutostart(long initTime);       // the automatic start, once, 10 s after onInit

void forgetBootGuard();  // a start by hand
bool autostartOn();
void toggleAutostart();  // the menu's checkbox
// The menu's other checkbox. Ticking creates the empty file (every USB port); unticking removes it, with the
// port name someone may have written in it by hand.
bool usbCableOn();
void toggleUsbCable();
// "Use the phone's GPS": for a car whose position wanders when it stops (#265). The service reads it at its start,
// like the link.
bool phoneGpsOn();
void togglePhoneGps();
// "Android Auto sound (experimental)": the phone's sound played by the car as CarPlay's is. Off by default; the service
// reads it at its start, like the link.
bool phoneAudioOn();
void togglePhoneAudio();
// "Larger text and icons": the density told to the phone, 160 instead of 140 (#434: small on the 6.5" panels). The
// service reads it at its start, like the link.
bool largerTextOn();
void toggleLargerText();
// "Arrows without navigation (exp.)": on an F series without BMW navigation, the service creates the cluster's guidance
// fields itself (#381). Off by default: the head unit restarted by itself during the trials, cause not found. The
// service reads it every second (unticked, what it created goes); Android Auto restarts so that a tick takes effect.
bool kombiCreateOn();
void toggleKombiCreate();
// The "keep logs" box: the maintenance profile's file (log_profile.hpp). The app's log follows at once, the
// service's from its next start. Unticking keeps the logs already written, for a copy to a USB stick.
bool keepLogsOn();
void toggleKeepLogs();
// "Guidance on the cluster": Android Auto's next turn on the cluster and the head-up display. On by default: the
// file kombi-nav-off is there only while the box is unticked. The service reads it every second, so a change takes
// effect at once, without a restart: unticked, an arrow up is cleared within a second. While kombi-off (set over SSH)
// is there, the box is not shown and the menu does not change that file.
bool clusterGuidanceOn();
void toggleClusterGuidance();
bool clusterGuidanceShown();

}  // namespace app
}  // namespace evo

#endif
