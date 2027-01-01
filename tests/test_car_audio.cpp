// Copyright (c) 2026 Jiraiya43
// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Sound through Android Auto on the PC: an output (platform/evo_audio_out.cpp) on tests/fake_libasound.c, then the
// whole of platform/car_audio.cpp with a fake vMOST port standing for the car's ConnectionMaster and a fake /proc. What
// is checked: nothing opens before the route is the car's answer, the music plays once it is, it stops at once when
// another source takes the route, the phone is told, a route goes back only once its output is closed, everything is
// given back, a lost or refusing link, and the refusal lines; the music acked as the car takes it, its window kept;
// the music of a phone that sends it as it plays it, kept playing through the stalls of a Wi-Fi link.
#include <dlfcn.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include <algorithm>
#include <deque>
#include <initializer_list>
#include <string>
#include <vector>

#include "atomic_file.hpp"
#include "car_audio.hpp"
#include "evo_audio_out.hpp"
#include "evo_log.hpp"
#include "music_resume.hpp"
#include "played_acks.hpp"
#include "rate_converter.hpp"
#include "ring.hpp"

#define CHECK(c)                                                 \
    do {                                                         \
        if (!(c)) {                                              \
            fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #c); \
            _exit(1);                                            \
        }                                                        \
    } while (0)

namespace {

namespace A = evo::audio;

void (*refuseOpens)(const char*, int);
void (*closeDelay)(int);
void (*openDelay)(int);
void (*xrunOnce)();
void (*realtime)(const char*);
void (*buffer)(const char*, int);
void (*stuck)(const char*, int);
void (*deaf)(const char*, int);
long long (*count)(const char*, int);
const int kWritten = 0, kOpens = 1, kOpenNow = 2, kRate = 3, kChannels = 4, kUnderruns = 5, kWaits = 6;

// The lead of the acks of music that plays as it comes, kMediaGatherMs after it came (CarAudio::takenQuery).
const uint32_t kLeadMs = aa::PlayedAcks::leadMs(evo::kMediaGatherMs);
// What the car's ALSA holds (its asound.conf: 2048 frames at 44.1 kHz).
const int kCarBufferMs = 46;

// What takenQuery counts as taken before the output took anything, for music that is not stamped: the second it waits
// here, less the base latency the session's lead was made for.
uint32_t unstampedTaken(bool usb, uint32_t perSecond) {
    return static_cast<uint32_t>(static_cast<uint64_t>(perSecond) *
                                 (evo::kMediaGatherMs - evo::MusicClock::latencyFor(usb) / 1000) / 1000);
}

// Polls `what` for up to ms milliseconds.
template <typename F>
bool within(unsigned ms, F what) {
    for (unsigned i = 0; i < ms / 10; ++i) {
        if (what()) {
            return true;
        }
        usleep(10000);
    }
    return what();
}

std::vector<uint8_t> pcm(unsigned ms, unsigned rate, unsigned channels) {
    return std::vector<uint8_t>(static_cast<size_t>(rate) * channels * 2 * ms / 1000, 0x11);
}

// The sound's queue gives back what it was given, in order, whatever the sizes and wherever its block starts over.
void checkRing() {
    evo::Ring<uint8_t> ring;
    std::deque<uint8_t> model;
    std::vector<uint8_t> in, out;
    unsigned seed = 1;
    const auto next = [&seed](unsigned below) {
        seed = seed * 1103515245u + 12345u;
        return (seed >> 16) % below;
    };
    size_t most = 0;
    for (int turn = 0; turn < 20000; ++turn) {
        const size_t n = next(turn % 100 ? 40 : 900);
        if (next(9) < 4) {
            in.resize(n);
            for (size_t i = 0; i < n; ++i) {
                in[i] = static_cast<uint8_t>(next(256));
            }
            ring.append(in.data(), n);
            model.insert(model.end(), in.begin(), in.end());
        } else if (next(9) == 0) {
            ring.append(n, static_cast<uint8_t>(7));
            model.insert(model.end(), n, 7);
        } else {
            const size_t take = std::min(n, model.size());
            out.assign(take + 1, 0xEE);
            ring.copy(out.data(), take);
            CHECK(std::equal(model.begin(), model.begin() + static_cast<long>(take), out.begin()) && out[take] == 0xEE);
            ring.drop(take);
            model.erase(model.begin(), model.begin() + static_cast<long>(take));
        }
        most = std::max(most, model.size());
        CHECK(ring.size() == model.size() && ring.empty() == model.empty());
        CHECK(model.empty() || (ring.front() == model.front() && ring.back() == model.back()));
        if (turn % 5000 == 4999) {
            ring.clear();
            model.clear();
            CHECK(ring.empty() && ring.size() == 0);
        }
    }
    CHECK(most > 200);  // it grew, and went round its block many times
    puts("PASS car audio, the sound's queue: first in, first out, against a model");
}

void checkOutput() {
    {
        evo::EvoAudioOut out("test-media", 1000);
        CHECK(out.start());
        out.format(48000, 2);
        const std::vector<uint8_t> second = pcm(1000, 48000, 2);
        out.push(second.data(), second.size());
        out.push(second.data(), second.size());  // 2 s before the route: only the last second waits
        usleep(150000);
        CHECK(count("test-media", kOpens) == 0 && count("test-media", kWritten) == 0 && !out.isOpen());
        CHECK(out.busy(evo::monoMs()));
        out.allow(true);
        CHECK(within(2000, [] { return count("test-media", kWritten) == 192000; }));
        CHECK(count("test-media", kOpenNow) == 1 && count("test-media", kRate) == 48000 && out.isOpen());
        CHECK(count("test-media", kChannels) == 2);
        // Played through an underrun the output recovers from.
        xrunOnce();
        out.push(second.data(), second.size());
        CHECK(within(2000, [] { return count("test-media", kWritten) == 2 * 192000; }));
        CHECK(out.played() == 2 * 192000ULL);
        // The route goes: closed at once, what waited dropped, nothing opened while it is not ours.
        out.allow(false);
        CHECK(within(500, [] { return count("test-media", kOpenNow) == 0; }));
        CHECK(!out.isOpen());
        out.push(second.data(), second.size());
        usleep(200000);
        CHECK(count("test-media", kOpens) == 1);
        // A new format closes and opens again at it.
        out.allow(true);
        CHECK(within(1000, [] { return count("test-media", kOpenNow) == 1; }));
        out.format(16000, 1);
        const std::vector<uint8_t> prompt = pcm(500, 16000, 1);
        out.push(prompt.data(), prompt.size());
        CHECK(within(2000, [] { return count("test-media", kRate) == 16000 && count("test-media", kChannels) == 1; }));
        out.stop();
        CHECK(count("test-media", kOpenNow) == 0);
    }
    {
        // The music keeps ALSA's start: a short first sound waits for a buffer's worth (200 ms) before playing.
        evo::EvoAudioOut out("test-music-tail", 1000);
        CHECK(out.start());
        out.allow(true);
        const std::vector<uint8_t> tail = pcm(100, 48000, 2);
        out.push(tail.data(), tail.size());
        CHECK(within(1000, [] { return count("test-music-tail", kOpenNow) == 1; }));
        usleep(300000);
        CHECK(count("test-music-tail", kWritten) == 0);
        out.push(tail.data(), tail.size());
        CHECK(within(1000, [] { return count("test-music-tail", kWritten) == 2 * 19200; }));
    }
    {
        // A prompt that waited more than 1.5 s for its route is not played when the output opens; one that comes
        // then is.
        evo::EvoAudioOut out("test-late", 4000, true);
        CHECK(out.start());
        out.format(16000, 1);
        const std::vector<uint8_t> prompt = pcm(300, 16000, 1);
        out.push(prompt.data(), prompt.size());
        CHECK(out.busy(evo::monoMs()));
        usleep((evo::EvoAudioOut::kPromptMaxAgeMs + 200) * 1000);
        CHECK(!out.busy(evo::monoMs()));  // too old to keep its route
        out.allow(true);
        CHECK(within(1000, [] { return count("test-late", kOpenNow) == 1; }));
        usleep(300000);
        CHECK(count("test-late", kWritten) == 0);
        out.push(prompt.data(), prompt.size());
        CHECK(within(1000, [] { return count("test-late", kWritten) == 9600; }));
    }
    {
        // A prompt's end shorter than ALSA's start threshold plays (started when the output runs dry), then the output
        // given nothing for 1.5 s closes, and opens again for the next sound.
        evo::EvoAudioOut out("test-tail", 1000, true);
        CHECK(out.start());
        out.allow(true);
        const std::vector<uint8_t> tail = pcm(100, 48000, 2);
        out.push(tail.data(), tail.size());
        CHECK(within(1000, [] { return count("test-tail", kWritten) == 19200; }));
        CHECK(out.isOpen() && out.busy(evo::monoMs()));
        CHECK(within(evo::EvoAudioOut::kIdleCloseMs + 600, [] { return count("test-tail", kOpenNow) == 0; }));
        CHECK(!out.isOpen() && !out.busy(evo::monoMs()));
        out.push(tail.data(), tail.size());
        CHECK(within(1000, [] { return count("test-tail", kWritten) == 2 * 19200; }));
        CHECK(count("test-tail", kOpens) == 2);
    }
    {
        // Held by another player (dshare refuses): tried again every 500 ms, played once free.
        refuseOpens("test-busy", 3);
        evo::EvoAudioOut out("test-busy", 1000);
        CHECK(out.start());
        out.allow(true);
        const std::vector<uint8_t> music = pcm(300, 48000, 2);
        out.push(music.data(), music.size());
        CHECK(within(3000, [] { return count("test-busy", kWritten) == 57600; }));
        CHECK(!out.failing(evo::monoMs() + evo::EvoAudioOut::kOpenFailMs + 1));
    }
    {
        // The prompts' output follows the device of its route: what waits plays on the one set before it opens; a
        // change closes it, and the next sound opens the other.
        evo::EvoAudioOut out("test-alt", 4000, true);
        CHECK(out.start());
        out.format(16000, 1);
        out.device("test-tts");
        CHECK(!strcmp(out.device(), "test-tts"));
        const std::vector<uint8_t> voice = pcm(300, 16000, 1);
        out.push(voice.data(), voice.size());
        out.allow(true);
        CHECK(within(1000, [] { return count("test-tts", kWritten) == 9600; }));
        CHECK(count("test-tts", kRate) == 16000 && count("test-alt", kOpens) == 0);
        out.device("test-alt");
        CHECK(within(1000, [] { return count("test-tts", kOpenNow) == 0; }));
        out.push(voice.data(), voice.size());
        CHECK(within(1000, [] { return count("test-alt", kWritten) == 9600; }));
        CHECK(count("test-tts", kOpens) == 1 && count("test-tts", kWritten) == 9600);
    }
    {
        // Never free: failing once allowed that long with sound waiting, and not before.
        refuseOpens("test-never", -1);
        evo::EvoAudioOut out("test-never", 1000);
        CHECK(out.start());
        out.allow(true);
        const std::vector<uint8_t> music = pcm(300, 48000, 2);
        out.push(music.data(), music.size());
        usleep(200000);
        CHECK(!out.failing(evo::monoMs()));
        CHECK(out.failing(evo::monoMs() + evo::EvoAudioOut::kOpenFailMs));
        CHECK(count("test-never", kOpenNow) == 0 && count("test-never", kWritten) == 0);
    }
    puts(
        "PASS car audio, output: opens only with the route, plays what waited and a short tail, closes at once "
        "without it and after 1.5 s without sound");
}

// The number written in a group's "tasks" file, 0 when none.
long inGroup(const char* tasks) {
    char text[32] = "";
    return evo::readRegularTextFile(tasks, text, sizeof(text)) > 0 ? atol(text) : 0;
}

// The music's writing thread: in the media players' group and at a real-time priority once its output opened (or
// refused it, on a PC without the right), never for an output that did not ask; and a wait that says "room" while the
// write takes nothing does not make it turn without sleeping, the priority given up then.
void checkWritingThread() {
    const std::vector<uint8_t> second = pcm(1000, 48000, 2);
    {
        evo::EvoAudioOut out("test-normal", 1000);
        CHECK(out.start());
        out.format(48000, 2);
        out.push(second.data(), second.size());
        out.allow(true);
        CHECK(within(2000, [] { return count("test-normal", kWritten) == 192000; }));
        CHECK(out.priority() == evo::EvoAudioOut::kPriorityNormal);
        out.stop();
    }
    evo::EvoAudioOut out("test-spin", 3000);
    char group[] = "/tmp/entry-aad-test-group-XXXXXX";
    close(mkstemp(group));
    out.realTime(group);
    CHECK(out.start());
    out.format(48000, 2);
    CHECK(out.priority() == evo::EvoAudioOut::kPriorityNormal && !inGroup(group));  // not before it opens
    out.push(second.data(), second.size());
    out.allow(true);
    CHECK(within(2000, [] { return count("test-spin", kWritten) == 192000; }));
    const int at = out.priority();
    CHECK(at == evo::EvoAudioOut::kPriorityRealTime || at == evo::EvoAudioOut::kPriorityRefused);
    const long writer = inGroup(group);  // a thread of this process, not the one that asked
    CHECK(writer > 0 && writer != getpid() && access(("/proc/self/task/" + std::to_string(writer)).c_str(), F_OK) == 0);
    CHECK(truncate(group, 0) == 0);
    stuck("test-spin", 1);
    const long long waits = count("test-spin", kWaits);
    out.push(second.data(), second.size());
    usleep(300000);
    const long long turns = count("test-spin", kWaits) - waits;
    CHECK(turns > 0 && turns < 3000);  // about a hundred quick turns per 100 ms, then a millisecond's sleep each
    CHECK(out.priority() == (at == evo::EvoAudioOut::kPriorityRealTime ? evo::EvoAudioOut::kPriorityGivenUp
                                                                       : evo::EvoAudioOut::kPriorityRefused));
    stuck("test-spin", 0);
    CHECK(within(2000, [] { return count("test-spin", kWritten) == 2 * 192000; }));
    out.stop();
    CHECK(!inGroup(group));  // not again while nothing took the priority back
    unlink(group);
    puts("PASS car audio, the music's writing thread: real-time once open, never spinning when the writes stall");
}

// A timer that wakes nobody when the output has room: the waits end by themselves, soon enough that the sound given
// ahead is never cut (90 ms in the output here, the car's holds 46; a wait of 100 ms cuts it each time).
void checkLostWakeUps() {
    const char* const name = "test-deaf";
    realtime(name);
    buffer(name, 90);
    deaf(name, 1);
    evo::EvoAudioOut out(name, 3000);
    out.realTime();
    CHECK(out.start());
    out.format(48000, 2);
    const std::vector<uint8_t> music = pcm(1500, 48000, 2);
    out.push(music.data(), music.size());
    out.allow(true);
    usleep(1200000);  // less than what it was given: no cut is the sound's own end
    CHECK(count(name, kUnderruns) == 0 && out.takeCuts() == 0);
    CHECK(count(name, kWritten) > 48000 * 4);
    out.stop();
    puts("PASS car audio, wake-ups lost: the output kept fed");
}

// The music acked as the car plays it (core/played_acks.hpp, AASession): the output says how much of what it was given
// left its queue, written or dropped, and its format's bytes a second; the queue keeps room for the lead and the
// phone's whole window whatever its message size; and a phone held to them plays on the car's clock: nothing
// dropped, the output never ran dry, never more than the lead and the window waiting.
void checkPlayedCounts() {
    const size_t kSecond = 48000 * 2 * 2;
    uint32_t given = 1, taken = 1, perSecond = 0;
    {
        evo::EvoAudioOut out("test-counts", 1000);
        CHECK(out.start());
        out.format(48000, 2);
        out.counts(given, taken, perSecond);
        CHECK(given == 0 && taken == 0 && perSecond == kSecond);
        const std::vector<uint8_t> part(7, 0x11);  // a frame and 3 bytes: the 3 cut off, taken at once
        out.push(part.data(), part.size());
        out.counts(given, taken, perSecond);
        CHECK(given == 7 && taken == 3);
        const std::vector<uint8_t> second = pcm(1000, 48000, 2);
        out.push(second.data(), second.size());  // past the second that may wait: the oldest bytes dropped, taken
        out.counts(given, taken, perSecond);
        CHECK(given == 7 + kSecond && given - taken == kSecond);
        out.allow(true);
        CHECK(within(2000, [&] {
            out.counts(given, taken, perSecond);
            return taken == given;
        }));
        CHECK(out.played() == kSecond);
        out.allow(false);  // what waits when the route goes is dropped, so is what clear() and a new format drop
        out.push(second.data(), second.size());
        out.clear();
        out.push(second.data(), second.size());
        out.format(16000, 1);
        out.counts(given, taken, perSecond);
        CHECK(given == 7 + 3 * kSecond && taken == given && perSecond == 32000);  // the format of the moment
    }
    {
        // Sound placed at its time (platform/music_clock.hpp) on an output not open yet is reckoned as if it played
        // from now, and how late it is not known yet (kNoTime). Too early: silence before it, never counted as given
        // or taken (the phone's acks follow its own sound); too late: nothing dropped before the output opens.
        evo::EvoAudioOut out("test-timed", 2000, false, 0);
        out.format(48000, 2);
        const std::vector<uint8_t> message = pcm(100, 48000, 2);
        bool corrected = false;
        uint32_t now = evo::monoMs();
        CHECK(out.pushAt(message.data(), message.size(), now + 1000, 80, true, corrected) == evo::EvoAudioOut::kNoTime);
        CHECK(corrected);
        out.counts(given, taken, perSecond);
        CHECK(given == message.size() && taken == 0);
        now = evo::monoMs();
        // 1.1 s late, after the silence and the first sound: nothing dropped before the opening.
        CHECK(out.pushAt(message.data(), message.size(), now, 80, true, corrected) == evo::EvoAudioOut::kNoTime);
        CHECK(!corrected);
        out.counts(given, taken, perSecond);
        CHECK(given == 2 * message.size() && taken == 0);
        unsigned silenceMs = 0, silences = 0, droppedMs = 0, drops = 0;
        out.takeTimed(silenceMs, silences, droppedMs, drops);
        CHECK(silenceMs >= 990 && silenceMs <= 1010 && silences == 1 && droppedMs == 0 && drops == 0);
        out.takeTimed(silenceMs, silences, droppedMs, drops);
        CHECK(silenceMs == 0 && silences == 0);
        // Within the tolerance: appended as it is.
        now = evo::monoMs();
        out.pushAt(message.data(), message.size(), now + 1200 - 30, 80, true, corrected);
        out.takeTimed(silenceMs, silences, droppedMs, drops);
        CHECK(!corrected && silences == 0 && drops == 0);
        out.clear();
        out.counts(given, taken, perSecond);
        CHECK(given == 3 * message.size() && taken == given);  // the silence went with it, never counted
    }
    {
        // On an output that plays, the first sound placed after the opening is put right exactly (what waited was
        // reckoned from its pushes, the output started later), the next ones within the tolerance; silence goes
        // before the sound it delays, which waits behind it. Late sound is dropped down to its time, or kept and
        // heard late when the caller says so (its latency grows by it).
        const char* const name = "test-timed-open";
        realtime(name);
        evo::EvoAudioOut out(name, 3000, false, 0);
        out.format(44100, 2);
        CHECK(out.start());
        out.allow(true);
        const std::vector<uint8_t> sound = pcm(100, 44100, 2);
        bool corrected = true;
        CHECK(out.pushAt(sound.data(), sound.size(), evo::monoMs(), 80, true, corrected) == evo::EvoAudioOut::kNoTime);
        CHECK(!corrected);
        CHECK(within(1000, [&] { return out.isOpen(); }));
        const int late = out.pushAt(sound.data(), sound.size(), evo::monoMs() + 400, 80, true, corrected);
        CHECK(corrected && late < -250 && late > -400);
        usleep(40000);
        out.counts(given, taken, perSecond);
        CHECK(given - taken == sound.size());  // behind the silence, not taken yet
        const int soon = out.pushAt(sound.data(), sound.size(), evo::monoMs() + out.aheadMs(evo::monoMs()) + 20, 80,
                                    true, corrected);
        CHECK(!corrected && soon <= -12 && soon >= -28);  // within the tolerance once the opening was put right
        unsigned silenceMs = 0, silences = 0, droppedMs = 0, drops = 0;
        out.takeTimed(silenceMs, silences, droppedMs, drops);
        // 300 ms late: kept and heard late when asked, dropped down to its time otherwise.
        const unsigned before = out.aheadMs(evo::monoMs());
        const int kept = out.pushAt(sound.data(), sound.size(), evo::monoMs() + before - 300, 80, false, corrected);
        CHECK(!corrected && kept >= 290 && kept <= 310);
        out.takeTimed(silenceMs, silences, droppedMs, drops);
        CHECK(drops == 0 && out.aheadMs(evo::monoMs()) >= before + 80);
        const unsigned now = out.aheadMs(evo::monoMs());
        const int dropped = out.pushAt(sound.data(), sound.size(), evo::monoMs() + now - 300, 80, true, corrected);
        CHECK(corrected && dropped >= 290 && dropped <= 310);
        out.takeTimed(silenceMs, silences, droppedMs, drops);
        CHECK(drops == 1 && droppedMs >= 290 && droppedMs <= 310);
        CHECK(within(3000, [&] {
            out.counts(given, taken, perSecond);
            return given == taken;
        }));
        CHECK(count(name, kUnderruns) == 0);
        out.stop();
    }
    {
        // The room: a 400 ms lead and 11 messages of 200 ms, 2.6 s past the second that may wait, wait whole while
        // the route is not the car's answer; one more drops the oldest.
        evo::EvoAudioOut out("test-room", 1000);
        out.roomFor(11, 400);
        const std::vector<uint8_t> message = pcm(200, 48000, 2);
        for (int i = 0; i < 13; ++i) {
            out.push(message.data(), message.size());
        }
        out.counts(given, taken, perSecond);
        CHECK(given == 13 * message.size() && taken == 0);
        out.push(message.data(), message.size());
        out.counts(given, taken, perSecond);
        CHECK(taken == message.size());
    }
    {
        // The service's music output keeps the lead, the phone's window and the message one more ack lets in, in
        // bytes of the car's 44.1 kHz: 200 ms of the phone's 48 kHz are 8820 frames once converted.
        evo::CarAudio car;
        CHECK(!evo::CarAudio::takenQuery(aa::channel::kGuidanceAudio, &given, &taken, &perSecond, &car));  // at once
        evo::CarAudio::onAudio(aa::channel::kMediaAudio, aa::AudioEvent::kStart, 0, nullptr, 0, &car);
        const std::vector<uint8_t> message = pcm(200, 48000, 2);
        const unsigned whole = aa::PlayedAcks::kWindow + 1 + kLeadMs / 200;
        for (unsigned i = 0; i < whole; ++i) {
            evo::CarAudio::onAudio(aa::channel::kMediaAudio, aa::AudioEvent::kData, 0, message.data(), message.size(),
                                   &car);
        }
        CHECK(evo::CarAudio::takenQuery(aa::channel::kMediaAudio, &given, &taken, &perSecond, &car));
        CHECK(perSecond == 44100 * 4 && given == whole * 8820 * 4 && taken == unstampedTaken(false, perSecond));
    }
    // A phone that sends a 10 ms message whenever its window allows, acked as AASession acks them, on an output that
    // plays on the clock, for 2 s; then the same music converted to 44.1 kHz before the output, as the service does,
    // the counts and the acks in bytes of 44.1 kHz.
    for (int converted = 0; converted < 2; ++converted) {
        const char* const name = converted ? "test-window-44k" : "test-window";
        const uint32_t second = converted ? 44100 * 4 : kSecond;
        realtime(name);
        evo::EvoAudioOut out(name, 1000);
        out.roomFor(aa::PlayedAcks::kWindow + 1, kLeadMs);
        if (converted) {
            out.format(44100, 2);
        }
        CHECK(out.start());
        out.allow(true);
        aa::PlayedAcks acks;
        aa::RateConverter converter(48000, 44100, 2);
        const std::vector<uint8_t> message = pcm(10, 48000, 2);
        std::vector<uint8_t> piece;
        const size_t ahead = aa::PlayedAcks::leadBytes(second, kLeadMs) + aa::PlayedAcks::kWindow * message.size();
        size_t sent = 0, mostWaiting = 0;
        const uint32_t start = evo::monoMs();
        while (evo::monoMs() - start < 2000) {
            out.counts(given, taken, perSecond);
            acks.due(taken, aa::PlayedAcks::leadBytes(perSecond, kLeadMs), evo::monoMs());
            while (acks.size() < aa::PlayedAcks::kWindow) {
                piece = message;
                if (converted) {
                    piece.clear();
                    converter.convert(message.data(), message.size(), piece);
                }
                out.push(piece.data(), piece.size());
                out.counts(given, taken, perSecond);
                acks.add(given, evo::monoMs());
                acks.due(taken, aa::PlayedAcks::leadBytes(perSecond, kLeadMs), evo::monoMs());
                sent += piece.size();
            }
            mostWaiting = std::max(mostWaiting, static_cast<size_t>(given - taken));
            usleep(2000);
        }
        out.counts(given, taken, perSecond);
        const unsigned long long played = out.played();
        out.stop();
        CHECK(perSecond == second);
        CHECK(count(name, kUnderruns) == 0);
        CHECK(taken - played <= 3840);  // nothing dropped: what left the queue was written, but the chunk in hand
        CHECK(mostWaiting <= ahead + message.size() && acks.forced() == 0);
        CHECK(played >= second * 3 / 2);                    // it played all along, after its start
        CHECK(sent <= played + ahead + second / 5 + 3840);  // held: what played, the lead, the window, ALSA's 200 ms
    }
    puts(
        "PASS car audio, music acked as played: the output's counts and format, its room for the lead and the "
        "phone's window, a phone held to them plays on the car's clock without a drop or an underrun, at 48 kHz and "
        "converted to 44.1 kHz");
}

// A phone that sends its music as it plays it, as the phones seen do (#393): a message of 1881 frames (42.65 ms at the
// car's 44.1 kHz) each time one is due on the clock, never ahead, and after a stall of the link, at once, all those the
// stall held back. Acked as AASession acks its music.
struct LivePhone {
    static const unsigned kFrames = 1881, kRate = 44100;

    evo::EvoAudioOut& out;
    aa::PlayedAcks acks;
    std::vector<uint8_t> message;
    uint32_t start;
    unsigned sent;

    explicit LivePhone(evo::EvoAudioOut& o) : out(o), message(kFrames * 4, 0x11), start(evo::monoMs()), sent(0) {}

    void runFor(unsigned ms) {
        const uint32_t begin = evo::monoMs();
        do {
            uint32_t given = 0, taken = 0, perSecond = 0;
            const unsigned due =
                1 + static_cast<unsigned>(static_cast<uint64_t>(evo::monoMs() - start) * kRate / (kFrames * 1000));
            while (sent < due) {
                out.push(message.data(), message.size());
                out.counts(given, taken, perSecond);
                acks.add(given, evo::monoMs());
                ++sent;
            }
            out.counts(given, taken, perSecond);
            acks.due(taken, aa::PlayedAcks::leadBytes(perSecond, kLeadMs), evo::monoMs());
            usleep(2000);
        } while (evo::monoMs() - begin < ms);
    }
    // The link stalls: nothing arrives for that long, the phone plays on.
    void stall(unsigned ms) { usleep(ms * 1000); }
};

// One run of the music through the stalls, on an output that plays on the clock. False when a count is not the
// expected one: a PC that held this test's own thread back for long cuts the music too, so the caller tries again.
bool musicThroughStalls(const char* name) {
    realtime(name);
    evo::EvoAudioOut out(name, evo::kMediaWaitMs, false, evo::kMediaGatherMs);  // as the service builds its music's
    out.roomFor(aa::PlayedAcks::kWindow + 1, kLeadMs);
    out.format(LivePhone::kRate, 2);
    CHECK(out.start());
    out.allow(true);
    LivePhone phone(out);
    // Nothing is played while the music gathers; it plays within half a second of the gather's end.
    phone.runFor(evo::kMediaGatherMs / 2);
    const bool gathered = out.played() == 0;
    phone.runFor(evo::kMediaGatherMs / 2 + 500);
    bool ok = gathered && out.played() > 0;
    // Stalls shorter than what was gathered (xexu059's G20 saw 150 to 400 ms, #393): the music plays through them,
    // and no ack waits its second out.
    const unsigned stalls[] = {150, 250, 300};
    for (unsigned stall : stalls) {
        phone.stall(stall);
        phone.runFor(800);
    }
    ok = ok && count(name, kUnderruns) == 0 && out.takeCuts() == 0 && phone.acks.forced() == 0;
    // A stall longer than what was gathered cuts the music, once, and the cut is counted; it then plays on.
    phone.stall(evo::kMediaGatherMs + 400);
    phone.runFor(evo::kMediaGatherMs + 500);
    ok = ok && count(name, kUnderruns) == 1 && out.takeCuts() == 1 && out.takeCuts() == 0;
    const unsigned long long played = out.played();
    phone.runFor(300);
    ok = ok && out.played() > played;
    out.stop();
    return ok;
}

// A phone that stamps its music as it captures it, placed on its clock as the service places it (MusicClock,
// EvoAudioOut::pushAt), on a car that plays on the clock.
struct StampedPhone {
    static const unsigned kFrames = 1881, kRate = 44100;
    static const int64_t kPhoneUs = 71854024975LL;  // the phone's clock less the car's

    evo::EvoAudioOut& out;
    evo::MusicClock clock;
    std::vector<uint8_t> message;
    int64_t startUs;
    unsigned next;  // the next message to capture

    static int64_t nowUs() {
        struct timespec t;
        clock_gettime(CLOCK_MONOTONIC, &t);
        return static_cast<int64_t>(t.tv_sec) * 1000000 + t.tv_nsec / 1000;
    }
    StampedPhone(evo::EvoAudioOut& o, bool usb)
        : out(o), clock(evo::MusicClock::latencyFor(usb)), message(kFrames * 4, 0x11), startUs(nowUs()), next(0) {}
    int64_t captureUs(unsigned i) const { return startUs + static_cast<int64_t>(i) * kFrames * 1000000 / kRate; }
    void send(unsigned i) {
        const int64_t now = nowUs();
        int64_t playAt = 0;
        const uint32_t stampMs = static_cast<uint32_t>((captureUs(i) + kPhoneUs) / 1000);
        if (clock.place(now, stampMs, kFrames, kRate, playAt)) {
            bool corrected = false;
            const int late = out.pushAt(message.data(), message.size(), static_cast<uint32_t>(playAt / 1000),
                                        clock.tolerance(), clock.dropsLate(), corrected);
            clock.heard(now, late == evo::EvoAudioOut::kNoTime ? +evo::MusicClock::kNoError : late, corrected);
        }
    }
    // Every message captured by now is sent, but those in [lostFrom, lostTo), which the phone lost.
    void runFor(unsigned ms, unsigned lostFrom = 0, unsigned lostTo = 0) {
        const int64_t until = nowUs() + static_cast<int64_t>(ms) * 1000;
        do {
            while (captureUs(next) <= nowUs()) {
                if (next < lostFrom || next >= lostTo) {
                    send(next);
                }
                ++next;
            }
            usleep(2000);
        } while (nowUs() < until);
    }
    // The link holds everything for that long: what is captured meanwhile comes after it, at once.
    void stall(unsigned ms) { usleep(ms * 1000); }
    // When sound pushed now will be heard, from now.
    int aheadMs() { return static_cast<int>(out.aheadMs(evo::monoMs())); }
};

// One run, false when a count is not the expected one (a PC that held this test's own thread back cuts the music too:
// the caller tries again). A stall shorter than the latency is not heard. A longer one cuts the sound, which comes
// back late, nothing of it dropped (CarPlay's re-buffer): the latency, and the lead, grown by what it was late. Sound
// the phone lost becomes silence, the lead the same, not less. The phone's acks count its own sound only.
bool musicOnTheClock(const char* name, bool usb) {
    realtime(name);
    buffer(name, usb ? kCarBufferMs : 0);  // 0.2 s leaves no room for the usual 200 ms of the fake
    evo::EvoAudioOut out(name, evo::kMediaWaitMs, false, 0);
    out.roomFor(aa::PlayedAcks::kWindow + 1, kLeadMs);
    out.format(StampedPhone::kRate, 2);
    CHECK(out.start());
    out.allow(true);
    out.realTime();
    StampedPhone phone(out, usb);
    const int latency = static_cast<int>(evo::MusicClock::latencyFor(usb) / 1000);
    unsigned silenceMs = 0, silences = 0, droppedMs = 0, drops = 0;
    char said[640] = "";
    size_t at = 0;
    bool ok = true;
    // One step: the lead, the underruns, the silence and the drops since the last one, kept for a failure's line.
    auto step = [&](const char* what, int leadLow, int leadHigh, long long cutsLow, long long cutsHigh,
                    unsigned silencesLow, unsigned silencesHigh, unsigned silenceLow, unsigned silenceHigh,
                    unsigned dropsHigh, unsigned droppedHigh) {
        const int lead = phone.aheadMs();
        const long long cuts = count(name, kUnderruns);
        out.takeTimed(silenceMs, silences, droppedMs, drops);
        const evo::MusicClockStats s = phone.clock.stats();
        const bool good = lead > leadLow && lead < leadHigh && cuts >= cutsLow && cuts <= cutsHigh &&
                          silences >= silencesLow && silences <= silencesHigh && silenceMs >= silenceLow &&
                          silenceMs <= silenceHigh && drops <= dropsHigh && droppedMs <= droppedHigh;
        if (at < sizeof(said)) {
            at += static_cast<size_t>(snprintf(
                said + at, sizeof(said) - at,
                "%s%s lead %d cuts %lld silence %u ms (%u) dropped %u ms (%u) latency %d kept %u%s", at ? "; " : "",
                what, lead, cuts, silenceMs, silences, droppedMs, drops, s.latencyMs, s.kept, good ? "" : " <- off"));
        }
        ok = ok && good;
        return s;
    };
    const unsigned most = 100000;
    phone.runFor(1600);
    // The start: its silence, then the opening's own delay put right exactly (a few ms dropped, of that silence).
    step("start", latency - 100, latency + 100, 0, 0, 1, 2, static_cast<unsigned>(latency) - 100, most, 1, 50);
    // A stall shorter than the latency: not heard.
    phone.stall(static_cast<unsigned>(latency) * 6 / 10);
    phone.runFor(1000);
    step("short stall", latency - 100, latency + 100, 0, 0, 0, 0, 0, 0, 0, 0);
    // A stall 0.6 s longer than the latency: cut, then heard late, nothing dropped: the latency grows by what it was
    // late (about 600 ms).
    phone.stall(static_cast<unsigned>(latency) + 600);
    phone.runFor(1200);
    const evo::MusicClockStats grown =
        step("long stall", latency + 450, latency + 750, 1, 1000, 0, 1000, 0, most, 0, 0);
    ok = ok && grown.kept >= 1 && grown.latencyMs > latency + 450 && grown.latencyMs < latency + 750;
    // 300 ms the phone lost: silence where it was missing, the lead the same. The silence is the loss less the
    // error of the moment (within kHardMs: this test does not convert, so no speed takes it up).
    const long long cuts = count(name, kUnderruns);
    const unsigned from = phone.next + 5;
    phone.runFor(1600, from, from + 7);
    step("300 ms lost", latency + 450, latency + 750, cuts, cuts, 1, 1000, 300 - evo::MusicClock::kHardMs - 20,
         300 + evo::MusicClock::kHardMs, 0, 0);
    // The phone's acks: what waits of its own sound, about the lead, never the silence put in.
    uint32_t given = 0, taken = 0, perSecond = 0;
    out.counts(given, taken, perSecond);
    ok = ok && given - taken <= perSecond * static_cast<uint32_t>(grown.latencyMs + 100) / 1000;
    out.stop();
    if (!ok) {
        fprintf(stderr, "music clock run %s: %s; waiting %u of %u bytes a second\n", name, said, given - taken,
                perSecond);
    }
    return ok;
}

void checkMusicOnTheClock() {
    const char* const names[2][3] = {{"test-clock-1", "test-clock-2", "test-clock-3"},
                                     {"test-clock-usb-1", "test-clock-usb-2", "test-clock-usb-3"}};
    for (int usb = 0; usb < 2; ++usb) {
        bool ok = false;
        for (unsigned i = 0; i < 3 && !ok; ++i) {
            ok = musicOnTheClock(names[usb][i], usb != 0);
        }
        CHECK(ok);
    }
    puts(
        "PASS car audio, music clock: a phone's stamped music heard a fixed time after it was captured, 0.8 s over "
        "the unit's Wi-Fi and 0.2 s over USB; a stall "
        "shorter than that not heard, a longer one heard late with nothing dropped and the latency grown by it, sound "
        "the phone lost made silence with the same lead; the phone's acks count its own sound only");
}

void checkMusicReserve() {
    // With 100 ms gathered, what the music had before: ALSA's own 200 ms, and the same stalls cut it.
    {
        const char* const name = "test-thin";
        realtime(name);
        evo::EvoAudioOut out(name, evo::kMediaWaitMs);
        out.format(LivePhone::kRate, 2);
        CHECK(out.start());
        out.allow(true);
        LivePhone phone(out);
        phone.runFor(800);
        CHECK(out.played() > 0);
        phone.stall(350);
        phone.runFor(600);
        CHECK(count(name, kUnderruns) >= 1 && out.takeCuts() >= 1);
        out.stop();
    }
    const char* const names[] = {"test-reserve-1", "test-reserve-2", "test-reserve-3"};
    bool ok = false;
    for (unsigned i = 0; i < 3 && !ok; ++i) {
        ok = musicThroughStalls(names[i]);
    }
    CHECK(ok);
    puts(
        "PASS car audio, the music's reserve: a phone that sends its music as it plays it, the gather before "
        "playing, Wi-Fi stalls of 150 to 300 ms not heard, no ack forced, a stall longer than the gather cut once "
        "and counted; with 100 ms, a stall of 350 ms cuts");
}

// The car's ConnectionMaster, as far as the requests go: what is sent is recorded with the outputs open at that
// moment; tables come when the test says, or, once the service closes, in pump() with the answers, from a model of
// the car's table (a build of an entertainment connection takes the place of the one playing).
class FakePort : public evo::VmostPort {
public:
    explicit FakePort(evo::CarAudio& car)
        : refuseShadow(false),
          failSends(false),
          failNext(0),
          pumps(0),
          car_(car),
          shadowOn_(false),
          shadows_(0),
          answerInPump_(false),
          answered_(0) {}
    int send(evo::VmostMsgOut& m) override {
        CHECK(m.fblock == A::kConnectionMasterFblock && m.inst == A::kConnectionMasterInstance && m.addr == 0xFFFF);
        if (failSends || failNext > 0) {
            failNext -= failNext > 0 ? 1 : 0;
            return -1;
        }
        Sent s;
        s.fkt = m.fkt;
        s.op = m.op;
        s.data.assign(m.data, m.data + m.len);
        if (!routesFile.empty() && m.fkt == A::kBuildFkt && !A::isEntertainment((m.data[2] << 8) | m.data[3])) {
            char text[64];
            CHECK(evo::readRegularTextFile(routesFile.c_str(), text, sizeof(text)) > 0);
            const std::vector<uint16_t> kept = A::readConnections(text);
            CHECK(std::count(kept.begin(), kept.end(), (m.data[2] << 8) | m.data[3]) == 1);  // before it goes
        }
        s.mediaOpen = count(evo::kMediaPcm, kOpenNow) != 0;
        s.guidanceOpen = count(evo::kGuidancePcm, kOpenNow) != 0;
        s.voiceOpen = count(evo::kVoicePcm, kOpenNow) != 0;
        sent.push_back(s);
        return 0;
    }
    int shadow(uint8_t fblock, uint8_t inst, bool on) override {
        CHECK(fblock == A::kConnectionMasterFblock && inst == A::kConnectionMasterInstance);
        ++shadows_;
        if (on && refuseShadow) {
            return -1;
        }
        shadowOn_ = on;
        return 0;
    }
    bool linked() override { return !failSends; }  // failSends: vmostd is gone; failNext: it refused, still there
    void pump(int ms) override {
        ++pumps;
        while (answerInPump_ && answered_ < sent.size()) {
            const Sent s = sent[answered_++];
            if (s.fkt == A::kTableFkt) {
                deliverTable();
                continue;
            }
            const uint16_t target = static_cast<uint16_t>((s.data[2] << 8) | s.data[3]);
            if (s.fkt == A::kBuildFkt) {
                if (target != A::kGuidanceConnection && target != A::kSpeechConnection) {
                    car.erase(
                        std::remove_if(car.begin(), car.end(),
                                       [](uint16_t c) { return c == A::kMediaConnection || A::isEntertainment(c); }),
                        car.end());
                }
                car.push_back(target);
            } else {
                car.erase(std::remove(car.begin(), car.end(), target), car.end());
            }
            deliver(s.fkt, A::kOpResultAck, std::vector<uint8_t>(s.data.begin(), s.data.begin() + 2));
        }
        usleep(static_cast<useconds_t>(ms) * 100);
    }
    void deliver(uint16_t fkt, uint32_t op, const std::vector<uint8_t>& data) {
        evo::VmostMsgView v;
        v.addr = 0x100;
        v.fblock = A::kConnectionMasterFblock;
        v.inst = A::kConnectionMasterInstance;
        v.fkt = fkt;
        v.op = op;
        v.len = static_cast<uint16_t>(data.size());
        v.data = data.data();
        CHECK(car_.wants(v));
        car_.onMessage(v);
    }
    void deliverTable() {
        std::vector<uint8_t> t(2, 0);
        for (uint16_t c : car) {
            t.push_back(static_cast<uint8_t>(c >> 8));
            t.push_back(static_cast<uint8_t>(c));
            t.push_back(1);
        }
        deliver(A::kTableFkt, A::kOpStatus, t);
    }
    // The car's table is now this one, and the service is told.
    void table(std::initializer_list<uint16_t> connections) {
        car.assign(connections.begin(), connections.end());
        deliverTable();
    }
    // The last request sent, and its connection.
    uint16_t lastConnection() const { return static_cast<uint16_t>((sent.back().data[2] << 8) | sent.back().data[3]); }
    void grantLast() {
        deliver(sent.back().fkt, A::kOpResultAck,
                std::vector<uint8_t>(sent.back().data.begin(), sent.back().data.begin() + 2));
    }
    void refuseLast() {
        std::vector<uint8_t> e(sent.back().data.begin(), sent.back().data.begin() + 2);
        e.push_back(0x41);
        deliver(sent.back().fkt, A::kOpErrorAck, e);
    }
    // Every build and removal sent since `from` granted, the car's table left as it is.
    void answerAll(size_t from) {
        for (size_t i = from; i < sent.size(); ++i) {
            if (sent[i].fkt != A::kTableFkt) {
                deliver(sent[i].fkt, A::kOpResultAck,
                        std::vector<uint8_t>(sent[i].data.begin(), sent[i].data.begin() + 2));
            }
        }
    }
    bool lastIsGet() const { return !sent.empty() && sent.back().fkt == A::kTableFkt; }
    // The builds or removals (fkt) of a connection sent since `from`.
    unsigned requests(size_t from, uint16_t fkt, uint16_t connection) const {
        unsigned n = 0;
        for (size_t i = from; i < sent.size(); ++i) {
            const bool same = sent[i].fkt == fkt && sent[i].data.size() == 4 &&
                              ((sent[i].data[2] << 8) | sent[i].data[3]) == connection;
            n += same ? 1 : 0;
        }
        return n;
    }

    struct Sent {
        uint16_t fkt;
        uint32_t op;
        std::vector<uint8_t> data;
        bool mediaOpen, guidanceOpen, voiceOpen;  // the outputs when it was sent
    };
    std::vector<Sent> sent;
    std::vector<uint16_t> car;
    bool refuseShadow;
    bool failSends;
    int failNext;            // that many sends refused by vmostd
    std::string routesFile;  // where each route must be named before it is asked for
    int pumps;
    bool shadowOn() const { return shadowOn_; }
    int shadows() const { return shadows_; }
    void answerInPump() {
        answerInPump_ = true;
        answered_ = sent.size();
    }

private:
    evo::CarAudio& car_;
    bool shadowOn_;
    int shadows_;
    bool answerInPump_;
    size_t answered_;
};

unsigned g_losses;
void onLoss(void*) {
    ++g_losses;
}

void tick(evo::CarAudio& car, FakePort& port) {
    car.tick(evo::monoMs(), port);
}

// A /proc with one process, named as given.
std::string fakeProc(const char* name) {
    char dir[] = "/tmp/entry-car-audio-proc-XXXXXX";
    CHECK(mkdtemp(dir));
    const std::string pid = std::string(dir) + "/1234";
    CHECK(mkdir(pid.c_str(), 0700) == 0);
    FILE* f = fopen((pid + "/comm").c_str(), "w");
    CHECK(f && fprintf(f, "%s\n", name) > 0 && fclose(f) == 0);
    return dir;
}

// A started service whose start check passed, a session that declared the sinks, and the phone's music held on 0x315
// with FM before it.
void musicPlays(evo::CarAudio& car, FakePort& port);
void musicHeld(evo::CarAudio& car, FakePort& port) {
    CHECK(car.start(onLoss, nullptr));
    tick(car, port);
    CHECK(port.lastIsGet());
    port.table({0x001});
    musicPlays(car, port);
}
// The session and its music, on a service whose start check passed.
void musicPlays(evo::CarAudio& car, FakePort& port) {
    CHECK(evo::CarAudio::pathQuery(&car));
    tick(car, port);
    port.table({0x001});
    evo::CarAudio::onAudio(9, aa::AudioEvent::kStart, 0, nullptr, 0, &car);
    const std::vector<uint8_t> music = pcm(300, 48000, 2);
    evo::CarAudio::onAudio(9, aa::AudioEvent::kData, 0, music.data(), music.size(), &car);
    tick(car, port);
    CHECK(port.lastIsGet());
    port.table({0x001});
    tick(car, port);
    CHECK(port.sent.back().fkt == A::kBuildFkt && port.lastConnection() == A::kMediaConnection);
    port.grantLast();
    tick(car, port);
    port.table({A::kMediaConnection});
    tick(car, port);
}

// A started service whose start check passed, with the radio playing, and a session that declared the sinks.
void sessionReady(evo::CarAudio& car, FakePort& port) {
    CHECK(car.start(onLoss, nullptr));
    tick(car, port);
    port.table({0x001});
    CHECK(evo::CarAudio::pathQuery(&car));
    tick(car, port);
    CHECK(port.lastIsGet());
    port.table({0x001});
}

// The music at the rate of the configuration the phone's start names: the discovery offers one, 48 kHz
// (aa::kMediaRate), converted to the car's 44.1 kHz (300 ms: 14400 frames in, 13230 out); one not offered is not
// played. The lead and the room the music's acks rest on, in bytes of the 44.1 kHz it plays at.
// The service's own path (platform/music_clock.hpp). Music not stamped (configuration 0) plays as it comes and holds no
// picture; stamped music is placed on the phone's clock, and a picture stamped on that clock is due about the latency
// after it, less the decoder's time, once the car plays the music; the session's end forgets it.
void checkStampedMusic(bool usb) {
    realtime(evo::kMediaPcm);  // the car's output plays on its clock: what waits there is what the latency holds
    buffer(evo::kMediaPcm, kCarBufferMs);
    evo::CarAudio car;
    car.setUsb(usb);
    CHECK(car.ackLeadMs() == (usb ? 100u : 700u));
    FakePort port(car);
    musicHeld(car, port);
    const std::vector<uint8_t> message(2048 * 4, 0x11);  // 2048 frames at 48 kHz: 42.67 ms
    const uint64_t messageUs = 2048 * 1000000ULL / 48000;
    const uint64_t phoneUs = 900000000000ULL;  // the phone's clock at the first message
    const int latency = static_cast<int>(evo::MusicClock::latencyFor(usb) / 1000);
    const uint32_t start = evo::monoMs();
    unsigned sent = 0;
    uint32_t dueMs = 0;
    bool anyHeld = false;
    // The phone's own pace: message n when n of them have played.
    auto pace = [&]() {
        const uint32_t at = start + static_cast<uint32_t>(sent * messageUs / 1000);
        const int32_t left = static_cast<int32_t>(at - evo::monoMs());
        if (left > 0) {
            usleep(static_cast<useconds_t>(left) * 1000);
        }
    };
    for (; evo::monoMs() - start < 1200; ++sent) {
        pace();
        evo::CarAudio::onAudio(9, aa::AudioEvent::kData, 0, message.data(), message.size(), &car);
        anyHeld = car.pictureDue(phoneUs + sent * messageUs, dueMs) || anyHeld;
    }
    CHECK(!anyHeld && !car.clockStats().stamped);
    bool held = false;
    int ahead = 0;
    for (const uint32_t from = evo::monoMs(); evo::monoMs() - from < 2600; ++sent) {
        pace();
        const uint64_t at = phoneUs + sent * messageUs;
        evo::CarAudio::onAudio(9, aa::AudioEvent::kData, static_cast<uint32_t>(at / 1000), message.data(),
                               message.size(), &car);
        held = car.pictureDue(at, dueMs);
        ahead = static_cast<int32_t>(dueMs - evo::monoMs());
    }
    const evo::MusicClockStats s = car.clockStats();
    if (!(s.stamped && !s.unusable && s.pictures == 1 && held && ahead > latency - 300 && ahead < latency + 100)) {
        fprintf(stderr, "stamped music: stamped %d unusable %d pictures %d held %d, due in %d ms\n", s.stamped,
                s.unusable, s.pictures, held, ahead);
    }
    CHECK(s.stamped && !s.unusable && s.pictures == 1);
    CHECK(held && ahead > latency - 300 && ahead < latency + 100);
    uint32_t given = 0, taken = 0, perSecond = 0;
    // The acks: what waits here right after a message came is a little more than the lead, so that it is acked about a
    // tenth of a second later: not at once, as with a lead longer than the latency, nor near the forced second.
    CHECK(evo::CarAudio::takenQuery(aa::channel::kMediaAudio, &given, &taken, &perSecond, &car));
    const int waits = static_cast<int>(static_cast<int32_t>(given - taken) * 1000LL / perSecond);
    if (waits <= latency - 100 || waits >= latency + 60) {
        fprintf(stderr, "stamped music: %d ms wait for a latency of %d ms\n", waits, latency);
    }
    CHECK(waits > latency - 100 && waits < latency + 60);
    // A stall of 1.6 s, then what the phone held back at once: the first message comes later than the latency
    // allows, is kept, and the latency grows by it. The acks' lead grows with it (takenQuery counts the latency above
    // its base as taken): what the phone is not acked for stays about the base latency, not the 1.6 s that wait.
    usleep(1600 * 1000);
    for (const uint32_t from = evo::monoMs(); evo::monoMs() - from < 1500; ++sent) {
        pace();
        const uint64_t at = phoneUs + sent * messageUs;
        evo::CarAudio::onAudio(9, aa::AudioEvent::kData, static_cast<uint32_t>(at / 1000), message.data(),
                               message.size(), &car);
    }
    const evo::MusicClockStats grown = car.clockStats();
    CHECK(evo::CarAudio::takenQuery(aa::channel::kMediaAudio, &given, &taken, &perSecond, &car));
    const uint32_t pending = given - taken;
    const uint32_t most = static_cast<uint32_t>(static_cast<uint64_t>(perSecond) * (latency + 120) / 1000);
    if (!(grown.kept >= 1 && grown.latencyMs > 1400 && grown.latencyMs < 1900 && pending < most)) {
        fprintf(stderr, "stamped music after a stall: kept %u, latency %d ms, %u of %u bytes a second not acked\n",
                grown.kept, grown.latencyMs, pending, perSecond);
    }
    CHECK(grown.kept >= 1 && grown.latencyMs > 1400 && grown.latencyMs < 1900);
    CHECK(pending < most);  // about 1.4 s without the lead following the latency
    car.sessionEnded();
    CHECK(!car.clockStats().stamped);
    port.answerInPump();
    car.finish(port);
    car.stop();
}

void checkMediaRate() {
    CHECK(aa::kMediaRate == 48000);
    for (uint32_t config = 0; config <= 1; ++config) {
        evo::CarAudio car;
        FakePort port(car);
        sessionReady(car, port);
        const long long written = count(evo::kMediaPcm, kWritten), opens = count(evo::kMediaPcm, kOpens);
        const unsigned rate = aa::kMediaRate;
        const std::vector<uint8_t> music = pcm(300, rate, 2);
        evo::CarAudio::onAudio(9, aa::AudioEvent::kStart, config, nullptr, 0, &car);
        evo::CarAudio::onAudio(9, aa::AudioEvent::kData, 0, music.data(), music.size(), &car);
        uint32_t given = 0, taken = 0, perSecond = 0;
        CHECK(evo::CarAudio::takenQuery(aa::channel::kMediaAudio, &given, &taken, &perSecond, &car));
        const size_t before = port.sent.size();
        if (config != 0) {
            // Not offered: its rate is not known. Nothing waits (each message acked as it comes), nothing is asked.
            CHECK(given == taken);
            tick(car, port);
            usleep(200000);
            tick(car, port);
            CHECK(port.requests(before, A::kBuildFkt, A::kMediaConnection) == 0);
            CHECK(count(evo::kMediaPcm, kOpens) == opens && count(evo::kMediaPcm, kWritten) == written);
        } else {
            CHECK(perSecond == evo::kCarRate * 4 && given == 13230 * 4 && taken == unstampedTaken(false, perSecond));
            tick(car, port);
            CHECK(port.lastIsGet());
            port.table({0x001});
            tick(car, port);
            CHECK(port.lastConnection() == A::kMediaConnection);
            port.grantLast();
            tick(car, port);
            CHECK(within(evo::kMediaGatherMs + 1500,
                         [&] { return count(evo::kMediaPcm, kWritten) == written + 13230 * 4; }));
            CHECK(count(evo::kMediaPcm, kRate) == evo::kCarRate && count(evo::kMediaPcm, kChannels) == 2);
            port.table({A::kMediaConnection});
        }
        port.answerInPump();
        car.finish(port);
        car.stop();
    }
    {
        // 40 ms messages of the phone (7680 bytes at 48 kHz) are 7056 bytes at 44.1 kHz: the lead is 176.4 bytes a
        // millisecond (700 ms over the unit's Wi-Fi: 123480 bytes), and the queue keeps that lead at its most (the
        // music clock's latency above its base added, kMediaLeadMostMs), the phone's window and the message one more
        // ack lets in, and no more, while the route is not the car's yes.
        evo::CarAudio car;
        evo::CarAudio::onAudio(9, aa::AudioEvent::kStart, 0, nullptr, 0, &car);
        const std::vector<uint8_t> message = pcm(40, 48000, 2);
        const uint32_t second = 44100 * 2 * 2, converted = 7056;
        CHECK(message.size() == 7680 && aa::PlayedAcks::leadBytes(second, car.ackLeadMs()) == 123480);
        const uint32_t room = static_cast<uint32_t>(static_cast<uint64_t>(second) * evo::kMediaLeadMostMs / 1000);
        const unsigned whole = aa::PlayedAcks::kWindow + 1 + room / converted;
        for (unsigned i = 0; i < whole; ++i) {
            evo::CarAudio::onAudio(9, aa::AudioEvent::kData, 0, message.data(), message.size(), &car);
        }
        uint32_t given = 0, taken = 0, perSecond = 0;
        CHECK(evo::CarAudio::takenQuery(aa::channel::kMediaAudio, &given, &taken, &perSecond, &car));
        const uint32_t counted = unstampedTaken(false, second);
        CHECK(perSecond == second && given == whole * converted && taken == counted);
        evo::CarAudio::onAudio(9, aa::AudioEvent::kData, 0, message.data(), message.size(), &car);
        CHECK(evo::CarAudio::takenQuery(aa::channel::kMediaAudio, &given, &taken, &perSecond, &car));
        CHECK(taken > counted && taken <= counted + converted);  // the oldest frames beyond that room, dropped
    }
    puts(
        "PASS car audio, music rate: the phone's 48 kHz, the one configuration offered, played converted to the "
        "car's 44.1 kHz, a configuration not offered not played; lead and room in bytes of 44.1 kHz");
}

// The Assistant's voice (the prompts' channel while the phone's microphone is open, and its answer): on tts under
// 0x319, Siri's route and output, nothing on carplay_alt; 0x319 given back once tts is closed. During a call, or once
// the car refused 0x319 or tts never opened: carplay_alt under 0x31A, as every prompt, and the sound box goes on.
void checkVoice() {
    const std::vector<uint8_t> voice = pcm(400, 16000, 1);
    {
        evo::CarAudio car;
        FakePort port(car);
        sessionReady(car, port);
        const long long onTts = count(evo::kVoicePcm, kWritten), onAlt = count(evo::kGuidancePcm, kWritten);
        const long long altOpens = count(evo::kGuidancePcm, kOpens);
        car.microphone(true);
        evo::CarAudio::onAudio(8, aa::AudioEvent::kStart, 0, nullptr, 0, &car);
        evo::CarAudio::onAudio(8, aa::AudioEvent::kData, 0, voice.data(), voice.size(), &car);
        tick(car, port);
        CHECK(port.sent.back().fkt == A::kBuildFkt && port.lastConnection() == A::kSpeechConnection);
        usleep(200000);
        CHECK(count(evo::kVoicePcm, kOpenNow) == 0);  // nothing before the car's yes
        port.grantLast();
        tick(car, port);
        CHECK(within(2000, [&] { return count(evo::kVoicePcm, kWritten) == onTts + 12800; }));
        CHECK(count(evo::kVoicePcm, kRate) == 16000 && count(evo::kVoicePcm, kChannels) == 1);
        port.table({0x001, A::kSpeechConnection});
        car.microphone(false);
        evo::CarAudio::onAudio(8, aa::AudioEvent::kStop, 0, nullptr, 0, &car);
        const size_t before = port.sent.size();
        CHECK(within(4000, [&] {
            tick(car, port);
            if (port.lastIsGet()) {
                port.table({0x001, A::kSpeechConnection});
            }
            return port.requests(before, A::kRemoveFkt, A::kSpeechConnection) == 1;
        }));
        CHECK(!port.sent.back().voiceOpen && !port.sent.back().guidanceOpen);  // tts closed before it went back
        CHECK(count(evo::kGuidancePcm, kWritten) == onAlt && count(evo::kGuidancePcm, kOpens) == altOpens);
        port.car.assign(1, 0x001);
        port.grantLast();
        port.answerInPump();
        car.finish(port);
        car.stop();
    }
    {
        // The phone wants the microphone as the voice ends and the capture is busy: 0x319 goes back without its 1.5 s.
        evo::CarAudio car;
        FakePort port(car);
        sessionReady(car, port);
        const long long onTts = count(evo::kVoicePcm, kWritten);
        car.microphone(true);
        evo::CarAudio::onAudio(8, aa::AudioEvent::kStart, 0, nullptr, 0, &car);
        evo::CarAudio::onAudio(8, aa::AudioEvent::kData, 0, voice.data(), voice.size(), &car);
        tick(car, port);
        port.grantLast();
        tick(car, port);
        CHECK(within(2000, [&] { return count(evo::kVoicePcm, kWritten) == onTts + 12800; }));
        port.table({0x001, A::kSpeechConnection});
        const size_t before = port.sent.size();
        evo::CarAudio::onAudio(8, aa::AudioEvent::kStop, 0, nullptr, 0, &car);
        const uint32_t stopped = evo::monoMs();
        CHECK(within(4000, [&] {
            car.microphoneBlocked();
            tick(car, port);
            if (port.lastIsGet()) {
                port.table({0x001, A::kSpeechConnection});
            }
            return port.requests(before, A::kRemoveFkt, A::kSpeechConnection) == 1;
        }));
        CHECK(evo::monoMs() - stopped < A::kGuidanceTailMs);
        CHECK(!port.sent.back().voiceOpen);  // its last words played, tts closed before it went back
        port.car.assign(1, 0x001);
        port.grantLast();
        port.answerInPump();
        car.finish(port);
        car.stop();
    }
    {
        // The phone's Assistant listens, the radio playing: 0x319 once the car's capture is open, nothing opened under
        // it; given back when the Assistant ends.
        evo::CarAudio car;
        FakePort port(car);
        sessionReady(car, port);
        const size_t before = port.sent.size();
        const long long opens = count(evo::kVoicePcm, kOpens);
        car.assistant(true);
        car.microphone(true);
        tick(car, port);
        CHECK(port.requests(before, A::kBuildFkt, A::kSpeechConnection) == 0);
        car.capture(true);
        tick(car, port);
        CHECK(port.requests(before, A::kBuildFkt, A::kSpeechConnection) == 1);
        port.grantLast();
        port.table({0x001, A::kSpeechConnection});
        tick(car, port);
        car.microphone(false);
        tick(car, port);
        CHECK(port.requests(before, A::kRemoveFkt, A::kSpeechConnection) == 0);
        car.assistant(false);
        tick(car, port);
        CHECK(port.requests(before, A::kRemoveFkt, A::kSpeechConnection) == 1);
        CHECK(count(evo::kVoicePcm, kOpens) == opens && count(evo::kVoicePcm, kOpenNow) == 0);
        port.car.assign(1, 0x001);
        port.grantLast();
        port.answerInPump();
        car.finish(port);
        car.stop();
    }
    {
        // During a call: carplay_alt under 0x31A, 0x319 never asked.
        evo::CarAudio car;
        FakePort port(car);
        sessionReady(car, port);
        car.callChanged(true);
        car.microphone(true);
        const size_t before = port.sent.size();
        const long long onAlt = count(evo::kGuidancePcm, kWritten);
        evo::CarAudio::onAudio(8, aa::AudioEvent::kStart, 0, nullptr, 0, &car);
        evo::CarAudio::onAudio(8, aa::AudioEvent::kData, 0, voice.data(), voice.size(), &car);
        tick(car, port);
        CHECK(port.lastConnection() == A::kGuidanceConnection);
        port.grantLast();
        tick(car, port);
        CHECK(within(2000, [&] { return count(evo::kGuidancePcm, kWritten) == onAlt + 12800; }));
        CHECK(port.requests(before, A::kBuildFkt, A::kSpeechConnection) == 0);
        port.table({0x001, A::kGuidanceConnection});  // the read the grant asked
        port.answerInPump();
        car.finish(port);
        car.stop();
    }
    {
        // The car refuses 0x319: the same voice on carplay_alt under 0x31A, the next one too; nothing refused.
        evo::CarAudio car;
        FakePort port(car);
        sessionReady(car, port);
        const size_t before = port.sent.size();
        const long long onAlt = count(evo::kGuidancePcm, kWritten);
        car.microphone(true);
        evo::CarAudio::onAudio(8, aa::AudioEvent::kStart, 0, nullptr, 0, &car);
        evo::CarAudio::onAudio(8, aa::AudioEvent::kData, 0, voice.data(), voice.size(), &car);
        tick(car, port);
        CHECK(port.lastConnection() == A::kSpeechConnection);
        port.refuseLast();
        tick(car, port);
        CHECK(port.sent.back().fkt == A::kBuildFkt && port.lastConnection() == A::kGuidanceConnection);
        port.grantLast();
        tick(car, port);
        CHECK(within(2000, [&] { return count(evo::kGuidancePcm, kWritten) == onAlt + 12800; }));
        evo::CarAudio::onAudio(8, aa::AudioEvent::kStop, 0, nullptr, 0, &car);
        evo::CarAudio::onAudio(8, aa::AudioEvent::kStart, 0, nullptr, 0, &car);  // the next one, within the tail
        evo::CarAudio::onAudio(8, aa::AudioEvent::kData, 0, voice.data(), voice.size(), &car);
        CHECK(within(2000, [&] { return count(evo::kGuidancePcm, kWritten) == onAlt + 2 * 12800; }));
        CHECK(port.requests(before, A::kBuildFkt, A::kSpeechConnection) == 1);
        port.table({0x001, A::kGuidanceConnection});  // the read the grant asked
        CHECK(evo::CarAudio::pathQuery(&car));        // the next session still has its sound through Android Auto
        port.answerInPump();
        car.finish(port);
        car.stop();
    }
    {
        // tts never opens (another player holds it): 0x319 given back, the voice to 0x31A; nothing refused.
        refuseOpens(evo::kVoicePcm, -1);
        evo::CarAudio car;
        FakePort port(car);
        sessionReady(car, port);
        const size_t before = port.sent.size();
        const long long opens = count(evo::kVoicePcm, kOpens), written = count(evo::kVoicePcm, kWritten);
        car.microphone(true);
        evo::CarAudio::onAudio(8, aa::AudioEvent::kStart, 0, nullptr, 0, &car);
        evo::CarAudio::onAudio(8, aa::AudioEvent::kData, 0, voice.data(), voice.size(), &car);
        tick(car, port);
        port.grantLast();
        tick(car, port);
        usleep(300000);  // tried, refused
        CHECK(count(evo::kVoicePcm, kOpens) == opens && count(evo::kVoicePcm, kWritten) == written);
        car.tick(evo::monoMs() + evo::EvoAudioOut::kOpenFailMs + 100, port);
        CHECK(port.requests(before, A::kRemoveFkt, A::kSpeechConnection) == 1);
        CHECK(port.requests(before, A::kBuildFkt, A::kGuidanceConnection) == 1);
        refuseOpens(evo::kVoicePcm, 0);
        CHECK(evo::CarAudio::pathQuery(&car));
        port.answerAll(before);
        port.table({0x001, A::kGuidanceConnection});  // 0x319 gone, 0x31A listed
        port.answerInPump();
        car.finish(port);
        car.stop();
    }
    puts(
        "PASS car audio, the Assistant's voice: on tts under 0x319, given back once tts is closed, and kept while the "
        "Assistant listens; during a call, refused or tts held: carplay_alt under 0x31A, the sound box kept");
}

void checkCarAudio() {
    const std::string noCarPlay = fakeProc("btmbt"), carPlay = fakeProc("CARPLAY");
    // CARPLAY not running when a session asks: Bluetooth for that session, said once; the next one looks again. A
    // refusal of the car later is said too.
    {
        evo::CarAudio::setCarForTest(noCarPlay.c_str());
        evo::CarAudio car;
        FakePort port(car);
        CHECK(car.start(onLoss, nullptr));
        tick(car, port);
        port.table({0x001});
        CHECK(!evo::CarAudio::pathQuery(&car));
        CHECK(!evo::CarAudio::pathQuery(&car));
        evo::CarAudio::setCarForTest(carPlay.c_str());
        CHECK(evo::CarAudio::pathQuery(&car));
        tick(car, port);
        port.table({0x001});
        evo::CarAudio::onAudio(9, aa::AudioEvent::kStart, 0, nullptr, 0, &car);
        const std::vector<uint8_t> music = pcm(100, 48000, 2);
        evo::CarAudio::onAudio(9, aa::AudioEvent::kData, 0, music.data(), music.size(), &car);
        tick(car, port);
        port.table({0x001});
        tick(car, port);
        CHECK(port.lastConnection() == A::kMediaConnection);
        g_losses = 0;
        port.refuseLast();
        tick(car, port);
        CHECK(g_losses == 1 && !evo::CarAudio::pathQuery(&car));
        port.table({0x001});  // not empty at once, nor at the end of the time that judges the refusal: it counts
        usleep((A::kJudgeMs + 50) * 1000);
        tick(car, port);
        port.table({0x001});
        tick(car, port);
        CHECK(!evo::CarAudio::pathQuery(&car));
        car.finish(port);
    }
    // The ConnectionMaster never answers: refused after kCheckMs, said why; nothing was built.
    {
        evo::CarAudio car;
        FakePort port(car);
        CHECK(car.start(onLoss, nullptr));
        const uint32_t now = evo::monoMs();
        car.tick(now, port);
        CHECK(!evo::CarAudio::pathQuery(&car));
        car.tick(now + A::kCheckMs, port);
        CHECK(!evo::CarAudio::pathQuery(&car));
        port.table({0x001});  // too late: refused for the service's life
        CHECK(!evo::CarAudio::pathQuery(&car));
        car.finish(port);
        CHECK(port.sent.size() == 1 && port.sent[0].fkt == A::kTableFkt && !port.shadowOn());
    }
    // vmostd refuses the copy of the ConnectionMaster's messages: refused, and never deregistered.
    {
        evo::CarAudio car;
        FakePort port(car);
        port.refuseShadow = true;
        CHECK(car.start(onLoss, nullptr));
        tick(car, port);
        CHECK(!evo::CarAudio::pathQuery(&car) && port.sent.empty());
        car.finish(port);
        CHECK(port.shadows() == 1);
    }
    // vmostd refuses a request once: it is not taken as sent, and goes again 500 ms later.
    {
        evo::CarAudio car;
        FakePort port(car);
        CHECK(car.start(onLoss, nullptr));
        tick(car, port);
        port.table({0x001});
        CHECK(evo::CarAudio::pathQuery(&car));
        tick(car, port);
        port.table({0x001});
        evo::CarAudio::onAudio(9, aa::AudioEvent::kStart, 0, nullptr, 0, &car);
        const std::vector<uint8_t> music = pcm(100, 48000, 2);
        evo::CarAudio::onAudio(9, aa::AudioEvent::kData, 0, music.data(), music.size(), &car);
        tick(car, port);
        port.table({0x001});
        port.failNext = 1;
        tick(car, port);
        CHECK(port.lastIsGet());  // the build vmostd did not take
        const uint32_t refusedAt = evo::monoMs();
        CHECK(within(1500, [&] {
            tick(car, port);
            return port.sent.back().fkt == A::kBuildFkt;
        }));
        CHECK(evo::monoMs() - refusedAt >= A::kResendMs - 20 && port.lastConnection() == A::kMediaConnection);
        port.car.assign(1, A::kMediaConnection);
        port.grantLast();  // answered: nothing left that the service would wait for at its end
        port.answerInPump();
        car.finish(port);
        CHECK(port.car.empty());
    }
    evo::CarAudio car;
    FakePort port(car);
    CHECK(car.start(onLoss, nullptr));
    CHECK(!evo::CarAudio::pathQuery(&car));  // the table not read yet: Bluetooth for this session, nothing said
    tick(car, port);
    CHECK(port.shadowOn() && port.sent.size() == 1 && port.sent[0].fkt == A::kTableFkt);
    port.table({0x001});  // the radio plays
    CHECK(evo::CarAudio::pathQuery(&car));
    tick(car, port);
    CHECK(port.lastIsGet());  // the session's fresh table
    port.table({0x001});
    // The phone's music: its stream starts (configuration 0, 48 kHz), its first sound asks for the route; nothing
    // plays before the car's yes.
    evo::CarAudio::onAudio(9, aa::AudioEvent::kStart, 0, nullptr, 0, &car);
    const std::vector<uint8_t> music = pcm(300, 48000, 2);
    evo::CarAudio::onAudio(9, aa::AudioEvent::kData, 0, music.data(), music.size(), &car);
    tick(car, port);
    CHECK(port.lastIsGet());
    port.table({0x001});
    tick(car, port);
    CHECK(port.sent.back().fkt == A::kBuildFkt && port.lastConnection() == A::kMediaConnection);
    usleep(200000);
    CHECK(count(evo::kMediaPcm, kOpens) == 0);
    port.grantLast();
    tick(car, port);
    // 300 ms at 44.1 kHz, played once the music's gather gives up waiting for more
    CHECK(within(evo::kMediaGatherMs + 1500, [] { return count(evo::kMediaPcm, kWritten) == 52920; }));
    CHECK(count(evo::kMediaPcm, kRate) == 44100 && count(evo::kMediaPcm, kChannels) == 2);
    port.table({0x315});  // the radio left: it is the one to build again
    tick(car, port);
    // A prompt (configuration 0: 16 kHz mono) over it: its own route and output.
    evo::CarAudio::onAudio(8, aa::AudioEvent::kStart, 0, nullptr, 0, &car);
    const std::vector<uint8_t> prompt = pcm(400, 16000, 1);
    evo::CarAudio::onAudio(8, aa::AudioEvent::kData, 0, prompt.data(), prompt.size(), &car);
    tick(car, port);
    CHECK(port.sent.back().fkt == A::kBuildFkt && port.lastConnection() == A::kGuidanceConnection);
    port.grantLast();
    tick(car, port);
    CHECK(within(2000, [] { return count(evo::kGuidancePcm, kWritten) == 12800; }));
    CHECK(count(evo::kGuidancePcm, kRate) == 16000 && count(evo::kGuidancePcm, kChannels) == 1);
    // Another source picked in iDrive, a key left to it since Android Auto last took the screen: the music's output
    // closes, the phone is told once.
    g_losses = 0;
    car.screenOwned(true);
    car.driverInput();
    car.screenOwned(true);  // still on screen: not taken anew, what the driver did stands
    port.table({0x0C7, 0x31A});
    tick(car, port);
    CHECK(g_losses == 1);
    CHECK(within(500, [] { return count(evo::kMediaPcm, kOpenNow) == 0; }));
    tick(car, port);
    CHECK(g_losses == 1);
    // The phone plays again: the route asked again; then the service stops with it and the prompt route held: the
    // outputs closed first, then both given back, Bluetooth audio (which it replaced this time) built again, the table
    // read to see them gone, the copy deregistered.
    evo::CarAudio::onAudio(9, aa::AudioEvent::kStart, 0, nullptr, 0, &car);
    evo::CarAudio::onAudio(9, aa::AudioEvent::kData, 0, music.data(), music.size(), &car);
    tick(car, port);
    port.table({0x0C7, 0x31A});
    tick(car, port);
    CHECK(port.lastConnection() == A::kMediaConnection);
    port.grantLast();
    tick(car, port);
    port.table({0x315, 0x31A});
    tick(car, port);
    CHECK(within(2000, [] { return count(evo::kMediaPcm, kOpenNow) == 1; }));
    const size_t before = port.sent.size();
    port.answerInPump();
    car.finish(port);
    CHECK(port.sent.size() >= before + 3);
    const FakePort::Sent& rebuild = port.sent[before];
    const FakePort::Sent& remove = port.sent[before + 1];
    CHECK(rebuild.fkt == A::kBuildFkt && rebuild.data[2] == 0x00 && rebuild.data[3] == 0xC7);
    CHECK(remove.fkt == A::kRemoveFkt && remove.data[3] == 0x1A);
    CHECK(!rebuild.mediaOpen && !rebuild.guidanceOpen && !remove.guidanceOpen);  // closed before they went back
    CHECK(port.sent.back().fkt == A::kTableFkt);
    CHECK(port.car == std::vector<uint16_t>(1, 0x0C7));
    CHECK(!port.shadowOn() && port.shadows() == 2);
    car.stop();
    CHECK(count(evo::kMediaPcm, kOpenNow) == 0 && count(evo::kGuidancePcm, kOpenNow) == 0);
    // A session that ends: its music route goes back only once its output is closed, also when ALSA is still opening
    // it.
    for (int slow = 0; slow < 2; ++slow) {
        openDelay(slow ? 100 : 0);
        evo::CarAudio held;
        FakePort heldPort(held);
        musicHeld(held, heldPort);
        CHECK(within(2000, [] { return count(evo::kMediaPcm, kOpenNow) == 1; }));
        held.sessionEnded();
        CHECK(within(1000, [&] {
            tick(held, heldPort);
            return heldPort.sent.back().fkt == A::kBuildFkt;
        }));
        CHECK(!heldPort.sent.back().mediaOpen && heldPort.lastConnection() == 0x001);
        openDelay(0);
        heldPort.car.assign(1, 0x001);  // FM built again in its place
        heldPort.grantLast();
        heldPort.answerInPump();
        held.finish(heldPort);
        CHECK(heldPort.car == std::vector<uint16_t>(1, 0x001));
        held.stop();
    }
    // The audio knob pressed, then the music's route gone with nothing in its place: the driver switched the sound
    // off. The phone is told at once, nothing is asked again (without the knob it would be, 2 s later, untold).
    {
        evo::CarAudio knob;
        FakePort knobPort(knob);
        musicHeld(knob, knobPort);
        g_losses = 0;
        knob.audioButton();
        knobPort.table({});
        tick(knob, knobPort);
        CHECK(g_losses == 1);
        knob.stop();
    }
    // iDrive's last source brought back in the music's place just after the phone came. The driver had only opened
    // Android Auto, more than 5 s before (what they did in iDrive ended when it took the screen): not their choice. The
    // phone is told nothing and the route is asked again 2 s later, the table read first.
    {
        evo::CarAudio own;
        FakePort ownPort(own);
        musicHeld(own, ownPort);
        g_losses = 0;
        own.driverInput();
        own.screenOwned(false);
        own.screenOwned(true);
        usleep((A::kInputMs + 100) * 1000);
        const size_t from = ownPort.sent.size();
        ownPort.table({0x0C7});
        tick(own, ownPort);
        CHECK(g_losses == 0 && !evo::CarAudio::musicOnRoute(&own));
        CHECK(within(A::kReaskMs + 2000, [&] {
            tick(own, ownPort);
            if (ownPort.sent.size() > from && ownPort.lastIsGet()) {
                ownPort.table({0x0C7});
                tick(own, ownPort);
            }
            return ownPort.requests(from, A::kBuildFkt, A::kMediaConnection) == 1;
        }));
        CHECK(g_losses == 0);
        own.stop();
    }
    // The wheel's track rocker goes to the phone only while the car plays its music (EvoKnob's track keys): not before
    // the route is granted, yes while held, no once another source took it, nor once given back at the session's end.
    {
        evo::CarAudio tracks;
        FakePort tracksPort(tracks);
        CHECK(!evo::CarAudio::musicOnRoute(&tracks));
        musicHeld(tracks, tracksPort);
        CHECK(evo::CarAudio::musicOnRoute(&tracks));
        tracks.driverInput();
        tracksPort.table({0x001});  // the radio picked in iDrive
        tick(tracks, tracksPort);
        CHECK(!evo::CarAudio::musicOnRoute(&tracks));
        tracks.stop();
        evo::CarAudio ended;
        FakePort endedPort(ended);
        musicHeld(ended, endedPort);
        ended.sessionEnded();
        CHECK(!evo::CarAudio::musicOnRoute(&ended));
        ended.stop();
    }
    // The vMOST link lost with the music playing: the output closes at once, the next sessions keep Bluetooth.
    {
        evo::CarAudio lost;
        FakePort lostPort(lost);
        musicHeld(lost, lostPort);
        CHECK(within(2000, [] { return count(evo::kMediaPcm, kOpenNow) == 1; }));
        g_losses = 0;
        bool muted = true;
        CHECK(lost.carMute(muted) && !muted);
        lost.connectionLost();
        CHECK(!lost.carMute(muted));  // its table is no longer followed
        CHECK(g_losses == 1);         // the phone pauses its music
        CHECK(within(500, [] { return count(evo::kMediaPcm, kOpenNow) == 0; }));
        CHECK(!evo::CarAudio::pathQuery(&lost));
        lost.stop();
    }
    // vmostd is gone while the service closes: it does not wait for answers that cannot come, nor on the connection.
    {
        evo::CarAudio refusing;
        FakePort refusingPort(refusing);
        musicHeld(refusing, refusingPort);
        CHECK(within(2000, [] { return count(evo::kMediaPcm, kOpenNow) == 1; }));
        refusingPort.failSends = true;
        refusingPort.pumps = 0;
        closeDelay(100);  // the output's closing takes a moment: the service waits for it, not on the connection
        const uint32_t start = evo::monoMs();
        refusing.finish(refusingPort);
        closeDelay(0);
        CHECK(evo::monoMs() - start < evo::kCloseWaitMs + 500 && refusingPort.pumps == 0);
        refusing.stop();
    }
    // vmostd refuses a send once while the service closes, the connection still there: tried again, given back.
    {
        evo::CarAudio again;
        FakePort againPort(again);
        musicHeld(again, againPort);
        againPort.answerInPump();
        againPort.failNext = 1;
        const uint32_t start = evo::monoMs();
        again.finish(againPort);
        CHECK(evo::monoMs() - start >= A::kResendMs && againPort.car == std::vector<uint16_t>(1, 0x001));
        again.stop();
    }
    // A new prompt's start drops what the last one left waiting for its route.
    {
        evo::CarAudio prompts;
        FakePort promptsPort(prompts);
        CHECK(prompts.start(onLoss, nullptr));
        tick(prompts, promptsPort);
        promptsPort.table({0x001});
        CHECK(evo::CarAudio::pathQuery(&prompts));
        tick(prompts, promptsPort);
        promptsPort.table({0x001});
        const long long before = count(evo::kGuidancePcm, kWritten);
        evo::CarAudio::onAudio(8, aa::AudioEvent::kStart, 0, nullptr, 0, &prompts);
        const std::vector<uint8_t> first = pcm(400, 16000, 1), second = pcm(100, 16000, 1);
        evo::CarAudio::onAudio(8, aa::AudioEvent::kData, 0, first.data(), first.size(), &prompts);
        tick(prompts, promptsPort);
        CHECK(promptsPort.lastConnection() == A::kGuidanceConnection);
        evo::CarAudio::onAudio(8, aa::AudioEvent::kStop, 0, nullptr, 0, &prompts);
        evo::CarAudio::onAudio(8, aa::AudioEvent::kStart, 0, nullptr, 0, &prompts);
        evo::CarAudio::onAudio(8, aa::AudioEvent::kData, 0, second.data(), second.size(), &prompts);
        promptsPort.grantLast();
        tick(prompts, promptsPort);
        CHECK(within(1000, [&] { return count(evo::kGuidancePcm, kWritten) == before + 3200; }));
        usleep(300000);
        CHECK(count(evo::kGuidancePcm, kWritten) == before + 3200);
        promptsPort.answerInPump();
        prompts.finish(promptsPort);
        prompts.stop();
    }
    // The controller reader has not started 5 s after the service: Bluetooth for that session, said once; the next
    // session asks again.
    {
        evo::CarAudio late;
        FakePort latePort(late);
        CHECK(late.start(onLoss, nullptr));
        CHECK(!evo::CarAudio::pathQuery(&late));
        usleep((A::kCheckMs + 100) * 1000);
        CHECK(!evo::CarAudio::pathQuery(&late) && !evo::CarAudio::pathQuery(&late));
        tick(late, latePort);
        latePort.table({0x001});
        CHECK(evo::CarAudio::pathQuery(&late));
        latePort.answerInPump();
        late.finish(latePort);
    }
}

// The refusal lines: one per service run for the run, one for a reason of a session; nothing while the car's answer
// is awaited, nothing when it is a yes.
void checkLines(const char* logPath) {
    FILE* f = fopen(logPath, "r");
    CHECK(f);
    char line[512];
    unsigned lines = 0;
    const char* const reasons[] = {
        "BMW's CarPlay program is not running",      "the car refused its media route",
        "the car's ConnectionMaster did not answer", "vmostd refused a copy of the ConnectionMaster's messages",
        "the vMOST link to the car was lost",        "the controller reader's vMOST connection has not started",
    };
    unsigned seen[sizeof(reasons) / sizeof(reasons[0])] = {0};
    while (fgets(line, sizeof(line), f)) {
        if (strstr(line, "sound through Android Auto refused:")) {
            ++lines;
            for (size_t i = 0; i < sizeof(reasons) / sizeof(reasons[0]); ++i) {
                seen[i] += strstr(line, reasons[i]) ? 1 : 0;
            }
        }
    }
    fclose(f);
    for (size_t i = 0; i < sizeof(reasons) / sizeof(reasons[0]); ++i) {
        if (seen[i] != 1) {
            fprintf(stderr, "reason seen %u times: %s\n", seen[i], reasons[i]);
        }
        CHECK(seen[i] == 1);
    }
    CHECK(lines == sizeof(reasons) / sizeof(reasons[0]));
    puts("PASS car audio: one line says why, once per service and once for a session's reason");
}

// The first music of a start, nothing playing in the car: its route is given back and asked again for iDrive's track
// menu, the output opened only for the second one, with the music that waited, and the phone never told of a loss.
void checkMusicFromNothing() {
    evo::CarAudio car;
    FakePort port(car);
    const unsigned opens = count(evo::kMediaPcm, kOpens);
    g_losses = 0;
    CHECK(car.start(onLoss, nullptr));
    tick(car, port);
    port.table({0x084, 0x085});
    CHECK(evo::CarAudio::pathQuery(&car));
    tick(car, port);
    port.table({0x084, 0x085});
    evo::CarAudio::onAudio(9, aa::AudioEvent::kStart, 0, nullptr, 0, &car);
    const std::vector<uint8_t> music = pcm(300, 48000, 2);
    evo::CarAudio::onAudio(9, aa::AudioEvent::kData, 0, music.data(), music.size(), &car);
    const size_t from = port.sent.size();
    port.answerInPump();  // from here, the model of the car answers: its table, the builds and the removals
    unsigned turns = 0;
    CHECK(within(3000, [&] {
        tick(car, port);
        port.pump(1);
        ++turns;
        const bool held = evo::CarAudio::musicOnRoute(&car);
        CHECK(held || count(evo::kMediaPcm, kOpens) == opens);  // never opened before it is there to stay
        return held;
    }));
    CHECK(port.requests(from, A::kBuildFkt, A::kMediaConnection) == 2);
    CHECK(port.requests(from, A::kRemoveFkt, A::kMediaConnection) == 1);
    CHECK(within(2000, [&] {
        tick(car, port);
        return count(evo::kMediaPcm, kOpens) == opens + 1;
    }));
    for (int i = 0; i < 20; ++i) {
        tick(car, port);
        port.pump(1);
    }
    CHECK(evo::CarAudio::musicOnRoute(&car) && g_losses == 0);
    CHECK(port.requests(from, A::kBuildFkt, A::kMediaConnection) == 2);  // once
    car.stop();
}

}  // namespace

// A file holds a line that contains text (the log written so far, stdout flushed first).
static bool fileHas(const char* path, const char* text) {
    FILE* f = fopen(path, "r");
    if (!f) {
        return false;
    }
    char line[512];
    bool found = false;
    while (!found && fgets(line, sizeof(line), f)) {
        found = strstr(line, text) != nullptr;
    }
    fclose(f);
    return found;
}

// Who serves CarPlay's source, as CarPlaySource::owner says it.
evo::audio::SourceOwner g_owner;
evo::audio::SourceOwner sourceOwner(void* user) {
    CHECK(user == &g_owner);
    return g_owner;
}

void checkSourceOwner() {
    typedef evo::audio::SourceOwner Owner;
    const std::string noCarPlay = fakeProc("btmbt"), carPlay = fakeProc("CARPLAY");
    char path[] = "/tmp/entry-car-audio-owner-XXXXXX";
    const int fd = mkstemp(path);
    CHECK(fd >= 0);
    fflush(stdout);
    const int console = dup(1);
    CHECK(console >= 0 && dup2(fd, 1) >= 0);
    // Without CARPLAY (a unit without Wi-Fi) as with one that serves nothing (CarPlay not activated): Bluetooth while
    // nobody serves the source, then the music on 0x315 through the service's own, though iDrive built it already.
    for (const std::string& proc : {noCarPlay, carPlay}) {
        evo::CarAudio::setCarForTest(proc.c_str());
        g_owner = Owner::kNobodyYet;
        evo::CarAudio car;
        FakePort port(car);
        car.setSource(sourceOwner, &g_owner);
        CHECK(car.start(onLoss, nullptr));
        CHECK(!car.settled());
        tick(car, port);
        CHECK(!car.settled());  // the car's table is awaited
        port.table({0x084, 0x085});
        CHECK(!car.settled() && !evo::CarAudio::pathQuery(&car));
        g_owner = Owner::kService;
        CHECK(!car.settled());  // the routes know it at the next turn
        tick(car, port);
        CHECK(car.settled() && evo::CarAudio::pathQuery(&car));
        tick(car, port);
        port.table({0x084, 0x085, A::kMediaConnection});
        const std::vector<uint8_t> music = pcm(300, 48000, 2);
        evo::CarAudio::onAudio(9, aa::AudioEvent::kStart, 0, nullptr, 0, &car);
        evo::CarAudio::onAudio(9, aa::AudioEvent::kData, 0, music.data(), music.size(), &car);
        tick(car, port);
        port.table({0x084, 0x085, A::kMediaConnection});
        tick(car, port);
        CHECK(port.sent.back().fkt == A::kBuildFkt && port.lastConnection() == A::kMediaConnection);
        port.grantLast();
        tick(car, port);
        CHECK(evo::CarAudio::musicOnRoute(&car));
        CHECK(within(2000, [] { return count(evo::kMediaPcm, kOpenNow) == 1; }));
        port.answerInPump();
        car.finish(port);
        car.stop();
        CHECK(car.settled());  // nothing to wait for any more
    }
    // CARPLAY's: its answer and its process are both needed, as a program that stopped serves nothing.
    {
        evo::CarAudio::setCarForTest(carPlay.c_str());
        g_owner = Owner::kCarPlay;
        evo::CarAudio car;
        FakePort port(car);
        car.setSource(sourceOwner, &g_owner);
        CHECK(car.start(onLoss, nullptr));
        tick(car, port);
        port.table({0x001});
        CHECK(car.settled() && evo::CarAudio::pathQuery(&car));
        evo::CarAudio::setCarForTest(noCarPlay.c_str());
        CHECK(!evo::CarAudio::pathQuery(&car));
        port.answerInPump();
        car.finish(port);
        car.stop();
    }
    // The table refused sound for want of the source (0x315 left there): read anew once the service serves it.
    {
        g_owner = Owner::kNobodyYet;
        evo::CarAudio car;
        FakePort port(car);
        car.setSource(sourceOwner, &g_owner);
        CHECK(car.start(onLoss, nullptr));
        tick(car, port);
        port.table({A::kMediaConnection});
        tick(car, port);
        CHECK(!evo::CarAudio::pathQuery(&car));
        g_owner = Owner::kService;
        tick(car, port);
        CHECK(port.lastIsGet() && port.sent.size() == 2);
        port.table({A::kMediaConnection});
        CHECK(car.settled() && evo::CarAudio::pathQuery(&car));
        port.answerInPump();
        car.finish(port);
        car.stop();
    }
    fflush(stdout);
    dup2(console, 1);
    close(console);
    close(fd);
    CHECK(fileHas(path, "refused: nothing serves CarPlay's source yet;"));
    CHECK(fileHas(path, "refused: BMW's CarPlay program is not running;"));
    unlink(path);
    puts(
        "PASS car audio, who serves CarPlay's source: Bluetooth while nobody does, then the music on 0x315 without "
        "CARPLAY; CARPLAY's only while it runs; a refusal from before looked at again");
}

// The steps logged in the maintenance profile, for a grant and its giving back; without it, not one line.
void checkDetails() {
    for (int on = 0; on < 2; ++on) {
        char path[] = "/tmp/entry-car-audio-details-XXXXXX";
        const int fd = mkstemp(path);
        CHECK(fd >= 0);
        fflush(stdout);
        const int console = dup(1);
        CHECK(console >= 0 && dup2(fd, 1) >= 0);
        {
            evo::CarAudio car;
            FakePort port(car);
            car.keepLogs(on != 0);
            musicHeld(car, port);
            CHECK(within(2000, [] { return count(evo::kMediaPcm, kOpenNow) == 1; }));
            // The output's thread marks itself open a moment after the library opened it, and its line is written
            // at the first tick that sees it: ticked until then. A single tick came too early on a loaded machine
            // (GitHub's CI of e66603c), and neither the opening nor the closing was logged.
            if (on) {
                CHECK(within(2000, [&] {
                    tick(car, port);
                    fflush(stdout);
                    return fileHas(path, "music output entertainment opened");
                }));
            } else {
                tick(car, port);
            }
            car.sessionEnded();
            CHECK(within(1000, [&] {
                tick(car, port);
                return port.sent.back().fkt == A::kBuildFkt;
            }));
            port.car.assign(1, 0x001);
            port.grantLast();
            port.answerInPump();
            car.finish(port);
            car.stop();
        }
        fflush(stdout);
        dup2(console, 1);
        close(console);
        FILE* f = fopen(path, "r");
        CHECK(f);
        std::string all;
        char line[512];
        unsigned lines = 0;
        while (fgets(line, sizeof(line), f)) {
            if (strstr(line, "[CarAudio]")) {
                ++lines;
                all += line;
            }
        }
        fclose(f);
        unlink(path);
        if (!on) {
            CHECK(lines == 0);
            continue;
        }
        const char* const steps[] = {
            "table at start: 001",
            "table at session start: 001",
            "asks 0x315 (handle 0x",
            "build of 0x315 granted after ",
            "0x315 took the place of 0x001",
            "music output entertainment opened (44100 Hz, 2 ch, the phone's 48000 Hz converted, ",
            "music output entertainment closed (",
            "gives back 0x315: builds 0x001 again",
            "rebuild of 0x001 granted after ",
            "0x315 gone from the table",
        };
        for (size_t i = 0; i < sizeof(steps) / sizeof(steps[0]); ++i) {
            if (all.find(steps[i]) == std::string::npos) {
                fprintf(stderr, "missing: %s\n--- logged ---\n%s", steps[i], all.c_str());
            }
            CHECK(all.find(steps[i]) != std::string::npos);
        }
        // No route refused (a PC without the right refuses the writing thread's priority: not a route).
        std::string routes = all;
        for (size_t at; (at = routes.find("real-time priority refused")) != std::string::npos;) {
            routes.erase(at, strlen("real-time priority refused"));
        }
        CHECK(routes.find("refused") == std::string::npos && lines < 20);
    }
    puts("PASS car audio, maintenance profile: each step of the exchange logged; without it, nothing");
}

// A service killed while the car holds the phone's music (#521): the file named its route before the car got the
// request, and the next service gives it back first, then plays its phone's music. A service that stops leaves no file,
// one that lost the car's answers leaves it for the next.
void checkKilled() {
    char dir[] = "/tmp/entry-car-audio-kill-XXXXXX";
    CHECK(mkdtemp(dir));
    const std::string file = std::string(dir) + "/routes", carPlay = fakeProc("CARPLAY");
    evo::CarAudio::setCarForTest(carPlay.c_str());
    const auto kept = [&file]() {
        char text[64] = "";
        return std::string(evo::readRegularTextFile(file.c_str(), text, sizeof(text)) < 0 ? "none" : text);
    };
    const auto written = [&file]() {  // when, in ns: a new file each time
        struct stat st;
        CHECK(stat(file.c_str(), &st) == 0);
        return st.st_mtim.tv_sec * 1000000000LL + st.st_mtim.tv_nsec;
    };
    {
        evo::CarAudio car;
        car.keepRoutes(file.c_str());
        FakePort port(car);
        port.routesFile = file;
        musicHeld(car, port);
        CHECK(kept() == "315 001");
        const std::vector<uint8_t> voice = pcm(100, 16000, 1);
        evo::CarAudio::onAudio(8, aa::AudioEvent::kStart, 0, nullptr, 0, &car);
        evo::CarAudio::onAudio(8, aa::AudioEvent::kData, 0, voice.data(), voice.size(), &car);
        tick(car, port);
        CHECK(port.lastConnection() == A::kGuidanceConnection && kept() == "315 31a 001");
    }  // gone without finish(): nothing was given back
    CHECK(kept() == "315 31a 001");
    const long long leftAt = written();
    usleep(20000);  // more than the file system's clock ticks
    {
        evo::CarAudio car;
        car.keepRoutes(file.c_str());
        FakePort port(car);
        port.routesFile = file;
        CHECK(car.start(onLoss, nullptr));
        tick(car, port);
        CHECK(port.lastIsGet() && kept() == "315 31a 001" && written() == leftAt);  // nothing new to write
        port.table({A::kMediaConnection, A::kGuidanceConnection});
        const size_t from = port.sent.size();
        tick(car, port);
        CHECK(port.requests(from, A::kBuildFkt, 0x001) == 1);
        CHECK(port.requests(from, A::kRemoveFkt, A::kGuidanceConnection) == 1 && kept() == "315 31a 001");
        port.answerAll(from);
        tick(car, port);
        CHECK(port.lastIsGet());
        port.table({0x001});
        tick(car, port);
        CHECK(kept() == "none");
        musicPlays(car, port);
        CHECK(within(2000, [] { return count(evo::kMediaPcm, kOpenNow) == 1; }) && kept() == "315 001");
        port.answerInPump();
        car.finish(port);
        CHECK(kept() == "none" && port.car.size() == 1 && port.car[0] == 0x001);
        car.stop();
    }
    {
        evo::CarAudio car;  // the vMOST link gone at the stop: nothing can be given back
        car.keepRoutes(file.c_str());
        FakePort port(car);
        musicHeld(car, port);
        port.failSends = true;
        car.finish(port);
        CHECK(kept() == "315 001");
        car.stop();
    }
    unlink(file.c_str());
    rmdir(dir);
    puts(
        "PASS car audio, a killed service: its routes in a file before the car is asked, given back first by the next "
        "one, whose music then plays; no file left by a stop");
}

// The music that the switch from Bluetooth audio paused (platform/music_resume.hpp): the phone told to play once the
// car lists 0x315, through the service's callback, called with no lock of CarAudio's held; not when the driver did
// something first, whoever got it, nor for a call, the Assistant, the session's end or a route lost.
struct Resumed {
    evo::CarAudio* car;
    unsigned plays;
    bool held;
};
void onPlay(bool play, void* user) {
    CHECK(play);
    Resumed* r = static_cast<Resumed*>(user);
    ++r->plays;
    r->held = evo::CarAudio::musicOnRoute(r->car);  // takes its lock
}
void checkMusicResumed() {
    enum { kPlays, kNotPlaying, kTouch, kIdriveInput, kAudioKnob, kCall, kAssistant, kSessionOver, kTaken, kCases };
    for (int c = 0; c < kCases; ++c) {
        evo::CarAudio car;
        FakePort port(car);
        Resumed told = {&car, 0, false};
        car.setPlay(onPlay, &told);
        CHECK(car.start(onLoss, nullptr));
        tick(car, port);
        port.table({A::kBluetoothConnection});
        CHECK(evo::CarAudio::pathQuery(&car));
        tick(car, port);
        port.table({A::kBluetoothConnection});
        evo::CarAudio::onPlaybackState(c == kNotPlaying ? 3 : 2, &car);
        car.phoneInput();  // the play button itself
        evo::CarAudio::onAudio(9, aa::AudioEvent::kStart, 0, nullptr, 0, &car);
        const std::vector<uint8_t> music = pcm(300, 48000, 2);
        evo::CarAudio::onAudio(9, aa::AudioEvent::kData, 0, music.data(), music.size(), &car);
        tick(car, port);
        CHECK(port.lastIsGet());
        port.table({A::kBluetoothConnection});
        tick(car, port);
        CHECK(port.sent.back().fkt == A::kBuildFkt && port.lastConnection() == A::kMediaConnection);
        evo::CarAudio::onPlaybackState(3, &car);
        port.grantLast();
        tick(car, port);
        port.table({A::kMediaConnection});
        tick(car, port);
        CHECK(told.plays == 0);
        g_losses = 0;
        if (c == kTouch) {
            car.phoneInput();
        } else if (c == kIdriveInput || c == kTaken) {
            car.driverInput();
        } else if (c == kAudioKnob) {
            car.audioButton();
        } else if (c == kCall) {
            car.callChanged(true);
        } else if (c == kAssistant) {
            car.microphone(true);
        } else if (c == kSessionOver) {
            car.sessionEnded();
        }
        if (c == kTaken) {
            port.table({0x001});
        }
        const uint32_t from = evo::monoMs();
        while (evo::monoMs() - from < A::kResumeSettleMs + 200) {
            tick(car, port);
            usleep(20000);
        }
        CHECK(told.plays == (c == kPlays ? 1u : 0u) && told.held == (c == kPlays));
        CHECK(g_losses == (c == kTaken ? 1u : 0u));
        CHECK(car.takeResumed() == told.plays && car.takeResumed() == 0);
        port.answerInPump();
        car.finish(port);
        car.stop();
    }
    puts(
        "PASS car audio: the music the switch from Bluetooth paused played on once, not after the driver's input, a "
        "call, the Assistant, the session's end or a route taken");
}

// The car muted while the phone's music plays on it (platform/mute_pause.hpp): the phone told to pause, then to play
// once iDrive's mute leaves the table, through the same callback, called with no lock of CarAudio's held.
struct Keys {
    evo::CarAudio* car;
    std::vector<bool> plays;
};
void onKey(bool play, void* user) {
    Keys* k = static_cast<Keys*>(user);
    k->plays.push_back(play);
    CHECK(evo::CarAudio::musicOnRoute(k->car));  // takes its lock
}
void checkMutePause() {
    evo::CarAudio car;
    FakePort port(car);
    Keys told = {&car, std::vector<bool>()};
    car.setPlay(onKey, &told);
    bool muted = false;
    CHECK(!car.carMute(muted));
    CHECK(car.start(onLoss, nullptr));
    tick(car, port);
    CHECK(!car.carMute(muted));  // no table yet
    port.table({A::kMuteConnection, 0x001});
    CHECK(car.carMute(muted) && muted);  // muted since the last drive, no session yet
    port.table({0x001});
    CHECK(car.carMute(muted) && !muted);
    CHECK(evo::CarAudio::pathQuery(&car));
    tick(car, port);
    port.table({0x001});
    evo::CarAudio::onPlaybackState(2, &car);
    evo::CarAudio::onAudio(9, aa::AudioEvent::kStart, 0, nullptr, 0, &car);
    const std::vector<uint8_t> music = pcm(300, 48000, 2);
    evo::CarAudio::onAudio(9, aa::AudioEvent::kData, 0, music.data(), music.size(), &car);
    tick(car, port);
    port.table({0x001});
    tick(car, port);
    CHECK(port.sent.back().fkt == A::kBuildFkt && port.lastConnection() == A::kMediaConnection);
    port.grantLast();
    tick(car, port);
    port.table({A::kMediaConnection});
    tick(car, port);
    CHECK(told.plays.empty());
    car.audioButton();  // the driver's press comes first, the mute 0.2 to 0.5 s after it
    tick(car, port);
    CHECK(told.plays.empty());
    g_losses = 0;
    port.table({A::kMuteConnection, A::kMediaConnection});
    CHECK(car.carMute(muted) && muted);
    tick(car, port);
    CHECK(told.plays.size() == 1 && !told.plays[0]);
    evo::CarAudio::onPlaybackState(3, &car);
    tick(car, port);
    CHECK(told.plays.size() == 1 && g_losses == 0);
    car.audioButton();
    port.table({A::kMediaConnection});
    tick(car, port);
    CHECK(told.plays.size() == 2 && told.plays[1]);
    CHECK(car.takeResumed() == 0);  // not the switch from Bluetooth's
    port.answerInPump();
    car.finish(port);
    car.stop();
    puts("PASS car audio: the phone's music paused while the car is muted, played on once the sound is back");
}

int main(int argc, char** argv) {
    if (argc != 2) {
        fprintf(stderr, "usage: test-car-audio <fake-libasound.so>\n");
        return 2;
    }
    void* fake = dlopen(argv[1], RTLD_NOW | RTLD_GLOBAL);
    CHECK(fake);
    *reinterpret_cast<void**>(&refuseOpens) = dlsym(fake, "fake_play_refuse");
    *reinterpret_cast<void**>(&xrunOnce) = dlsym(fake, "fake_play_xrun_once");
    *reinterpret_cast<void**>(&closeDelay) = dlsym(fake, "fake_play_close_delay");
    *reinterpret_cast<void**>(&openDelay) = dlsym(fake, "fake_play_open_delay");
    *reinterpret_cast<void**>(&count) = dlsym(fake, "fake_play_count");
    *reinterpret_cast<void**>(&realtime) = dlsym(fake, "fake_play_realtime");
    *reinterpret_cast<void**>(&buffer) = dlsym(fake, "fake_play_buffer");
    *reinterpret_cast<void**>(&stuck) = dlsym(fake, "fake_play_stuck");
    *reinterpret_cast<void**>(&deaf) = dlsym(fake, "fake_play_deaf");
    CHECK(refuseOpens && xrunOnce && count && closeDelay && openDelay && realtime && buffer && stuck && deaf);
    checkRing();
    checkOutput();
    checkWritingThread();
    checkLostWakeUps();
    checkPlayedCounts();
    checkMusicReserve();
    checkMusicOnTheClock();
    // The service's lines go to a file for the time of the car's checks.
    char logPath[] = "/tmp/entry-car-audio-log-XXXXXX";
    const int logFd = mkstemp(logPath);
    CHECK(logFd >= 0);
    fflush(stdout);
    const int console = dup(1);
    CHECK(console >= 0 && dup2(logFd, 1) >= 0);
    checkCarAudio();
    checkMediaRate();
    checkVoice();
    checkStampedMusic(false);
    checkStampedMusic(true);
    checkMusicFromNothing();
    fflush(stdout);
    dup2(console, 1);
    puts(
        "PASS car audio: Bluetooth until the table is read, music once the car grants 0x315, a prompt on 0x31A, "
        "stopped and the phone told when another source takes over, outputs closed before the routes go back, all "
        "given back and checked at the end, a lost or refusing link");
    puts(
        "PASS car audio: the music at 48 kHz from the phone and 44.1 kHz to the car, the Assistant's voice on tts "
        "under 0x319, "
        "0x31A instead during a call or once 0x319 or tts failed");
    puts(
        "PASS car audio, music clock in the service: music not stamped played as it comes and no picture held; "
        "stamped music placed on the phone's clock, its picture due about the latency after it, 0.8 s over the "
        "unit's Wi-Fi and 0.2 s over USB, its acks a tenth of a second after it came; after a stall, the "
        "latency grown and the acks' lead with it; forgotten at the session's end");
    puts(
        "PASS car audio: the first music of a start with nothing playing takes its route twice, the output opened "
        "once, "
        "for the second, the phone told of nothing");
    checkLines(logPath);
    unlink(logPath);
    checkDetails();
    checkKilled();
    checkMusicResumed();
    checkMutePause();
    checkSourceOwner();
    return 0;
}
