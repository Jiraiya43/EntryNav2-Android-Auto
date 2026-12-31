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
// open it; the route is given back only once it is closed (inUse()). Sound that comes before the route waits, up to
// the output's limit (the oldest dropped beyond it). The plug PCMs of the car convert rate, format and channels.
//
// Before it starts playing, the output gathers what it was built for (100 ms; the music a second, kMediaGatherMs, when
// it is not placed on the phone's clock by pushAt(), whose start's silence takes that place), for that long at most. A
// phone sends its music as it plays it, a message of 42.67 ms every 42.67 ms on the phones seen (#393), never ahead:
// what the car holds when it starts playing is all that covers a stall of the link. With 100 ms that was ALSA's own
// 200 ms, and a Wi-Fi stall of 250 ms cut the music.
//  - A prompts output gathers again each time its queue empties (prompts come in pieces).
//  - The music does not: its queue empties between two messages while ALSA still holds sound, and waiting there for
//    its gather would run ALSA dry. It gathers again only after ALSA itself ran dry (an underrun: a cut, counted), or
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
// evenings in a car, never at SCHED_RR 50. On an F20 (#393) it still let ALSA run dry 39 times in four minutes, with
// 100 ms of sound or more waiting here, for a cause not found. So nothing should hold it up:
//  - its priority and its group are those of BMW's CarPlay for the same job (the car's bootwart.conf: NmeAudioDevice,
//    RR 71, cgUserTwo), asked again after a cut if the system took the priority back. The car shares its processors
//    between groups of threads (/etc/cgconfig.conf), each with so much real-time running a second, and stops the
//    real-time threads of one that spent it; iDrive, which starts the service, has the display's threads in its own;
//  - a wait for room lasts kRoomWaitMs at most, about a period of the car's output: a wake-up that ALSA's timer loses
//    then costs a few milliseconds, not a cut;
//  - it takes the sound from a ring (ring.hpp), which neither allocates nor frees;
//  - the lock lends its priority to the thread that holds it (PTHREAD_PRIO_INHERIT, where the system has it).
// A wait that says "room" while the write takes nothing would make that thread turn without ever sleeping and starve
// the rest: past kSpinTurns such turns within kSpinMs it gives the priority up for good and sleeps a millisecond at
// each turn.
// Nothing is logged: a failure shows in failing(), which the caller turns into Bluetooth for what follows; the
// priority in priority().
#ifndef ENTRY_AAD_PLATFORM_EVO_AUDIO_OUT_HPP
#define ENTRY_AAD_PLATFORM_EVO_AUDIO_OUT_HPP

#include <pthread.h>
#include <stddef.h>
#include <stdint.h>

#include <string>
#include <vector>

#include "cut_trace.hpp"
#include "ring.hpp"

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
    static const int kRealTimePriority = 71;
    static const char* soundGroup() { return "/sys/fs/cgroup/cpu/cgUserTwo/tasks"; }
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
    // The sound gathered before playing, from now on: gatherMs for sound pushed as it comes, 0 for sound placed by
    // pushAt(), whose start's silence takes its place. Any thread.
    void gather(unsigned ms);
    // Sound whose first frame should be heard at playAtMs (monoMs(); platform/music_clock.hpp): appended as push()
    // appends it, with silence before it when it would be heard more than toleranceMs early. When it would be heard
    // more than toleranceMs late: with dropLate, the oldest sound is dropped down to its time; without, it is kept and
    // heard late (the caller's latency grows by it, as CarPlay's jitter buffer re-buffers). 0: exactly. The first one
    // after the output opens is put right exactly both ways, whatever is asked: the opening's own delay is not the
    // phone's. Before the output opens nothing is dropped (what waits is heard from the opening): it is reckoned as if
    // it played from now, and kNoTime returned. Otherwise how late it would have been heard before any correction (ms,
    // negative: early); kNoTime without a format. `corrected` when silence was put before it or late sound dropped.
    // The silence is never counted as given (counts()): the phone's acks follow its own sound. The session thread.
    static const int kNoTime = -2147483647 - 1;
    int pushAt(const uint8_t* pcm, size_t len, uint32_t playAtMs, int toleranceMs, bool dropLate, bool& corrected);
    // The silence put in and the sound dropped by pushAt() since the last call, in ms, and how many times each. Any
    // thread.
    void takeTimed(unsigned& silenceMs, unsigned& silences, unsigned& droppedMs, unsigned& drops);
    // How long sound pushed now would wait before it is heard: what waits here and what ALSA holds, in ms (0 before
    // the output opens). Any thread; for the tests.
    unsigned aheadMs(uint32_t nowMs);
    // The car's route is ours (true) or not: the output may open and play, or closes and drops what waits.
    void allow(bool on);
    // Allowed, with sound waiting, and not opened for kOpenFailMs.
    bool failing(uint32_t nowMs);
    // The ALSA output is open now.
    bool isOpen();
    // The same, or it is being opened, which ALSA does outside the lock: the car's route may not go back yet.
    bool inUse();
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
    // The writing thread at a real-time priority from the output's first opening, in this group of threads. Before
    // start().
    void realTime(const std::string& group = soundGroup()) {
        realTimeWanted_ = true;
        group_ = group;
    }
    // Trial: a finished cut's story, the oldest not taken yet; what the output is made of, in frames (0: not known);
    // and the longest times between two writes since the last call, asked now and given once the thread wrote again.
    bool takeCut(CutTrace::Cut& out);
    void made(unsigned long& bufferFrames, unsigned long& periodFrames, long& writer);
    bool takeLongest(CutTrace::Longest& out);
    // One of Priority: normal until the output first opens with realTime(), then real-time, refused by the system, or
    // given up after the thread turned without writing. Any thread.
    int priority();

private:
    static void* threadStub(void* arg);
    void loop();
    bool load();
    void* openOutput(const char* name, unsigned rate, unsigned channels);
    void closeOutput();
    void spinGuard();    // the thread's: a turn that wrote nothing
    void askPriority();  // the thread's: real-time, unless it was refused or given up
    // Under mu_: what the format allows to wait, and what is gathered before playing.
    size_t limitBytes() const;
    size_t gatherBytes() const;

    // Under mu_: whole frames of the phone's sound at the queue's end, with `silence` bytes of silence before them
    // (pushAt()), then the oldest dropped past the limit.
    void append(const uint8_t* pcm, size_t len, uint32_t nowMs, size_t silence);
    void dropFront(size_t bytes);  // under mu_: from the queue and its pieces
    void dropOld(uint32_t nowMs);  // under mu_: a prompts output's sound older than kPromptMaxAgeMs

    const char* name_;  // under mu_
    unsigned maxMs_;
    bool prompts_;
    unsigned gatherMs_;  // under mu_ once started
    unsigned roomPushes_, roomMs_;
    void* lib_;
    pthread_t thread_;
    pthread_mutex_t mu_;
    pthread_cond_t cv_;
    bool started_, quit_;
    // Under mu_.
    Ring<uint8_t> queue_;
    // The queue's pieces, oldest first: what each push brought and when, and the silence pushAt() put in.
    struct Piece {
        size_t bytes;
        uint32_t atMs;
        bool silence;
    };
    Ring<Piece> arrivals_;
    size_t silenceQueued_;  // bytes of the queue that are silence put in, not the phone's
    bool freshOpen_;        // opened since the last pushAt(), which puts it right exactly
    unsigned timedSilenceMs_, timedSilences_, timedDroppedMs_, timedDrops_;  // see takeTimed()
    unsigned rate_, channels_;
    bool allowed_;
    bool formatChanged_;     // the format or the device: an open output closes, opened again as asked
    uint32_t failingSince_;  // allowed with sound waiting and not open since then, 0 when not
    unsigned long long played_;
    uint32_t given_;        // bytes given to push(), wrapping
    size_t largestPush_;    // the largest push seen (roomFor)
    unsigned cuts_;         // ALSA ran dry with more sound to play, since takeCuts()
    bool opened_;           // the thread's output is open
    bool opening_;          // ALSA is opening it
    uint32_t lastWriteMs_;  // the last write, or the opening
    // When the sound of now would be heard (pushAt()): what ALSA held after the last write and when, and what of the
    // chunk in hand is not written yet.
    size_t alsaBytes_;
    uint32_t alsaAtMs_;
    size_t restBytes_;
    size_t aheadBytes(uint32_t nowMs) const;  // under mu_: all that plays before sound pushed now
    std::vector<CutTrace::Cut> cutsSeen_;
    unsigned long bufferFrames_, periodFrames_;
    long writer_;  // the writing thread's number
    bool longestAsked_, longestIn_;
    CutTrace::Longest longest_;
    // Thread only.
    CutTrace trace_;
    unsigned openRate_;
    void* pcm_;
    bool gathering_;
    bool realTimeWanted_;
    std::string group_;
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
    int (*start_)(void*);         // optional
    int (*delay_)(void*, long*);  // optional: snd_pcm_delay, what ALSA holds
    int (*getParams_)(void*, unsigned long*, unsigned long*);
};

}  // namespace evo

#endif  // ENTRY_AAD_PLATFORM_EVO_AUDIO_OUT_HPP
