// Copyright (c) 2026 Jiraiya43
// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// What the volume pill shows, decided as iDrive decides its own volume bar: pure, no clock, no lock.
//
// Read in the reference car's HmiMain3D (iDrive 202111011321) and libhmil6services.so:
//  - The level is an array property of the AudioMaster (fkt 0xC08, CPxyAudioMaster::CVisibleVolumeIndicator), one
//    record per display: value, min, max (one byte each, 0 to 100). A Status starts with PosX, PosY: PosX 0 carries
//    the whole array, PosX n the single record n - 1. The front display's record is the first one
//    (CHmiVolumeIndicatorService::copyVolumeIndicatorValuesToStruct, index 0 for this unit's role).
//  - iDrive keeps that record in one of two slots by its minimum: 0, the volume the knob turns; above 0, another
//    source's (seen on a MINI F57 at connection: 25 between 25 and 100, ten times in four seconds, while the knob's
//    volume was 3 between 0 and 100). The second slot's levels come by themselves too, at the start and the end of a
//    voice, and do not show.
//  - While a voice interrupts the music (a guidance prompt, the Assistant), the knob moves the second slot, the
//    voice's volume, which iDrive shows then ("INT Value", below): one changed level of it for each step, and none of
//    the first slot, 11 steps out of 11 in the logs of an F45, an X2 F39 and an F20. So outside a call a level of the
//    second slot shows when it changed right after a step, and only then.
//  - During a call the knob and the steering wheel buttons move the second slot, the call's volume, which iDrive
//    shows then (CHmiVolumeIndicatorService: "INT Value"). Seen on a MINI F56 (#88): 53 between 25 and 100 a quarter
//    of a second after the call started, with no key, then one level per step of either control, and no level of
//    the first slot until the call ended. So during a call that slot shows, like the knob's outside one; its first
//    level of the call, which comes by itself, does not.
//  - The same level comes again without anything changing; iDrive's bar opens on a change or a volume key, so does
//    the pill.
//  - The knob's first level comes by itself too: the AudioMaster's answer when the service asks for the level at its
//    start (evo_knob.hpp). It is the level as it stands, not a change, and iDrive's bar does not open on that Status
//    (CHmiVolumeIndicatorService::onVisibleVolumeIndicatorChange only refreshes the bar's values): it is kept, and
//    shows only within a key's window, like the call's first level.
//  - Mute is iDrive's own: pressing the audio knob (CECenterStack 0x15.0C fkt 0xC04 PushButtonAudio, value 1) toggles
//    it (CDevVolumeControl::onPushButtonAudio, then onMuteTriggered); a volume step ends it. The AudioMaster's level
//    does not change, so the pill shows the speaker crossed out from the button alone.
//  - The button alone is wrong in a car muted before the service started (13 starts out of 31), and after a step that
//    did not end the mute (the voice's volume, turned while the music was muted; an F20). With the sound box the car's
//    own mute is read in its sound table (audio_routes.hpp, 0x008): it has the last word.
// tests/test_volume_state.cpp.
#ifndef ENTRY_AAD_PLATFORM_VOLUME_STATE_HPP
#define ENTRY_AAD_PLATFORM_VOLUME_STATE_HPP

#include <stdint.h>

namespace evo {

// One record of the volume level, as the AudioMaster reports it.
struct VolumeLevel {
    unsigned value, min, max;
};

class VolumeState {
public:
    static const uint32_t kKeyWindowMs = 1000;  // a level within this of a volume key or the audio button shows

    // What the pill shows after an event: nothing, or a level (value at min for the crossed-out speaker).
    struct Shown {
        bool show;
        VolumeLevel level;
    };

    VolumeState()
        : known_(false), muted_(false), inCall_(false), secondKnown_(false), carMuted_(false), keyAt_(0), stepAt_(0) {
        level_.value = level_.min = level_.max = 0;
        second_ = level_;
    }

    // A level of the front display: the knob's, or another source's (minimum above 0).
    Shown level(const VolumeLevel& reported, uint32_t now) {
        if (reported.min != 0) {
            return secondLevel(reported, now);
        }
        const bool changed = known_ && (reported.value != level_.value || reported.max != level_.max);
        level_ = reported;
        known_ = true;
        if (!changed && !recent(keyAt_, now)) {
            return none();
        }
        return shown();
    }
    // A volume step (knob or steering wheel): ends the mute; the level that follows shows.
    void volumeKey(uint32_t now) {
        muted_ = false;
        keyAt_ = stepAt_ = nz(now);
    }
    // The audio knob pressed: mute on or off, shown at once when the level is known.
    Shown audioButton(uint32_t now) {
        muted_ = !muted_;
        keyAt_ = nz(now);
        return known_ ? shown() : none();
    }
    // The car's mute as its sound table has it now, at each turn while that table is read. A mute enters the table up
    // to half a second after the press, and leaves it at once: right after a key only a mute that leaves counts, and
    // shows when a press had just shown the contrary.
    Shown carMute(bool on, uint32_t now) {
        const bool left = carMuted_ && !on;
        carMuted_ = on;
        const bool keyed = recent(keyAt_, now);
        if (on == muted_ || (keyed && !left)) {
            return none();
        }
        muted_ = on;
        return known_ && keyed ? shown() : none();
    }

    // A call starts or ends (iDrive's callStatus): during one the second slot is its volume.
    void call(bool on) {
        if (on != inCall_) {
            secondKnown_ = false;
        }
        inCall_ = on;
    }

    bool known() const { return known_; }
    bool muted() const { return muted_; }

private:
    // The second slot: the call's volume, shown on a change or after a key, as the knob's; outside a call the voice's,
    // shown when a step just changed it. The audio knob's mute is not applied to it: a voice is heard over the mute,
    // and it was never seen during a call.
    Shown secondLevel(const VolumeLevel& reported, uint32_t now) {
        const bool changed = secondKnown_ && (reported.value != second_.value || reported.min != second_.min ||
                                              reported.max != second_.max);
        second_ = reported;
        secondKnown_ = true;
        if (inCall_ ? !changed && !recent(keyAt_, now) : !changed || !recent(stepAt_, now)) {
            return none();
        }
        Shown s;
        s.show = true;
        s.level = second_;
        return s;
    }
    static uint32_t nz(uint32_t t) { return t ? t : 1; }                                         // 0 means "no key yet"
    static bool recent(uint32_t key, uint32_t now) { return key && now - key <= kKeyWindowMs; }  // wraps with the clock
    static Shown none() {
        Shown s;
        s.show = false;
        s.level.value = s.level.min = s.level.max = 0;
        return s;
    }
    Shown shown() const {
        Shown s;
        s.show = true;
        s.level = level_;
        if (muted_) {
            s.level.value = level_.min;  // the pill crosses the speaker out at its minimum
        }
        return s;
    }

    VolumeLevel level_, second_;
    bool known_, muted_, inCall_, secondKnown_;
    bool carMuted_;            // in the car's sound table, as last read
    uint32_t keyAt_, stepAt_;  // the last key of the volume; the last that was a step
};

}  // namespace evo

#endif  // ENTRY_AAD_PLATFORM_VOLUME_STATE_HPP
