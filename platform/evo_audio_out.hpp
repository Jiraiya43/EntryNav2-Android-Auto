// Copyright (c) 2026 Jiraiya43
// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// One of the car's sound outputs for sound through Android Auto: the phone's PCM written to an ALSA output of the head
// unit (/etc/asound.conf: "entertainment" for the media, "carplay_alt" for the prompts and "tts" for the Assistant's
// voice, as BMW's CarPlay writes its music, Maps' prompts and Siri), through the HU's own libasound.so.2 loaded with
// dlopen, on a thread of its own.
//
// The output opens only while the car's route behind it is ours (allow(), platform/audio_routes.hpp): before, another
// player may hold it (the Bluetooth or USB player on the same channels of the DSP), and what is written would not be
// heard. It closes as soon as the route goes, and after 1.5 s without sound, so that the player the driver picks can
// open it; the route is given back only once it is closed (isOpen()). Sound that comes before the route waits, up to
// the output's limit (the oldest dropped beyond it). The plug PCMs of the car convert rate, format and channels.
//
// Before it starts playing, the output gathers what it was built for (100 ms, the music 500 ms, kMediaGatherMs), for
// that long at most. A phone sends its music as it plays it, a message of 42.67 ms every 42.67 ms on the phones seen
// (#393), never ahead: what the car holds when it starts playing is all that covers a stall of the link. With 100 ms
// that was ALSA's own 200 ms, and a Wi-Fi stall of 250 ms cut the music.
//  - A prompts output gathers again each time its queue empties (prompts come in pieces).
//  - The music does not: its queue empties between two messages while ALSA still holds sound, and waiting there for
//    500 ms would run ALSA dry. It gathers again only after ALSA itself ran dry (an underrun: a cut, counted), or
//    after it closed.
//
// A prompts output (the guidance) plays its sound at once or not at all: what waited more than 1.5 s when it opens is
// dropped (a "turn right now" granted 20 s late is not played), and when it runs dry it is started (snd_pcm_start) so
// that a prompt's end shorter than ALSA's start threshold (the whole buffer, snd_pcm_set_params) plays too. The music
// keeps ALSA's own start, with its whole buffer ahead.
//
// Its counts of the bytes it was given and of those it took (handed to ALSA, or dropped) let the session ack the
// phone's music as it plays (core/played_acks.hpp): the phone then keeps a lead and a window of messages ahead and no
// more. The queue keeps room for both whatever the phone's message size (roomFor), so that a phone held to them never
// has its sound dropped.
//
// The music's output writes at a real-time priority (realTime): ALSA holds only 46 ms on the car (asound.conf, buffer
// 2048 frames at 44.1 kHz), and at a normal priority the writing thread came 30 ms late or more 47 times in two
// evenings in a car, never at SCHED_RR 50 (below the car's own sound threads). A wait that says "room" while the write
// takes nothing would make that thread turn without ever sleeping and starve the rest: past kSpinTurns such turns
// within kSpinMs it gives the priority up for good and sleeps a millisecond at each turn.
// Nothing is logged: a failure shows in failing(), which the caller turns into Bluetooth for what follows; the
// priority in priority().
#ifndef ENTRY_AAD_PLATFORM_EVO_AUDIO_OUT_HPP
#define ENTRY_AAD_PLATFORM_EVO_AUDIO_OUT_HPP

#include <pthread.h>
#include <stddef.h>
#include <stdint.h>

#include <deque>
#include <utility>

namespace evo {

class EvoAudioOut {
public:
    // An output allowed, with sound waiting, that has not opened for this long has failed.
    static const uint32_t kOpenFailMs = 10000;
    // An open output given nothing for this long closes.
    static const uint32_t kIdleCloseMs = 1500;
    // What a write still plays in ALSA after it (its latency, with a margin): busy() until then.
    static const uint32_t kPlayingAfterWriteMs = 300;
    // A prompts output: sound older than this when the output opens is dropped.
    static const uint32_t kPromptMaxAgeMs = 1500;
    // Gathered before playing, unless the output is built for more.
    static const unsigned kGatherMs = 100;
    // realTime(): SCHED_RR at this priority, given up after kSpinTurns turns without a write within kSpinMs.
    static const int kRealTimePriority = 50;
    static const unsigned kSpinTurns = 100;
    static const uint32_t kSpinMs = 100;
    // priority(): what the writing thread runs at.
    enum Priority { kPriorityGivenUp = -2, kPriorityRefused = -1, kPriorityNormal = 0, kPriorityRealTime = 1 };

    // pcm: the ALSA name, kept as given. maxMs: what may wait, at the format of the moment. prompts: a prompts output
    // (see above). gatherMs: the sound gathered before it starts playing.
    EvoAudioOut(const char* pcm, unsigned maxMs, bool prompts = false, unsigned gatherMs = kGatherMs);
    ~EvoAudioOut();
    // Loads the car's libasound (shared with the other outputs and the microphone through dlopen's count) and starts
    // the thread. False when libasound or one of its functions is missing, or when the thread cannot start.
    bool start();
    // Returns within about a wait slice (100 ms).
    void stop();

    // The format of what follows (a stream starts): s16le, interleaved. A change closes an open output. Any thread.
    void format(unsigned rate, unsigned channels);
    // The ALSA output of what follows, kept as given (the prompts': tts on the speech route, carplay_alt on theirs). A
    // change closes an open output, opened again on the new one; what waits stays. Any thread.
    void device(const char* pcm);
    const char* device();
    // Sound for the output, kept until played or dropped. Never blocks for long (the session thread).
    void push(const uint8_t* pcm, size_t len);
    // What waits is dropped: the session ended.
    void clear();
    // The car's route is ours (true) or not: the output may open and play, or closes and drops what waits.
    void allow(bool on);
    // Allowed, with sound waiting, and not opened for kOpenFailMs.
    bool failing(uint32_t nowMs);
    // The ALSA output is open now.
    bool isOpen();
    // Sound waits (for a prompts output, sound young enough to be played), or the last write is still playing.
    bool busy(uint32_t nowMs);
    // Bytes written to the output since start(): for the tests.
    unsigned long long played();
    // How many times ALSA ran dry with more sound to play (the sound cut, heard) since the last call. Sound that comes
    // back within kIdleCloseMs of a pause or of a track's end counts too. Any thread.
    unsigned takeCuts();
    // The bytes given to push() and, of those, the bytes taken from the queue (written, or dropped: past the limit, by
    // clear(), allow(false), a format change, cut from a push as part of a frame), since the output was made, both
    // wrapping at 2^32; and the bytes a second of the format of the moment. Any thread.
    void counts(uint32_t& given, uint32_t& taken, uint32_t& perSecond);
    // The queue keeps at least `ms` of sound and this many of the largest pushes seen, beyond its maxMs if need be.
    // Before start().
    void roomFor(unsigned pushes, unsigned ms) {
        roomPushes_ = pushes;
        roomMs_ = ms;
    }
    // The writing thread at a real-time priority from the output's first opening. Before start().
    void realTime(bool on) { realTimeWanted_ = on; }
    // One of Priority: normal until the output first opens with realTime(), then real-time, refused by the system, or
    // given up after the thread turned without writing. Any thread.
    int priority();

private:
    static void* threadStub(void* arg);
    void loop();
    bool load();
    void* openOutput(const char* name, unsigned rate, unsigned channels);
    void closeOutput();
    void spinGuard();  // the thread's: a turn that wrote nothing
    // Under mu_: what the format allows to wait, and what is gathered before playing.
    size_t limitBytes() const;
    size_t gatherBytes() const;

    void dropFront(size_t bytes);  // under mu_: from the queue and its arrival times
    void dropOld(uint32_t nowMs);  // under mu_: a prompts output's sound older than kPromptMaxAgeMs

    const char* name_;  // under mu_
    unsigned maxMs_;
    bool prompts_;
    unsigned gatherMs_;
    unsigned roomPushes_, roomMs_;
    void* lib_;
    pthread_t thread_;
    pthread_mutex_t mu_;
    pthread_cond_t cv_;
    bool started_, quit_;
    // Under mu_.
    std::deque<uint8_t> queue_;
    std::deque<std::pair<size_t, uint32_t>> arrivals_;  // bytes of the queue and when each push brought them
    unsigned rate_, channels_;
    bool allowed_;
    bool formatChanged_;     // the format or the device: an open output closes, opened again as asked
    uint32_t failingSince_;  // allowed with sound waiting and not open since then, 0 when not
    unsigned long long played_;
    uint32_t given_;        // bytes given to push(), wrapping
    size_t largestPush_;    // the largest push seen (roomFor)
    unsigned cuts_;         // ALSA ran dry with more sound to play, since takeCuts()
    bool opened_;           // the thread's output is open
    uint32_t lastWriteMs_;  // the last write, or the opening
    // Thread only.
    void* pcm_;
    bool gathering_;
    bool realTimeWanted_;
    int priority_;  // one of Priority; written by the thread, under mu_
    unsigned spinTurns_;
    uint32_t spinSince_;
    uint32_t gatherFrom_;  // the first sound gathered, 0 when none
    uint32_t retryAt_;
    // libasound entry points (resolved with dlsym).
    int (*open_)(void**, const char*, int, int);
    int (*setParams_)(void*, int, int, unsigned, unsigned, int, unsigned);
    long (*writei_)(void*, const void*, unsigned long);
    int (*wait_)(void*, int);
    int (*recover_)(void*, int, int);
    int (*close_)(void*);
    int (*start_)(void*);  // optional
};

}  // namespace evo

#endif  // ENTRY_AAD_PLATFORM_EVO_AUDIO_OUT_HPP
