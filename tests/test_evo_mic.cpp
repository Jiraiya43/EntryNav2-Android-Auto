// Copyright (c) 2026 Jiraiya43
// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The car microphone (platform/evo_mic.cpp) on tests/fake_libasound.c: sound reaches the phone, and a silent or broken
// microphone neither holds stop() nor reopens in a loop. Without the processed microphone, nothing else is opened.
// With it (platform/car_mic.cpp, its messages answered by a stand-in reader thread as micin, btmtel and the
// ConnectionMaster would): proxy_voip_in read once micin says yes, and mic1 instead when micin refuses, stays silent,
// the loopback gives only zeros or is busy, or a call comes; the scenario stopped whenever it was started.
#include <dlfcn.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include <vector>

#include "car_mic.hpp"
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
const int kSound = 0, kSilent = 1, kBroken = 2, kVoice = 3, kBusy = 4;
const int kNonBlocking = 1;  // SND_PCM_NONBLOCK
// stop() must come back within kPromptMs; one still blocked after kStuckMs ends the test.
const uint32_t kPromptMs = 400, kStuckMs = 3000;
const char kMic1[] = "mic1";
const char* const kProcessed = evo::carmic::kProcessedPcm;
const int kTries = 0, kOpened = 1, kOpenNow = 2;

void (*behave)(int);
int (*opens)();
int (*openNow)();
int (*lastMode)();
void (*captureBehave)(const char*, int);
void (*captureReset)();
int (*captureCount)(const char*, int);

volatile size_t g_bytes;
volatile size_t g_voiceBytes;  // of them, the stand-in loopback's processed sound (non-zero samples)
void onSound(const uint8_t* pcm, size_t n, void*) {
    g_bytes = g_bytes + n;
    if (n && pcm[0]) {
        g_voiceBytes = g_voiceBytes + n;
    }
}

void sleepMs(unsigned ms) {
    usleep(ms * 1000);
}

// Polls `what` for up to ms milliseconds.
template <typename F>
bool within(unsigned ms, F what) {
    for (unsigned i = 0; i < ms / 10; ++i) {
        if (what()) {
            return true;
        }
        sleepMs(10);
    }
    return what();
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

// The controller reader's thread for CarMic, with the car on the other side: btmtel has no downlink, the
// ConnectionMaster's table no CarPlay route, and micin grants, refuses (0xFF) or never answers a start; a stop is
// answered. It notes how many times mic1 had been opened when each stop came.
class StandInReader : public evo::VmostPort {
public:
    enum Micin { kGrant, kRefuse, kMute };
    StandInReader(evo::CarMic& car, Micin micin)
        : car_(car), micin_(micin), quit_(false), starts_(0), stops_(0), mic1AtStop_(-1) {
        pthread_mutex_init(&mu_, nullptr);
        pthread_create(&thread_, nullptr, run, this);
    }
    ~StandInReader() {
        pthread_mutex_lock(&mu_);
        quit_ = true;
        pthread_mutex_unlock(&mu_);
        pthread_join(thread_, nullptr);
        pthread_mutex_destroy(&mu_);
    }
    int starts() {
        pthread_mutex_lock(&mu_);
        const int n = starts_;
        pthread_mutex_unlock(&mu_);
        return n;
    }
    int stops() {
        pthread_mutex_lock(&mu_);
        const int n = stops_;
        pthread_mutex_unlock(&mu_);
        return n;
    }
    int mic1AtLastStop() {
        pthread_mutex_lock(&mu_);
        const int n = mic1AtStop_;
        pthread_mutex_unlock(&mu_);
        return n;
    }

    int send(evo::VmostMsgOut& m) override {
        const std::vector<uint8_t> data(m.data, m.data + m.len);
        pthread_mutex_lock(&mu_);
        if (m.fblock == evo::carmic::kBlock && m.inst == evo::carmic::kPhoneInstance) {
            answers_.push_back(Answer(m.fblock, m.inst, m.fkt, 0xC, {0, 0}));
        } else if (m.fblock == 0x03) {
            answers_.push_back(Answer(m.fblock, m.inst, m.fkt, 0xC, {0, 0, 0x00, 0x01, 1}));
        } else if (m.len == 7 && data[3] == evo::carmic::kStart) {
            ++starts_;
            if (micin_ != kMute) {
                const uint8_t ctrl = micin_ == kGrant ? data[3] : 0xFF;
                answers_.push_back(Answer(m.fblock, m.inst, m.fkt, 0xD, {data[0], data[1], data[2], ctrl}));
            }
        } else if (m.len == 7) {
            ++stops_;
            mic1AtStop_ = captureCount(kMic1, kTries);
            answers_.push_back(Answer(m.fblock, m.inst, m.fkt, 0xD, {data[0], data[1], data[2], data[3]}));
        }
        pthread_mutex_unlock(&mu_);
        return 0;
    }
    int shadow(uint8_t, uint8_t, bool) override { return 0; }
    void pump(int ms) override { sleepMs(static_cast<unsigned>(ms)); }

private:
    struct Answer {
        Answer(uint8_t b, uint8_t i, uint16_t f, uint32_t o, std::vector<uint8_t> d)
            : fblock(b), inst(i), fkt(f), op(o), data(d) {}
        uint8_t fblock, inst;
        uint16_t fkt;
        uint32_t op;
        std::vector<uint8_t> data;
    };
    static void* run(void* self) {
        static_cast<StandInReader*>(self)->loop();
        return nullptr;
    }
    // As EvoKnob: what arrived, then the peer's turn, every 10 ms; its last calls when it stops.
    void loop() {
        for (;;) {
            pthread_mutex_lock(&mu_);
            const bool quit = quit_;
            std::vector<Answer> answers;
            answers.swap(answers_);
            pthread_mutex_unlock(&mu_);
            for (size_t i = 0; i < answers.size(); ++i) {
                evo::VmostMsgView v;
                v.addr = 0x100;
                v.fblock = answers[i].fblock;
                v.inst = answers[i].inst;
                v.fkt = answers[i].fkt;
                v.op = answers[i].op;
                v.len = static_cast<uint16_t>(answers[i].data.size());
                v.data = answers[i].data.data();
                if (car_.wants(v)) {
                    car_.onMessage(v);
                }
            }
            if (quit) {
                car_.finish(*this);
                return;
            }
            car_.tick(evo::monoMs(), *this);
            sleepMs(10);
        }
    }

    evo::CarMic& car_;
    Micin micin_;
    pthread_t thread_;
    pthread_mutex_t mu_;
    bool quit_;
    int starts_, stops_;
    int mic1AtStop_;
    std::vector<Answer> answers_;
};

// Without the processed microphone, as always: mic1 alone.
void mic1Only() {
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
    CHECK(captureCount(kProcessed, kTries) == 0 && captureCount(kMic1, kTries) == 7);
    puts(
        "PASS micro : ouvert sans blocage, son transmis, stop() immediat avec un micro muet ou en panne, 2 s sans son "
        "= echec, reouverture apres 1 s, abandon apres 3 echecs sans son jusqu'a la demande suivante; sans le micro "
        "traite, rien d'autre que mic1");
}

// One run of the service with the processed microphone: the reader started, then the microphone, whose test of the
// loopback at its start is done (a free loopback: a stop of what an earlier run may have left).
struct Run {
    Run(StandInReader::Micin micin, int loopback) : reader(car, micin), stopsAtStart(0), triesAtStart(0) {
        captureReset();
        behave(kSound);  // mic1: a quiet microphone, zeros
        captureBehave(kProcessed, loopback);
        g_bytes = 0;
        g_voiceBytes = 0;
        mic.useCar(&car);
        CHECK(mic.start(onSound, nullptr));
        CHECK(within(1000, [] { return captureCount(kProcessed, kTries) == 1; }));
        const int leftovers = loopback == kBusy ? 0 : 1;
        CHECK(within(1000, [this, leftovers] { return reader.stops() == leftovers; }));
        sleepMs(50);
        CHECK(reader.stops() == leftovers && reader.starts() == 0);
        stopsAtStart = reader.stops();
        triesAtStart = captureCount(kProcessed, kTries);
    }
    ~Run() { CHECK(timedStop(mic) < kPromptMs); }
    int stops() { return reader.stops() - stopsAtStart; }
    int tries() { return captureCount(kProcessed, kTries) - triesAtStart; }

    evo::CarMic car;
    StandInReader reader;
    evo::EvoMic mic;
    int stopsAtStart, triesAtStart;
};

void processed() {
    // micin says yes and the loopback carries the car's processed sound: the phone gets it, mic1 is never opened,
    // the scenario is stopped when the phone closes the microphone; the next request asks again.
    {
        Run run(StandInReader::kGrant, kVoice);
        run.mic.request(true);
        CHECK(within(1000, [] { return g_voiceBytes >= 2 * 320; }));
        CHECK(run.reader.starts() == 1 && run.stops() == 0);
        CHECK(captureCount(kProcessed, kOpenNow) == 1 && captureCount(kMic1, kTries) == 0);
        CHECK(run.tries() == 2);  // the loopback tested, then read
        run.mic.request(false);
        CHECK(within(500, [&run] { return run.stops() == 1; }));
        CHECK(within(300, [] { return captureCount(kProcessed, kOpenNow) == 0; }));
        CHECK(g_voiceBytes == g_bytes && captureCount(kMic1, kTries) == 0);
        run.mic.request(true);
        CHECK(within(1000, [&run] { return run.reader.starts() == 2 && captureCount(kProcessed, kOpenNow) == 1; }));
        run.mic.request(false);
        CHECK(within(500, [&run] { return run.stops() == 2; }));
    }
    // micin refuses: mic1 at once, nothing to stop, and the next requests go straight to mic1.
    {
        Run run(StandInReader::kRefuse, kVoice);
        run.mic.request(true);
        CHECK(within(1000, [] { return captureCount(kMic1, kOpenNow) == 1; }));
        CHECK(run.reader.starts() == 1 && run.tries() == 1 && captureCount(kProcessed, kOpenNow) == 0);
        CHECK(within(300, [] { return g_bytes >= 2 * 320; }) && g_voiceBytes == 0);
        run.mic.request(false);
        sleepMs(300);
        CHECK(run.stops() == 0);
        run.mic.request(true);
        CHECK(within(500, [] { return captureCount(kMic1, kOpened) == 2; }));
        CHECK(run.reader.starts() == 1 && run.tries() == 1);
    }
    // micin never answers: mic1 after its second, the scenario stopped since micin may still open it; off after.
    {
        Run run(StandInReader::kMute, kVoice);
        const uint32_t from = evo::monoMs();
        run.mic.request(true);
        CHECK(within(2000, [] { return captureCount(kMic1, kOpenNow) == 1; }));
        CHECK(evo::monoMs() - from >= evo::carmic::kAnswerMs);
        CHECK(within(300, [&run] { return run.stops() == 1; }));
        CHECK(run.reader.starts() == 1 && run.tries() == 1);
        run.mic.request(false);
        sleepMs(100);
        run.mic.request(true);
        CHECK(within(500, [] { return captureCount(kMic1, kOpened) == 2; }));
        CHECK(run.reader.starts() == 1 && run.tries() == 1);
    }
    // The phone closes the microphone before micin answers: the scenario stopped all the same, mic1 never opened.
    {
        Run run(StandInReader::kMute, kVoice);
        run.mic.request(true);
        CHECK(within(500, [&run] { return run.reader.starts() == 1; }));
        run.mic.request(false);
        CHECK(within(500, [&run] { return run.stops() == 1; }));
        CHECK(captureCount(kMic1, kTries) == 0);
    }
    // micin says yes but the loopback gives only zeros: after a second, mic1 and the scenario stopped; off after.
    {
        Run run(StandInReader::kGrant, kSound);
        const uint32_t from = evo::monoMs();
        run.mic.request(true);
        CHECK(within(2500, [] { return captureCount(kMic1, kOpenNow) == 1; }));
        CHECK(evo::monoMs() - from >= 1000);
        CHECK(within(300, [&run] { return run.stops() == 1; }) && captureCount(kProcessed, kOpenNow) == 0);
        CHECK(run.reader.mic1AtLastStop() == 0);  // mic1 opened once the scenario was given back
        run.mic.request(false);
        sleepMs(100);
        run.mic.request(true);
        CHECK(within(500, [] { return captureCount(kMic1, kOpened) == 2; }));
        CHECK(run.reader.starts() == 1 && run.stops() == 1);
    }
    // The loopback busy (CarPlay's call or Siri, BMW's telematics on micin): mic1, nothing asked of micin; the next
    // request looks again.
    {
        Run run(StandInReader::kGrant, kBusy);
        run.mic.request(true);
        CHECK(within(500, [] { return captureCount(kMic1, kOpenNow) == 1; }));
        CHECK(run.reader.starts() == 0 && run.stops() == 0 && run.tries() == 1);
        run.mic.request(false);
        sleepMs(100);
        captureBehave(kProcessed, kVoice);
        run.mic.request(true);
        CHECK(within(1000, [] { return g_voiceBytes > 0; }));
        CHECK(run.reader.starts() == 1);
    }
    // A call: nothing tried; a call that begins while it is held: mic1 at once, the scenario stopped.
    {
        Run run(StandInReader::kGrant, kVoice);
        run.car.callChanged(true);
        run.mic.request(true);
        CHECK(within(500, [] { return captureCount(kMic1, kOpenNow) == 1; }));
        CHECK(run.reader.starts() == 0 && run.tries() == 0);
        run.mic.request(false);
        run.car.callChanged(false);
        sleepMs(100);
        run.mic.request(true);
        CHECK(within(1000, [] { return captureCount(kProcessed, kOpenNow) == 1 && g_voiceBytes > 0; }));
        run.car.callChanged(true);
        CHECK(within(300, [] { return captureCount(kMic1, kOpenNow) == 1; }));
        CHECK(captureCount(kProcessed, kOpenNow) == 0 && within(300, [&run] { return run.stops() == 1; }));
        CHECK(run.reader.mic1AtLastStop() == captureCount(kMic1, kTries) - 1);
    }
    puts(
        "PASS micro traite : proxy_voip_in lu apres le oui de micin, scenario arrete a la fermeture; mic1 si refus, "
        "silence de micin (arret envoye), zeros seulement (arret envoye), boucle occupee ou appel; un appel pendant "
        "l'usage rend mic1 et arrete le scenario");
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
    *reinterpret_cast<void**>(&captureBehave) = dlsym(fake, "fake_capture_behave");
    *reinterpret_cast<void**>(&captureReset) = dlsym(fake, "fake_capture_reset");
    *reinterpret_cast<void**>(&captureCount) = dlsym(fake, "fake_capture_count");
    CHECK(behave && opens && openNow && lastMode && captureBehave && captureReset && captureCount);
    mic1Only();
    processed();
    return 0;
}
