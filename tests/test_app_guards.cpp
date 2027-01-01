// Copyright (c) 2026 Jiraiya43
// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Tests the menu's boxes kept as files by hmiapp/app_guards.cpp: "Guidance on the cluster" (kombi-nav-off, there only
// while the box is unticked; hidden while kombi-off is there) and, for comparison, "Start automatically" (autostart,
// there while ticked).
// The files live in /var/local/data/AA on the car: here the file calls are wrapped (--wrap) and sent to a temporary
// folder instead.
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

#include "../hmiapp/app_guards.hpp"
#include "../hmiapp/service_state.hpp"
#include "../platform/service_contract.hpp"
#include "kombi_test_util.hpp"

namespace {

std::string g_dir;  // stands for /var/local/data/AA

std::string mapped(const char* path) {
    const std::string prefix = std::string(evo::contract::kDataDir) + "/";
    if (strncmp(path, prefix.c_str(), prefix.size()) == 0) {
        return g_dir + "/" + (path + prefix.size());
    }
    return path;
}

}  // namespace

extern "C" {
int __real_stat(const char* path, struct stat* st);
int __real_open(const char* path, int flags, ...);
int __real_unlink(const char* path);

int __wrap_stat(const char* path, struct stat* st) {
    const std::string p = mapped(path);
    return __real_stat(p.c_str(), st);
}
int __wrap_open(const char* path, int flags, ...) {
    mode_t mode = 0;
    if (flags & O_CREAT) {
        va_list ap;
        va_start(ap, flags);
        mode = static_cast<mode_t>(va_arg(ap, int));
        va_end(ap);
    }
    const std::string p = mapped(path);
    return __real_open(p.c_str(), flags, mode);
}
int __wrap_unlink(const char* path) {
    const std::string p = mapped(path);
    return __real_unlink(p.c_str());
}
}

// The app's log and the service's start, which the boxes don't use.
namespace evo {
namespace app {
void alog(const char*, ...) {}
void launchService() {}
ServiceState readServiceState() {
    return ServiceState();
}
}  // namespace app
}  // namespace evo

namespace {

using evo::app::autostartOn;
using evo::app::clusterGuidanceOn;
using evo::app::toggleAutostart;
using evo::app::toggleClusterGuidance;

bool there(const char* name) {
    struct stat st;
    return stat((g_dir + "/" + name).c_str(), &st) == 0;
}

std::string contents(const char* name) {
    char text[32] = "";
    FILE* f = fopen((g_dir + "/" + name).c_str(), "r");
    CHECK(f);
    const size_t n = fread(text, 1, sizeof(text), f);
    fclose(f);
    return std::string(text, n);
}

void touch(const char* name) {
    FILE* f = fopen((g_dir + "/" + name).c_str(), "w");
    CHECK(f);
    fclose(f);
}

}  // namespace

int main() {
    char dir[] = "/tmp/app-guardsXXXXXX";
    CHECK(mkdtemp(dir));
    g_dir = dir;
    CHECK(mapped(evo::contract::kKombiNavOff) == g_dir + "/kombi-nav-off");  // the file the service reads
    CHECK(mapped(evo::contract::kKombiOff) == g_dir + "/kombi-off");

    // On and shown by default: no file, the box ticked.
    CHECK(clusterGuidanceOn());
    CHECK(evo::app::clusterGuidanceShown());
    CHECK(!there("kombi-nav-off") && !there("kombi-off"));

    // Unticked: kombi-nav-off written, and kept (it is still there when read again, as at the next start of iDrive).
    // The box stays in the menu, and kombi-off is not written.
    toggleClusterGuidance();
    CHECK(!clusterGuidanceOn());
    CHECK(there("kombi-nav-off"));
    CHECK(contents("kombi-nav-off").empty());
    CHECK(!there("kombi-off"));
    CHECK(evo::app::clusterGuidanceShown());

    // Ticked again: kombi-nav-off removed.
    toggleClusterGuidance();
    CHECK(clusterGuidanceOn());
    CHECK(!there("kombi-nav-off"));

    // kombi-off set over SSH: the box is hidden. Removing it shows the box again.
    touch("kombi-off");
    CHECK(!evo::app::clusterGuidanceShown());
    CHECK(clusterGuidanceOn());
    unlink((g_dir + "/kombi-off").c_str());
    CHECK(evo::app::clusterGuidanceShown());

    // The box's own file is independent of kombi-off: neither writes nor removes the other.
    toggleClusterGuidance();
    CHECK(!clusterGuidanceOn() && there("kombi-nav-off"));
    touch("kombi-off");
    CHECK(!evo::app::clusterGuidanceShown() && !clusterGuidanceOn() && there("kombi-nav-off"));
    toggleClusterGuidance();
    CHECK(clusterGuidanceOn() && !there("kombi-nav-off") && there("kombi-off"));
    CHECK(!evo::app::clusterGuidanceShown());
    toggleClusterGuidance();
    CHECK(!clusterGuidanceOn() && there("kombi-nav-off") && there("kombi-off"));
    unlink((g_dir + "/kombi-off").c_str());
    CHECK(evo::app::clusterGuidanceShown() && !clusterGuidanceOn() && there("kombi-nav-off"));
    toggleClusterGuidance();
    CHECK(clusterGuidanceOn() && !there("kombi-nav-off"));

    // The other boxes are left alone.
    CHECK(!autostartOn());
    toggleAutostart();
    CHECK(autostartOn() && there("autostart") && !there("kombi-nav-off"));
    toggleClusterGuidance();
    CHECK(!clusterGuidanceOn() && there("kombi-nav-off") && autostartOn());
    toggleClusterGuidance();
    CHECK(clusterGuidanceOn() && autostartOn());

    unlink((g_dir + "/autostart").c_str());
    rmdir(dir);
    puts(
        "PASS app guards: guidance on the cluster on by default, unticked writes kombi-nav-off, ticked removes it, "
        "kept "
        "across reads, independent of kombi-off, hidden while kombi-off is there and shown otherwise, autostart "
        "untouched");
    return 0;
}
