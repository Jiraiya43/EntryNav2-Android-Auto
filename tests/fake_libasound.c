// Copyright (c) 2026 Jiraiya43
// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
/* PC-only stand-in for the HU's libasound.so.2: the calls platform/evo_mic.cpp makes, on a microphone the test
 * chooses with fake_mic_behave(), makes busy for a number of opens with fake_mic_busy() and as loud as
 * fake_mic_loud() says (tests/test_evo_mic.cpp),
 * and those of platform/evo_audio_out.cpp, on outputs that
 * take every frame but play only once started, as ALSA after snd_pcm_set_params (a whole buffer, 200 ms, written or
 * snd_pcm_start), refuse to open as many times as fake_play_refuse() says, or report one underrun
 * (tests/test_car_audio.cpp); with counters each test reads back. An output made real-time (fake_play_realtime) plays
 * on the clock instead: its buffer (200 ms, or what fake_play_buffer() says, as the car's 46) drains at its rate once
 * started, a write takes only what fits, and one that comes after the buffer ran dry is an underrun; its waits for room
 * may be made to end at their timeout only (fake_play_deaf), as when the timer that wakes them loses a tick. Built with
 * the soname libasound.so.2: once the test has loaded it, the dlopen("libasound.so.2") of the code under test gets this
 * library, never the PC's own. */
#define _POSIX_C_SOURCE 200809L
#include <errno.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

enum { kSound = 0, kSilent = 1, kBroken = 2 };
enum { kNonBlocking = 1, kFramesPerMs = 16, kPeriodFrames = 320 };
enum { kPlayback = 0, kOutputs = 32 };

struct fake_pcm {
    int mode;
    int started;
    long long startMs;
    long long consumed;
    int output; /* playback: its slot in g_outputs, -1 for a capture */
    unsigned channels;
    unsigned rate;
    int running;         /* playback: started, what is written plays */
    long long waiting;   /* playback: bytes written before the start */
    long long rtStartMs; /* real-time playback: its start, */
    long long rtFrames;  /* and the frames given since */
};

/* Playback outputs by name: bytes played (written once started), opens, open now, the last format. */
struct fake_output {
    char name[32];
    long long written;
    int opens, openNow, refuse;
    unsigned rate, channels;
    int realtime;
    int bufferMs; /* of a real-time output; 0: 200 */
    long long underruns;
    int stuck;       /* a wait says "room" at once while a write takes nothing */
    int deaf;        /* a wait never says "room": it ends at its timeout */
    long long waits; /* snd_pcm_wait calls */
};
static struct fake_output g_outputs[kOutputs];
static int g_xrunOnce;
static int g_closeDelayMs; /* an output's close takes that long */
static int g_openDelayMs;  /* an output is held that long before its open returns */

static pthread_mutex_t g_mu = PTHREAD_MUTEX_INITIALIZER;
static int g_behaviour = kSound;
static int g_opens, g_openNow, g_lastMode = -1;
static int g_micSize;                  /* the sound of a capture: samples of that size, one up, one down */
static int g_busyOpens, g_busyAnswers; /* capture opens still to answer busy (-1: every one), and those answered so */

static long long nowMs(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (long long)t.tv_sec * 1000 + t.tv_nsec / 1000000;
}
static void sleepMs(long long ms) {
    struct timespec t;
    t.tv_sec = ms / 1000;
    t.tv_nsec = (long)(ms % 1000) * 1000000L;
    nanosleep(&t, 0);
}
static int behaviour(void) {
    pthread_mutex_lock(&g_mu);
    const int b = g_behaviour;
    pthread_mutex_unlock(&g_mu);
    return b;
}
/* Frames captured and not read yet: 16 per ms since the first read started the capture, as with ALSA's start
 * threshold of one frame. */
static long long pending(const struct fake_pcm* p) {
    return p->started ? (nowMs() - p->startMs) * kFramesPerMs - p->consumed : 0;
}

/* Controls and counters for the test: a behaviour, and the open count started again from zero. */
void fake_mic_behave(int how) {
    pthread_mutex_lock(&g_mu);
    g_behaviour = how;
    g_opens = 0;
    pthread_mutex_unlock(&g_mu);
}
int fake_mic_opens(void) {
    pthread_mutex_lock(&g_mu);
    const int n = g_opens;
    pthread_mutex_unlock(&g_mu);
    return n;
}
int fake_mic_open_now(void) {
    pthread_mutex_lock(&g_mu);
    const int n = g_openNow;
    pthread_mutex_unlock(&g_mu);
    return n;
}
int fake_mic_last_mode(void) {
    pthread_mutex_lock(&g_mu);
    const int n = g_lastMode;
    pthread_mutex_unlock(&g_mu);
    return n;
}
/* The next `opens` capture opens answer EBUSY, as mic1 does while another client holds the capture (-1: every one,
 * 0: none); the count of those answers starts again from zero. */
void fake_mic_loud(int size) {
    pthread_mutex_lock(&g_mu);
    g_micSize = size;
    pthread_mutex_unlock(&g_mu);
}
void fake_mic_busy(int opens) {
    pthread_mutex_lock(&g_mu);
    g_busyOpens = opens;
    g_busyAnswers = 0;
    pthread_mutex_unlock(&g_mu);
}
int fake_mic_busy_answers(void) {
    pthread_mutex_lock(&g_mu);
    const int n = g_busyAnswers;
    pthread_mutex_unlock(&g_mu);
    return n;
}

/* Under g_mu: the output of that name, made on first use; -1 when the table is full. */
static int outputSlot(const char* name) {
    for (int i = 0; i < kOutputs; ++i) {
        if (!strcmp(g_outputs[i].name, name)) {
            return i;
        }
    }
    for (int i = 0; i < kOutputs; ++i) {
        if (!g_outputs[i].name[0]) {
            strncpy(g_outputs[i].name, name, sizeof(g_outputs[i].name) - 1);
            return i;
        }
    }
    return -1;
}

/* Controls and counters of the outputs: refuse that many opens (-1: every one). */
void fake_play_refuse(const char* name, int opens) {
    pthread_mutex_lock(&g_mu);
    const int i = outputSlot(name);
    if (i >= 0) {
        g_outputs[i].refuse = opens;
    }
    pthread_mutex_unlock(&g_mu);
}
void fake_play_close_delay(int ms) {
    pthread_mutex_lock(&g_mu);
    g_closeDelayMs = ms;
    pthread_mutex_unlock(&g_mu);
}
void fake_play_open_delay(int ms) {
    pthread_mutex_lock(&g_mu);
    g_openDelayMs = ms;
    pthread_mutex_unlock(&g_mu);
}
void fake_play_realtime(const char* name) {
    pthread_mutex_lock(&g_mu);
    const int i = outputSlot(name);
    if (i >= 0) {
        g_outputs[i].realtime = 1;
    }
    pthread_mutex_unlock(&g_mu);
}
/* A real-time output's buffer, when ALSA gives less than asked, as the car's asound.conf does. */
void fake_play_buffer(const char* name, int ms) {
    pthread_mutex_lock(&g_mu);
    const int i = outputSlot(name);
    if (i >= 0) {
        g_outputs[i].bufferMs = ms;
    }
    pthread_mutex_unlock(&g_mu);
}
void fake_play_stuck(const char* name, int on) {
    pthread_mutex_lock(&g_mu);
    const int i = outputSlot(name);
    if (i >= 0) {
        g_outputs[i].stuck = on;
    }
    pthread_mutex_unlock(&g_mu);
}
void fake_play_deaf(const char* name, int on) {
    pthread_mutex_lock(&g_mu);
    const int i = outputSlot(name);
    if (i >= 0) {
        g_outputs[i].deaf = on;
    }
    pthread_mutex_unlock(&g_mu);
}
void fake_play_xrun_once(void) {
    pthread_mutex_lock(&g_mu);
    g_xrunOnce = 1;
    pthread_mutex_unlock(&g_mu);
}
/* What: 0 bytes written, 1 opens, 2 open now, 3 last rate, 4 last channels, 5 underruns (real-time), 6 waits. */
long long fake_play_count(const char* name, int what) {
    pthread_mutex_lock(&g_mu);
    const int i = outputSlot(name);
    long long n = 0;
    if (i >= 0) {
        const struct fake_output* o = &g_outputs[i];
        const long long counts[7] = {o->written,   o->opens, o->openNow, (long long)o->rate, (long long)o->channels,
                                     o->underruns, o->waits};
        n = what >= 0 && what < 7 ? counts[what] : 0;
    }
    pthread_mutex_unlock(&g_mu);
    return n;
}

/* The libasound calls, with the PC's own signatures reduced to what EvoMic and EvoAudioOut pass. */
int snd_pcm_open(void** pcm, const char* name, int stream, int mode) {
    int output = -1;
    if (stream == kPlayback) {
        pthread_mutex_lock(&g_mu);
        output = outputSlot(name);
        const int refused = output < 0 || g_outputs[output].refuse != 0; /* < 0: every open */
        if (output >= 0 && g_outputs[output].refuse > 0) {
            --g_outputs[output].refuse;
        }
        pthread_mutex_unlock(&g_mu);
        if (refused) {
            return -EINVAL; /* as dshare answers for channels another process holds */
        }
    } else {
        pthread_mutex_lock(&g_mu);
        const int busy = g_busyOpens != 0; /* < 0: every open */
        if (busy) {
            ++g_busyAnswers;
            if (g_busyOpens > 0) {
                --g_busyOpens;
            }
        }
        pthread_mutex_unlock(&g_mu);
        if (busy) {
            return -EBUSY;
        }
    }
    struct fake_pcm* p = calloc(1, sizeof(*p));
    if (!p) {
        return -ENOMEM;
    }
    p->mode = mode;
    p->output = output;
    if (output >= 0) {
        pthread_mutex_lock(&g_mu);
        ++g_outputs[output].opens;
        ++g_outputs[output].openNow;
        const int delay = g_openDelayMs;
        pthread_mutex_unlock(&g_mu);
        if (delay > 0) {
            sleepMs(delay);
        }
        *pcm = p;
        return 0;
    }
    pthread_mutex_lock(&g_mu);
    ++g_opens;
    ++g_openNow;
    g_lastMode = mode;
    pthread_mutex_unlock(&g_mu);
    *pcm = p;
    return 0;
}
int snd_pcm_set_params(void* pcm, int format, int access, unsigned channels, unsigned rate, int resample,
                       unsigned latency) {
    struct fake_pcm* p = pcm;
    (void)format;
    (void)access;
    (void)resample;
    (void)latency;
    p->channels = channels;
    p->rate = rate;
    if (p->output >= 0) {
        pthread_mutex_lock(&g_mu);
        g_outputs[p->output].rate = rate;
        g_outputs[p->output].channels = channels;
        pthread_mutex_unlock(&g_mu);
    }
    return 0;
}
/* Under g_mu: an output starts, what it was given plays. */
static void startOutput(struct fake_pcm* p) {
    p->running = 1;
    g_outputs[p->output].written += p->waiting;
    p->rtStartMs = nowMs();
    p->rtFrames = p->waiting / ((long long)p->channels * 2);
    p->waiting = 0;
}
/* A real-time output: its buffer in frames, and what of it is still to play (below 0: it ran dry). */
static long long bufferFrames(const struct fake_pcm* p) {
    const int ms = g_outputs[p->output].bufferMs;
    return (long long)p->rate * (ms ? ms : 200) / 1000;
}
static long long rtFill(const struct fake_pcm* p) {
    return p->rtFrames - (nowMs() - p->rtStartMs) * (long long)p->rate / 1000;
}
/* Under g_mu: a write to a real-time output, as ALSA takes it in non-blocking mode. */
static long rtWrite(struct fake_pcm* p, unsigned long size) {
    struct fake_output* o = &g_outputs[p->output];
    const long long frameBytes = (long long)p->channels * 2;
    if (!p->running) {
        long long room = bufferFrames(p) - p->waiting / frameBytes;
        long long n = (long long)size < room ? (long long)size : room;
        if (n <= 0) {
            return -EAGAIN;
        }
        p->waiting += n * frameBytes;
        if (p->waiting / frameBytes >= bufferFrames(p)) {
            startOutput(p);
        }
        return (long)n;
    }
    const long long fill = rtFill(p);
    if (fill < 0) {
        ++o->underruns;
        p->running = 0;
        return -EPIPE;
    }
    const long long room = bufferFrames(p) - fill;
    const long long n = (long long)size < room ? (long long)size : room;
    if (n <= 0) {
        return -EAGAIN;
    }
    p->rtFrames += n;
    o->written += n * frameBytes;
    return (long)n;
}
/* An output takes every frame at once and starts by itself once a buffer (200 ms) waits, as ALSA's start threshold;
 * but reports one underrun when the test asked for it, which stops it. */
long snd_pcm_writei(void* pcm, const void* buffer, unsigned long size) {
    struct fake_pcm* p = pcm;
    (void)buffer;
    if (p->output < 0) {
        return -EBADF;
    }
    pthread_mutex_lock(&g_mu);
    if (g_outputs[p->output].stuck) {
        pthread_mutex_unlock(&g_mu);
        return -EAGAIN;
    }
    if (g_outputs[p->output].realtime) {
        const long n = rtWrite(p, size);
        pthread_mutex_unlock(&g_mu);
        return n;
    }
    const int xrun = g_xrunOnce;
    g_xrunOnce = 0;
    if (xrun) {
        p->running = 0;
    } else if (p->running) {
        g_outputs[p->output].written += (long long)size * p->channels * 2;
    } else {
        p->waiting += (long long)size * p->channels * 2;
        if (p->waiting >= (long long)p->rate * p->channels * 2 / 5) {
            startOutput(p);
        }
    }
    pthread_mutex_unlock(&g_mu);
    return xrun ? -EPIPE : (long)size;
}
int snd_pcm_start(void* pcm) {
    struct fake_pcm* p = pcm;
    if (p->output < 0) {
        return -EBADF;
    }
    pthread_mutex_lock(&g_mu);
    const int running = p->running;
    if (!running) {
        startOutput(p);
    }
    pthread_mutex_unlock(&g_mu);
    return running ? -EBADF : 0; /* -EBADFD in ALSA: not in the PREPARED state */
}
long snd_pcm_readi(void* pcm, void* buffer, unsigned long size) {
    struct fake_pcm* p = pcm;
    const int how = behaviour();
    if (how == kBroken) {
        return -EIO;
    }
    if (how == kSilent) {
        if (p->mode & kNonBlocking) {
            return -EAGAIN;
        }
        for (;;) {
            pause(); /* a blocking read on a microphone that gives nothing never returns */
        }
    }
    if (!p->started) {
        p->started = 1;
        p->startMs = nowMs();
    }
    while (pending(p) < (long long)size && !(p->mode & kNonBlocking)) {
        sleepMs(5);
    }
    long long n = pending(p);
    if (n <= 0) {
        return -EAGAIN;
    }
    if (n > (long long)size) {
        n = (long long)size;
    }
    short* const samples = buffer;
    pthread_mutex_lock(&g_mu);
    const int size16 = g_micSize;
    pthread_mutex_unlock(&g_mu);
    for (long long i = 0; i < n; ++i) {
        samples[i] = (short)(i % 2 ? -size16 : size16);
    }
    p->consumed += n;
    return (long)n;
}
int snd_pcm_wait(void* pcm, int timeout) {
    struct fake_pcm* p = pcm;
    if (p->output >= 0) {
        /* An output has room, at once or, real-time, once 10 ms of its buffer played. */
        const long long until = nowMs() + timeout;
        pthread_mutex_lock(&g_mu);
        ++g_outputs[p->output].waits;
        const int stuck = g_outputs[p->output].stuck, deaf = g_outputs[p->output].deaf;
        pthread_mutex_unlock(&g_mu);
        if (stuck) {
            return 1;
        }
        if (deaf) {
            sleepMs(timeout);
            return 0;
        }
        for (;;) {
            pthread_mutex_lock(&g_mu);
            const int room = !g_outputs[p->output].realtime || !p->running ||
                             bufferFrames(p) - rtFill(p) >= (long long)p->rate / 100;
            pthread_mutex_unlock(&g_mu);
            if (room) {
                return 1;
            }
            if (nowMs() >= until) {
                return 0;
            }
            sleepMs(2);
        }
    }
    const long long until = nowMs() + timeout;
    /* Only a running capture with sound wakes the wait before its timeout. */
    while (nowMs() < until) {
        if (behaviour() == kSound && p->started && pending(p) >= kPeriodFrames) {
            return 1;
        }
        sleepMs(5);
    }
    return 0;
}
int snd_pcm_recover(void* pcm, int err, int silent) {
    struct fake_pcm* p = pcm;
    (void)silent;
    if (p->output >= 0) {
        return 0;
    }
    return behaviour() == kBroken ? err : 0;
}
int snd_pcm_close(void* pcm) {
    struct fake_pcm* p = pcm;
    pthread_mutex_lock(&g_mu);
    const int delay = p->output >= 0 ? g_closeDelayMs : 0;
    pthread_mutex_unlock(&g_mu);
    if (delay > 0) {
        sleepMs(delay);
    }
    pthread_mutex_lock(&g_mu);
    if (p->output >= 0) {
        --g_outputs[p->output].openNow;
    } else {
        --g_openNow;
    }
    pthread_mutex_unlock(&g_mu);
    free(pcm);
    return 0;
}
const char* snd_strerror(int err) {
    return err == -EIO ? "fake I/O error" : err == -EBUSY ? "fake busy device" : "fake error";
}
