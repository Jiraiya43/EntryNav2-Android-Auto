// Copyright (c) 2026 Jiraiya43
// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// hmiapp/guard_file.hpp: the guards' files count only recent events whose run ended early (or of this start of the
// unit), and are replaced whole.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include <string>

#include "../hmiapp/guard_file.hpp"

#define CHECK(x)                                                \
    do {                                                        \
        if (!(x)) {                                             \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); \
            exit(1);                                            \
        }                                                       \
    } while (0)

namespace {

using evo::app::GuardEntry;
using evo::app::guardTurn;
using evo::app::markGuardLived;
using evo::app::readGuardEntries;
using evo::app::writeGuardEntries;

const long kWindow = 15 * 60;
const int kMax = 3;
const long kNow = 1795000000;  // a date in 2026
// Starts of the unit, as /proc/sys/kernel/random/boot_id names them.
const char kBootA[] = "1b4e28ba-2fa1-11d2-883f-0016d3cca427";
const char kBootB[] = "6fa459ea-ee8a-3ca4-894e-db77e160355e";
const char kBootC[] = "16fd2706-8baf-433b-82eb-8c7fada847da";
const char kBootD[] = "886313e1-3b8a-5372-9b90-0c9aee199e5d";

std::string g_dir;

std::string path(const char* name) {
    return g_dir + "/" + name;
}

void put(const std::string& file, const std::string& text) {
    FILE* f = fopen(file.c_str(), "w");
    CHECK(f && fputs(text.c_str(), f) >= 0);
    fclose(f);
}

std::string get(const std::string& file) {
    FILE* f = fopen(file.c_str(), "r");
    if (!f) {
        return "(missing)";
    }
    std::string text;
    char b[256];
    size_t n;
    while ((n = fread(b, 1, sizeof(b), f)) > 0) {
        text.append(b, n);
    }
    fclose(f);
    return text;
}

// One line as the guard writes it.
std::string line(long date, const char* boot, bool lived) {
    char text[96];
    snprintf(text, sizeof(text), "%ld %s %d\n", date, boot[0] ? boot : "-", lived ? 1 : 0);
    return text;
}

// Lines of an older version: a date alone.
std::string dates(long a, long b = 0, long c = 0) {
    char text[96];
    snprintf(text, sizeof(text), "%ld\n", a);
    std::string all = text;
    for (long v : {b, c}) {
        if (v) {
            snprintf(text, sizeof(text), "%ld\n", v);
            all += text;
        }
    }
    return all;
}

bool exists(const std::string& file) {
    struct stat st;
    return stat(file.c_str(), &st) == 0;
}

// Code review of 25/11 (L1): every line counted, however old. Three short trips, even days apart, turned the app off
// until someone removed the file over SSH.
void oldLoadsDoNotCount() {
    const std::string f = path("app-guard");
    const long twoDays = 2 * 24 * 3600;
    put(f, dates(kNow - twoDays - 600, kNow - twoDays - 300, kNow - twoDays));
    int counted = -1;
    CHECK(guardTurn(f.c_str(), kNow, kWindow, kMax, kBootA, &counted));
    CHECK(counted == 0);
    CHECK(get(f) == line(kNow, kBootA, false));  // the old ones dropped, this load counted
    CHECK(!exists(f + ".tmp"));
    puts("PASS loads of other days do not count");
}

// iDrive brought down right after loading the app, start after start of the unit: none of them lived.
void crashLoop() {
    const std::string f = path("loop");
    int counted = -1;
    unlink(f.c_str());
    CHECK(guardTurn(f.c_str(), kNow, kWindow, kMax, kBootA, &counted) && counted == 0);  // no file yet
    CHECK(guardTurn(f.c_str(), kNow + 70, kWindow, kMax, kBootB, &counted) && counted == 1);
    CHECK(guardTurn(f.c_str(), kNow + 140, kWindow, kMax, kBootC, &counted) && counted == 2);
    const std::string three =
        line(kNow, kBootA, false) + line(kNow + 70, kBootB, false) + line(kNow + 140, kBootC, false);
    CHECK(get(f) == three);
    CHECK(!guardTurn(f.c_str(), kNow + 210, kWindow, kMax, kBootD, &counted) && counted == 3);  // the third: off
    CHECK(get(f) == three);                                                                     // left as it is
    CHECK(!guardTurn(f.c_str(), kNow + kWindow - 1, kWindow, kMax, kBootD, &counted) && counted == 3);
    // 15 minutes after the first load: it no longer counts, the app loads again
    CHECK(guardTurn(f.c_str(), kNow + kWindow, kWindow, kMax, kBootD, &counted) && counted == 2);
    CHECK(get(f) ==
          line(kNow + 70, kBootB, false) + line(kNow + 140, kBootC, false) + line(kNow + kWindow, kBootD, false));
    puts("PASS 3 loads that did not last within 15 minutes turn the app off, until the first is 15 minutes old");
}

// #261, X2 F39: a parked car woke the unit again and again overnight, each run about a minute long, the unit's date the
// same early in each start. Each load lived 30 s: none of them counts, whatever the dates say.
void nightWakeUps() {
    const std::string f = path("night");
    unlink(f.c_str());
    const char* boots[] = {kBootA, kBootB, kBootC, kBootD};
    int counted = -1;
    for (int i = 0; i < 4; ++i) {
        CHECK(guardTurn(f.c_str(), kNow, kWindow, kMax, boots[i], &counted) && counted == 0);
        CHECK(markGuardLived(f.c_str(), boots[i]));
    }
    // The morning's start: loaded, the earlier runs that lasted dropped from the file.
    CHECK(guardTurn(f.c_str(), kNow, kWindow, kMax, kBootA, &counted) && counted == 0);
    CHECK(get(f) == line(kNow, kBootA, false));
    puts("PASS loads followed by 30 s of running never add up, overnight wake-ups included");
}

// iDrive itself restarted (the unit did not): a load that lived still counts within the same start.
void restartWithinOneStart() {
    const std::string f = path("same");
    unlink(f.c_str());
    int counted = -1;
    for (int i = 0; i < 3; ++i) {
        CHECK(guardTurn(f.c_str(), kNow + 60 * i, kWindow, kMax, kBootA, &counted) && counted == i);
        CHECK(markGuardLived(f.c_str(), kBootA));
    }
    CHECK(!guardTurn(f.c_str(), kNow + 200, kWindow, kMax, kBootA, &counted) && counted == 3);
    // In a new start of the unit, those that lived no longer count.
    CHECK(guardTurn(f.c_str(), kNow + 260, kWindow, kMax, kBootB, &counted) && counted == 0);
    puts("PASS iDrive restarting three times within one start of the unit turns the app off");
}

// markGuardLived only touches the lines of its own start, and nothing without a known start.
void livedOnlyForItsStart() {
    const std::string f = path("mark");
    put(f, line(kNow, kBootA, false) + line(kNow + 5, kBootB, false));
    CHECK(markGuardLived(f.c_str(), kBootB));
    CHECK(get(f) == line(kNow, kBootA, false) + line(kNow + 5, kBootB, true));
    CHECK(markGuardLived(f.c_str(), ""));  // unknown start: nothing written
    CHECK(get(f) == line(kNow, kBootA, false) + line(kNow + 5, kBootB, true));
    // A unit without a boot id: its loads are never marked, so they count as before.
    unlink(f.c_str());
    int counted = -1;
    for (int i = 0; i < 3; ++i) {
        CHECK(guardTurn(f.c_str(), kNow + i, kWindow, kMax, "", &counted) && counted == i);
        CHECK(markGuardLived(f.c_str(), ""));
    }
    CHECK(!guardTurn(f.c_str(), kNow + 3, kWindow, kMax, "", &counted) && counted == 3);
    puts("PASS only the lines of this start are marked; without a boot id, loads count as before");
}

// The lines of the version before: a date alone, counted as a load that did not last.
void olderLines() {
    const std::string f = path("older");
    put(f, dates(kNow - 30, kNow - 20, kNow - 10));
    int counted = -1;
    CHECK(!guardTurn(f.c_str(), kNow, kWindow, kMax, kBootA, &counted) && counted == 3);
    put(f, dates(kNow - 30, kNow - 20));
    CHECK(guardTurn(f.c_str(), kNow, kWindow, kMax, kBootA, &counted) && counted == 2);
    CHECK(get(f) == line(kNow - 30, "", false) + line(kNow - 20, "", false) + line(kNow, kBootA, false));
    puts("PASS a date alone (the version before) counts as before");
}

void dateMovedBack() {
    const std::string f = path("back");
    // A line 5 minutes ahead (the date stepped back a little since) still counts; one a day ahead does not.
    put(f, dates(kNow + 300, kNow - 60, kNow + 24 * 3600));
    int counted = -1;
    CHECK(guardTurn(f.c_str(), kNow, kWindow, kMax, kBootA, &counted) && counted == 2);
    CHECK(get(f) == line(kNow + 300, "", false) + line(kNow - 60, "", false) + line(kNow, kBootA, false));
    // On the car, long is 32 bits: a date far from now must not overflow the difference.
    put(f, "-2147483647\n2147483647\n");
    CHECK(guardTurn(f.c_str(), 2147483000L, kWindow, kMax, kBootA, &counted) && counted == 1);
    puts("PASS a date a little ahead counts, one far ahead or far behind does not");
}

void notALine() {
    const std::string f = path("cut");
    const std::string good = line(kNow - 10, kBootA, false);
    // A line cut by a power loss, an empty line, text, a bad start, a bad mark: none of them counts.
    put(f, std::string("17952") + "x\n\nhello\n" + "1795000000 not-a-boot! 0\n" + "1795000000 " + kBootA + " 7\n" +
               "1795000000 " + kBootA + " 1 more\n" + good + good);
    int counted = -1;
    CHECK(guardTurn(f.c_str(), kNow, kWindow, kMax, kBootB, &counted) && counted == 2);
    CHECK(get(f) == good + good + line(kNow, kBootB, false));
    GuardEntry entries[evo::app::kGuardDatesMax];
    std::string many;
    for (int i = 0; i < 12; ++i) {
        many += good;
    }
    put(f, many);
    CHECK(readGuardEntries(f.c_str(), kNow, kWindow, entries) == evo::app::kGuardDatesMax);  // at most 8 read
    puts("PASS a line that is not one is ignored, 8 lines at most");
}

void replacedWhole() {
    const std::string f = path("whole");
    GuardEntry two[2] = {{kNow - 5, "", false}, {kNow, "", true}};
    memcpy(two[1].boot, kBootA, sizeof(kBootA));
    put(f + ".tmp", "left by a power loss\n");  // a write cut before its rename
    put(f, dates(kNow - 900));
    CHECK(writeGuardEntries(f.c_str(), two, 2));
    CHECK(get(f) == line(kNow - 5, "", false) + line(kNow, kBootA, true) && !exists(f + ".tmp"));
    // It cannot be written (no such folder): false, nothing left behind; the guard still lets the start go.
    const std::string nowhere = path("missing/app-guard");
    CHECK(!writeGuardEntries(nowhere.c_str(), two, 2) && !exists(nowhere));
    int counted = -1;
    CHECK(guardTurn(nowhere.c_str(), kNow, kWindow, kMax, kBootA, &counted) && counted == 0);
    puts("PASS written beside, then renamed over the old file; a file that cannot be written stops nothing");
}

}  // namespace

int main() {
    char dir[] = "/tmp/guard-file-XXXXXX";
    CHECK(mkdtemp(dir));
    g_dir = dir;
    oldLoadsDoNotCount();
    crashLoop();
    nightWakeUps();
    restartWithinOneStart();
    livedOnlyForItsStart();
    olderLines();
    dateMovedBack();
    notALine();
    replacedWhole();
    const char* names[] = {"app-guard", "loop", "night", "same", "mark", "older", "back", "cut", "whole"};
    for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); ++i) {
        unlink(path(names[i]).c_str());
    }
    rmdir(dir);
    puts("PASS guard file: recent events whose run ended early, or of this start, replaced whole");
    return 0;
}
