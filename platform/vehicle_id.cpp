// Copyright (c) 2026 Jiraiya43
// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// This installation's vehicle id: read from its file, else drawn once and kept there (see vehicle_id.hpp).
#include "vehicle_id.hpp"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include "atomic_file.hpp"

namespace evo {
namespace {

const size_t kIdLength = kVehicleIdSize - 1;
const size_t kFileMax = 64;  // an id and its end of line, with room to see a longer line as no id
const char kHex[] = "0123456789abcdef";

bool dashAt(size_t i) {
    return i == 8 || i == 13 || i == 18 || i == 23;
}

bool draw(const char* source, uint8_t* out, size_t size) {
    const int fd = source ? open(source, O_RDONLY | O_CLOEXEC) : -1;
    if (fd < 0) {
        return false;
    }
    size_t got = 0;
    while (got < size) {
        const ssize_t n = read(fd, out + got, size - got);
        if (n < 0 && errno == EINTR) {
            continue;
        }
        if (n <= 0) {
            break;
        }
        got += static_cast<size_t>(n);
    }
    close(fd);
    return got == size;
}

}  // namespace

bool parseVehicleId(const char* text, char* out) {
    if (!text || !out) {
        return false;
    }
    const size_t len = strcspn(text, "\r\n");
    const char* end = text + len;
    end += *end == '\r' ? 1 : 0;
    end += *end == '\n' ? 1 : 0;
    if (len != kIdLength || *end) {
        return false;
    }
    for (size_t i = 0; i < kIdLength; ++i) {
        const char c = text[i];
        if (dashAt(i) ? c != '-' : !((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) {
            return false;
        }
    }
    memcpy(out, text, kIdLength);
    out[kIdLength] = '\0';
    return true;
}

void formatVehicleId(const uint8_t bytes[16], char* out) {
    uint8_t b[16];
    memcpy(b, bytes, sizeof(b));
    b[6] = static_cast<uint8_t>((b[6] & 0x0F) | 0x40);  // version 4: random
    b[8] = static_cast<uint8_t>((b[8] & 0x3F) | 0x80);  // the RFC's variant
    size_t at = 0;
    for (size_t i = 0; i < sizeof(b); ++i) {
        if (dashAt(at)) {
            out[at++] = '-';
        }
        out[at++] = kHex[b[i] >> 4];
        out[at++] = kHex[b[i] & 0x0F];
    }
    out[at] = '\0';
}

VehicleIdOrigin loadVehicleId(const char* path, char* out, const char* randomSource) {
    if (!out) {
        return VehicleIdOrigin::kNone;
    }
    out[0] = '\0';
    if (!path || !*path) {
        return VehicleIdOrigin::kNone;
    }
    char text[kFileMax];
    errno = 0;  // set by the open alone: a file that is there but not a regular file leaves it 0
    const ssize_t got = readRegularTextFile(path, text, sizeof(text));
    if (got >= 0 && parseVehicleId(text, out)) {
        return VehicleIdOrigin::kKept;
    }
    const bool absent = got < 0 && errno == ENOENT;
    if (got < 0 && !absent) {
        return VehicleIdOrigin::kNone;  // there but unreadable: it may hold the id the phone knows
    }
    uint8_t bytes[16];
    char id[kVehicleIdSize];
    if (!draw(randomSource, bytes, sizeof(bytes))) {
        return VehicleIdOrigin::kNone;
    }
    formatVehicleId(bytes, id);
    char line[kVehicleIdSize + 1];
    snprintf(line, sizeof(line), "%s\n", id);
    if (!writeAtomicFile(path, line, kIdLength + 1, 0644, true)) {
        return VehicleIdOrigin::kNone;
    }
    memcpy(out, id, kVehicleIdSize);
    return absent ? VehicleIdOrigin::kMade : VehicleIdOrigin::kReplaced;
}

}  // namespace evo
