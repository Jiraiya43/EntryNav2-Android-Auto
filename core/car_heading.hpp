// Copyright (c) 2026 Jiraiya43
// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The way the car faces, for the phone's COMPASS sensor (car_sensors.hpp): the course of the car's fixes while it
// drives forward, kept while it stands still. Pure: no I/O.
//
// At a standstill Android Auto turns its map with a compass, the phone's own unless the car gives one. Google Maps is
// known to follow the car's compass at a stop, rather than the way the phone lies in the car, only after some driving;
// not yet seen on our cars. The position keeps no bearing at a standstill (StandstillHold, platform/evo_gps.hpp):
// nothing shows the phone would use one at speed 0.
//
// On this head unit only the BMW navigation knows the way the car faces at a standstill (its dead reckoning, from a
// gyroscope and the wheel ticks), and only where it is coded; the receiver's course means nothing below 0.5 m/s. What
// is left is the course while the car moves, whose last valid value BMW's CarPlay also keeps (cbCourseSend
// @0x1c0320): the way the car faces while it drives forward, still true while its wheels stand still. In reverse the
// course points behind the car, so it counts only while the gear says drive. A car that moves without a course (it
// may turn), in another gear or one not known, or a fix lost, forgets it: no heading is ever made up.
#ifndef ENTRY_AAD_CORE_CAR_HEADING_HPP
#define ENTRY_AAD_CORE_CAR_HEADING_HPP

#include "car_location.hpp"
#include "car_sensors.hpp"

namespace aa {

class HeadingHold {
public:
    HeadingHold() : known_(false), headingDeg_(0) {}
    // One call per main-loop turn. fix: the fix sent to the phone; standing: its position is held because the wheel
    // speed says 0 (evo::CarGpsFeed::holding); car: the car's other readings, given back with the heading.
    CarReadings apply(const CarLocation& fix, bool standing, CarReadings car) {
        if (!fix.valid) {
            known_ = false;
        } else if (!standing) {
            known_ = fix.hasBearing && car.hasGear && car.gear == kGearDrive;
            headingDeg_ = known_ ? fix.bearingDeg : 0;
        }
        car.hasHeading = known_;
        car.headingDeg = known_ ? headingDeg_ : 0;
        car.headingFixMs = known_ ? fix.sampledMs : 0;
        return car;
    }
    bool known() const { return known_; }

private:
    bool known_;
    double headingDeg_;
};

}  // namespace aa

#endif  // ENTRY_AAD_CORE_CAR_HEADING_HPP
