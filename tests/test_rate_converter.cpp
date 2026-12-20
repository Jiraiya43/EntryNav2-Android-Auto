// Copyright (c) 2026 Jiraiya43
// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The phone's music from 48 kHz to the car's 44.1 kHz (core/rate_converter.hpp): one second in, exactly one second
// out; the same bytes whatever the pieces it comes in (a piece may end within a frame); a constant kept exactly;
// tones from 100 Hz to 19.5 kHz at their level within 0.05 dB and at least 80 dB above everything else; the image of a
// 10 kHz tone (6.1 kHz once folded) 85 dB down; the channels apart; a recording beyond the 16-bit range clipped, never
// wrapped; reset() as a new converter. ALSA's linear interpolation, the car's own converter, measured the same way for
// comparison.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

#include <vector>

#include "rate_converter.hpp"

#define CHECK(x)                                                 \
    do {                                                         \
        if (!(x)) {                                              \
            fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #x); \
            exit(1);                                             \
        }                                                        \
    } while (0)

namespace {

const unsigned kIn = 48000, kOut = 44100;
const double kPi = 3.14159265358979323846;

void put(std::vector<uint8_t>& out, int v) {
    const uint16_t u = static_cast<uint16_t>(static_cast<int16_t>(v));
    out.push_back(static_cast<uint8_t>(u & 0xFF));
    out.push_back(static_cast<uint8_t>(u >> 8));
}

// `frames` stereo frames at 48 kHz: a tone of `hz` at `amplitude` on the left, and on the right too unless rightSilent.
std::vector<uint8_t> tone(size_t frames, double hz, double amplitude, bool rightSilent = false) {
    std::vector<uint8_t> out;
    for (size_t i = 0; i < frames; ++i) {
        const int v = static_cast<int>(lround(amplitude * sin(2 * kPi * hz * static_cast<double>(i) / kIn)));
        put(out, v);
        put(out, rightSilent ? 0 : v);
    }
    return out;
}

// One channel of s16le stereo frames.
std::vector<double> channel(const std::vector<uint8_t>& pcm, unsigned which) {
    std::vector<double> out;
    for (size_t at = which * 2; at + 1 < pcm.size(); at += 4) {
        out.push_back(static_cast<int16_t>(static_cast<uint16_t>(pcm[at] | (pcm[at + 1] << 8))));
    }
    return out;
}

std::vector<uint8_t> convertAll(const std::vector<uint8_t>& in) {
    aa::RateConverter c(kIn, kOut, 2);
    std::vector<uint8_t> out;
    c.convert(in.data(), in.size(), out);
    return out;
}

// The least-squares fit of a tone of `hz` at `rate` to x[from, to): its amplitude, the RMS of what is left, and what
// is left (zero outside [from, to)).
struct Fit {
    double amplitude, residual;
    std::vector<double> rest;
};
Fit fit(const std::vector<double>& x, double hz, unsigned rate, size_t from, size_t to) {
    double ss = 0, sc = 0, cc = 0, xs = 0, xc = 0;
    for (size_t i = from; i < to; ++i) {
        const double w = 2 * kPi * hz * static_cast<double>(i) / rate;
        const double s = sin(w), c = cos(w);
        ss += s * s;
        sc += s * c;
        cc += c * c;
        xs += x[i] * s;
        xc += x[i] * c;
    }
    const double det = ss * cc - sc * sc;
    const double a = (xs * cc - xc * sc) / det, b = (xc * ss - xs * sc) / det;
    Fit f;
    f.rest.assign(x.size(), 0.0);
    double rest = 0;
    for (size_t i = from; i < to; ++i) {
        const double w = 2 * kPi * hz * static_cast<double>(i) / rate;
        const double e = x[i] - a * sin(w) - b * cos(w);
        f.rest[i] = e;
        rest += e * e;
    }
    f.amplitude = sqrt(a * a + b * b);
    f.residual = sqrt(rest / static_cast<double>(to - from));
    return f;
}

double db(double ratio) {
    return 20 * log10(ratio);
}

// ALSA's linear interpolation (pcm_rate_linear), the car's converter when the music is written at 48 kHz: each output
// frame between the two input frames around its position.
std::vector<double> linear(const std::vector<double>& x) {
    std::vector<double> out;
    for (size_t m = 0;; ++m) {
        const double pos = static_cast<double>(m) * kIn / kOut;
        const size_t i = static_cast<size_t>(pos);
        if (i + 1 >= x.size()) {
            break;
        }
        const double f = pos - static_cast<double>(i);
        out.push_back(floor(x[i] + f * (x[i + 1] - x[i]) + 0.5));
    }
    return out;
}

void lengths() {
    aa::RateConverter c(kIn, kOut, 2);
    CHECK(c.up() == 147 && c.down() == 160);
    const std::vector<uint8_t> second = tone(kIn, 1000, 10000);
    const std::vector<uint8_t> out = convertAll(second);
    CHECK(out.size() == kOut * 4);  // one second in, one second out
}

// The same bytes in one piece or in pieces of any size, one ending within a frame or within a sample.
void pieces() {
    const std::vector<uint8_t> in = tone(20000, 3000, 12000);
    const std::vector<uint8_t> whole = convertAll(in);
    for (unsigned seed = 1; seed <= 5; ++seed) {
        srand(seed);
        aa::RateConverter c(kIn, kOut, 2);
        std::vector<uint8_t> out;
        for (size_t at = 0; at < in.size();) {
            size_t n = 1 + static_cast<size_t>(rand() % 3000);
            if (n > in.size() - at) {
                n = in.size() - at;
            }
            c.convert(&in[at], n, out);
            at += n;
        }
        CHECK(out == whole);
    }
    aa::RateConverter c(kIn, kOut, 2);
    std::vector<uint8_t> out;
    for (size_t at = 0; at < in.size(); ++at) {
        c.convert(&in[at], 1, out);  // byte by byte
    }
    CHECK(out == whole);
}

void constant() {
    std::vector<uint8_t> in;
    for (int i = 0; i < 4800; ++i) {
        put(in, 1000);
        put(in, -32768);
    }
    const std::vector<uint8_t> out = convertAll(in);
    const std::vector<double> left = channel(out, 0), right = channel(out, 1);
    for (size_t i = aa::RateConverter::kTaps; i < left.size(); ++i) {
        CHECK(left[i] == 1000 && right[i] == -32768);
    }
}

// Tones through the passband: level and what else comes out, ours and the linear interpolation's.
void tones(double& ours10k, double& linear10k, double& ours15k, double& linear15k) {
    const double hzs[] = {100, 1000, 5000, 10000, 15000, 18000, 19500};
    for (double hz : hzs) {
        const double amplitude = 20000;
        const std::vector<uint8_t> in = tone(kIn / 2, hz, amplitude);
        const std::vector<double> out = channel(convertAll(in), 0);
        const Fit f = fit(out, hz, kOut, 200, out.size() - 200);
        const double level = db(f.amplitude / amplitude), clean = db(f.amplitude / sqrt(2.0) / f.residual);
        CHECK(fabs(level) < 0.05);
        CHECK(clean >= 80);
        const std::vector<double> lin = linear(channel(in, 0));
        const Fit g = fit(lin, hz, kOut, 200, lin.size() - 200);
        const double linClean = db(g.amplitude / sqrt(2.0) / g.residual);
        if (hz == 10000) {
            ours10k = clean;
            linear10k = linClean;
            CHECK(clean - linClean >= 30);
            // The image of 10 kHz, at 38 kHz before the fold, 6.1 kHz after: 85 dB down here.
            // Measured on what is left once the tone itself is taken out, so that the tone does not leak into it.
            const Fit folded = fit(f.rest, kOut - (kIn - hz), kOut, 200, out.size() - 200);
            CHECK(db(folded.amplitude / amplitude) <= -85);
            const Fit linFolded = fit(g.rest, kOut - (kIn - hz), kOut, 200, lin.size() - 200);
            CHECK(db(linFolded.amplitude / amplitude) > -60);  // the linear interpolation's, for comparison
        }
        if (hz == 15000) {
            ours15k = clean;
            linear15k = linClean;
        }
    }
}

void channelsApart() {
    const std::vector<uint8_t> out = convertAll(tone(9600, 7000, 25000, true));
    const std::vector<double> right = channel(out, 1);
    for (double v : right) {
        CHECK(v == 0);
    }
}

// A square wave at full scale: its peaks between the samples go beyond 16 bits, clipped and counted, never wrapped.
void clipping() {
    std::vector<uint8_t> in;
    for (int i = 0; i < 9600; ++i) {
        const int v = (i / 50) % 2 ? -32768 : 32767;
        put(in, v);
        put(in, v);
    }
    aa::RateConverter c(kIn, kOut, 2);
    std::vector<uint8_t> out;
    c.convert(in.data(), in.size(), out);
    CHECK(c.clipped() > 0);
    const std::vector<double> left = channel(out, 0);
    for (size_t m = aa::RateConverter::kTaps; m < left.size(); ++m) {
        // The input frame this output frame stands for, the filter's half length behind.
        const double at = static_cast<double>(m) * kIn / kOut - aa::RateConverter::kTaps / 2.0;
        const double inHalf = fmod(at, 100.0);
        if (inHalf >= 15 && inHalf <= 35) {
            CHECK(left[m] > 20000);
        } else if (inHalf >= 65 && inHalf <= 85) {
            CHECK(left[m] < -20000);
        }
    }
}

void resetIsNew() {
    const std::vector<uint8_t> a = tone(5000, 440, 15000), b = tone(5000, 2500, 9000);
    aa::RateConverter c(kIn, kOut, 2);
    std::vector<uint8_t> out;
    c.convert(a.data(), a.size() - 3, out);  // ends within a frame
    c.reset();
    out.clear();
    c.convert(b.data(), b.size(), out);
    CHECK(out == convertAll(b));
}

double speed() {
    const std::vector<uint8_t> in = tone(kIn * 10, 1000, 10000);
    aa::RateConverter c(kIn, kOut, 2);
    std::vector<uint8_t> out;
    const clock_t start = clock();
    for (size_t at = 0; at < in.size(); at += 3840) {  // 20 ms pieces, as the phone sends
        c.convert(&in[at], in.size() - at < 3840 ? in.size() - at : 3840, out);
    }
    const double seconds = static_cast<double>(clock() - start) / CLOCKS_PER_SEC;
    CHECK(out.size() == kOut * 4 * 10);
    CHECK(seconds < 2.0);  // 10 s of music
    return seconds;
}

// A little faster or slower (setSpeed). Speed 1: the same bytes as without it; another speed, the same
// bytes in any pieces. At 0.5 % and 0.05 % either way, a tone comes out at its frequency times the speed, at its level
// within 0.05 dB and 78 dB clean, and one second in gives a second divided by the speed. A speed changed in the middle
// of a tone leaves no step: the largest change of slope stays the tone's own.
void speeds(double& worstClean) {
    {
        const std::vector<uint8_t> in = tone(20000, 3000, 12000);
        aa::RateConverter c(kIn, kOut, 2);
        c.setSpeed(1.0);
        std::vector<uint8_t> out;
        c.convert(in.data(), in.size(), out);
        CHECK(out == convertAll(in));
    }
    // At a speed other than 1, the same bytes in one piece or in pieces of any size, one ending within a frame: an
    // output frame that falls between the last phase and the next input frame waits for that frame.
    for (double speed : {0.9953, 1.0047}) {
        const std::vector<uint8_t> in = tone(30000, 3000, 12000);
        aa::RateConverter whole(kIn, kOut, 2);
        whole.setSpeed(speed);
        std::vector<uint8_t> once;
        whole.convert(in.data(), in.size(), once);
        for (unsigned seed = 1; seed <= 3; ++seed) {
            srand(seed);
            aa::RateConverter c(kIn, kOut, 2);
            c.setSpeed(speed);
            std::vector<uint8_t> out;
            for (size_t at = 0; at < in.size();) {
                const size_t n = 1 + static_cast<size_t>(rand()) % 997;
                const size_t take = n < in.size() - at ? n : in.size() - at;
                c.convert(&in[at], take, out);
                at += take;
            }
            CHECK(out == once);
        }
    }
    worstClean = 1000;
    const double speedsTried[] = {0.995, 0.9995, 1.0005, 1.005};
    const double hzs[] = {1000, 10000, 17000};
    for (double speed : speedsTried) {
        for (double hz : hzs) {
            const double amplitude = 20000;
            const std::vector<uint8_t> in = tone(kIn, hz, amplitude);
            aa::RateConverter c(kIn, kOut, 2);
            c.setSpeed(speed);
            std::vector<uint8_t> raw;
            c.convert(in.data(), in.size(), raw);
            const std::vector<double> out = channel(raw, 0);
            CHECK(fabs(static_cast<double>(out.size()) - kOut / speed) <= 2);
            const Fit f = fit(out, hz * speed, kOut, 200, out.size() - 200);
            const double clean = db(f.amplitude / sqrt(2.0) / f.residual);
            CHECK(fabs(db(f.amplitude / amplitude)) < 0.05);
            CHECK(clean >= 78);
            worstClean = clean < worstClean ? clean : worstClean;
        }
    }
    // Speed changed in the middle, three times, in pieces of any size.
    const double amplitude = 20000, hz = 1000;
    const std::vector<uint8_t> in = tone(kIn, hz, amplitude);
    aa::RateConverter c(kIn, kOut, 2);
    std::vector<uint8_t> raw;
    const double changes[] = {1.0, 1.004, 0.997, 1.0};
    const size_t quarter = in.size() / 4 / 4 * 4;
    for (unsigned i = 0; i < 4; ++i) {
        c.setSpeed(changes[i]);
        const size_t from = i * quarter, to = i == 3 ? in.size() : from + quarter;
        c.convert(&in[from], to - from - 2, raw);  // ending within a frame: the rest comes with the next piece
        c.convert(&in[to - 2], 2, raw);
    }
    const std::vector<double> out = channel(raw, 0);
    const double w = 2 * kPi * hz * 1.004 / kOut;
    const double ownSlope = amplitude * (2 - 2 * cos(w)) + 2;  // the tone's largest change of slope, and rounding
    double largest = 0;
    for (size_t i = 200; i + 1 < out.size(); ++i) {
        const double d2 = fabs(out[i + 1] - 2 * out[i] + out[i - 1]);
        largest = d2 > largest ? d2 : largest;
    }
    CHECK(largest <= ownSlope);
}

}  // namespace

int main() {
    lengths();
    pieces();
    constant();
    channelsApart();
    clipping();
    resetIsNew();
    puts(
        "PASS rate converter: 48 kHz to 44.1 kHz, one second for one second, the same bytes in any pieces, a constant "
        "kept, the channels apart, clipped not wrapped, reset as new");
    double ours10k = 0, linear10k = 0, ours15k = 0, linear15k = 0;
    tones(ours10k, linear10k, ours15k, linear15k);
    printf(
        "PASS rate converter, tones 100 Hz to 19.5 kHz within 0.05 dB and 80 dB clean; at 10 kHz %.0f dB clean (the "
        "car's linear interpolation %.0f dB), at 15 kHz %.0f dB (%.0f dB); the folded image 85 dB down\n",
        ours10k, linear10k, ours15k, linear15k);
    printf("PASS rate converter, speed: 10 s of music in %.3f s\n", speed());
    double worstClean = 0;
    speeds(worstClean);
    printf(
        "PASS rate converter, speeds: speed 1 the same bytes, 0.5 %% and 0.05 %% either way at the tone's level "
        "and %.0f dB clean at worst (1, 10 and 17 kHz), a speed changed mid-tone without a step\n",
        worstClean);
    return 0;
}
