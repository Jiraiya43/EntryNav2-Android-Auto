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
// its Bluetooth source screen, #266): iDrive's touch then goes off too, from the app's status poll.
//
// iDrive's camera, park assist's view and its popups open over the page without hiding it: the page stays visible and
// only loses the focus, and Android Auto's picture steps aside for them (hmiapp/hold_machine.hpp). iDrive's touch is
// given back to iDrive meanwhile, by the rule the service applies to the port on the G20 (platform/main.cpp): the touch
// is Android Auto's only while its picture is on top (HoldMachine::pictureOnTop: the service says it is on screen, and
// the app keeps it aside for none of these). Given back from the status poll only, at the second poll in a row that
// finds the picture aside: by then the service has taken it off the screen (one turn of its loop, 100 ms), so no tap
// reaches Android Auto and the page under it at once. Taken again before the picture comes back: the hold machine
// tells (HoldIo::pictureBack) before each message that can bring it back ("show", "popup 0", the gear out of reverse,
// "pdc 0"), and a few seconds before the service's own limit brings it back over a popup still open; the page shown
// again, or a poll that finds the picture on top, take it too. A focus taken by something unseen (an invisible iDrive
// popup on top of its stack, the one that refuses the page with 215) gives nothing back while the picture shows: the
// hold machine does not step aside while the page it asked for under its own popup has not had the focus, and
// whatever it steps aside for, the picture is off the screen while iDrive has the touch. The service's own short
// peeks (volume, driving mode display) leave the touch with Android Auto.
//
// Called from iDrive's handlers (the page's visibility), the hold machine's pictureBack, the app's status poll and
// onFinalize, one at a time (the app holds a lock around them). The switch only sets a flag iDrive's touch client reads
// (the input manager's enableTouchDevice writes one entry of a std::map<int, bool> that its constructor filled), so any
// thread may turn it. No I/O here but the port check (idrive_touch.cpp); tested in tests/test_idrive_touch.cpp.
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
    // kHandedBack: turned back on while the page shows, one of iDrive's screens covering Android Auto.
    // kTakenAgain: turned off again after kHandedBack, Android Auto's picture back on top or about to be.
    enum Action { kNothing, kTurnedOff, kTurnedOn, kHandedBack, kTakenAgain };

    TouchSwitchHolder() : sw_(), holding_(false), handedBack_(false), unheldPolls_(0), coveredPolls_(0) {}
    void set(const IdriveTouchSwitch& sw) { sw_ = sw; }
    // Everything found, and no speed lock coded on this car.
    bool usable() const { return sw_.manager && sw_.enable && sw_.isEnabled && sw_.speedLockCoded == 0; }
    bool holding() const { return holding_; }
    bool handedBack() const { return handedBack_; }

    // Android Auto's page shown or gone. keptAside: the app keeps Android Auto's picture aside for one of iDrive's
    // screens (HoldMachine::pictureKeptAside); the page showing then leaves the switch to the poll. portKept is asked
    // only when the switch would be turned off.
    Action shown(bool visible, bool keptAside, bool (*portKept)()) {
        if (!visible) {
            coveredPolls_ = 0;
            handedBack_ = false;
            return release();
        }
        if (keptAside) {
            return kNothing;
        }
        return takeOff(portKept);
    }

    // Android Auto's picture may come back on screen (HoldIo::pictureBack): off at once if the page shows, before the
    // picture does. Without the page, the poll below decides, as before.
    Action back(bool pageVisible, bool (*portKept)()) {
        if (!pageVisible) {
            return kNothing;
        }
        return takeOff(portKept);
    }

    // The app's status poll, once a second: whether the page is shown, and whether Android Auto's picture is on top
    // (HoldMachine::pictureOnTop). The page shown: off with the picture on top, handed back to iDrive at the second
    // poll in a row with the picture aside. Picture on top without the page: off from the second poll in a row, so
    // that a key that took iDrive elsewhere has reached the service first (the page leaving turns it back on at once,
    // through shown(false)). Neither: on.
    Action poll(bool pageVisible, bool onTop, bool (*portKept)()) {
        if (pageVisible) {
            unheldPolls_ = 0;
            if (onTop) {
                return takeOff(portKept);
            }
            if (++coveredPolls_ < 2 || !holding_) {
                return kNothing;
            }
            release();
            handedBack_ = true;
            return kHandedBack;
        }
        coveredPolls_ = 0;
        handedBack_ = false;
        if (!onTop) {
            unheldPolls_ = 0;
            return release();
        }
        if (++unheldPolls_ < 2) {
            return kNothing;
        }
        return takeOff(portKept);
    }

    // Back on, if the app turned it off.
    Action release() {
        handedBack_ = false;
        if (!holding_) {
            return kNothing;
        }
        sw_.enable(sw_.manager, true, kTouchScreenDevice);
        holding_ = false;
        return kTurnedOn;
    }

private:
    // Off, unless it is already, the switch is not usable, the port is shared, or iDrive had it off itself.
    Action takeOff(bool (*portKept)()) {
        coveredPolls_ = 0;
        const bool again = handedBack_;
        handedBack_ = false;
        if (holding_ || !usable() || !portKept || !portKept() || !sw_.isEnabled(sw_.manager, kTouchScreenDevice)) {
            return kNothing;
        }
        sw_.enable(sw_.manager, false, kTouchScreenDevice);
        holding_ = true;
        return again ? kTakenAgain : kTurnedOff;
    }

    IdriveTouchSwitch sw_;
    bool holding_;
    bool handedBack_;        // on again for one of iDrive's screens over the page (kHandedBack)
    unsigned unheldPolls_;   // polls in a row with the picture on top and the page not shown
    unsigned coveredPolls_;  // polls in a row with the page shown and the picture aside
};

}  // namespace app
}  // namespace evo

#endif  // ENTRY_AAD_HMIAPP_IDRIVE_TOUCH_HPP
