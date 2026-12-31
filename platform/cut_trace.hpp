// Copyright (c) 2026 Jiraiya43
// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Trial build only (1.2.0-alpha.5), not for a release: what the music's writing thread did between its last write and a
// cut (#393), so that the log says what held it up. The thread fills it; its owner reads the finished cuts under its
// own lock.
#ifndef ENTRY_AAD_PLATFORM_CUT_TRACE_HPP
#define ENTRY_AAD_PLATFORM_CUT_TRACE_HPP

#include <errno.h>
#include <fcntl.h>
#include <sched.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>

#include <algorithm>
#include <string>

namespace evo {

class CutTrace {
public:
    struct Cut {
        unsigned sinceMs;               // since the last write that took sound
        unsigned heldMs;                // what the output held after it
        unsigned waitingMs;             // the sound that waited here
        unsigned waits, longestWaitMs;  // for room, since then
        int lastWait;                   // what the last one answered: 1 room, 0 nothing in time, below 0 an error
        unsigned lockMs, writeMs;       // the longest wait for the lock, the longest call to write
        unsigned ranMs, readyMs;        // on a processor, and ready without one
        long pages, switches, forced;   // pages read from the flash, times it slept, times it lost its processor
        int policy, priority;           // of the moment, as the system says them
        unsigned emptyMs;               // slept with nothing to write (the phone's sound had not come)
        unsigned againMs;               // from the cut to the next write that took sound
        // The write before all this, which took sound: how long it lasted, and ready without a processor since the one
        // before it (a stall inside a write that succeeds would not show otherwise).
        unsigned beforeWriteMs, beforeReadyMs;
        long thread;  // the thread's number, for its group
    };
    struct Longest {
        unsigned betweenMs, lockMs, writeMs, readyMs;
        unsigned lost;  // waits that ended without news while the output had room
    };

    CutTrace()
        : stat_(-1),
          wroteUs_(0),
          cutUs_(0),
          heldMs_(0),
          beforeWriteMs_(0),
          beforeReadyMs_(0),
          quiet_(false),
          ran_(0),
          ready_(0) {
        memset(&usage_, 0, sizeof(usage_));
        memset(&since_, 0, sizeof(since_));
        memset(&longest_, 0, sizeof(longest_));
    }
    ~CutTrace() {
        if (stat_ >= 0) {
            close(stat_);
        }
    }

    static uint64_t us() {
        struct timespec t;
        clock_gettime(CLOCK_MONOTONIC, &t);
        return static_cast<uint64_t>(t.tv_sec) * 1000000 + static_cast<uint64_t>(t.tv_nsec) / 1000;
    }
    // The thread's, at each opening: nothing written yet.
    void opened() {
        wroteUs_ = 0;
        cutUs_ = 0;
    }
    void locked(uint64_t fromUs) { since_.lockMs = std::max(since_.lockMs, ms(us() - fromUs)); }
    void empty(uint64_t fromUs) { since_.emptyMs += ms(us() - fromUs); }
    void called(uint64_t fromUs) { since_.writeMs = std::max(since_.writeMs, ms(us() - fromUs)); }
    void waited(uint64_t fromUs, int answer) {
        ++since_.waits;
        since_.longestWaitMs = std::max(since_.longestWaitMs, ms(us() - fromUs));
        since_.lastWait = answer;
        quiet_ = answer == 0;
    }
    // A write took sound: the output holds heldMs now. True when a cut's story is complete, in `out`.
    bool wrote(unsigned heldMs, Cut& out) {
        const uint64_t now = us();
        bool done = false;
        long long ran = 0, ready = 0;
        readStat(ran, ready);
        if (cutUs_) {
            out = cut_;
            out.againMs = ms(now - cutUs_);
            cutUs_ = 0;
            done = true;
        } else if (wroteUs_) {
            if (!since_.emptyMs) {
                longest_.betweenMs = std::max(longest_.betweenMs, ms(now - wroteUs_));
            }
            longest_.lockMs = std::max(longest_.lockMs, since_.lockMs);
            longest_.writeMs = std::max(longest_.writeMs, since_.writeMs);
            longest_.readyMs = std::max(longest_.readyMs, static_cast<unsigned>((ready - ready_) / 1000000));
            longest_.lost += quiet_ ? 1 : 0;
        }
        beforeWriteMs_ = since_.writeMs;
        beforeReadyMs_ = wroteUs_ ? static_cast<unsigned>((ready - ready_) / 1000000) : 0;
        wroteUs_ = now;
        heldMs_ = heldMs;
        quiet_ = false;
        ran_ = ran;
        ready_ = ready;
        getrusage(RUSAGE_THREAD, &usage_);
        memset(&since_, 0, sizeof(since_));
        return done;
    }
    // The output ran dry with waitingMs of sound here.
    void dry(unsigned waitingMs) {
        if (!wroteUs_ || cutUs_) {
            return;
        }
        cutUs_ = us();
        cut_ = since_;
        cut_.sinceMs = ms(cutUs_ - wroteUs_);
        cut_.heldMs = heldMs_;
        cut_.beforeWriteMs = beforeWriteMs_;
        cut_.beforeReadyMs = beforeReadyMs_;
        cut_.thread = static_cast<long>(syscall(SYS_gettid));
        cut_.waitingMs = waitingMs;
        long long ran = 0, ready = 0;
        readStat(ran, ready);
        cut_.ranMs = static_cast<unsigned>((ran - ran_) / 1000000);
        cut_.readyMs = static_cast<unsigned>((ready - ready_) / 1000000);
        struct rusage now;
        memset(&now, 0, sizeof(now));
        getrusage(RUSAGE_THREAD, &now);
        cut_.pages = now.ru_majflt - usage_.ru_majflt;
        cut_.switches = now.ru_nvcsw - usage_.ru_nvcsw;
        cut_.forced = now.ru_nivcsw - usage_.ru_nivcsw;
        struct sched_param param;
        memset(&param, 0, sizeof(param));
        sched_getparam(0, &param);
        cut_.policy = sched_getscheduler(0);
        cut_.priority = param.sched_priority;
    }
    Longest takeLongest() {
        const Longest l = longest_;
        memset(&longest_, 0, sizeof(longest_));
        return l;
    }

    static std::string describe(const Cut& c, unsigned number) {
        const char* const policy = c.policy == SCHED_RR ? "RR" : c.policy == SCHED_FIFO ? "FIFO" : "normal";
        char last[24];
        snprintf(last, sizeof(last), c.lastWait < 0 ? "error %d" : c.lastWait ? "room" : "nothing in time", c.lastWait);
        char line[640];
        snprintf(line, sizeof(line),
                 "trial: music cut %u: %u ms after the last write, which took %u ms (%u ms ready without a processor "
                 "before it) and left %u ms in the output; %u ms waiting here; "
                 "since then %u ms without sound from the phone, %u wait(s) for room, the longest %u ms, the last "
                 "one's answer: %s; the lock %u ms and a "
                 "write %u ms at most; %u ms on a processor, %u ms ready without one, %ld page(s) read from the flash, "
                 "slept %ld time(s), stopped %ld; priority %s %d; written again after %u ms",
                 number, c.sinceMs, c.beforeWriteMs, c.beforeReadyMs, c.heldMs, c.waitingMs, c.emptyMs, c.waits, c.longestWaitMs, c.waits ? last : "none",
                 c.lockMs, c.writeMs, c.ranMs, c.readyMs, c.pages, c.switches, c.forced, policy, c.priority, c.againMs);
        return line;
    }
    // The processor group of a thread ("/cgInteraction"), from its /proc/.../cgroup; "" when it can't be read. The car
    // shares its processors between groups (/etc/cgconfig.conf), and which one the service is in was never seen.
    static std::string group(const std::string& path) {
        FILE* f = fopen(path.c_str(), "re");
        if (!f) {
            return "";
        }
        std::string out;
        char line[256];
        while (out.empty() && fgets(line, sizeof(line), f)) {  // "3:cpuacct,cpu:/cgInteraction"
            line[strcspn(line, "\n")] = '\0';
            char* const names = strchr(line, ':');
            char* const where = names ? strchr(names + 1, ':') : nullptr;
            if (!where) {
                continue;
            }
            *where = '\0';
            const std::string list = std::string(",") + (names + 1) + ",";
            if (list.find(",cpu,") != std::string::npos) {
                out = where + 1;
            }
        }
        fclose(f);
        return out;
    }
    static std::string threadGroup(long thread) {
        char path[64];
        snprintf(path, sizeof(path), "/proc/self/task/%ld/cgroup", thread);
        return group(path);
    }
    // The last thing the kernel said of a group stopped for having spent its real-time budget, with its time since the
    // start; "" when it said nothing. The budget below is read too late to show it: it is full again by then.
    static std::string throttled(const char* path = "/dev/kmsg") {
        const int fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
        std::string out;
        char record[8192];  // the kernel's longest; one a read: "4,1234,5678901,-;sched: RT throttling activated\n"
        for (unsigned i = 0; fd >= 0 && i < 20000; ++i) {
            const ssize_t n = read(fd, record, sizeof(record) - 1);
            if (n > 0) {
                record[n] = '\0';
                const char* const text = strchr(record, ';');
                unsigned long long at = 0;
                if (text && strstr(text, "throttling") && sscanf(record, "%*[^,],%*[^,],%llu", &at) == 1) {
                    char line[160];
                    snprintf(line, sizeof(line), "%.*s, at %llu.%03llu s", static_cast<int>(strcspn(text + 1, "\n")),
                             text + 1, at / 1000000, at / 1000 % 1000);
                    out = line;
                }
            } else if (n == 0 || (errno != EPIPE && errno != EINTR && errno != EINVAL)) {
                break;  // EPIPE: older records are gone, the next read has the oldest left
            }
        }
        if (fd >= 0) {
            close(fd);
        }
        return out;
    }
    // The real-time budget of a group on each processor (/proc/sched_debug): how much of this second's it has used now.
    static std::string budget(const std::string& of, const char* path = "/proc/sched_debug") {
        FILE* f = fopen(path, "re");
        if (!f) {
            return "not readable";
        }
        std::string out;
        char line[256], group[128] = "";
        while (fgets(line, sizeof(line), f)) {
            if (!strncmp(line, "rt_rq[", 6)) {
                snprintf(group, sizeof(group), "%.*s", static_cast<int>(strcspn(line, "\n")), line);
            } else if (line[0] == '\n') {
                group[0] = '\0';
            } else if (group[0] && strchr(group, ':') && of == strchr(group, ':') + 1) {
                char name[64] = "", value[64] = "";
                if (sscanf(line, " .%63s : %63s", name, value) == 2) {
                    out += std::string(out.empty() ? "" : ", ") + (strstr(name, "nr_running") ? group : "") +
                           (strstr(name, "nr_running") ? " " : "") + name + " " + value;
                }
            }
        }
        fclose(f);
        return out.empty() ? "no such group" : out.substr(0, 400);
    }

private:
    static unsigned ms(uint64_t us) { return static_cast<unsigned>((us + 500) / 1000); }
    // Nanoseconds the thread spent on a processor, and ready without one, since it started.
    void readStat(long long& ran, long long& ready) {
        if (stat_ < 0) {
            char path[64];
            snprintf(path, sizeof(path), "/proc/self/task/%ld/schedstat", static_cast<long>(syscall(SYS_gettid)));
            stat_ = open(path, O_RDONLY | O_CLOEXEC);
        }
        char text[96] = "";
        const ssize_t n = stat_ >= 0 ? pread(stat_, text, sizeof(text) - 1, 0) : -1;
        if (n > 0) {
            text[n] = '\0';
            char* end = nullptr;
            ran = strtoll(text, &end, 10);
            ready = strtoll(end, nullptr, 10);
        }
    }

    int stat_;
    uint64_t wroteUs_, cutUs_;
    unsigned heldMs_, beforeWriteMs_, beforeReadyMs_;
    bool quiet_;  // the last wait ended without news
    long long ran_, ready_;
    struct rusage usage_;
    Cut since_, cut_;
    Longest longest_;
};

}  // namespace evo

#endif  // ENTRY_AAD_PLATFORM_CUT_TRACE_HPP
