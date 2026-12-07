// Copyright (c) 2026 Jiraiya43
// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
/* PC-only stand-in for the HU's libasound.so.2: the calls platform/evo_mic.cpp makes, on a microphone the test
 * chooses with fake_mic_behave() (tests/test_evo_mic.cpp), and those of platform/evo_audio_out.cpp, on outputs that
 * take every frame but play only once started, as ALSA after snd_pcm_set_params (a whole buffer, 200 ms, written or
 * snd_pcm_start), refuse to open as many times as fake_play_refuse() says, or report one underrun
 * (tests/test_car_audio.cpp); with counters each test reads back. An output made real-time (fake_play_realtime) plays
 * on the clock instead: its 200 ms buffer drains at its rate once started, a write takes only what fits, and one that
 * comes after the buffer ran dry is an underrun. A capture may be given its own behaviour by name
 * (fake_capture_behave): the car's loopback that gives voice, only zeros, or is busy (tests/test_evo_mic.cpp, the
 * processed microphone). Built with the soname libasound.so.2: once the test has loaded it, the
 * dlopen("libasound.so.2") of the code under test gets this library, never the PC's own. */
#define _POSIX_C_SOURCE 200809L
#include <errno.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

/* kSound gives zeros, as a quiet microphone; kVoice samples that are not; kBusy refuses to open (another process
 * holds it). */
enum { kSound = 0, kSilent = 1, kBroken = 2, kVoice = 3, kBusy = 4 };
enum { kNonBlocking = 1, kFramesPerMs = 16, kPeriodFrames = 320 };
enum { kPlayback = 0, kOutputs = 16 };

struct fake_pcm {
    int mode;
    int started;
    long long startMs;
    long long consumed;
    int output;  /* playback: its slot in g_outputs, -1 for a capture */
    int capture; /* capture: its slot in g_captures */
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
    long long underruns;
};
static struct fake_output g_outputs[kOutputs];

/* Captures by name: a behaviour of their own (-1: the one fake_mic_behave set), opens tried, opened, open now. */
struct fake_capture {
    char name[32];
    int behaviour;
    int tries, opens, openNow;
};
static struct fake_capture g_captures[kOutputs];
static int g_xrunOnce;
static int g_closeDelayMs; /* an output's close takes that long */

static pthread_mutex_t g_mu = PTHREAD_MUTEX_INITIALIZER;
static int g_behaviour = kSound;
static int g_opens, g_openNow, g_lastMode = -1;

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
/* A capture's behaviour: its own when the test gave it one, else the one fake_mic_behave set. */
static int behaviourOf(const struct fake_pcm* p) {
    pthread_mutex_lock(&g_mu);
    const int own = p->capture >= 0 ? g_captures[p->capture].behaviour : -1;
    const int b = own >= 0 ? own : g_behaviour;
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

/* Under g_mu: the capture of that name, made on first use; -1 when the table is full. */
static int captureSlot(const char* name) {
    for (int i = 0; i < kOutputs; ++i) {
        if (!strcmp(g_captures[i].name, name)) {
            return i;
        }
    }
    for (int i = 0; i < kOutputs; ++i) {
        if (!g_captures[i].name[0]) {
            strncpy(g_captures[i].name, name, sizeof(g_captures[i].name) - 1);
            g_captures[i].behaviour = -1;
            return i;
        }
    }
    return -1;
}

/* Controls and counters of the captures by name: a behaviour (-1: the global one), every capture forgotten, and
 * what: 0 opens tried, 1 opened, 2 open now. */
void fake_capture_behave(const char* name, int how) {
    pthread_mutex_lock(&g_mu);
    const int i = captureSlot(name);
    if (i >= 0) {
        g_captures[i].behaviour = how;
    }
    pthread_mutex_unlock(&g_mu);
}
void fake_capture_reset(void) {
    pthread_mutex_lock(&g_mu);
    memset(g_captures, 0, sizeof(g_captures));
    pthread_mutex_unlock(&g_mu);
}
int fake_capture_count(const char* name, int what) {
    pthread_mutex_lock(&g_mu);
    const int i = captureSlot(name);
    int n = 0;
    if (i >= 0) {
        const int counts[3] = {g_captures[i].tries, g_captures[i].opens, g_captures[i].openNow};
        n = what >= 0 && what < 3 ? counts[what] : 0;
    }
    pthread_mutex_unlock(&g_mu);
    return n;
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
void fake_play_realtime(const char* name) {
    pthread_mutex_lock(&g_mu);
    const int i = outputSlot(name);
    if (i >= 0) {
        g_outputs[i].realtime = 1;
    }
    pthread_mutex_unlock(&g_mu);
}
void fake_play_xrun_once(void) {
    pthread_mutex_lock(&g_mu);
    g_xrunOnce = 1;
    pthread_mutex_unlock(&g_mu);
}
/* What: 0 bytes written, 1 opens, 2 open now, 3 last rate, 4 last channels, 5 underruns (real-time). */
long long fake_play_count(const char* name, int what) {
    pthread_mutex_lock(&g_mu);
    const int i = outputSlot(name);
    long long n = 0;
    if (i >= 0) {
        const struct fake_output* o = &g_outputs[i];
        const long long counts[6] = {o->written,  o->opens, o->openNow, (long long)o->rate, (long long)o->channels,
                                     o->underruns};
        n = what >= 0 && what < 6 ? counts[what] : 0;
    }
    pthread_mutex_unlock(&g_mu);
    return n;
}

/* The libasound calls, with the PC's own signatures reduced to what EvoMic and EvoAudioOut pass. */
int snd_pcm_open(void** pcm, const char* name, int stream, int mode) {
    int output = -1;
    int capture = -1;
    if (stream != kPlayback) {
        pthread_mutex_lock(&g_mu);
        capture = captureSlot(name);
        const int busy = capture >= 0 && g_captures[capture].behaviour == kBusy;
        if (capture >= 0) {
            ++g_captures[capture].tries;
        }
        pthread_mutex_unlock(&g_mu);
        if (busy) {
            return -EBUSY;
        }
    }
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
    }
    struct fake_pcm* p = calloc(1, sizeof(*p));
    if (!p) {
        return -ENOMEM;
    }
    p->mode = mode;
    p->output = output;
    p->capture = capture;
    if (output >= 0) {
        pthread_mutex_lock(&g_mu);
        ++g_outputs[output].opens;
        ++g_outputs[output].openNow;
        pthread_mutex_unlock(&g_mu);
        *pcm = p;
        return 0;
    }
    pthread_mutex_lock(&g_mu);
    ++g_opens;
    ++g_openNow;
    g_lastMode = mode;
    if (capture >= 0) {
        ++g_captures[capture].opens;
        ++g_captures[capture].openNow;
    }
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
    return (long long)p->rate / 5;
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
    const int how = behaviourOf(p);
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
    memset(buffer, how == kVoice ? 0x21 : 0, (size_t)n * 2);
    p->consumed += n;
    return (long)n;
}
int snd_pcm_wait(void* pcm, int timeout) {
    struct fake_pcm* p = pcm;
    if (p->output >= 0) {
        /* An output has room, at once or, real-time, once 10 ms of its buffer played. */
        const long long until = nowMs() + timeout;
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
        const int how = behaviourOf(p);
        if ((how == kSound || how == kVoice) && p->started && pending(p) >= kPeriodFrames) {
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
    return behaviourOf(p) == kBroken ? err : 0;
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
        if (p->capture >= 0) {
            --g_captures[p->capture].openNow;
        }
    }
    pthread_mutex_unlock(&g_mu);
    free(pcm);
    return 0;
}
const char* snd_strerror(int err) {
    return err == -EIO ? "fake I/O error" : "fake error";
}
