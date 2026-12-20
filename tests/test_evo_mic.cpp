// Copyright (c) 2026 Jiraiya43
// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The car microphone (platform/evo_mic.cpp) on tests/fake_libasound.c: sound reaches the phone, and a silent or broken
// microphone neither holds stop() nor reopens in a loop; a busy one is opened again while the phone wants it, for a
// bounded time.
#include <dlfcn.h>
#include <pthread.h>
#include <stdio.h>
#include <unistd.h>

#include <cstdlib>
#include <string>

#include "evo_log.hpp"
#include "evo_mic.hpp"

// _exit, not return: a microphone stuck in a read would also hold the stop() of EvoMic's destructor.
#define CHECK(c)                                                 \
    do {                                                         \
        if (!(c)) {                                              \
            fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #c); \
            _exit(1);                                            \
        }                                                        \
    } while (0)

namespace {

// The fake microphone's behaviours (tests/fake_libasound.c).
const int kSound = 0, kSilent = 1, kBroken = 2;
const int kNonBlocking = 1;  // SND_PCM_NONBLOCK
// stop() must come back within kPromptMs; one still blocked after kStuckMs ends the test.
const uint32_t kPromptMs = 400, kStuckMs = 3000;

void (*behave)(int);
int (*opens)();
int (*openNow)();
int (*lastMode)();
void (*busy)(int);
int (*busyAnswers)();

volatile size_t g_bytes;
void onSound(const uint8_t*, size_t n, void*) {
    g_bytes = g_bytes + n;
}

void sleepMs(unsigned ms) {
    usleep(ms * 1000);
}

volatile bool g_stopDone;
void* watchStop(void*) {
    sleepMs(kStuckMs);
    if (!g_stopDone) {
        fprintf(stderr, "FAIL stop() still blocked after %u ms\n", static_cast<unsigned>(kStuckMs));
        _exit(1);
    }
    return nullptr;
}

// How long stop() took; the test ends if it never returns.
uint32_t timedStop(evo::EvoMic& mic) {
    g_stopDone = false;
    pthread_t watchdog;
    pthread_create(&watchdog, nullptr, watchStop, nullptr);
    pthread_detach(watchdog);
    const uint32_t from = evo::monoMs();
    mic.stop();
    g_stopDone = true;
    return evo::monoMs() - from;
}

// The microphone's log lines (ELOG writes to stdout) caught in a temporary file while a test runs, then echoed.
class LogCapture {
public:
    LogCapture() : file_(tmpfile()), saved_(-1) {
        CHECK(file_);
        fflush(stdout);
        saved_ = dup(STDOUT_FILENO);
        CHECK(saved_ >= 0 && dup2(fileno(file_), STDOUT_FILENO) >= 0);
    }
    std::string stop() {
        fflush(stdout);
        CHECK(dup2(saved_, STDOUT_FILENO) >= 0);
        close(saved_);
        rewind(file_);
        std::string text;
        char buf[4096];
        size_t n;
        while ((n = fread(buf, 1, sizeof(buf), file_)) > 0) {
            text.append(buf, n);
        }
        fclose(file_);
        fputs(text.c_str(), stdout);
        return text;
    }

private:
    FILE* file_;
    int saved_;
};

// The number the log writes right after `before`; -1 when no line has it.
long numberAfter(const std::string& text, const std::string& before) {
    const size_t at = text.find(before);
    return at == std::string::npos ? -1 : strtol(text.c_str() + at + before.size(), nullptr, 10);
}

}  // namespace

int main(int argc, char** argv) {
    if (argc != 2) {
        fprintf(stderr, "usage: test-evo-mic <fake-libasound.so>\n");
        return 2;
    }
    // Loaded first, under its soname: EvoMic's dlopen("libasound.so.2") then returns this library.
    void* fake = dlopen(argv[1], RTLD_NOW | RTLD_GLOBAL);
    CHECK(fake);
    *reinterpret_cast<void**>(&behave) = dlsym(fake, "fake_mic_behave");
    *reinterpret_cast<void**>(&opens) = dlsym(fake, "fake_mic_opens");
    *reinterpret_cast<void**>(&openNow) = dlsym(fake, "fake_mic_open_now");
    *reinterpret_cast<void**>(&lastMode) = dlsym(fake, "fake_mic_last_mode");
    *reinterpret_cast<void**>(&busy) = dlsym(fake, "fake_mic_busy");
    *reinterpret_cast<void**>(&busyAnswers) = dlsym(fake, "fake_mic_busy_answers");
    CHECK(behave && opens && openNow && lastMode && busy && busyAnswers);

    // A working microphone: opened non-blocking, its sound handed on, closed by stop().
    {
        behave(kSound);
        evo::EvoMic mic;
        CHECK(mic.start(onSound, nullptr));
        mic.request(true);
        sleepMs(300);
        CHECK(opens() == 1 && openNow() == 1 && (lastMode() & kNonBlocking));
        CHECK(g_bytes >= 2 * 320);  // at least one 20 ms read of 16-bit samples
        CHECK(timedStop(mic) < kPromptMs && openNow() == 0);
    }

    // A microphone that gives nothing: 2 s of silence fail the capture, opened again only after the 1 s pause, and
    // stop() returns at once.
    {
        behave(kSilent);
        evo::EvoMic mic;
        CHECK(mic.start(onSound, nullptr));
        mic.request(true);
        sleepMs(300);
        CHECK(opens() == 1 && openNow() == 1);
        sleepMs(2100);  // 2.4 s: the silent capture is closed, the pause runs
        CHECK(opens() == 1 && openNow() == 0);
        sleepMs(900);  // 3.3 s: opened again
        CHECK(opens() == 2 && openNow() == 1);
        CHECK(timedStop(mic) < kPromptMs && openNow() == 0);
    }

    // A microphone that fails as soon as it is opened: reopened once a second, three times in all, then left alone
    // until the phone's next request; stop() during a pause returns at once.
    {
        behave(kBroken);
        evo::EvoMic mic;
        CHECK(mic.start(onSound, nullptr));
        mic.request(true);
        sleepMs(400);
        CHECK(opens() == 1 && openNow() == 0);  // no reopen before the pause is over
        sleepMs(1100);
        CHECK(opens() == 2);
        sleepMs(1100);  // 2.6 s: the third failure in a row without sound
        CHECK(opens() == 3);
        sleepMs(900);  // 3.5 s: given up
        CHECK(opens() == 3 && openNow() == 0);
        mic.request(true);  // the phone's next request: a fresh start
        sleepMs(300);
        CHECK(opens() == 4 && openNow() == 0);
        CHECK(timedStop(mic) < kPromptMs);
    }

    // Another client holds the capture when the phone asks (on a G20, while the car still played the Assistant's
    // question): opened again every 100 ms, without a new request from the phone; once free, the sound goes to the
    // phone and the open's line says how long it was busy.
    {
        behave(kSound);
        busy(3);
        g_bytes = 0;
        LogCapture log;
        evo::EvoMic mic;
        CHECK(mic.start(onSound, nullptr));
        mic.request(true);
        sleepMs(150);
        CHECK(opens() == 0 && busyAnswers() >= 1 && busyAnswers() <= 2);
        sleepMs(550);  // 0.7 s: free at the fourth open, about 300 ms after the first
        CHECK(busyAnswers() == 3 && opens() == 1 && openNow() == 1 && g_bytes > 0);
        CHECK(timedStop(mic) < kPromptMs && openNow() == 0);
        const std::string text = log.stop();
        const long waited = numberAfter(text, "open for the phone (mic1, after ");
        CHECK(waited >= 300 && waited < 700 && text.find("cannot open") == std::string::npos);
    }

    // Busy until the phone closes the microphone: nothing more after the close, the line says how long it was tried,
    // the phone's next request tries again, and stop() during a pause returns at once.
    {
        behave(kSound);
        busy(-1);
        LogCapture log;
        evo::EvoMic mic;
        CHECK(mic.start(onSound, nullptr));
        mic.request(true);
        sleepMs(1050);
        const int tried = busyAnswers();
        CHECK(tried >= 5 && tried <= 12 && opens() == 0);  // about one open every 100 ms, not a loop
        mic.request(false);
        sleepMs(300);
        const int after = busyAnswers();
        sleepMs(500);
        CHECK(busyAnswers() == after && after <= tried + 1 && opens() == 0);
        mic.request(true);
        sleepMs(250);
        CHECK(busyAnswers() > after && opens() == 0);
        CHECK(timedStop(mic) < kPromptMs && openNow() == 0);
        const std::string text = log.stop();
        const long closedAfter = numberAfter(text, "cannot open mic1 for ");
        CHECK(closedAfter >= 1000 && closedAfter < 1500);
        CHECK(text.find(" ms: fake busy device") != std::string::npos &&
              text.find("open for the phone") == std::string::npos);
        busy(0);
    }

    // Busy for longer than the bound (here 500 ms) while the phone keeps asking: given up, nothing more until the
    // phone's next request, which tries again and opens it once free.
    {
        behave(kSound);
        busy(-1);
        LogCapture log;
        evo::EvoMic mic(500);
        CHECK(mic.start(onSound, nullptr));
        mic.request(true);
        sleepMs(900);
        const int tried = busyAnswers();
        CHECK(tried >= 3 && tried <= 7);  // 0 to 500 ms
        sleepMs(500);
        CHECK(busyAnswers() == tried && opens() == 0);  // given up, the phone still asking
        mic.request(true);                              // its next request
        sleepMs(250);
        CHECK(busyAnswers() > tried && opens() == 0);
        busy(0);  // the other client lets go
        sleepMs(250);
        CHECK(opens() == 1 && openNow() == 1);
        CHECK(timedStop(mic) < kPromptMs && openNow() == 0);
        const std::string text = log.stop();
        const long gaveUpAfter = numberAfter(text, "cannot open mic1 for ");
        CHECK(gaveUpAfter >= 500 && gaveUpAfter < 900);
        CHECK(numberAfter(text, "open for the phone (mic1, after ") >= 100);
    }
    puts(
        "PASS mic: opened without blocking, sound passed on, stop() at once with a silent, broken or busy microphone, "
        "2 s without sound = failure, opened again after 1 s, left after 3 failures without sound until the next "
        "request; a busy one opened again every 100 ms while the phone wants it, for a bounded time, the line saying "
        "how long");
    return 0;
}
