// Copyright (c) 2026 Jiraiya43
// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// How loud the car's microphone gave the driver's voice, for the log line of each capture. Pure: tested on PC.
#ifndef ENTRY_AAD_PLATFORM_MIC_LEVEL_HPP
#define ENTRY_AAD_PLATFORM_MIC_LEVEL_HPP
#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

namespace evo {

// In dB below the loudest a 16-bit sample can be (0 dB); kFloorDb: that quiet, or quieter. A capture holds the
// driver's sentence and the quiet around it: an average would mix the two, so the time is sorted by level.
class MicLevel {
public:
    static const int kFloorDb = -90;

    MicLevel() : total_(0), peak_(0) { memset(at_, 0, sizeof(at_)); }

    // One read of the capture, 20 ms at most: one level.
    void add(const int16_t* samples, size_t count) {
        if (!count) {
            return;
        }
        double sum = 0, squares = 0;
        for (size_t i = 0; i < count; ++i) {
            const int s = samples[i];
            const int size = s < 0 ? -s : s;
            peak_ = size > peak_ ? size : peak_;
            sum += s;
            squares += static_cast<double>(s) * s;
        }
        // A constant offset of the converter is no sound.
        const double mean = sum / count;
        const double power = squares / count - mean * mean;
        at_[-decibels(power > 0 ? sqrt(power) : 0)] += count;
        total_ += count;
    }

    bool heard() const { return total_ != 0; }
    int peakDb() const { return decibels(peak_); }
    // The level reached or passed during the loudest tenth of the time: the voice, when there was one.
    int loudestTenthDb() const { return passedDuring(total_ / 10); }
    // The level reached or passed during all but the quietest tenth: the noise of the cabin.
    int quietestTenthDb() const { return passedDuring(total_ - total_ / 10 - 1); }

private:
    static int decibels(double size) {
        if (size < 1) {
            return kFloorDb;
        }
        const int db = static_cast<int>(floor(20 * log10(size / 32768) + 0.5));
        return db < kFloorDb ? kFloorDb : db > 0 ? 0 : db;
    }
    int passedDuring(uint64_t samples) const {
        uint64_t louder = 0;
        for (int i = 0; i < -kFloorDb; ++i) {
            louder += at_[i];
            if (louder > samples) {
                return -i;
            }
        }
        return kFloorDb;
    }

    uint64_t at_[-kFloorDb + 1];  // samples read at 0 dB, -1 dB, ... kFloorDb
    uint64_t total_;
    int peak_;
};

}  // namespace evo

#endif  // ENTRY_AAD_PLATFORM_MIC_LEVEL_HPP
