// Copyright (c) 2026 Jiraiya43
// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// What the service needs of the car's coding, read inside iDrive and written for it: which key each controller
// button is (platform/controller_layout.hpp), the brand (platform/car_brand.hpp), the driver's side
// (platform/driver_side.hpp), the series (platform/car_series.hpp) and whether the car has BMW's factory navigation
// (platform/nav_coding.hpp).
//
// iDrive keeps its coding behind a variant server: hmiplugin::get<IHmiVariantServer>(), then isVariantSet(id)
// (vtable slot 3) and getRole() (slot 21), as CHmiCCSController::pushbuttonToKeycode does in HmiMain3D. The app runs
// inside HmiMain3D, so it asks the same server; both functions are found with dlsym, nothing is linked. If one is
// missing or the server is not there yet, nothing is written: the service keeps its G-style keys and a BMW. iDrive's
// variants do not cover the navigation coding: it is read where BMW's CarPlay reads it, from the car's persistence
// library (pclKeyReadData, found with dlsym as well).
// Called from onInit and iDrive's handlers. The lookups go through iDrive's per-thread instance cache: inside one of
// the app's posted tasks they are refused, logged once, and nothing changes (posted_task.hpp).
#ifndef ENTRY_AAD_HMIAPP_IDRIVE_CODING_HPP
#define ENTRY_AAD_HMIAPP_IDRIVE_CODING_HPP

#include "media_key.hpp"
#include "skip_hook.hpp"
#include "voice_key.hpp"

namespace evo {
namespace app {

// Reads the coding and writes contract::kControllerFile, contract::kBrandFile, contract::kDriverSideFile,
// contract::kSeriesFile and contract::kNavigationFile. False when one was not written (logged); a file not written is
// removed, except when refused inside a posted task: the files stay as they were.
bool writeIdriveCoding();

// iDrive's own driving mode popup, read for the app itself (popup_peek.hpp, driveModePopupExpected).
//  - setting: the driving mode entry of iDrive's popup settings (per driver profile), as its driving mode device
//    IDevCarFES::isPopupAvailable() gives it: on and the device coded. Reached as HmiMain3D's CCarFesModeService::init
//    does; the function is called only when the device's vtable holds this very one.
//  - forced: coding variant 0x519d, with which CDevCarFES35 shows the popup even with the setting off.
// Each 1, 0, or -1 when it could not be read (both -1 inside a posted task). Logged. Called like writeIdriveCoding().
struct DriveModePopup {
    int setting, forced;
};
DriveModePopup readDriveModePopup();

// iDrive's own touchscreen switch, CHmiInputManager::enableTouchDevice(bool, ETouchDevice): the one its speed lock
// turns (CTouchDataClient::speedlockTouchCID, called by CTouchService::onSpeedLockChanged only on a car coded with
// variant 0x5389). Switched off, iDrive drops every frame of that device: CTouchDataClient::forwardTouchDataSync asks
// isTouchDeviceEnabled first. The manager comes from iDrive's instance cache, hmiplugin::get<CHmiInputManager>(), the
// two functions by their exported names; any of them missing: null. speedLockCoded: variant 0x5389, 1 or 0, -1 when it
// could not be read. Logged. Called like writeIdriveCoding() (null inside a posted task).
struct IdriveTouchSwitch {
    void* manager;
    void (*enable)(void* manager, bool on, int device);
    bool (*isEnabled)(void* manager, int device);
    int speedLockCoded;
};
IdriveTouchSwitch findTouchSwitch();

// iDrive's own skip decision (skip_hook.hpp): a listener of CHmiSkipEvent on this
// thread's proc unit, getHmiProcUnit() (libhmicom, through iDrive's instance cache), added and taken off through its
// vtable slots 9 and 10 only when they hold CHmiProcUnit::doRegisterEvent and doUnregisterEvent. The callback runs on
// iDrive's thread with the event's reason. One line logged: registered, or not and why. Called from onInit (null
// inside a posted task, as the lookups above).
bool armSkipHook(SkipCallback callback);
// Takes the listener off, if registered (onFinalize, destroy): one line logged when it did.
void disarmSkipHook();
// The steering wheel's voice key (voice_key.hpp): a listener of
// CHmiMFLControllerEvent added and taken off the same way, the events taken only with that class's own vtable. The
// callback runs on iDrive's thread with each event of the voice key (VoiceKeyEvent). iDrive's voice dialog listener
// (Speech::CDevControllerInteraction's) and the proc unit's dispatcher (CHmiProcUnit::getDispatcher) are looked up
// then too: one line logged, found or not.
bool armVoiceKeyHook(SkipCallback callback);
// From that callback only, at a press of the voice key (kVoiceDown): iDrive's voice dialog set aside or given back
// (DialogKeyListener::onPress), one of DialogAtPress.
int voiceKeyDialogAtPress(bool aaOnScreen);
// Takes the listener off, if registered (onFinalize, destroy): one line logged when it did. iDrive's voice dialog
// listener, if set aside, is not given back then: iDrive is ending, and its own destructor takes it off.
void disarmVoiceKeyHook();
// The centre-console MEDIA key (media_key.hpp): marks MEDIA presses as long while isOnScreen() is true so iDrive's
// CHmiHomeApplication::controllerEvent skips opening the sources popup (screen 2026).
bool armMediaKeyHook(SkipCallback callback, bool (*isOnScreen)());
// Takes the MEDIA key listener off, if registered.
void disarmMediaKeyHook();

}  // namespace app
}  // namespace evo

#endif
