// Copyright (c) 2026 Jiraiya43
// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// iDrive's touchscreen switched off for iDrive while Android Auto's page is on screen, on the units that keep the
// touchscreen's port to themselves.
//
// The service reads the touch frames from a copy (platform/evo_touch.hpp). Where it can also take the port, iDrive gets
// no touch while the picture is ours (the reference G20). Where it cannot (software 202402191339, #266 and #203), the
// hidden iDrive acted on every touch too: a tap on Android Auto could press what lay under it on
// iDrive's page and bring iDrive's own screen back. There, the app turns off the switch iDrive's speed lock uses
// (idrive_coding.hpp, IdriveTouchSwitch) when the page shows, and turns it back on as soon as it leaves, or when the
// app ends. Never on a car coded with that speed lock: only the lock turns this switch there, and leaving Android Auto
// must not turn the touchscreen back on while the lock wants it off. Nothing is done when the switch was already off.
// Called from iDrive's handlers (the page's visibility) and onFinalize, on iDrive's own thread. No I/O here but the
// port check (idrive_touch.cpp); tested in tests/test_idrive_touch.cpp.
#ifndef ENTRY_AAD_HMIAPP_IDRIVE_TOUCH_HPP
#define ENTRY_AAD_HMIAPP_IDRIVE_TOUCH_HPP

#include "idrive_coding.hpp"

namespace evo {
namespace app {

// ETouchDevice of the screen: the device CTouchDataClient::speedlockTouchCID switches.
const int kTouchScreenDevice = 1;

// Whether iDrive keeps the touchscreen's UDP port to itself: a socket that asks to share it, as the service's does, is
// refused. Opened and closed at once.
bool touchPortKept();

class TouchSwitchHolder {
public:
    enum Action { kNothing, kTurnedOff, kTurnedOn };

    TouchSwitchHolder() : sw_(), holding_(false) {}
    void set(const IdriveTouchSwitch& sw) { sw_ = sw; }
    // Everything found, and no speed lock coded on this car.
    bool usable() const { return sw_.manager && sw_.enable && sw_.isEnabled && sw_.speedLockCoded == 0; }
    bool holding() const { return holding_; }

    // Android Auto's page shown or gone. portKept is asked only when the switch would be turned off.
    Action shown(bool visible, bool (*portKept)()) {
        if (!visible) {
            return release();
        }
        if (holding_ || !usable() || !portKept || !portKept() || !sw_.isEnabled(sw_.manager, kTouchScreenDevice)) {
            return kNothing;
        }
        sw_.enable(sw_.manager, false, kTouchScreenDevice);
        holding_ = true;
        return kTurnedOff;
    }

    // Back on, if the app turned it off.
    Action release() {
        if (!holding_) {
            return kNothing;
        }
        sw_.enable(sw_.manager, true, kTouchScreenDevice);
        holding_ = false;
        return kTurnedOn;
    }

private:
    IdriveTouchSwitch sw_;
    bool holding_;
};

}  // namespace app
}  // namespace evo

#endif  // ENTRY_AAD_HMIAPP_IDRIVE_TOUCH_HPP
