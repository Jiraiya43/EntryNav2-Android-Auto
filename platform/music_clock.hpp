// Copyright (c) 2026 Jiraiya43
// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The phone's music and its picture on one clock, as CarPlay plays them. Pure: the times are the caller's
// (microseconds of a monotonic clock), and so are the output's answers. tests/test_music_clock.cpp.
//
// CarPlay (read in the car's libNmeCarPlay.so): the iPhone and the car share a clock, every piece of sound is played at
// its time on that clock after a latency, a jitter buffer re-buffers where sound is missing and drops what comes too
// late, and the playing rate follows the phone's clock. Android Auto shares no clock and the phone hears of no latency:
// it stamps each music message and each picture with its own clock, in microseconds, and sends them as they come.
// Here, with those stamps:
//  - Each music message gets a place on the phone's timeline: its stamp, smoothed. Messages the phone reads together
//    carry one stamp: they are placed one after the other, by their frames. The places move to the stamps when the
//    stamps stay off them over kNudgeMessages messages: by the least of those offsets (the phone stamps a message when
//    it reads it, never before it captured it), when they all lie within kNudgeSpreadUs (a burst read together
//    spreads more): ahead, sound the phone lost (silence takes its place); behind, places that ran ahead. A stamp more
//    than kJumpUs ahead (a pause, a long loss) is taken at once.
//  - The two clocks' difference is not known: the floor is the least "read here less place" seen, the clocks'
//    difference plus the quickest way through the link. It follows a quicker way at once and a slower one only as
//    clocks drift (LeastOf): a link that stays slow does not move the music, its slack shrinks. A message placed at P
//    is heard at P + floor + the latency: one that came the quickest way waits the latency, one the link held back
//    waits less.
//  - The latency starts at its base, given for the link (latencyFor): kWifiLatencyUs (0.8 s) over the unit's own Wi-Fi,
//    whose music comes 0.3 to 1.7 s late a few times per drive; kUsbLatencyUs (0.2 s) over USB, not less: the phone
//    sends its music in pieces of about 43 ms and the car's output holds only 46 ms. It grows as CarPlay's jitter
//    buffer re-buffers: a message that comes later than that (the phone's radio slowed for a second or two) is kept,
//    heard late after a gap, and the latency grows by what it was late, up to kLatencyMostUs, so that the same stall
//    does not cut the music twice; it comes back to its base kLatencyHoldUs after the last such message, by
//    kLatencyBackPpm (the music a little faster, unheard). Past kLatencyMostUs, what comes too late is dropped, the
//    excess of the message that reached it at the next message. A new stream (the phone starts its music again) starts
//    at the base, or after what the output still holds of the last one, up to the latency of the moment.
//  - A phone whose radio slowed may send its music a little slower than it plays, for seconds: every message then comes
//    a little later than the one before, finds the output dry and leaves a hole of its own, a crackle (10 cuts in 10 s
//    on an F45, #79). At the second of those the sound waits once, kGatherAgainUs more than it has to, as a jitter
//    buffer re-buffers, and the next ones come in time. On the real arrivals of 33 such dips, 14 cuts instead of 33
//    over the Wi-Fi's latency. After a stall the music comes in a burst, each message less late than the one before:
//    nothing is added.
//  - The car's output (EvoAudioOut::pushAt) makes each message heard at that time: silence before it where sound is
//    missing (at the start, after sound the phone lost), and when it would be heard late though it came in time (the
//    places moved earlier: the phone read a burst at a stream's start), the oldest dropped (the start's silence, as a
//    rule); when off by more than kHardMs, or exactly when an error of kExactMs or more stayed kExactMessages
//    messages. A smaller error is taken up by the music's speed (RateConverter::setSpeed, within kSpeedMostPpm), so
//    that the car's and the phone's clocks never drift apart, as CarPlay's rate estimate does.
//  - A picture of the phone stamped T is shown at T + floor + the latency too, less what the decoder takes, when the
//    phone stamps its music and its picture on one clock (their floors close: 22-24 ms apart, steady, on the cars
//    measured); on its own floor otherwise. Sound and picture come out together, whatever the link does in between.
#ifndef ENTRY_AAD_PLATFORM_MUSIC_CLOCK_HPP
#define ENTRY_AAD_PLATFORM_MUSIC_CLOCK_HPP

#include <stdint.h>

namespace evo {

// The floor: the least of a value seen over the last kSpanUs to 2 * kSpanUs. A lower value is taken at once; a higher
// least, once the lower ones are older than that, only at kRisePerSecondUs a second at most: as two clocks drift (a few
// tens of millionths), not as a link that stays slow.
class LeastOf {
public:
    static const int64_t kSpanUs = 10000000;
    static const int64_t kRisePerSecondUs = 500;

    LeastOf() { reset(); }
    void reset() {
        seen_ = false;
        cur_ = prev_ = since_ = value_ = lastUs_ = 0;
    }
    bool seen() const { return seen_; }
    int64_t value() const { return value_; }
    void add(int64_t nowUs, int64_t v) {
        if (!seen_) {
            seen_ = true;
            cur_ = prev_ = value_ = v;
            since_ = lastUs_ = nowUs;
            return;
        }
        if (nowUs - since_ >= kSpanUs) {
            prev_ = cur_;
            cur_ = v;
            since_ = nowUs;
        } else if (v < cur_) {
            cur_ = v;
        }
        const int64_t least = cur_ < prev_ ? cur_ : prev_;
        if (least <= value_) {
            value_ = least;
            lastUs_ = nowUs;
        } else {
            // What the time since the last rise allows, the rest of it kept for the next add (adds a ms apart give
            // nothing each, but the time adds up).
            const int64_t rise = (nowUs > lastUs_ ? nowUs - lastUs_ : 0) * kRisePerSecondUs / 1000000;
            if (rise > 0) {
                value_ = least - value_ <= rise ? least : value_ + rise;
                lastUs_ += rise * 1000000 / kRisePerSecondUs;
            }
        }
    }
    // Everything seen so far moved by `by` (its places were relabelled).
    void shift(int64_t by) {
        cur_ += by;
        prev_ += by;
        value_ += by;
    }

private:
    bool seen_;
    int64_t cur_, prev_, since_, value_, lastUs_;
};

struct MusicClockStats {
    bool stamped;           // the music is placed on the phone's stamps
    bool unusable;          // the phone's music stamps were found unusable (another unit): played as it comes
    int errorMs;            // the music heard that late of its time, smoothed (negative: early)
    int speedPpm;           // the music's speed, in millionths above 1
    int latencyMs;          // the latency of the moment (its base, more after late sound was kept)
    unsigned kept;          // messages that came late, kept, the latency grown by them
    unsigned nudges;        // places moved to the stamps
    unsigned jumps;         // pauses, or sound the phone lost for longer than kJumpUs
    unsigned starts;        // the phone's clock started over (another base)
    unsigned exacts;        // errors put right exactly, once they stayed
    int pictures;           // 0: no picture held, 1: on the music's clock, 2: on the picture's own floor
    bool picturesUnusable;  // the picture's stamps do not move as the time they come (another unit)
    bool floorsKnown;       // both floors seen: floorsApartMs means something
    int floorsApartMs;      // the picture's floor less the music's
};

class MusicClock {
public:
    static const int64_t kWifiLatencyUs = 800000;    // the music heard that long after the quickest way: Wi-Fi,
    static const int64_t kUsbLatencyUs = 200000;     // and USB, a cable or a wireless dongle ...
    static const int64_t kLatencyMostUs = 2000000;   // ... up to 2 s after sound that came late (kept)
    static const int64_t kLatencyHoldUs = 30000000;  // the latency kept 30 s after the last late sound ...
    static const int kLatencyBackPpm = 1000;         // ... then back by 1 ms a second, the music that much faster
    static const int64_t kSlowWithinUs = 3000000;    // a late message this soon after another one ...
    static const int64_t kSlowSlackUs = 10000;  // ... and no less late, within this: the link is slower than the music
    static const int64_t kGatherAgainUs = 200000;  // ... this much more sound is waited for, once
    static const int64_t kJumpUs = 500000;         // a stamp ahead of its place by more: placed at its stamp at once
    static const int64_t kBackUs = 3000000;        // behind by more, or a floor that far below: another clock base
    static const int64_t kNudgeUs = 20000;         // places moved to the stamps when these stay this far off
    static const int64_t kNudgeSpreadUs = 150000;  // ... within this (messages read in twos or threes)
    static const unsigned kNudgeMessages = 12;     // over this many messages (about half a second)
    static const int64_t kActiveUs = 1500000;      // music placed this recently: pictures wait for it
    static const int64_t kCommonUs = 1500000;      // floors closer than this: the phone stamps both on one clock
    static const int64_t kDecoderUs = 50000;       // what a picture takes to the panel once decoding starts (estimate)
    static const int kHardMs = 80;                 // an error beyond: silence, a drop or a longer latency at once
    static const int kExactMs = 25;                // a smoothed error of this or more ...
    static const unsigned kExactMessages = 12;     // ... for this many messages: put right exactly at the next one
    static const int kSpeedMostPpm = 5000;         // the music's speed within 0.5 %
    static const int kDriftMostPpm = 500;          // the clocks' drift taken up within this
    static const unsigned kCheckMessages = 48;     // the music stamps' unit checked over this many messages (2 s)
    static const unsigned kCheckPictures = 8;      // the pictures' unit: the last 8 comparisons ...
    static const int64_t kCheckSpanUs = 500000;    // ... each over 500 ms or more
    static const int kNoError = -2147483647 - 1;   // the output could not tell (EvoAudioOut::kNoTime)

    // The base latency of the phone's link: USB, or the unit's own Wi-Fi.
    static int64_t latencyFor(bool usb) {
        if (usb) {
            return kUsbLatencyUs;
        }
        return kWifiLatencyUs;
    }

    // baseUs: the latency the music starts at and comes back to (latencyFor()).
    explicit MusicClock(int64_t baseUs) : baseUs_(baseUs), latencyUs_(baseUs) { reset(); }

    // A new session: nothing known.
    void reset() {
        floor_.reset();
        pictureFloor_.reset();
        latencyUs_ = baseUs_;  // newStream() keeps what it may of the latency of the moment: none in a new session
        newStream();
        drift_ = 0;
        speedPpm_ = 0;
        haveStamp_ = false;
        unusable_ = false;
        anchorUs_ = 0;
        framesFromAnchor_ = 0;
        rate_ = 0;
        lastStampMs_ = 0;
        lastStampUs_ = 0;
        for (unsigned i = 0; i < kNudgeMessages; ++i) {
            window_[i] = 0;
        }
        checked_ = 0;
        checkJumps_ = 0;
        checkStampUs_ = checkDurUs_ = 0;
        nudges_ = jumps_ = starts_ = exacts_ = kept_ = 0;
        picturesSeen_ = false;
        refSet_ = false;
        refNowUs_ = refPts_ = 0;
        checkCount_ = 0;
        for (unsigned i = 0; i < kCheckPictures; ++i) {
            checks_[i] = false;
        }
        lastPtsUs_ = 0;
        pictures_ = 0;
        lastPlaceUs_ = 0;
    }
    // The phone starts its music again: places start over at its next stamp, floors and drift kept, at the base latency
    // or, while the output still holds heldUs of the last stream's sound, at that, up to the latency of the moment: the
    // new stream starts after it, neither of them cut (a pause and a play again within the latency).
    void newStream(int64_t heldUs = 0) {
        anchored_ = false;
        windowCount_ = 0;
        error_ = 0;
        offFor_ = 0;
        exactNext_ = false;
        usedTolerance_ = kHardMs;
        keepLate_ = false;
        lastHeardUs_ = 0;
        latencyUs_ = heldUs < latencyUs_ ? heldUs : latencyUs_;
        latencyUs_ = latencyUs_ > baseUs_ ? latencyUs_ : baseUs_;
        keptAtUs_ = 0;  // above the base, it comes back at once
        backFromUs_ = 0;
        lateAtUs_ = lateWayUs_ = 0;
    }

    // A music message of `frames` frames at `rate`, read at nowUs, stamped stampMs by the phone (its clock in ms,
    // wrapping; 0: none). True with playAtUs, when it should be heard on the caller's clock; false: not stamped, or
    // stamps found unusable (another unit): the output plays it as it comes.
    bool place(int64_t nowUs, uint32_t stampMs, unsigned frames, unsigned rate, int64_t& playAtUs) {
        if (!stampMs || unusable_ || !rate) {
            return false;
        }
        int64_t s = static_cast<int64_t>(stampMs) * 1000;
        if (haveStamp_) {
            s = lastStampUs_ + static_cast<int64_t>(static_cast<int32_t>(stampMs - lastStampMs_)) * 1000;
        }
        const int64_t step = s - lastStampUs_;
        const bool first = !haveStamp_;
        haveStamp_ = true;
        lastStampMs_ = stampMs;
        lastStampUs_ = s;
        if (!check(first, step, static_cast<int64_t>(frames) * 1000000 / rate)) {
            return false;
        }
        int64_t pos = s;
        if (!anchored_ || rate != rate_) {
            anchor(s, rate);
        } else {
            const int64_t tail = tailUs();
            const int64_t err = s - tail;
            if (err > kJumpUs) {
                ++jumps_;
                anchor(s, rate);
            } else if (err < -kBackUs) {
                startOver();
                anchor(s, rate);
            } else {
                pos = tail;
                window_[windowCount_ % kNudgeMessages] = err;
                ++windowCount_;
            }
        }
        const int64_t way = nowUs - pos;
        if (floor_.seen() && way < floor_.value() - kBackUs) {
            startOver();  // a stamp far ahead of every one before, with no pause: another base
        }
        floor_.add(nowUs, way);
        comeBack(nowUs);
        // Came later than the latency allows (way beyond floor + latency): kept, the latency grown by it, unless it is
        // at its most already. A message that came in time is never kept late (its lateness is the places': dropped).
        gatherAgain(nowUs, way);
        keepLate_ = latencyUs_ < kLatencyMostUs && way - floor_.value() - latencyUs_ > kHardMs * 1000;
        playAtUs = pos + floor_.value() + latencyUs_;  // before a nudge: this message's place and floor go together
        usedTolerance_ = exactNext_ ? 0 : kHardMs;     // this message's; a nudge below is for the next one
        exactNext_ = false;
        framesFromAnchor_ += frames;
        nudge();
        lastPlaceUs_ = nowUs;
        return true;
    }
    // The output's tolerance for the message just placed (EvoAudioOut::pushAt): kHardMs, or 0 (put right exactly)
    // once an error stayed, or after the places moved to the stamps for sound the phone lost.
    int tolerance() const { return usedTolerance_; }
    // Whether the output drops what of it would be heard late (EvoAudioOut::pushAt): not for a message that came late
    // while the latency may still grow (it is kept, heard late, and the latency grows by it).
    bool dropsLate() const { return !keepLate_; }

    // The output's answer for the message just placed: heard that many ms late before it put anything right
    // (EvoAudioOut::pushAt), kNoError when it could not tell (not open yet); `corrected` when it put silence before
    // it or dropped what was late: the error is then gone, the speed back to the drift.
    void heard(int64_t nowUs, int errorMs, bool corrected) {
        if (errorMs == kNoError) {
            return;
        }
        if (!corrected && keepLate_ && errorMs > kHardMs) {
            // Kept, heard late after a gap: the latency grows by it, as CarPlay's jitter buffer re-buffers.
            const int64_t grown = latencyUs_ + static_cast<int64_t>(errorMs) * 1000;
            latencyUs_ = grown < kLatencyMostUs ? grown : kLatencyMostUs;
            exactNext_ = grown > kLatencyMostUs;  // past the most, the rest is put right at the next message
            keptAtUs_ = nowUs;
            backFromUs_ = 0;
            ++kept_;
            error_ = 0;
            offFor_ = 0;
            lastHeardUs_ = nowUs;
            setSpeed(drift_ + backPpm());
            return;
        }
        if (corrected) {
            error_ = 0;
            offFor_ = 0;
            lastHeardUs_ = nowUs;
            exacts_ += errorMs <= kHardMs && errorMs >= -kHardMs ? 1 : 0;
            setSpeed(drift_ + backPpm());
            return;
        }
        error_ += (errorMs - error_) * kSmoothing;
        double dt = lastHeardUs_ ? static_cast<double>(nowUs - lastHeardUs_) / 1e6 : 0.0;
        dt = dt < 0 ? 0 : dt > 0.2 ? 0.2 : dt;
        lastHeardUs_ = nowUs;
        drift_ += kIntegral * error_ * dt;
        drift_ = drift_ > kDriftMostPpm ? kDriftMostPpm : drift_ < -kDriftMostPpm ? -kDriftMostPpm : drift_;
        setSpeed(kProportional * error_ + drift_ + backPpm());
        if (error_ >= kExactMs || error_ <= -kExactMs) {
            if (++offFor_ >= kExactMessages) {
                exactNext_ = true;  // the next message is put right exactly: a step, not a speed held for seconds
                offFor_ = 0;
            }
        } else {
            offFor_ = 0;
        }
    }

    // The music's speed for the next message (1: as it comes). Above 1 when the music is heard late, and while the
    // latency comes back.
    double speed() const { return 1.0 + speedPpm_ * 1e-6; }
    // The latency of the moment, in us (its base, more after late sound was kept).
    int64_t latencyUs() const { return latencyUs_; }
    int64_t baseUs() const { return baseUs_; }

    // A picture stamped ptsUs read at nowUs: every one, so that the picture's floor and stamps are known. True with
    // dueUs when it should wait for its sound: music placed within kActiveUs, outputPlays (the car plays it), the
    // stamps of both usable.
    bool pictureDue(int64_t nowUs, uint64_t ptsUs, bool outputPlays, int64_t& dueUs) {
        const int64_t pts = static_cast<int64_t>(ptsUs);
        if (picturesSeen_ && (pts - lastPtsUs_ < -kBackUs / 3 || pts - lastPtsUs_ > kBackUs * 10)) {
            pictureFloor_.reset();  // another stream of pictures (the unit check goes on: one comparison spoilt)
        }
        picturesSeen_ = true;
        lastPtsUs_ = pts;
        checkPicture(nowUs, pts);
        const int64_t way = nowUs - pts;
        if (pictureFloor_.seen() && way < pictureFloor_.value() - kBackUs) {
            pictureFloor_.reset();
        }
        pictureFloor_.add(nowUs, way);
        const bool active = outputPlays && anchored_ && !unusable_ && picturesUsable() && floor_.seen() &&
                            nowUs - lastPlaceUs_ < kActiveUs;
        if (!active) {
            pictures_ = 0;
            return false;
        }
        const int64_t apart = apartUs();
        const bool common = apart < kCommonUs && apart > -kCommonUs;
        pictures_ = common ? 1 : 2;
        // On one clock, the music's floor as the picture's stamps count it (the music's stamps wrap with their ms).
        const int64_t base = common ? pictureFloor_.value() - apart : pictureFloor_.value();
        dueUs = pts + base + latencyUs_ + static_cast<int64_t>(error_ * 1000) - kDecoderUs;
        return true;
    }

    MusicClockStats stats() const {
        MusicClockStats s;
        s.stamped = anchored_ && !unusable_;
        s.unusable = unusable_;
        s.errorMs = static_cast<int>(error_ >= 0 ? error_ + 0.5 : error_ - 0.5);
        s.speedPpm = speedPpm_;
        s.latencyMs = static_cast<int>(latencyUs_ / 1000);
        s.kept = kept_;
        s.nudges = nudges_;
        s.jumps = jumps_;
        s.starts = starts_;
        s.exacts = exacts_;
        s.pictures = pictures_;
        s.picturesUnusable = checkCount_ >= kCheckPictures && !picturesUsable();
        s.floorsKnown = floor_.seen() && pictureFloor_.seen();
        s.floorsApartMs = s.floorsKnown ? static_cast<int>(apartUs() / 1000) : 0;
        return s;
    }

private:
    static constexpr double kSmoothing = 0.1;     // of each new error, in the smoothed one
    static constexpr double kProportional = 100;  // ppm of speed per ms heard late
    static constexpr double kIntegral = 1;        // ppm of drift per ms late, per second

    // Where the next message goes when it follows the last one: by the frames since the anchor, exactly.
    int64_t tailUs() const { return anchorUs_ + framesFromAnchor_ * 1000000 / rate_; }
    void anchor(int64_t atUs, unsigned rate) {
        anchored_ = true;
        anchorUs_ = atUs;
        framesFromAnchor_ = 0;
        rate_ = rate;
        windowCount_ = 0;
    }

    // The latency coming back to its base: kLatencyHoldUs after the last late sound kept, by kLatencyBackPpm of the
    // time since; the music plays that much faster meanwhile (backPpm()), so that nothing is heard but the pitch moved
    // by a thousandth.
    void comeBack(int64_t nowUs) {
        if (latencyUs_ <= baseUs_ || nowUs - keptAtUs_ < kLatencyHoldUs) {
            backFromUs_ = 0;
            return;
        }
        if (backFromUs_ && nowUs > backFromUs_) {
            const int64_t back = (nowUs - backFromUs_) * kLatencyBackPpm / 1000000;
            if (back <= 0) {
                return;  // the time adds up until a microsecond is due
            }
            latencyUs_ = latencyUs_ - back > baseUs_ ? latencyUs_ - back : baseUs_;
            backFromUs_ += back * 1000000 / kLatencyBackPpm;
            return;
        }
        backFromUs_ = nowUs;
    }
    // A message that came late, soon after another one and no less late: the music comes slower than it plays. The
    // latency then grows by what it is late and kGatherAgainUs more: this message waits that long (silence before it),
    // and those after it are in time.
    void gatherAgain(int64_t nowUs, int64_t way) {
        if (way - floor_.value() <= latencyUs_ || latencyUs_ >= kLatencyMostUs) {
            return;
        }
        if (!lateAtUs_ || nowUs - lateAtUs_ > kSlowWithinUs || way < lateWayUs_ - kSlowSlackUs) {
            lateAtUs_ = nowUs;
            lateWayUs_ = way;
            return;
        }
        const int64_t grown = way - floor_.value() + kGatherAgainUs;
        latencyUs_ = grown < kLatencyMostUs ? grown : kLatencyMostUs;
        keptAtUs_ = nowUs;
        backFromUs_ = 0;
        lateAtUs_ = 0;
        ++kept_;
    }
    double backPpm() const { return latencyUs_ > baseUs_ && backFromUs_ ? kLatencyBackPpm : 0; }

    // The picture's floor less the music's. The music's stamps come in ms on 32 bits (they wrap after 49.7 days of
    // the phone's clock) and the picture's in us on 64: on one clock they differ by whole turns of the ms, taken out.
    int64_t apartUs() const {
        const int64_t turnUs = (static_cast<int64_t>(1) << 32) * 1000;
        int64_t apart = (pictureFloor_.value() - floor_.value()) % turnUs;
        apart = apart > turnUs / 2 ? apart - turnUs : apart <= -turnUs / 2 ? apart + turnUs : apart;
        return apart;
    }

    void setSpeed(double ppm) {
        ppm = ppm > kSpeedMostPpm ? kSpeedMostPpm : ppm < -kSpeedMostPpm ? -kSpeedMostPpm : ppm;
        speedPpm_ = static_cast<int>(ppm >= 0 ? ppm + 0.5 : ppm - 0.5);
    }

    // The phone's clock started over: places and floors with it.
    void startOver() {
        ++starts_;
        floor_.reset();
        lateAtUs_ = 0;
        windowCount_ = 0;
        error_ = 0;
        offFor_ = 0;
    }

    // The stamps stayed off their places: by `least`, the least of the last kNudgeMessages offsets (a stamp is never
    // taken before its sound was captured), when they all lie within kNudgeSpreadUs. Ahead (sound the phone lost, or
    // its sound slower than its clock): the places move later, the floor kept, so that silence fills the gap and the
    // music stays with the picture. Behind (places that ran ahead, messages read together at the start): earlier, the
    // floor moved with them, so that nothing heard changes and the picture comes with the sound.
    void nudge() {
        if (windowCount_ < kNudgeMessages) {
            return;
        }
        int64_t least = window_[0], most = window_[0];
        for (unsigned i = 1; i < kNudgeMessages; ++i) {
            least = window_[i] < least ? window_[i] : least;
            most = window_[i] > most ? window_[i] : most;
        }
        if (most - least > kNudgeSpreadUs || (least < kNudgeUs && least > -kNudgeUs)) {
            return;
        }
        anchorUs_ += least;
        if (least < 0) {
            floor_.shift(-least);
        } else {
            exactNext_ = true;  // the sound the phone lost: silence for it, exactly, at the next message
        }
        ++nudges_;
        lateAtUs_ = 0;  // what was late was so of the places before
        windowCount_ = 0;
    }

    // The stamps' unit, over the first kCheckMessages messages: they must move about as the sound lasts. Stamps of
    // another unit (nanoseconds, milliseconds) are found unusable for the rest of the session.
    bool check(bool first, int64_t step, int64_t durUs) {
        if (checked_ >= kCheckMessages) {
            return true;
        }
        ++checked_;
        if (!first) {
            if (step > kJumpUs || step < -kBackUs) {
                ++checkJumps_;
            } else {
                checkStampUs_ += step;
                checkDurUs_ += durUs;
            }
        }
        if (checked_ < kCheckMessages) {
            return true;
        }
        const bool ok = checkJumps_ * 4 < kCheckMessages && checkDurUs_ > 0 && checkStampUs_ * 2 >= checkDurUs_ &&
                        checkStampUs_ <= checkDurUs_ * 2;
        if (!ok) {
            unusable_ = true;
            anchored_ = false;
        }
        return ok;
    }

    // The pictures' stamps against the time they came, each time kCheckSpanUs or more passed since the last time:
    // about as far apart (a quarter to four times) is a stamp in microseconds; another unit is a thousand times off.
    // A still screen sends few pictures: they compare as well. The last kCheckPictures comparisons decide, at every
    // picture: a stall of the link spoils one now and then, never most.
    void checkPicture(int64_t nowUs, int64_t pts) {
        if (!refSet_) {
            refSet_ = true;
            refNowUs_ = nowUs;
            refPts_ = pts;
            return;
        }
        const int64_t span = nowUs - refNowUs_;
        if (span < kCheckSpanUs) {
            return;
        }
        const int64_t moved = pts - refPts_;
        checks_[checkCount_ % kCheckPictures] = moved * 4 >= span && moved <= span * 4;
        ++checkCount_;
        refNowUs_ = nowUs;
        refPts_ = pts;
    }
    bool picturesUsable() const {
        const unsigned n = checkCount_ < kCheckPictures ? checkCount_ : kCheckPictures;
        unsigned good = 0;
        for (unsigned i = 0; i < n; ++i) {
            good += checks_[i] ? 1 : 0;
        }
        return n >= 2 && good * 2 > n;
    }

    LeastOf floor_, pictureFloor_;
    bool anchored_, haveStamp_, unusable_;
    int64_t anchorUs_;          // the place of the first message since the places were last set to a stamp
    int64_t framesFromAnchor_;  // the frames placed since
    unsigned rate_;
    uint32_t lastStampMs_;
    int64_t lastStampUs_;
    int64_t window_[kNudgeMessages];
    unsigned windowCount_;
    double error_, drift_;
    int speedPpm_;
    unsigned offFor_;  // messages the smoothed error stayed kExactMs or more
    bool exactNext_;
    int usedTolerance_;
    bool keepLate_;       // the message just placed came late: kept and the latency grown (dropsLate())
    int64_t baseUs_;      // the link's latency (latencyFor())
    int64_t latencyUs_;   // baseUs_, more after late sound was kept
    int64_t keptAtUs_;    // the last late sound kept, 0: none since the stream started
    int64_t backFromUs_;  // the latency comes back from then, 0: it does not
    int64_t lateAtUs_;    // when the last message that came late did, 0: none to compare with
    int64_t lateWayUs_;   // and how long after its place
    int64_t lastHeardUs_, lastPlaceUs_;
    unsigned checked_, checkJumps_;
    int64_t checkStampUs_, checkDurUs_;
    unsigned nudges_, jumps_, starts_, exacts_, kept_;
    bool picturesSeen_, refSet_;
    int64_t refNowUs_, refPts_;
    bool checks_[kCheckPictures];
    unsigned checkCount_;
    int64_t lastPtsUs_;
    int pictures_;
};

}  // namespace evo

#endif  // ENTRY_AAD_PLATFORM_MUSIC_CLOCK_HPP
