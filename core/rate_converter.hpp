// Copyright (c) 2026 Jiraiya43
// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Sound through Android Auto: the phone's music converted from its 48 kHz to the car's 44.1 kHz. Pure.
// tests/test_rate_converter.cpp.
//
// The phone sends its music at 48 kHz only (core/sdr_builder.hpp) and the car's DSP runs at 44.1 kHz: written at
// 48 kHz, the car's plug PCM converts with ALSA's linear interpolation, the only converter the car has, which dulls the
// high notes and adds faint tones of its own. This one is a polyphase filter: the rate ratio reduced (147/160 for
// 44.1 over 48 kHz), one phase per output position between two input frames, each phase a Kaiser-windowed sinc of
// kTaps input frames. The prototype's cutoff is the output's Nyquist frequency (22.05 kHz) and its transition runs from
// 20 kHz to 24.1 kHz: flat to 20 kHz, and whatever would fold below 20 kHz (the images of the 48 kHz input, what lies
// above the output's Nyquist) at least 85 dB down. What lies between 22.05 and 24 kHz folds above 20 kHz. Each phase's
// coefficients sum to exactly 1, so that a constant stays the same constant at every phase.
//
// A stream: s16le interleaved frames in, s16le interleaved frames out, whatever the size of each piece (a piece may
// end within a frame: the rest waits for the next). The output lags the input by half the filter, about kTaps / 2
// input frames (0.67 ms at 48 kHz); the last of those stay in the filter until more comes or reset(). Samples beyond
// the 16-bit range (a loud recording's peaks between its samples) are clipped and counted.
//
// setSpeed() plays the music a little faster or slower (within kSpeedMost), as CarPlay's receiver keeps
// its sound on the phone's clock: each output frame then falls between two phases, and is the one of each, weighted by
// where it falls (linear interpolation between neighbouring phases of a prototype 147 times finer than the input:
// about 100 dB below the tones). At speed 1 every output frame falls on a phase: the same bytes as before.
#ifndef ENTRY_AAD_CORE_RATE_CONVERTER_HPP
#define ENTRY_AAD_CORE_RATE_CONVERTER_HPP

#include <stddef.h>
#include <stdint.h>

#include <cmath>
#include <cstddef>
#include <vector>

namespace aa {

class RateConverter {
public:
    static const unsigned kTaps = 64;           // input frames each output frame is computed from (a multiple of 4)
    static constexpr double kSpeedMost = 0.02;  // setSpeed() within 1 +- this

    // inRate to outRate, both > 0, channels > 0; s16le interleaved.
    RateConverter(unsigned inRate, unsigned outRate, unsigned channels)
        : up_(1), down_(1), channels_(channels), clipped_(0) {
        const unsigned g = gcd(inRate, outRate);
        up_ = outRate / g;
        down_ = inRate / g;
        design(inRate, outRate);
        reset();
    }

    // From the next frame on, the input taken that much faster (above 1: the music plays faster,
    // fewer frames out for the same frames in) or slower; within 1 +- kSpeedMost. 1: as without it.
    void setSpeed(double speed) {
        speed = speed < 1.0 - kSpeedMost ? 1.0 - kSpeedMost : speed > 1.0 + kSpeedMost ? 1.0 + kSpeedMost : speed;
        step_ = static_cast<uint64_t>(std::floor(static_cast<double>(down_) * kOne * speed + 0.5));
    }

    unsigned up() const { return up_; }      // 147 for 48 to 44.1 kHz
    unsigned down() const { return down_; }  // 160

    // A new stream: the filter emptied (silence before), nothing carried, at speed 1.
    void reset() {
        history_.assign(channels_, std::vector<float>(kTaps - 1, 0.0f));
        newest_ = kTaps - 1;  // the index, in history_, of the input frame the next output frame ends on
        phase_ = 0;
        step_ = static_cast<uint64_t>(down_) * kOne;
        carry_.clear();
    }

    // The frames of `pcm` converted, appended to `out`.
    void convert(const uint8_t* pcm, size_t len, std::vector<uint8_t>& out) {
        const size_t frameBytes = 2 * channels_;
        // Whole frames: what the last piece left, completed, then this one's.
        size_t used = 0;
        if (!carry_.empty()) {
            while (carry_.size() < frameBytes && used < len) {
                carry_.push_back(pcm[used++]);
            }
            if (carry_.size() < frameBytes) {
                return;
            }
            append(&carry_[0], 1);
            carry_.clear();
        }
        const size_t frames = (len - used) / frameBytes;
        append(pcm + used, frames);
        used += frames * frameBytes;
        carry_.insert(carry_.end(), pcm + used, pcm + len);
        produce(out);
    }

    // Samples clipped to the 16-bit range since the converter was made.
    unsigned long long clipped() const { return clipped_; }

private:
    static unsigned gcd(unsigned a, unsigned b) {
        while (b) {
            const unsigned t = a % b;
            a = b;
            b = t;
        }
        return a;
    }

    // The zeroth-order modified Bessel function of the first kind, by its series.
    static double besselI0(double x) {
        double sum = 1.0, term = 1.0;
        for (int k = 1; k < 64; ++k) {
            const double h = x / (2.0 * k);
            term *= h * h;
            sum += term;
            if (term < sum * 1e-17) {
                break;
            }
        }
        return sum;
    }

    // The prototype at up_ times the input rate, cut in up_ phases of kTaps, each phase reversed so that its first
    // coefficient goes with the oldest of its input frames.
    void design(unsigned inRate, unsigned outRate) {
        const double pi = 3.14159265358979323846;
        const size_t n = static_cast<size_t>(up_) * kTaps;
        const double centre = (static_cast<double>(n) - 1.0) / 2.0;
        // Cutoff at the lower Nyquist frequency, in cycles per sample of the prototype's rate.
        const double cutoff = 0.5 * (inRate < outRate ? inRate : outRate) / (static_cast<double>(inRate) * up_);
        // About 86 dB down at the stopband: Kaiser's beta for it.
        const double beta = 8.6;
        const double i0Beta = besselI0(beta);
        std::vector<double> h(n);
        for (size_t i = 0; i < n; ++i) {
            const double t = static_cast<double>(i) - centre;
            const double x = 2.0 * cutoff * t;
            const double sinc = t == 0.0 ? 1.0 : std::sin(pi * x) / (pi * x);
            const double r = 2.0 * static_cast<double>(i) / (static_cast<double>(n) - 1.0) - 1.0;
            const double window = besselI0(beta * std::sqrt(1.0 - r * r)) / i0Beta;
            h[i] = sinc * window;
        }
        // Output frame m is the prototype at position m * down_ of the input stuffed with up_ - 1 zeros between
        // frames: phase p = (m * down_) % up_ takes h[p + j * up_] with the input frame j behind the newest.
        coefficients_.assign(static_cast<size_t>(up_) * kTaps, 0.0f);
        for (unsigned p = 0; p < up_; ++p) {
            double sum = 0.0;
            for (unsigned j = 0; j < kTaps; ++j) {
                sum += h[p + static_cast<size_t>(j) * up_];
            }
            for (unsigned j = 0; j < kTaps; ++j) {
                const double c = h[p + static_cast<size_t>(j) * up_] / sum;
                coefficients_[static_cast<size_t>(p) * kTaps + (kTaps - 1 - j)] = static_cast<float>(c);
            }
        }
    }

    void append(const uint8_t* pcm, size_t frames) {
        for (unsigned c = 0; c < channels_; ++c) {
            std::vector<float>& h = history_[c];
            const size_t at = h.size();
            h.resize(at + frames);
            for (size_t f = 0; f < frames; ++f) {
                const uint8_t* s = pcm + (f * channels_ + c) * 2;
                h[at + f] = static_cast<float>(static_cast<int16_t>(static_cast<uint16_t>(s[0] | (s[1] << 8))));
            }
        }
    }

    // One phase's sum over the kTaps input frames that end on `x`'s last one.
    static float dot(const float* k, const float* x) {
        // Four sums, so that each multiply-add need not wait for the one before.
        float a0 = 0.0f, a1 = 0.0f, a2 = 0.0f, a3 = 0.0f;
        for (unsigned t = 0; t < kTaps; t += 4) {
            a0 += k[t] * x[t];
            a1 += k[t + 1] * x[t + 1];
            a2 += k[t + 2] * x[t + 2];
            a3 += k[t + 3] * x[t + 3];
        }
        return (a0 + a1) + (a2 + a3);
    }

    void produce(std::vector<uint8_t>& out) {
        const size_t available = history_[0].size();
        const uint64_t cycle = static_cast<uint64_t>(up_) * kOne;  // one input frame, in steps of the phase
        while (newest_ < available) {
            const unsigned p = static_cast<unsigned>(phase_ / kOne);
            const uint64_t fine = phase_ % kOne;
            // Between phase p and the next one, which past the last phase is the first one of the next input frame:
            // that frame must have come.
            const bool between = fine != 0;
            const bool nextFrame = between && p + 1 == up_;
            if (nextFrame && newest_ + 1 >= available) {
                break;
            }
            const float* k = &coefficients_[static_cast<size_t>(p) * kTaps];
            const float* k1 = between ? &coefficients_[static_cast<size_t>(nextFrame ? 0 : p + 1) * kTaps] : k;
            const float w = static_cast<float>(static_cast<double>(fine) / kOne);
            for (unsigned c = 0; c < channels_; ++c) {
                const float* x = &history_[c][newest_ + 1 - kTaps];
                float y = dot(k, x);
                if (between) {
                    y += w * (dot(k1, nextFrame ? x + 1 : x) - y);
                }
                long v = std::lround(y);
                if (v > 32767) {
                    v = 32767;
                    ++clipped_;
                } else if (v < -32768) {
                    v = -32768;
                    ++clipped_;
                }
                const uint16_t u = static_cast<uint16_t>(static_cast<int16_t>(v));
                out.push_back(static_cast<uint8_t>(u & 0xFF));
                out.push_back(static_cast<uint8_t>(u >> 8));
            }
            phase_ += step_;
            newest_ += static_cast<size_t>(phase_ / cycle);
            phase_ %= cycle;
        }
        // The frames no output frame needs any more go.
        const size_t keepFrom = newest_ + 1 - kTaps;
        if (keepFrom > 0) {
            for (unsigned c = 0; c < channels_; ++c) {
                history_[c].erase(history_[c].begin(), history_[c].begin() + static_cast<std::ptrdiff_t>(keepFrom));
            }
            newest_ -= keepFrom;
        }
    }

    unsigned up_, down_, channels_;
    std::vector<float> coefficients_;          // up_ phases of kTaps, each reversed
    std::vector<std::vector<float>> history_;  // per channel: the input frames still needed, then those to come
    size_t newest_;
    // The position of the next output frame past newest_, in 1 / kOne of a phase (a phase: 1 / up_ of an input frame),
    // and how far each output frame moves it (down_ phases at speed 1).
    static const uint64_t kOne = 1u << 24;
    uint64_t phase_;
    uint64_t step_;
    std::vector<uint8_t> carry_;  // the start of a frame a piece ended within
    unsigned long long clipped_;
};

}  // namespace aa

#endif  // ENTRY_AAD_CORE_RATE_CONVERTER_HPP
