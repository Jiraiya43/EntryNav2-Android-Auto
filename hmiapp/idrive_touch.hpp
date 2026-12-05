// Copyright (c) 2026 Jiraiya43
// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// iDrive's touchscreen switched off for iDrive while Android Auto is on screen, on the units that keep the
// touchscreen's port to themselves.
//
// The service reads the touch frames from a copy (platform/evo_touch.hpp). Where it can also take the port, iDrive gets
// no touch while the picture is ours (the reference G20). Where it cannot (software 202402191339, #266 and #203), the
// hidden iDrive acted on every touch too: a tap on Android Auto could press what lay under it on
// iDrive's page and bring iDrive's own screen back. There, the app turns off the switch iDrive's speed lock uses
// (idrive_coding.hpp, IdriveTouchSwitch) when the page shows, and turns it back on as soon as it leaves, or when the
// app ends. Never on a car coded with that speed lock: only the lock turns this switch there, and leaving Android Auto
// must not turn the touchscreen back on while the lock wants it off. Nothing is done when the switch was already off.
// Android Auto can also be on screen without the page, when iDrive refuses it over one of its own screens (an F45 on
// its Bluetooth source screen, #266): iDrive's touch then goes off too, from the app's status poll. Called from
// iDrive's handlers (the page's visibility), the app's status poll and onFinalize, one at a time (the app holds a lock
// around them). The switch only sets a flag iDrive's touch client reads (the input manager's enableTouchDevice writes
// one entry of a std::map<int, bool> that its constructor filled), so any thread may turn it. No I/O here but the port
// check (idrive_touch.cpp); tested in tests/test_idrive_touch.cpp.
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

    TouchSwitchHolder() : sw_(), holding_(false), unheldPolls_(0) {}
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

    // The app's status poll, once a second: whether the page is shown, and whether the service's picture is on screen.
    // Picture on screen without the page: off from the second poll in a row, so that a key that took iDrive elsewhere
    // has reached the service first (the page leaving turns it back on at once, through shown(false)). Picture gone:
    // on. The page shown: shown() takes care of it.
    Action poll(bool pageVisible, bool onScreen, bool (*portKept)()) {
        if (pageVisible) {
            unheldPolls_ = 0;
            return kNothing;
        }
        if (!onScreen) {
            unheldPolls_ = 0;
            return release();
        }
        if (++unheldPolls_ < 2) {
            return kNothing;
        }
        return shown(true, portKept);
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
    unsigned unheldPolls_;  // polls in a row with the picture on screen and the page not shown
};

}  // namespace app
}  // namespace evo

#endif  // ENTRY_AAD_HMIAPP_IDRIVE_TOUCH_HPP
