// Copyright (c) 2026 Jiraiya43
// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Captures the car microphone through the HU's libasound, on a thread woken by the phone's mic requests.
#include "evo_mic.hpp"

#include <dlfcn.h>
#include <errno.h>
#include <time.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "car_mic.hpp"
#include "evo_log.hpp"

namespace evo {

namespace {
const int kStreamCapture = 1;                 // SND_PCM_STREAM_CAPTURE
const int kOpenNonBlocking = 1;               // SND_PCM_NONBLOCK: a read never waits for sound that may not come
const int kFormatS16LE = 2;                   // SND_PCM_FORMAT_S16_LE
const int kAccessRwInterleaved = 3;           // SND_PCM_ACCESS_RW_INTERLEAVED
const unsigned kRate = 16000, kFrames = 320;  // 20 ms per read
const char* const kPcm = "mic1";              // the car's microphone (observed working on the car)
// The longest the thread waits for sound in one go: how soon a close from the phone or stop() is seen.
const int kWaitSliceMs = 100;
// A capture that gives no frame for this long has failed: the phone's Assistant hears nothing anyway.
const uint32_t kSilenceMs = 2000;
// After a failed capture, before opening again: a capture that fails at once cannot spin the thread.
const unsigned kReopenPauseMs = 1000;
// Failed captures in a row that never gave a frame: the microphone is left alone until the phone asks again.
const unsigned kSilentFailuresBeforeRest = 3;

// The car's processed microphone (car_mic.hpp). Its first non-zero sample must come this soon after proxy_voip_in
// opened: the loopback gives zeros, not nothing, while no one writes to its other end.
const uint32_t kProcessedProbeMs = 1000;
// micin's answer is awaited in such slices, and given up after kCarGiveUpMs (the reader's thread stuck: CarMic's own
// deadlines come well before).
const unsigned kAnswerPollMs = 20;
const uint32_t kCarGiveUpMs = 3000;
// mic1 after the processed microphone: opened once micin answered our stop (its speech service may hold the car's
// capture until then), or after this long.
const uint32_t kGiveBackWaitMs = 600;
const char kNoReader[] = "the controller reader did not move the request on";
const char kLoopbackBusy[] = "proxy_voip_in, the car's VoIP loopback, is busy or missing";
const char kNoOpenRun[] = "proxy_voip_in did not open after micin's yes (off until Android Auto restarts)";
const char kNoSoundRun[] = "proxy_voip_in gave only silence for 1 s (off until Android Auto restarts)";
const char kStalled[] = "proxy_voip_in stopped giving sound";
const char kBroken[] = "proxy_voip_in failed";

// The absolute CLOCK_MONOTONIC time `ms` from now, for pthread_cond_timedwait on cv_.
struct timespec monotonicDeadline(unsigned ms) {
    struct timespec at;
    clock_gettime(CLOCK_MONOTONIC, &at);
    at.tv_sec += ms / 1000;
    at.tv_nsec += static_cast<long>(ms % 1000) * 1000000L;
    if (at.tv_nsec >= 1000000000L) {
        at.tv_sec += 1;
        at.tv_nsec -= 1000000000L;
    }
    return at;
}
}  // namespace

EvoMic::EvoMic()
    : cb_(nullptr),
      user_(nullptr),
      car_(nullptr),
      lib_(nullptr),
      started_(false),
      quit_(false),
      want_(false),
      asks_(0),
      open_(nullptr),
      setParams_(nullptr),
      readi_(nullptr),
      wait_(nullptr),
      recover_(nullptr),
      close_(nullptr),
      strerror_(nullptr) {
    pthread_mutex_init(&mu_, nullptr);
    // The pause before reopening is timed on the monotonic clock: the unit's wall clock can jump by hours.
    pthread_condattr_t attr;
    pthread_condattr_init(&attr);
    pthread_condattr_setclock(&attr, CLOCK_MONOTONIC);
    pthread_cond_init(&cv_, &attr);
    pthread_condattr_destroy(&attr);
}

EvoMic::~EvoMic() {
    stop();
    if (lib_) {
        dlclose(lib_);
    }
    pthread_cond_destroy(&cv_);
    pthread_mutex_destroy(&mu_);
}

template <typename T>
bool loadSym(void* lib, const char* name, T& out) {
    void* p = dlsym(lib, name);
    memcpy(&out, &p, sizeof(p));
    return p != nullptr;
}

bool EvoMic::load() {
    lib_ = dlopen("libasound.so.2", RTLD_NOW | RTLD_LOCAL);
    if (!lib_) {
        ELOG("Mic", "libasound.so.2 not found: no microphone");
        return false;
    }
    const bool ok = loadSym(lib_, "snd_pcm_open", open_) && loadSym(lib_, "snd_pcm_set_params", setParams_) &&
                    loadSym(lib_, "snd_pcm_readi", readi_) && loadSym(lib_, "snd_pcm_wait", wait_) &&
                    loadSym(lib_, "snd_pcm_recover", recover_) && loadSym(lib_, "snd_pcm_close", close_) &&
                    loadSym(lib_, "snd_strerror", strerror_);
    if (!ok) {
        ELOG("Mic", "libasound incomplete: no microphone");
        dlclose(lib_);
        lib_ = nullptr;
        return false;
    }
    return true;
}

bool EvoMic::start(DataCallback cb, void* user) {
    if (started_) {
        return true;
    }
    if (!lib_ && !load()) {
        return false;
    }
    cb_ = cb;
    user_ = user;
    quit_ = false;
    want_ = false;
    if (pthread_create(&thread_, nullptr, threadStub, this) != 0) {
        ELOG("Mic", "cannot start the thread");
        return false;
    }
    started_ = true;
    if (car_) {
        ELOG("Mic", "ready (%s, 16 kHz mono; the car's processed microphone %s first, experimental)", kPcm,
             carmic::kProcessedPcm);
    } else {
        ELOG("Mic", "ready (%s, 16 kHz mono)", kPcm);
    }
    return true;
}

void EvoMic::request(bool open) {
    pthread_mutex_lock(&mu_);
    want_ = open;
    if (open) {
        ++asks_;
    }
    pthread_cond_signal(&cv_);
    pthread_mutex_unlock(&mu_);
}

void EvoMic::stop() {
    if (!started_) {
        return;
    }
    pthread_mutex_lock(&mu_);
    quit_ = true;
    want_ = false;
    pthread_cond_signal(&cv_);
    pthread_mutex_unlock(&mu_);
    pthread_join(thread_, nullptr);
    started_ = false;
}

void* EvoMic::threadStub(void* arg) {
    static_cast<EvoMic*>(arg)->loop();
    return nullptr;
}

bool EvoMic::wanted() {
    pthread_mutex_lock(&mu_);
    const bool keep = want_ && !quit_;
    pthread_mutex_unlock(&mu_);
    return keep;
}

// Sleeps `ms`, woken early by a close from the phone or stop(). True if the phone still wants the mic.
bool EvoMic::pauseWhileWanted(unsigned ms) {
    const struct timespec until = monotonicDeadline(ms);
    pthread_mutex_lock(&mu_);
    int waited = 0;
    while (want_ && !quit_ && waited != ETIMEDOUT) {
        waited = pthread_cond_timedwait(&cv_, &mu_, &until);
    }
    const bool keep = want_ && !quit_;
    pthread_mutex_unlock(&mu_);
    return keep;
}

// Waits for a newer open request than `seen`, a close or stop(): only a new request opens the microphone again.
void EvoMic::restUntilAskedAgain(unsigned seen) {
    pthread_mutex_lock(&mu_);
    while (!quit_ && want_ && asks_ == seen) {
        pthread_cond_wait(&cv_, &mu_);
    }
    pthread_mutex_unlock(&mu_);
}

void* EvoMic::openCapture() {
    void* pcm = nullptr;
    int err = open_(&pcm, kPcm, kStreamCapture, kOpenNonBlocking);
    if (err >= 0) {
        err = setParams_(pcm, kFormatS16LE, kAccessRwInterleaved, 1, kRate, 1, 100000);
    }
    if (err < 0) {
        ELOG("Mic", "cannot open %s: %s", kPcm, strerror_(err));
        if (pcm) {
            close_(pcm);
        }
        return nullptr;
    }
    return pcm;
}

// Reads until the phone closes the mic or stop() (true), or until the capture fails (false): an error the stream
// cannot recover from, or no frame for kSilenceMs.
bool EvoMic::captureUntilClosed(void* pcm, unsigned long& frames, unsigned& errors) {
    int16_t buf[kFrames];
    uint32_t lastFrameMs = monoMs();
    while (wanted()) {
        // Read first: the first read starts the capture, and a wait on a stream not started yet would only time out.
        long n = readi_(pcm, buf, kFrames);
        if (n > 0) {
            const unsigned long got = static_cast<unsigned long>(n) > kFrames ? kFrames : static_cast<unsigned long>(n);
            frames += got;
            lastFrameMs = monoMs();
            if (cb_) {
                cb_(reinterpret_cast<const uint8_t*>(buf), static_cast<size_t>(got) * 2, user_);
            }
            continue;
        }
        if (monoMs() - lastFrameMs >= kSilenceMs) {
            ELOG("Mic", "no sound for %u ms: capture failed", static_cast<unsigned>(kSilenceMs));
            return false;
        }
        if (n == 0 || n == -EAGAIN) {
            const int ready = wait_(pcm, kWaitSliceMs);
            if (ready >= 0) {
                continue;  // a period is there, or the slice is over: look at the phone's request again
            }
            n = ready;  // an overrun or a suspend, reported by the wait
        }
        if (++errors <= 5) {
            ELOG("Mic", "read: %s", strerror_(static_cast<int>(n)));
        }
        if (recover_(pcm, static_cast<int>(n), 1) < 0) {
            return false;
        }
    }
    return true;
}

// One request of the phone, until it closes the mic or stop(). A failed capture is reopened after kReopenPauseMs;
// after kSilentFailuresBeforeRest failures in a row without a single frame, nothing more until the next request.
void EvoMic::listenMic1() {
    unsigned silentFailures = 0;
    for (;;) {
        pthread_mutex_lock(&mu_);
        const unsigned seen = asks_;
        pthread_mutex_unlock(&mu_);
        void* pcm = openCapture();
        if (!pcm) {
            restUntilAskedAgain(seen);  // an open that fails is not retried until the phone asks again
            return;
        }
        ELOG("Mic", "open for the phone (%s)", kPcm);
        unsigned long frames = 0;
        unsigned errors = 0;
        const bool closed = captureUntilClosed(pcm, frames, errors);
        close_(pcm);
        ELOG("Mic", "closed (%lu ms captured, %u error(s))", frames / 16, errors);
        if (closed) {
            return;
        }
        silentFailures = frames ? 0 : silentFailures + 1;
        if (silentFailures >= kSilentFailuresBeforeRest) {
            ELOG("Mic", "%u captures in a row without sound: microphone left until the phone asks again",
                 silentFailures);
            restUntilAskedAgain(seen);
            return;
        }
        if (!pauseWhileWanted(kReopenPauseMs)) {
            return;
        }
    }
}

// One request of the phone: the car's processed microphone first when it is on, mic1 otherwise or for what is left.
void EvoMic::listen() {
    if (!car_) {
        listenMic1();
        return;
    }
    const Processed p = listenProcessed();
    const uint32_t from = monoMs();
    bool keep = !p.closed;
    while (keep && car_->givingBack() && monoMs() - from < kGiveBackWaitMs) {
        keep = pauseWhileWanted(kAnswerPollMs);
    }
    if (keep) {
        listenMic1();
    }
    if (p.used && p.closed) {
        char sound[40] = "closed before any sound";
        if (p.heard) {
            snprintf(sound, sizeof(sound), "first sound after %u ms", static_cast<unsigned>(p.soundMs));
        }
        ELOG("Mic",
             "request: %s, the car's processed microphone (micin answered in %u ms, %s; %lu ms captured, %u error(s))",
             carmic::kProcessedPcm, static_cast<unsigned>(p.answerMs), sound, p.frames / 16, p.errors);
    } else if (p.used) {
        ELOG("Mic", "request: %s for %lu ms, then %s: %s", carmic::kProcessedPcm, p.frames / 16, kPcm, p.why);
    } else if (p.closed) {
        ELOG("Mic", "request: closed while the car's processed microphone was asked for");
    } else {
        ELOG("Mic", "request: %s, not the car's processed microphone: %s%s%s", kPcm, p.why, p.err ? ", " : "",
             p.err ? strerror_(p.err) : "");
    }
}

void* EvoMic::openProcessed(int& err) {
    void* pcm = nullptr;
    err = open_(&pcm, carmic::kProcessedPcm, kStreamCapture, kOpenNonBlocking);
    if (err >= 0) {
        err = setParams_(pcm, kFormatS16LE, kAccessRwInterleaved, 1, kRate, 1, 100000);
    }
    if (err < 0) {
        if (pcm) {
            close_(pcm);
        }
        return nullptr;
    }
    err = 0;
    return pcm;
}

// The car's processed microphone for this request, until the phone closes it (closed) or it must give way to mic1.
EvoMic::Processed EvoMic::listenProcessed() {
    Processed p;
    memset(&p, 0, sizeof(p));
    const char* why = nullptr;
    if (!car_->mayAsk(why)) {
        p.why = why;
        return p;
    }
    // CARPLAY and BMW's other users of micin's VoIP scenarios hold the loopback's capture while they use them: then
    // nothing is asked, and our stop can never end their scenario.
    void* probe = openProcessed(p.err);
    if (!probe) {
        p.why = kLoopbackBusy;
        return p;
    }
    close_(probe);
    const uint32_t askedAt = monoMs();
    car_->ask(askedAt);
    for (;;) {
        const carmic::Answer a = car_->answer(why);
        if (a == carmic::kGranted) {
            break;
        }
        if (a == carmic::kRefused || monoMs() - askedAt >= kCarGiveUpMs) {
            p.why = a == carmic::kRefused ? why : kNoReader;
            car_->release(nullptr, monoMs());
            return p;
        }
        if (!pauseWhileWanted(kAnswerPollMs)) {
            p.closed = true;
            car_->release(nullptr, monoMs());
            return p;
        }
    }
    p.answerMs = monoMs() - askedAt;
    void* pcm = openProcessed(p.err);
    if (!pcm) {
        p.why = kNoOpenRun;
        car_->release(kNoOpenRun, monoMs());
        return p;
    }
    p.used = true;
    const char* failure = nullptr;
    p.closed = captureProcessed(pcm, p, failure);
    close_(pcm);
    car_->release(failure, monoMs());
    return p;
}

// Reads proxy_voip_in until the phone closes the microphone or stop() (true), or until it must give way to mic1
// (false, why in p): no non-zero sample within kProcessedProbeMs (failure: kept off until Android Auto restarts), no
// frame for kSilenceMs after that, an error it cannot recover from, or the scenario taken back by a call.
bool EvoMic::captureProcessed(void* pcm, Processed& p, const char*& failure) {
    int16_t buf[kFrames];
    const uint32_t openedAt = monoMs();
    uint32_t lastFrameMs = openedAt;
    bool heard = false;
    const char* why = nullptr;
    while (wanted()) {
        if (car_->lost(why)) {
            p.why = why;
            return false;
        }
        long n = readi_(pcm, buf, kFrames);
        const uint32_t now = monoMs();
        const unsigned long got = n <= 0                                    ? 0
                                  : static_cast<unsigned long>(n) > kFrames ? kFrames
                                                                            : static_cast<unsigned long>(n);
        for (unsigned long i = 0; !heard && i < got; ++i) {
            if (buf[i] != 0) {
                heard = p.heard = true;
                p.soundMs = now - openedAt;
            }
        }
        if (!heard && now - openedAt >= kProcessedProbeMs) {
            p.why = failure = kNoSoundRun;
            return false;
        }
        if (got) {
            p.frames += got;
            lastFrameMs = now;
            if (cb_) {
                cb_(reinterpret_cast<const uint8_t*>(buf), static_cast<size_t>(got) * 2, user_);
            }
            continue;
        }
        if (now - lastFrameMs >= kSilenceMs) {
            p.why = kStalled;
            return false;
        }
        if (n == 0 || n == -EAGAIN) {
            const int ready = wait_(pcm, kWaitSliceMs);
            if (ready >= 0) {
                continue;
            }
            n = ready;
        }
        ++p.errors;
        if (recover_(pcm, static_cast<int>(n), 1) < 0) {
            p.why = kBroken;
            return false;
        }
    }
    return true;
}

void EvoMic::loop() {
    if (car_) {
        // No one on the loopback when the service starts: a scenario of ours an earlier run left open may be stopped.
        int err = 0;
        void* probe = openProcessed(err);
        if (probe) {
            close_(probe);
            car_->leftoverCheck();
        }
    }
    for (;;) {
        pthread_mutex_lock(&mu_);
        while (!quit_ && !want_) {
            pthread_cond_wait(&cv_, &mu_);
        }
        const bool quit = quit_;
        pthread_mutex_unlock(&mu_);
        if (quit) {
            return;
        }
        listen();
    }
}

}  // namespace evo
