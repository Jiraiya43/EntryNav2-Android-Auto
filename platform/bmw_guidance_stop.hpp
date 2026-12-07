// Copyright (c) 2026 Jiraiya43
// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The stop of the BMW guidance for a phone that starts guiding: when it is sent, how often, when it is given up. Pure:
// the BMW navigation's watch (kombi_nav.cpp) gives it the time and what the navigation says.

// As iDrive does for CarPlay (HmiMain3D): CHmiCarPlayService::onModesChanged stops the BMW guidance once when the
// iPhone takes turn-by-turn while the BMW navigation guides, and CDevNaviGuidanceManagerECE::doStopGuidance sends that
// stop only while the navigation says it guides. Here: one stop when wanted and the navigation guides; if it still
// guides `checkS` later, a second one; if it still guides `checkS` after that, it is left guiding (kept), and not
// stopped again until that guidance ends. A want while a stop runs joins it. Not guiding, or unknown, ends a run
// without a stop.
#ifndef ENTRY_AAD_PLATFORM_BMW_GUIDANCE_STOP_HPP
#define ENTRY_AAD_PLATFORM_BMW_GUIDANCE_STOP_HPP

namespace evo {
namespace kombi {

class BmwGuidanceStop {
public:
    enum Step {
        kNothing,  // nothing to send now
        kSend,     // a stop to send now, then sent()
        kKept,     // the navigation guided through every stop: left guiding
    };
    static const unsigned kMaxStops = 2;

    explicit BmwGuidanceStop(double checkS) : checkS_(checkS), wanted_(false), kept_(false), sent_(0), sentAt_(0) {}

    // The phone starts guiding. False when the navigation kept its guidance through the last stops and has not ended it
    // since: it is not stopped again.
    bool want() {
        if (kept_) {
            return false;
        }
        if (sent_ == 0) {
            wanted_ = true;
        }
        return true;
    }
    // What to do now, with the state just read: 1 the BMW navigation guides, 0 it does not, -1 unknown.
    Step next(double now, int bmw) {
        if (bmw != 1) {
            end();
            kept_ = false;
            return kNothing;
        }
        if (wanted_) {
            return kSend;
        }
        if (sent_ == 0 || now - sentAt_ < checkS_) {
            return kNothing;
        }
        if (sent_ < kMaxStops) {
            return kSend;
        }
        end();
        kept_ = true;
        return kKept;
    }
    // A stop was sent; `now` once its call returned.
    void sent(double now) {
        wanted_ = false;
        ++sent_;
        sentAt_ = now;
    }
    unsigned sentCount() const { return sent_; }
    // Seconds until next() may have something to do; negative when nothing runs.
    double dueIn(double now) const {
        if (wanted_) {
            return 0;
        }
        if (sent_ == 0) {
            return -1;
        }
        const double left = sentAt_ + checkS_ - now;
        return left > 0 ? left : 0;
    }

private:
    void end() {
        wanted_ = false;
        sent_ = 0;
    }

    const double checkS_;
    bool wanted_;  // the phone started guiding, no stop sent yet
    bool kept_;    // the navigation kept its guidance through the stops: none until it ends
    unsigned sent_;
    double sentAt_;
};

}  // namespace kombi
}  // namespace evo

#endif
