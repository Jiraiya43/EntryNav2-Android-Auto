// Copyright (c) 2026 Jiraiya43
// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Park assist beside Android Auto: iDrive's own park view keeps the screen and a strip of Android Auto stays at the
// right edge ("pdc 2" from the iDrive app, hmiapp/hold_machine.hpp). Optional: only with the file contract::kParkSplit,
// written by hand from a photo of the car's park view, "width=NNN" the strip's width in panel pixels (160 to 400):
// 800 minus the rightmost pixel BMW's park view uses, minus a margin. There is no default width: without the file, or
// with a width out of bounds, park assist hides Android Auto as before.
//
// What the driver sees: iDrive's park view on the left part of the screen, never moved, scaled or covered there, and
// the phone's own left columns (Android Auto's rail and the start of its turn or media card) 1:1 in the strip. Never in
// reverse. The strip is view-only: the knob, the keys, the touchscreen and the volume act on iDrive's park view, so the
// first one of them while the strip shows ends it for the rest of the episode (iDrive's whole park view, as before),
// and the driver always sees what the input acts on. The app re-sends "pdc 2" at each status poll: without it for
// kParkLeaseMs the strip goes (the park view stays). The app also ends it for the episode when iDrive shows another
// screen meanwhile (Check Control, a call, a menu). Pure: tested in tests/test_park_split.cpp.
#ifndef ENTRY_AAD_PLATFORM_PARK_SPLIT_HPP
#define ENTRY_AAD_PLATFORM_PARK_SPLIT_HPP

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

namespace evo {

const uint32_t kParkStripMinWidth = 160, kParkStripMaxWidth = 400;
const uint32_t kParkLeaseMs = 3000;

// The text of the park-split file: lines, '#' starts a comment, "width=NNN" (digits only, 160 to 400; the last valid
// line wins). False when no valid width: no strip.
inline bool parseParkSplit(const char* text, uint32_t& width) {
    bool found = false;
    for (const char* p = text; p && *p;) {
        const char* end = strchr(p, '\n');
        const size_t n = end ? static_cast<size_t>(end - p) : strlen(p);
        char line[64];
        if (n < sizeof(line)) {
            memcpy(line, p, n);
            line[n] = 0;
            char* hash = strchr(line, '#');
            if (hash) {
                *hash = 0;
            }
            size_t len = strlen(line);
            while (len && (line[len - 1] == '\r' || line[len - 1] == ' ' || line[len - 1] == '\t')) {
                line[--len] = 0;
            }
            if (!strncmp(line, "width=", 6) && line[6] >= '1' && line[6] <= '9' && strlen(line + 6) <= 4) {
                char* stop = nullptr;
                const unsigned long w = strtoul(line + 6, &stop, 10);
                if (stop && !*stop && w >= kParkStripMinWidth && w <= kParkStripMaxWidth) {
                    width = static_cast<uint32_t>(w);
                    found = true;
                }
            }
        }
        p = end ? end + 1 : nullptr;
    }
    return found;
}

class ParkSplit {
public:
    ParkSplit() : mode_(0), leaseMs_(0), revealed_(false) {}

    // "pdc N" from the iDrive app: 0 no park assist (or the driver chose Android Auto over it), 1 iDrive's park view
    // owns the screen, 2 the same with the strip allowed (its lease, renewed at each poll). Anything else counts as 1.
    // An episode starting (from 0) forgets the previous one's reveal. True when the mode changed.
    bool command(long mode, uint32_t nowMs) {
        const int m = mode == 0 || mode == 2 ? static_cast<int>(mode) : 1;
        if (mode_ == 0 && m != 0) {
            revealed_ = false;
        }
        const bool changed = m != mode_;
        mode_ = m;
        if (m == 2) {
            leaseMs_ = nowMs;
        }
        return changed;
    }
    int mode() const { return mode_; }
    bool parkAssist() const { return mode_ != 0; }  // the picture leaves the whole screen to iDrive's park view
    bool revealed() const { return revealed_; }

    // The strip is wanted now: allowed and its lease fresh, a width, not in reverse, not ended by an input. The caller
    // adds what the picture itself needs (the session up, the app's focus).
    bool wanted(uint32_t nowMs, uint32_t width, bool reverse) const {
        return mode_ == 2 && width && !reverse && !revealed_ && static_cast<uint32_t>(nowMs - leaseMs_) <= kParkLeaseMs;
    }
    // An input (knob, key, touch, volume) while the strip shows (shownNow): iDrive's whole park view until the episode
    // ends. True the first time, for the log.
    bool reveal(bool shownNow) {
        if (!shownNow || revealed_ || mode_ != 2) {
            return false;
        }
        revealed_ = true;
        return true;
    }

private:
    int mode_;
    uint32_t leaseMs_;
    bool revealed_;
};

}  // namespace evo

#endif  // ENTRY_AAD_PLATFORM_PARK_SPLIT_HPP
