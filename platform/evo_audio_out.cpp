// Copyright (c) 2026 Jiraiya43
// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// One car sound output for sound through Android Auto, on a thread of its own (see evo_audio_out.hpp).
#include "evo_audio_out.hpp"

#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <sched.h>
#include <stdio.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>

#include <cstring>
#include <vector>

#include "evo_log.hpp"

namespace evo {

namespace {
const int kStreamPlayback = 0;          // SND_PCM_STREAM_PLAYBACK
const int kOpenNonBlocking = 1;         // SND_PCM_NONBLOCK: a write never waits for room that may not come
const int kFormatS16LE = 2;             // SND_PCM_FORMAT_S16_LE
const int kAccessRwInterleaved = 3;     // SND_PCM_ACCESS_RW_INTERLEAVED
const unsigned kLatencyUs = 200000;     // what the car's ALSA keeps ahead of the DSP
const int kWaitSliceMs = 100;           // the longest the thread sleeps with nothing to write
const size_t kCutsSeen = 40;            // trial: stories kept until they are taken
const int kRoomWaitMs = 15;             // the longest a write waits for room (see evo_audio_out.hpp)
const unsigned kChunkMs = 20;           // written at a time
const uint32_t kReopenPauseMs = 500;    // after an open that failed
const uint32_t kRecoverPauseMs = 1000;  // after a write the output could not recover from

struct timespec monotonicIn(unsigned ms) {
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

template <typename T>
bool loadSymbol(void* lib, const char* name, T& out) {
    void* p = dlsym(lib, name);
    memcpy(&out, &p, sizeof(p));
    return p != nullptr;
}

// This thread moved to another of the groups the car shares its processors between (its "tasks" file). Where there is
// no such group, or it refuses, the thread stays where it is.
void joinGroup(const char* tasks) {
    const int fd = open(tasks, O_WRONLY | O_CLOEXEC);
    if (fd < 0) {
        return;
    }
    char thread[16];
    const int n = snprintf(thread, sizeof(thread), "%ld", static_cast<long>(syscall(SYS_gettid)));
    const ssize_t written = write(fd, thread, static_cast<size_t>(n));
    (void)written;
    close(fd);
}
}  // namespace

EvoAudioOut::EvoAudioOut(const char* pcm, unsigned maxMs, bool prompts, unsigned gatherMs)
    : name_(pcm),
      maxMs_(maxMs),
      prompts_(prompts),
      gatherMs_(gatherMs),
      roomPushes_(0),
      roomMs_(0),
      lib_(nullptr),
      started_(false),
      quit_(false),
      silenceQueued_(0),
      freshOpen_(false),
      timedSilenceMs_(0),
      timedSilences_(0),
      timedDroppedMs_(0),
      timedDrops_(0),
      rate_(48000),
      channels_(2),
      allowed_(false),
      formatChanged_(false),
      failingSince_(0),
      played_(0),
      given_(0),
      largestPush_(0),
      cuts_(0),
      opened_(false),
      opening_(false),
      lastWriteMs_(0),
      alsaBytes_(0),
      alsaAtMs_(0),
      restBytes_(0),
      bufferFrames_(0),
      periodFrames_(0),
      writer_(0),
      longestAsked_(false),
      longestIn_(false),
      openRate_(48000),
      pcm_(nullptr),
      gathering_(true),
      realTimeWanted_(false),
      priority_(kPriorityNormal),
      spinTurns_(0),
      spinSince_(0),
      gatherFrom_(0),
      retryAt_(0),
      open_(nullptr),
      setParams_(nullptr),
      writei_(nullptr),
      wait_(nullptr),
      recover_(nullptr),
      close_(nullptr),
      start_(nullptr),
      delay_(nullptr),
      getParams_(nullptr) {
    cutsSeen_.reserve(kCutsSeen);
    pthread_mutexattr_t lending;
    pthread_mutexattr_init(&lending);
    if (pthread_mutexattr_setprotocol(&lending, PTHREAD_PRIO_INHERIT) != 0 || pthread_mutex_init(&mu_, &lending) != 0) {
        pthread_mutex_init(&mu_, nullptr);  // the system has no such mutex
    }
    pthread_mutexattr_destroy(&lending);
    pthread_condattr_t attr;
    pthread_condattr_init(&attr);
    pthread_condattr_setclock(&attr, CLOCK_MONOTONIC);  // the unit's wall clock can jump by hours
    pthread_cond_init(&cv_, &attr);
    pthread_condattr_destroy(&attr);
}

EvoAudioOut::~EvoAudioOut() {
    stop();
    if (lib_) {
        dlclose(lib_);
    }
    pthread_cond_destroy(&cv_);
    pthread_mutex_destroy(&mu_);
}

bool EvoAudioOut::load() {
    lib_ = dlopen("libasound.so.2", RTLD_NOW | RTLD_LOCAL);
    if (!lib_) {
        return false;
    }
    const bool ok = loadSymbol(lib_, "snd_pcm_open", open_) && loadSymbol(lib_, "snd_pcm_set_params", setParams_) &&
                    loadSymbol(lib_, "snd_pcm_writei", writei_) && loadSymbol(lib_, "snd_pcm_wait", wait_) &&
                    loadSymbol(lib_, "snd_pcm_recover", recover_) && loadSymbol(lib_, "snd_pcm_close", close_);
    if (!ok) {
        dlclose(lib_);
        lib_ = nullptr;
    } else {
        loadSymbol(lib_, "snd_pcm_start", start_);  // without it, a short tail waits for the next sound
        loadSymbol(lib_, "snd_pcm_delay", delay_);  // without it, what ALSA holds is reckoned from the writes
        loadSymbol(lib_, "snd_pcm_get_params", getParams_);
    }
    return ok;
}

bool EvoAudioOut::start() {
    if (started_) {
        return true;
    }
    if (!lib_ && !load()) {
        return false;
    }
    quit_ = false;
    if (pthread_create(&thread_, nullptr, threadStub, this) != 0) {
        return false;
    }
    started_ = true;
    return true;
}

void EvoAudioOut::stop() {
    if (!started_) {
        return;
    }
    pthread_mutex_lock(&mu_);
    quit_ = true;
    pthread_cond_signal(&cv_);
    pthread_mutex_unlock(&mu_);
    pthread_join(thread_, nullptr);
    started_ = false;
}

void EvoAudioOut::format(unsigned rate, unsigned channels) {
    if (!rate || !channels) {
        return;
    }
    pthread_mutex_lock(&mu_);
    if (rate != rate_ || channels != channels_) {
        rate_ = rate;
        channels_ = channels;
        formatChanged_ = true;
        queue_.clear();  // sound of the old format would play at the wrong speed
        arrivals_.clear();
        silenceQueued_ = 0;
        pthread_cond_signal(&cv_);
    }
    pthread_mutex_unlock(&mu_);
}

void EvoAudioOut::device(const char* pcm) {
    if (!pcm) {
        return;
    }
    pthread_mutex_lock(&mu_);
    if (strcmp(pcm, name_) != 0) {
        name_ = pcm;
        formatChanged_ = true;  // the same sound, on the other output
        pthread_cond_signal(&cv_);
    }
    pthread_mutex_unlock(&mu_);
}

const char* EvoAudioOut::device() {
    pthread_mutex_lock(&mu_);
    const char* name = name_;
    pthread_mutex_unlock(&mu_);
    return name;
}

size_t EvoAudioOut::limitBytes() const {
    const size_t perSecond = static_cast<size_t>(rate_) * channels_ * 2;
    const size_t limit = perSecond * maxMs_ / 1000;
    const size_t room = perSecond * roomMs_ / 1000 + largestPush_ * roomPushes_;
    return room > limit ? room : limit;
}

size_t EvoAudioOut::gatherBytes() const {
    return static_cast<size_t>(rate_) * channels_ * 2 * gatherMs_ / 1000;
}

void EvoAudioOut::push(const uint8_t* pcm, size_t len) {
    if (!pcm || !len) {
        return;
    }
    const uint32_t now = monoMs();
    pthread_mutex_lock(&mu_);
    append(pcm, len, now, 0);
    pthread_cond_signal(&cv_);
    pthread_mutex_unlock(&mu_);
}

void EvoAudioOut::append(const uint8_t* pcm, size_t len, uint32_t now, size_t silence) {
    given_ += static_cast<uint32_t>(len);
    largestPush_ = len > largestPush_ ? len : largestPush_;
    const size_t frame = channels_ * 2;
    len -= len % frame;  // whole frames only: a cut one would swap the channels of what follows
    silence -= silence % frame;
    if (silence) {
        queue_.append(silence, static_cast<uint8_t>(0));
        const Piece quiet = {silence, now, true};
        arrivals_.append(&quiet, 1);
        silenceQueued_ += silence;
    }
    queue_.append(pcm, len);
    const Piece piece = {len, now, false};
    arrivals_.append(&piece, 1);
    const size_t limit = limitBytes();
    if (queue_.size() > limit) {
        size_t drop = queue_.size() - limit;
        drop += (frame - drop % frame) % frame;
        dropFront(drop > queue_.size() ? queue_.size() : drop);
    }
}

int EvoAudioOut::pushAt(const uint8_t* pcm, size_t len, uint32_t playAtMs, int toleranceMs, bool dropLate,
                        bool& corrected) {
    corrected = false;
    if (!pcm || !len) {
        return kNoTime;
    }
    const uint32_t now = monoMs();
    pthread_mutex_lock(&mu_);
    const uint64_t perSecond = static_cast<uint64_t>(rate_) * channels_ * 2;
    if (!perSecond) {
        append(pcm, len, now, 0);
        pthread_cond_signal(&cv_);
        pthread_mutex_unlock(&mu_);
        return kNoTime;
    }
    // When this sound's first frame would be heard: after all that is ahead of it, here and in ALSA once open.
    const size_t waiting = opened_ ? aheadBytes(now) : queue_.size();
    const uint32_t aheadMs = static_cast<uint32_t>(static_cast<uint64_t>(waiting) * 1000 / perSecond);
    const int late = static_cast<int32_t>(now + aheadMs - playAtMs);
    int tolerance = toleranceMs;
    if (opened_ && freshOpen_) {
        tolerance = 0;  // what waited was reckoned from its pushes, the output started later
        dropLate = true;
        freshOpen_ = false;
    }
    size_t silence = 0;
    if (late < -tolerance) {
        corrected = true;
        silence = static_cast<size_t>(static_cast<uint64_t>(-static_cast<int64_t>(late)) * perSecond / 1000);
        timedSilenceMs_ += static_cast<unsigned>(-late);
        ++timedSilences_;
    }
    append(pcm, len, now, silence);
    if (late > tolerance && opened_ && dropLate) {
        const size_t frame = channels_ * 2;
        size_t drop = static_cast<size_t>(static_cast<uint64_t>(late) * perSecond / 1000);
        drop = drop < queue_.size() ? drop : queue_.size();
        drop -= drop % frame;
        dropFront(drop);
        corrected = true;
        timedDroppedMs_ += static_cast<unsigned>(static_cast<uint64_t>(drop) * 1000 / perSecond);
        ++timedDrops_;
    }
    const bool known = opened_;
    pthread_cond_signal(&cv_);
    pthread_mutex_unlock(&mu_);
    return known ? late : kNoTime;  // before the opening, when it is heard is not known yet
}

void EvoAudioOut::takeTimed(unsigned& silenceMs, unsigned& silences, unsigned& droppedMs, unsigned& drops) {
    pthread_mutex_lock(&mu_);
    silenceMs = timedSilenceMs_;
    silences = timedSilences_;
    droppedMs = timedDroppedMs_;
    drops = timedDrops_;
    timedSilenceMs_ = timedSilences_ = timedDroppedMs_ = timedDrops_ = 0;
    pthread_mutex_unlock(&mu_);
}

unsigned EvoAudioOut::aheadMs(uint32_t nowMs) {
    pthread_mutex_lock(&mu_);
    const size_t perMs = static_cast<size_t>(rate_) * channels_ * 2 / 1000;
    const unsigned ms = opened_ && perMs ? static_cast<unsigned>(aheadBytes(nowMs) / perMs) : 0;
    pthread_mutex_unlock(&mu_);
    return ms;
}

void EvoAudioOut::clear() {
    pthread_mutex_lock(&mu_);
    queue_.clear();
    arrivals_.clear();
    silenceQueued_ = 0;
    pthread_mutex_unlock(&mu_);
}

void EvoAudioOut::dropFront(size_t bytes) {
    queue_.drop(bytes);
    while (bytes && !arrivals_.empty()) {
        Piece& front = arrivals_.front();
        const size_t part = front.bytes < bytes ? front.bytes : bytes;
        front.bytes -= part;
        bytes -= part;
        if (front.silence) {
            silenceQueued_ -= part;
        }
        if (!front.bytes) {
            arrivals_.drop(1);
        }
    }
}

void EvoAudioOut::gather(unsigned ms) {
    pthread_mutex_lock(&mu_);
    gatherMs_ = ms;
    pthread_cond_signal(&cv_);
    pthread_mutex_unlock(&mu_);
}

void EvoAudioOut::dropOld(uint32_t nowMs) {
    while (!arrivals_.empty() && nowMs - arrivals_.front().atMs > kPromptMaxAgeMs) {
        dropFront(arrivals_.front().bytes);
    }
}

// What waits here, what of the chunk in hand is not written, and what ALSA held after the last write less what it
// played since.
size_t EvoAudioOut::aheadBytes(uint32_t nowMs) const {
    const size_t perMs = static_cast<size_t>(rate_) * channels_ * 2 / 1000;
    const int32_t sinceMs = static_cast<int32_t>(nowMs - alsaAtMs_);  // a write after `now` (another thread): 0
    const size_t playedSince = sinceMs > 0 ? static_cast<size_t>(sinceMs) * perMs : 0;
    const size_t alsa = alsaBytes_ > playedSince ? alsaBytes_ - playedSince : 0;
    return queue_.size() + restBytes_ + alsa;
}

void EvoAudioOut::allow(bool on) {
    pthread_mutex_lock(&mu_);
    if (allowed_ != on) {
        allowed_ = on;
        failingSince_ = 0;
        if (!on) {
            queue_.clear();  // the route went: what waited is no longer the sound of now
            arrivals_.clear();
            silenceQueued_ = 0;
        }
        pthread_cond_signal(&cv_);
    }
    pthread_mutex_unlock(&mu_);
}

bool EvoAudioOut::failing(uint32_t nowMs) {
    pthread_mutex_lock(&mu_);
    const bool failed = allowed_ && failingSince_ && nowMs - failingSince_ >= kOpenFailMs;
    pthread_mutex_unlock(&mu_);
    return failed;
}

bool EvoAudioOut::isOpen() {
    pthread_mutex_lock(&mu_);
    const bool open = opened_;
    pthread_mutex_unlock(&mu_);
    return open;
}

bool EvoAudioOut::inUse() {
    pthread_mutex_lock(&mu_);
    const bool held = opened_ || opening_;
    pthread_mutex_unlock(&mu_);
    return held;
}

bool EvoAudioOut::busy(uint32_t nowMs) {
    pthread_mutex_lock(&mu_);
    bool waiting = !queue_.empty();
    if (waiting && prompts_ && !arrivals_.empty()) {
        waiting = nowMs - arrivals_.back().atMs <= kPromptMaxAgeMs;  // too old to be played: keeps nothing
    }
    const bool b = waiting || (opened_ && nowMs - lastWriteMs_ < kPlayingAfterWriteMs);
    pthread_mutex_unlock(&mu_);
    return b;
}

void EvoAudioOut::counts(uint32_t& given, uint32_t& taken, uint32_t& perSecond) {
    pthread_mutex_lock(&mu_);
    given = given_;
    // What is not waiting any more: the phone's own sound, not the silence put in.
    taken = given_ - static_cast<uint32_t>(queue_.size() - silenceQueued_);
    perSecond = rate_ * channels_ * 2;
    pthread_mutex_unlock(&mu_);
}

unsigned long long EvoAudioOut::played() {
    pthread_mutex_lock(&mu_);
    const unsigned long long n = played_;
    pthread_mutex_unlock(&mu_);
    return n;
}

unsigned EvoAudioOut::takeCuts() {
    pthread_mutex_lock(&mu_);
    const unsigned n = cuts_;
    cuts_ = 0;
    pthread_mutex_unlock(&mu_);
    return n;
}

bool EvoAudioOut::takeCut(CutTrace::Cut& out) {
    pthread_mutex_lock(&mu_);
    const bool any = !cutsSeen_.empty();
    if (any) {
        out = cutsSeen_.front();
        cutsSeen_.erase(cutsSeen_.begin());
    }
    pthread_mutex_unlock(&mu_);
    return any;
}

void EvoAudioOut::made(unsigned long& bufferFrames, unsigned long& periodFrames, long& writer) {
    pthread_mutex_lock(&mu_);
    bufferFrames = bufferFrames_;
    periodFrames = periodFrames_;
    writer = writer_;
    pthread_mutex_unlock(&mu_);
}

bool EvoAudioOut::takeLongest(CutTrace::Longest& out) {
    pthread_mutex_lock(&mu_);
    const bool in = longestIn_;
    if (in) {
        out = longest_;
        longestIn_ = false;
    } else {
        longestAsked_ = true;
    }
    pthread_mutex_unlock(&mu_);
    return in;
}

int EvoAudioOut::priority() {
    pthread_mutex_lock(&mu_);
    const int p = priority_;
    pthread_mutex_unlock(&mu_);
    return p;
}

void* EvoAudioOut::threadStub(void* arg) {
    static_cast<EvoAudioOut*>(arg)->loop();
    return nullptr;
}

void* EvoAudioOut::openOutput(const char* name, unsigned rate, unsigned channels) {
    void* pcm = nullptr;
    int err = open_(&pcm, name, kStreamPlayback, kOpenNonBlocking);
    if (err >= 0) {
        err = setParams_(pcm, kFormatS16LE, kAccessRwInterleaved, channels, rate, 1, kLatencyUs);
    }
    if (err < 0) {
        if (pcm) {
            close_(pcm);
        }
        return nullptr;
    }
    return pcm;
}

void EvoAudioOut::closeOutput() {
    if (pcm_) {
        close_(pcm_);  // non-blocking: what ALSA still holds is dropped, the output is free at once
        pcm_ = nullptr;
        pthread_mutex_lock(&mu_);
        opened_ = false;
        alsaBytes_ = 0;  // nothing ahead in an output that is closed
        restBytes_ = 0;
        pthread_mutex_unlock(&mu_);
    }
}

void EvoAudioOut::loop() {
    std::vector<uint8_t> chunk;
    size_t chunkAt = 0;  // what of chunk is written
    unsigned frameBytes = 4;
    for (;;) {
        const uint64_t lockFrom = CutTrace::us();
        pthread_mutex_lock(&mu_);
        trace_.locked(lockFrom);
        // Something to do: quit, close an output that may no longer play or has been given nothing for a while, or
        // play what waits.
        bool idle = false;
        for (;;) {
            const bool play = allowed_ && (!queue_.empty() || chunkAt < chunk.size());
            idle = pcm_ && !play && monoMs() - lastWriteMs_ >= kIdleCloseMs;
            const bool close = pcm_ && (!allowed_ || formatChanged_ || idle);
            if (quit_ || close || play) {
                break;
            }
            const struct timespec until = monotonicIn(kWaitSliceMs);
            const uint64_t from = CutTrace::us();
            pthread_cond_timedwait(&cv_, &mu_, &until);
            trace_.empty(from);
        }
        if (quit_) {
            pthread_mutex_unlock(&mu_);
            closeOutput();
            return;
        }
        if (pcm_ && (!allowed_ || formatChanged_ || idle)) {
            pthread_mutex_unlock(&mu_);  // opened again, at the new format, if it may still play
            closeOutput();
            chunk.clear();
            chunkAt = 0;
            continue;
        }
        if (!pcm_) {
            const uint32_t now = monoMs();
            if (retryAt_ && static_cast<int32_t>(now - retryAt_) < 0) {
                const struct timespec until = monotonicIn(kWaitSliceMs);
                pthread_cond_timedwait(&cv_, &mu_, &until);
                pthread_mutex_unlock(&mu_);
                continue;
            }
            const unsigned rate = rate_, channels = channels_;
            const char* const name = name_;
            formatChanged_ = false;
            opening_ = true;
            pthread_mutex_unlock(&mu_);
            void* pcm = openOutput(name, rate, channels);
            if (pcm) {
                askPriority();
            }
            pthread_mutex_lock(&mu_);
            opening_ = false;
            if (!pcm) {
                retryAt_ = now + kReopenPauseMs;
                if (!failingSince_) {
                    failingSince_ = now ? now : 1;
                }
            } else {
                retryAt_ = 0;
                failingSince_ = 0;
                opened_ = true;
                openRate_ = rate;
                trace_.opened();
                writer_ = static_cast<long>(syscall(SYS_gettid));
                bufferFrames_ = periodFrames_ = 0;
                if (getParams_ && getParams_(pcm, &bufferFrames_, &periodFrames_) < 0) {
                    bufferFrames_ = periodFrames_ = 0;
                }
                freshOpen_ = true;
                lastWriteMs_ = monoMs();
                alsaBytes_ = 0;
                alsaAtMs_ = lastWriteMs_;
                restBytes_ = 0;
                pcm_ = pcm;
                if (prompts_) {
                    dropOld(lastWriteMs_);  // a prompt that waited too long for its route is not played late
                }
                gathering_ = true;
                gatherFrom_ = 0;
                frameBytes = channels * 2;
                chunk.clear();
                chunkAt = 0;
            }
            pthread_mutex_unlock(&mu_);
            continue;
        }
        if (chunkAt >= chunk.size()) {
            if (gathering_ && queue_.size() < gatherBytes()) {
                // Gathered for gatherMs_ at most: the end of a prompt plays even when less follows.
                const uint32_t now = monoMs();
                gatherFrom_ = gatherFrom_ ? gatherFrom_ : (now ? now : 1);
                if (now - gatherFrom_ < gatherMs_) {
                    const struct timespec until = monotonicIn(kChunkMs);
                    pthread_cond_timedwait(&cv_, &mu_, &until);
                    pthread_mutex_unlock(&mu_);
                    continue;
                }
            }
            gathering_ = false;
            gatherFrom_ = 0;
            if (queue_.empty()) {
                // A prompt gathers again before playing on. The music does not: ALSA still holds sound, which waiting
                // here for a whole gather would run dry.
                gathering_ = prompts_;
                pthread_mutex_unlock(&mu_);
                continue;
            }
            size_t take = static_cast<size_t>(rate_) * channels_ * 2 * kChunkMs / 1000;
            take = take < queue_.size() ? take : queue_.size();
            take -= take % frameBytes;
            chunk.resize(take);
            queue_.copy(chunk.data(), take);
            dropFront(take);
            chunkAt = 0;
            restBytes_ = chunk.size();
        }
        pthread_mutex_unlock(&mu_);
        if (chunk.empty()) {
            continue;
        }
        const unsigned long frames = (chunk.size() - chunkAt) / frameBytes;
        const uint64_t writeFrom = CutTrace::us();
        long n = writei_(pcm_, &chunk[chunkAt], frames);
        trace_.called(writeFrom);
        if (n > 0) {
            spinTurns_ = 0;
            chunkAt += static_cast<size_t>(n) * frameBytes;
            long held = 0;  // frames ALSA holds now; without snd_pcm_delay, what was written counts as held
            const bool measured = delay_ && delay_(pcm_, &held) == 0 && held >= 0;
            CutTrace::Cut story;
            const bool told = trace_.wrote(static_cast<unsigned>(measured ? held * 1000 / openRate_ : 0), story);
            const uint64_t againFrom = CutTrace::us();
            pthread_mutex_lock(&mu_);
            trace_.locked(againFrom);
            if (told && cutsSeen_.size() < kCutsSeen) {
                cutsSeen_.push_back(story);
            }
            if (longestAsked_) {
                longestAsked_ = false;
                longestIn_ = true;
                longest_ = trace_.takeLongest();
            }
            played_ += static_cast<unsigned long long>(n) * frameBytes;
            lastWriteMs_ = monoMs();
            alsaBytes_ =
                measured ? static_cast<size_t>(held) * frameBytes
                         : aheadBytes(lastWriteMs_) - queue_.size() - restBytes_ + static_cast<size_t>(n) * frameBytes;
            alsaAtMs_ = lastWriteMs_;
            restBytes_ = chunk.size() - chunkAt;
            const bool dry = chunkAt >= chunk.size() && queue_.empty();
            pthread_mutex_unlock(&mu_);
            if (dry && prompts_ && start_) {
                start_(pcm_);  // a prompt's end: what ALSA holds plays even below its start threshold
            }
            continue;
        }
        if (n == 0 || n == -EAGAIN) {
            const uint64_t waitFrom = CutTrace::us();
            const int ready = wait_(pcm_, kRoomWaitMs);
            trace_.waited(waitFrom, ready);
            if (ready >= 0) {
                spinGuard();
                continue;  // room, or the slice is over: look at allow() and stop() again
            }
            n = ready;  // an underrun or a suspend, reported by the wait
        }
        if (n == -EPIPE) {
            pthread_mutex_lock(&mu_);
            ++cuts_;  // ALSA ran dry, and here is more sound: it was cut
            const size_t perMs = static_cast<size_t>(rate_) * channels_ * 2 / 1000;
            const size_t here = perMs ? (queue_.size() + chunk.size() - chunkAt) / perMs : 0;
            alsaBytes_ = 0;
            alsaAtMs_ = monoMs();
            pthread_mutex_unlock(&mu_);
            trace_.dry(static_cast<unsigned>(here));
            askPriority();  // in case the system took it back
        }
        if (recover_(pcm_, static_cast<int>(n), 1) < 0) {
            closeOutput();
            chunk.clear();
            chunkAt = 0;
            pthread_mutex_lock(&mu_);
            retryAt_ = monoMs() + kRecoverPauseMs;
            pthread_mutex_unlock(&mu_);
        } else {
            // ALSA starts again from nothing: as at the opening, the sound is gathered first (after the chunk in hand).
            gathering_ = true;
            gatherFrom_ = 0;
        }
    }
}

// The writing thread's group and priority, when the output wants them: until the system refuses the priority or the
// thread gives it up (spinGuard), and only when the thread doesn't have it.
void EvoAudioOut::askPriority() {
    if (!realTimeWanted_ || priority() < kPriorityNormal || sched_getscheduler(0) == SCHED_RR) {
        return;
    }
    joinGroup(group_.c_str());  // first: the priority is refused in a group without real-time running
    struct sched_param param;
    memset(&param, 0, sizeof(param));
    param.sched_priority = kRealTimePriority;
    const bool refused = pthread_setschedparam(pthread_self(), SCHED_RR, &param) != 0;
    pthread_mutex_lock(&mu_);
    priority_ = refused ? kPriorityRefused : kPriorityRealTime;
    pthread_mutex_unlock(&mu_);
}

// A turn of the loop that wrote nothing. kSpinTurns of them within kSpinMs: the thread turns without sleeping (a wait
// that says "room" while the write takes nothing); at a real-time priority that would starve every other thread, so
// the priority is given up for good, and each such turn sleeps a millisecond.
void EvoAudioOut::spinGuard() {
    const uint32_t now = monoMs();
    if (!spinTurns_ || now - spinSince_ > kSpinMs) {
        spinSince_ = now;
        spinTurns_ = 0;
    }
    if (++spinTurns_ < kSpinTurns) {
        return;
    }
    pthread_mutex_lock(&mu_);
    const bool was = priority_ == kPriorityRealTime;
    if (was) {
        priority_ = kPriorityGivenUp;
    }
    pthread_mutex_unlock(&mu_);
    if (was) {
        struct sched_param param;
        memset(&param, 0, sizeof(param));
        pthread_setschedparam(pthread_self(), SCHED_OTHER, &param);
    }
    usleep(1000);
}

}  // namespace evo
