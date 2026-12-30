// Copyright (c) 2026 Jiraiya43
// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The steering wheel's thumbwheel, or a MINI's track buttons, which send the same, for the phone's music the car plays:
// one turn, or one press of such a button, one track; a short press of the wheel, or OK, pauses it or plays it on.
//
// Only in a car whose BMW CarPlay is not activated (carplay_coding.hpp). Elsewhere they are iDrive's alone: it opens
// its own track selection with them, on the cluster or the head-up display, and its choice reaches the phone by
// EvoKnob::idriveSkip. That selection is the current player's, and iDrive creates the player of this music, CarPlay's,
// only with CarPlay activated (HmiMain3D, CHmiAppProcUnit::createApplications). Without it: no reaction at all on a
// MINI F56 (#516), none to a press on an F20 (#443).
//
// What the car's files show (HmiMain3D of software 202111011321) and what the reference car sends:
//   - ControlElementsMFL 0x15.02 fkt 0xC30 RotarySteps, one byte: 0x7F at rest and 0xFF no information, both ignored;
//     below 0x7F, 0x7F - value steps one way; above, value - 0x7F steps the other (CHmiControlElementsMFLController::
//     onRotaryStepsStatus). With Bluetooth audio or a USB stick, iDrive's skip menu on the cluster takes a value below
//     0x7F as the next track and one above as the previous (CICUSBSkipController::onButtonCustomDelegate).
//   - iDrive gives each turn to the menu the cluster shows; with none, it opens the current player's for 4 s
//     (CHmiInstrumentClusterApp::onICControllerEvent).
//   - A list to scroll opens on the cluster only from the wheel's phone button (0x400), MODE (0x513) or voice key
//     (0x512), or during a call, and closes by itself 2 to 10 s after the last input. The turns are the list's then:
//     for kListMs after one of those, and again after each turn or press of the wheel meanwhile.
//   - One turn of the wheel comes as several statuses, with rests between them (7d, 7f, 7e, 7f within 300 ms): the
//     track changes at the first, and again only once the wheel has been still for kStillMs.
//   - fkt 0xC31 RotaryPress, one byte: 1 pressed, 0 released, 3 no information. A press lasts 60 to 160 ms on an F20,
//     and a turn may press the wheel too, 0 to 40 ms after its first step: a press within kStillMs of a turn, or with
//     one before its release, is part of that turn. It counts at its release, before kLongPressMs. The press that
//     picks from the cluster's list, or answers a call there, is iDrive's.
// Pure, tested on the PC (tests/test_skip_hook.cpp). One thread; the clock is the caller's, in milliseconds (compared
// with wrap-around).
#ifndef ENTRY_AAD_PLATFORM_THUMBWHEEL_HPP
#define ENTRY_AAD_PLATFORM_THUMBWHEEL_HPP

#include <stdint.h>

#include "../core/aa_input.hpp"

namespace evo {

const uint16_t kWheelPhoneFkt = 0x400, kWheelVoiceFkt = 0x512, kWheelModeFkt = 0x513;
const uint16_t kWheelStepsFkt = 0xC30, kWheelPressFkt = 0xC31;

class Thumbwheel {
public:
    static const uint32_t kStillMs = 400;
    static const uint32_t kListMs = 12000;  // the cluster's longest list, 10 s, and a margin
    static const uint32_t kLongPressMs = 1000;

    Thumbwheel() : turned_(false), list_(false), down_(false), alone_(false), turnedMs_(0), listMs_(0), pressedMs_(0) {}

    // A status of the steering wheel (0x15.02), every one in order, call: a phone call runs. The key for the phone,
    // 0 for none.
    uint32_t status(uint16_t fkt, uint8_t value, bool call, uint32_t nowMs) {
        const bool turn = fkt == kWheelStepsFkt && value != 0x7F && value != 0xFF;
        const bool press = fkt == kWheelPressFkt && value == 1;
        const bool opensList = (fkt == kWheelPhoneFkt || fkt == kWheelVoiceFkt || fkt == kWheelModeFkt) && value == 1;
        if (list_ && nowMs - listMs_ >= kListMs) {
            list_ = false;
        }
        if (opensList || ((turn || press) && (list_ || call))) {
            list_ = true;
            listMs_ = nowMs;
        }
        if (fkt == kWheelPressFkt) {
            const bool plays = value == 0 && alone_ && !list_ && !call && nowMs - pressedMs_ < kLongPressMs;
            if (!press) {
                alone_ = false;
            } else if (!down_) {
                alone_ = !list_ && !(turned_ && nowMs - turnedMs_ < kStillMs);
                pressedMs_ = nowMs;
            }
            down_ = press;
            return plays ? aa::AAK_MEDIA_PLAY_PAUSE : 0;
        }
        if (!turn) {
            return 0;
        }
        alone_ = false;
        const bool sameTurn = turned_ && nowMs - turnedMs_ < kStillMs;
        turned_ = true;
        turnedMs_ = nowMs;
        if (sameTurn || list_) {
            return 0;
        }
        return value < 0x7F ? aa::AAK_MEDIA_NEXT : aa::AAK_MEDIA_PREVIOUS;
    }

private:
    bool turned_, list_;
    bool down_, alone_;           // the wheel is held down; that press is the music's so far: no turn, no list
    uint32_t turnedMs_, listMs_;  // the last turn's status; the last input to the cluster's list
    uint32_t pressedMs_;
};

}  // namespace evo

#endif  // ENTRY_AAD_PLATFORM_THUMBWHEEL_HPP
