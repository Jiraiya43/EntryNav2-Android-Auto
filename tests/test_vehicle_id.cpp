// Copyright (c) 2026 Jiraiya43
// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// This installation's vehicle id (platform/vehicle_id.hpp): drawn once, kept, read back the same at every later start;
// an id that could not be kept is never handed out, and a file that cannot be read is left as it is.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include <string>

#include "vehicle_id.hpp"

#define CHECK(c)                                                 \
    do {                                                         \
        if (!(c)) {                                              \
            fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #c); \
            return 1;                                            \
        }                                                        \
    } while (0)

namespace {

const char kShared[] = "3b9e7d52-1c4f-4a8e-b6d0-5f2a9c81e4b3";  // the id every installation sent before
const char kCounting[] = "00010203-0405-4607-8809-0a0b0c0d0e0f";
const char kOnes[] = "ffffffff-ffff-4fff-bfff-ffffffffffff";

bool put(const std::string& path, const std::string& text) {
    FILE* f = fopen(path.c_str(), "wb");
    if (!f) {
        return false;
    }
    const bool written = fwrite(text.data(), 1, text.size(), f) == text.size();
    return fclose(f) == 0 && written;
}

std::string get(const std::string& path) {
    FILE* f = fopen(path.c_str(), "rb");
    if (!f) {
        return "(none)";
    }
    std::string text;
    char buf[128];
    size_t n;
    while ((n = fread(buf, 1, sizeof(buf), f)) > 0) {
        text.append(buf, n);
    }
    fclose(f);
    return text;
}

bool missing(const std::string& path) {
    struct stat st;
    return lstat(path.c_str(), &st) != 0;
}

}  // namespace

int main() {
    char folder[] = "/tmp/entry-vehicle-id-XXXXXX";
    CHECK(mkdtemp(folder) != nullptr);
    const std::string dir = folder;
    const std::string file = dir + "/vehicle-id", counting = dir + "/counting", ones = dir + "/ones";

    // The id: 8-4-4-4-12 lowercase hex digits, version 4, the RFC's variant; whatever the bytes drawn.
    uint8_t bytes[16];
    for (int i = 0; i < 16; ++i) {
        bytes[i] = static_cast<uint8_t>(i);
    }
    char id[evo::kVehicleIdSize];
    evo::formatVehicleId(bytes, id);
    CHECK(!strcmp(id, kCounting));
    CHECK(put(counting, std::string(reinterpret_cast<const char*>(bytes), sizeof(bytes))));
    memset(bytes, 0xFF, sizeof(bytes));
    evo::formatVehicleId(bytes, id);
    CHECK(!strcmp(id, kOnes));
    CHECK(put(ones, std::string(reinterpret_cast<const char*>(bytes), sizeof(bytes))));
    // The file's line, read back; the shared id too, which a driver may write there to stay the car his phone knows.
    char parsed[evo::kVehicleIdSize];
    CHECK(evo::parseVehicleId("00010203-0405-4607-8809-0a0b0c0d0e0f\n", parsed) && !strcmp(parsed, kCounting));
    CHECK(evo::parseVehicleId("ffffffff-ffff-4fff-bfff-ffffffffffff\r\n", parsed) && !strcmp(parsed, kOnes));
    CHECK(evo::parseVehicleId(kShared, parsed) && !strcmp(parsed, kShared));
    CHECK(!evo::parseVehicleId("00010203-0405-4607-8809-0A0B0C0D0E0F", parsed) &&
          !evo::parseVehicleId("000102030-405-4607-8809-0a0b0c0d0e0f", parsed) &&
          !evo::parseVehicleId("00010203-0405-4607-8809-0a0b0c0d0e0", parsed) &&
          !evo::parseVehicleId("00010203-0405-4607-8809-0a0b0c0d0e0f0", parsed) &&
          !evo::parseVehicleId("00010203-0405-4607-8809-0a0b0c0d0e0f ", parsed) &&
          !evo::parseVehicleId("00010203-0405-4607-8809-0a0b0c0d0e0f\n\n", parsed) &&
          !evo::parseVehicleId("00010203-0405-4607-8809-0a0b0c0d0e0f\nx", parsed) &&
          !evo::parseVehicleId("0001020g-0405-4607-8809-0a0b0c0d0e0f", parsed) && !evo::parseVehicleId("", parsed) &&
          !evo::parseVehicleId(nullptr, parsed) && !strcmp(parsed, kShared));
    puts("PASS vehicle id: a version 4 UUID in lowercase, its file's line read back, anything else refused");

    // The first start: no file, an id drawn, written before it is handed out.
    CHECK(evo::loadVehicleId(file.c_str(), id, counting.c_str()) == evo::VehicleIdOrigin::kMade);
    CHECK(!strcmp(id, kCounting) && get(file) == std::string(kCounting) + "\n");
    struct stat first, later;
    CHECK(stat(file.c_str(), &first) == 0);
    // Every later start: the same id, whatever the source would draw now, even none; the file not written again.
    const char* const sources[] = {ones.c_str(), "/dev/urandom", nullptr};
    for (size_t i = 0; i < sizeof(sources) / sizeof(sources[0]); ++i) {
        char again[evo::kVehicleIdSize];
        CHECK(evo::loadVehicleId(file.c_str(), again, sources[i]) == evo::VehicleIdOrigin::kKept);
        CHECK(!strcmp(again, kCounting));
    }
    CHECK(stat(file.c_str(), &later) == 0 && later.st_ino == first.st_ino &&
          get(file) == std::string(kCounting) + "\n");
    // The shared id written there by hand: kept as it is.
    CHECK(put(file, std::string(kShared) + "\n"));
    CHECK(evo::loadVehicleId(file.c_str(), id, ones.c_str()) == evo::VehicleIdOrigin::kKept && !strcmp(id, kShared));
    puts("PASS vehicle id: drawn at the first start and kept, the same at every later one");

    // A file that holds no id (damaged, emptied): a new one in its place.
    CHECK(put(file, "not an id\n"));
    CHECK(evo::loadVehicleId(file.c_str(), id, ones.c_str()) == evo::VehicleIdOrigin::kReplaced);
    CHECK(!strcmp(id, kOnes) && get(file) == std::string(kOnes) + "\n");
    CHECK(put(file, ""));
    CHECK(evo::loadVehicleId(file.c_str(), id, counting.c_str()) == evo::VehicleIdOrigin::kReplaced);
    CHECK(!strcmp(id, kCounting) && get(file) == std::string(kCounting) + "\n");
    puts("PASS vehicle id: a file that holds no id is replaced");

    // Nothing that could not be kept: no source, a source that falls short, a folder that is not there.
    CHECK(unlink(file.c_str()) == 0);
    const std::string shortSource = dir + "/short";
    CHECK(put(shortSource, "12345"));
    const char* const dry[] = {nullptr, "/nonexistent/random", shortSource.c_str()};
    for (size_t i = 0; i < sizeof(dry) / sizeof(dry[0]); ++i) {
        strcpy(id, "x");
        CHECK(evo::loadVehicleId(file.c_str(), id, dry[i]) == evo::VehicleIdOrigin::kNone && id[0] == '\0');
        CHECK(missing(file));
    }
    const std::string nowhere = dir + "/gone/vehicle-id";
    CHECK(evo::loadVehicleId(nowhere.c_str(), id, counting.c_str()) == evo::VehicleIdOrigin::kNone && id[0] == '\0');
    CHECK(evo::loadVehicleId(nullptr, id, counting.c_str()) == evo::VehicleIdOrigin::kNone && id[0] == '\0');
    CHECK(evo::loadVehicleId("", id, counting.c_str()) == evo::VehicleIdOrigin::kNone && id[0] == '\0');
    CHECK(evo::loadVehicleId(file.c_str(), nullptr, counting.c_str()) == evo::VehicleIdOrigin::kNone && missing(file));
    // There but unreadable: a link (never followed), a folder, a file without read permission. Left as it is: it may
    // hold the id the phone knows.
    const std::string target = dir + "/target";
    CHECK(put(target, std::string(kShared) + "\n") && symlink(target.c_str(), file.c_str()) == 0);
    CHECK(evo::loadVehicleId(file.c_str(), id, counting.c_str()) == evo::VehicleIdOrigin::kNone && id[0] == '\0');
    struct stat st;
    CHECK(lstat(file.c_str(), &st) == 0 && S_ISLNK(st.st_mode) && get(target) == std::string(kShared) + "\n");
    CHECK(unlink(file.c_str()) == 0 && mkdir(file.c_str(), 0700) == 0);
    CHECK(evo::loadVehicleId(file.c_str(), id, counting.c_str()) == evo::VehicleIdOrigin::kNone && id[0] == '\0');
    CHECK(rmdir(file.c_str()) == 0);
    if (geteuid() != 0) {  // root reads it all the same
        CHECK(put(file, std::string(kOnes) + "\n") && chmod(file.c_str(), 0) == 0);
        CHECK(evo::loadVehicleId(file.c_str(), id, counting.c_str()) == evo::VehicleIdOrigin::kNone && id[0] == '\0');
        CHECK(chmod(file.c_str(), 0644) == 0 && get(file) == std::string(kOnes) + "\n" && unlink(file.c_str()) == 0);
    }
    puts("PASS vehicle id: none handed out that could not be kept, an unreadable file left as it is");

    // Two installations, the system's own random source: two ids, neither the shared one.
    const std::string carA = dir + "/a", carB = dir + "/b";
    char idA[evo::kVehicleIdSize], idB[evo::kVehicleIdSize];
    CHECK(evo::loadVehicleId(carA.c_str(), idA) == evo::VehicleIdOrigin::kMade);
    CHECK(evo::loadVehicleId(carB.c_str(), idB) == evo::VehicleIdOrigin::kMade);
    CHECK(strcmp(idA, idB) != 0 && strcmp(idA, kShared) != 0 && strcmp(idB, kShared) != 0);
    CHECK(evo::parseVehicleId(idA, parsed) && idA[14] == '4' && idA[19] && strchr("89ab", idA[19]) != nullptr);
    CHECK(get(carA) == std::string(idA) + "\n" && get(carB) == std::string(idB) + "\n");
    puts("PASS vehicle id: two installations, two ids");

    // Nothing left behind but what was written: no temporary file.
    const std::string left[] = {carA, carB, counting, ones, shortSource, target};
    for (size_t i = 0; i < sizeof(left) / sizeof(left[0]); ++i) {
        CHECK(unlink(left[i].c_str()) == 0);
    }
    CHECK(rmdir(dir.c_str()) == 0);
    return 0;
}
