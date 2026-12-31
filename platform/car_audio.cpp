// Copyright (c) 2026 Jiraiya43
// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Sound through Android Auto: the session's audio streams, the car's routes asked over vMOST, the two outputs (see
// car_audio.hpp).
#include "car_audio.hpp"

#include <dirent.h>
#include <unistd.h>

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "atomic_file.hpp"
#include "evo_log.hpp"
#include "played_acks.hpp"

namespace evo {

namespace {

// Tests: setCarForTest.
std::string g_procDir = "/proc";

// BMW's CARPLAY process (/usr/local/bin/CARPLAY, CARPLAY.service): the AuxiliaryInput source 0x24/0x70 behind
// CarPlay's routes, which answers the car when a route is built. Looked for at each session: the service may start
// before it, and nothing restarts it once it stopped.
bool carPlayRunning() {
    DIR* dir = opendir(g_procDir.c_str());
    if (!dir) {
        return false;
    }
    bool found = false;
    while (!found) {
        const struct dirent* e = readdir(dir);
        if (!e) {
            break;
        }
        if (e->d_name[0] < '1' || e->d_name[0] > '9') {
            continue;
        }
        const std::string path = g_procDir + "/" + e->d_name + "/comm";
        FILE* f = fopen(path.c_str(), "re");
        if (!f) {
            continue;
        }
        char name[32] = {0};
        if (fgets(name, sizeof(name), f)) {
            found = !strcmp(name, "CARPLAY\n") || !strcmp(name, "CARPLAY");
        }
        fclose(f);
    }
    closedir(dir);
    return found;
}

unsigned guidanceRate(uint32_t config) {
    const size_t n = sizeof(kGuidanceRates) / sizeof(kGuidanceRates[0]);
    return kGuidanceRates[config < n ? config : 0];
}

// The music's rate, as the configuration the phone's start names: the template's only one (0) is 48 kHz; 0 for one the
// discovery did not offer.
unsigned mediaRate(uint32_t config) {
    return config == 0 ? aa::kMediaRate : 0;
}

}  // namespace

void CarAudio::setCarForTest(const char* procDir) {
    g_procDir = procDir ? procDir : "/proc";
}

CarAudio::CarAudio()
    : media_(kMediaPcm, kMediaWaitMs, false, kMediaGatherMs),
      guidance_(kGuidancePcm, kGuidanceWaitMs, true),
      loss_(nullptr),
      lossUser_(nullptr),
      play_(nullptr),
      playUser_(nullptr),
      resumed_(0),
      source_(nullptr),
      sourceUser_(nullptr),
      started_(false),
      startMs_(0),
      startRefusal_(nullptr),
      refusalLogged_(false),
      sessionRefusalLogged_(false),
      details_(false),
      mediaRate_(aa::kMediaRate),
      guidanceRate_(kGuidanceRates[0]),
      screenOwned_(false),
      mediaWasOpen_(false),
      guidanceWasOpen_(false),
      trialCuts_(0),
      trialAt_(0),
      guidanceOpenOn_(kGuidancePcm),
      shadowAsked_(false),
      shadowed_(false),
      routesFile_(nullptr),
      mediaStream_(false),
      mediaAsked_(false),
      mediaUnknown_(false),
      converter_(aa::kMediaRate, kCarRate, kMediaChannels),
      clipped_(0),
      clock_(MusicClock::latencyFor(false)),
      clocked_(false) {
    pthread_mutex_init(&mu_, nullptr);
    pthread_mutex_init(&clockMu_, nullptr);
    // The lead the music's acks give the phone at its most, its whole window, and the message the last ack lets in.
    media_.roomFor(aa::PlayedAcks::kWindow + 1, kMediaLeadMostMs);
    media_.realTime();  // ALSA holds 46 ms: see platform/evo_audio_out.hpp
}

CarAudio::~CarAudio() {
    stop();
    pthread_mutex_destroy(&clockMu_);
    pthread_mutex_destroy(&mu_);
}

namespace {
int64_t monoUs() {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return static_cast<int64_t>(ts.tv_sec) * 1000000 + ts.tv_nsec / 1000;
}
}  // namespace

bool CarAudio::pictureDue(uint64_t ptsUs, uint32_t& dueMs) {
    const bool plays = media_.isOpen();
    const int64_t nowUs = monoUs();
    int64_t dueUs = 0;
    pthread_mutex_lock(&clockMu_);
    const bool hold = clock_.pictureDue(nowUs, ptsUs, plays && clocked_, dueUs);
    pthread_mutex_unlock(&clockMu_);
    dueMs = static_cast<uint32_t>(dueUs / 1000);  // monoMs(): the same clock, in ms on 32 bits
    return hold;
}

MusicClockStats CarAudio::clockStats() {
    pthread_mutex_lock(&clockMu_);
    MusicClockStats s = clock_.stats();
    pthread_mutex_unlock(&clockMu_);
    return s;
}

bool CarAudio::start(LossCallback loss, void* user) {
    loss_ = loss;
    lossUser_ = user;
    if (!media_.start() || !guidance_.start()) {
        media_.stop();
        guidance_.stop();
        refuseStart("the car's sound library could not be loaded");
        return false;
    }
    pthread_mutex_lock(&mu_);
    started_ = true;
    startMs_ = monoMs();
    routes_.setReporting(details_);
    pthread_mutex_unlock(&mu_);
    return true;
}

void CarAudio::refuseStart(const char* why) {
    pthread_mutex_lock(&mu_);
    startRefusal_ = why;
    pthread_mutex_unlock(&mu_);
}

void CarAudio::stop() {
    media_.stop();
    guidance_.stop();
    pthread_mutex_lock(&mu_);
    started_ = false;
    pthread_mutex_unlock(&mu_);
}

void CarAudio::logRefusal(const char* why) {
    if (!refusalLogged_.exchange(true)) {
        ELOG("CarAudio", "sound through Android Auto refused: %s; media and guidance over Bluetooth", why);
    }
}

// The same line, for a reason that holds for one session: said once too, without using up the service's own.
void CarAudio::logSessionRefusal(const char* why) {
    if (!sessionRefusalLogged_.exchange(true)) {
        ELOG("CarAudio", "sound through Android Auto refused: %s; media and guidance over Bluetooth", why);
    }
}

bool CarAudio::settled() {
    const audio::SourceOwner owner = sourceOwner();
    pthread_mutex_lock(&mu_);
    const audio::AudioRoutes::Check check = routes_.check();
    const bool known = owner == audio::SourceOwner::kCarPlay || routes_.ownSource();
    const bool done = startRefusal_ || !started_ || (known && check != audio::AudioRoutes::kChecking);
    pthread_mutex_unlock(&mu_);
    return done;
}

bool CarAudio::pathQuery(void* self) {
    CarAudio* a = static_cast<CarAudio*>(self);
    const uint32_t now = monoMs();
    const bool carPlay = carPlayRunning();
    const char* runWhy = nullptr;
    const char* sessionWhy = nullptr;
    bool ok = false;
    pthread_mutex_lock(&a->mu_);
    if (a->startRefusal_) {
        runWhy = a->startRefusal_;
    } else if (!a->started_) {
        runWhy = "the car's sound outputs did not start";
    } else {
        const audio::AudioRoutes::Check check = a->routes_.check();
        if (check == audio::AudioRoutes::kRefused) {
            runWhy = a->routes_.refusal();
        } else if (!a->routes_.begun() && now - a->startMs_ >= audio::kCheckMs) {
            sessionWhy = "the controller reader's vMOST connection has not started";  // the next session looks again
        } else if (check == audio::AudioRoutes::kUsable) {
            const bool served = a->sourceOwner() == audio::SourceOwner::kCarPlay;
            if (!a->routes_.ownSource() && !(carPlay && served)) {  // the next session looks again
                sessionWhy = carPlay ? "nothing serves CarPlay's source yet" : "BMW's CarPlay program is not running";
            } else {
                ok = a->routes_.sessionAsks(now, sessionWhy);
            }
        }
        // kChecking: the service just started. Bluetooth for this session, nothing said; the answer tells the next.
    }
    if (ok) {
        a->resume_.sessionStarted(now);
        a->mute_.sessionStarted();
    }
    pthread_mutex_unlock(&a->mu_);
    if (runWhy) {
        a->logRefusal(runWhy);
    } else if (sessionWhy) {
        a->logSessionRefusal(sessionWhy);
    }
    return ok;
}

void CarAudio::onAudio(uint8_t channel, aa::AudioEvent event, uint32_t config, const uint8_t* pcm, size_t len,
                       void* self) {
    CarAudio* a = static_cast<CarAudio*>(self);
    const uint32_t now = monoMs();
    if (channel == aa::channel::kMediaAudio) {
        if (event == aa::AudioEvent::kStart) {
            // At the rate the phone says it took, never one assumed: a configuration not offered is not played.
            const unsigned rate = mediaRate(config);
            a->mediaUnknown_ = !rate;
            if (rate) {
                a->converter_.reset();  // a new stream: nothing of the last one in the filter
                a->mediaRate_ = kCarRate;
                a->media_.format(kCarRate, kMediaChannels);
                // Placed again from its next stamp, on the same clocks, after what the output still holds of the
                // last stream (a pause and a play again within the latency): neither of them cut.
                const int64_t heldUs = static_cast<int64_t>(a->media_.aheadMs(now)) * 1000;
                pthread_mutex_lock(&a->clockMu_);
                a->clock_.newStream(heldUs);
                pthread_mutex_unlock(&a->clockMu_);
            } else if (a->details_) {
                ELOG("CarAudio", "music: the phone named configuration %u, not offered: not played", config);
            }
            a->mediaStream_ = rate != 0;
            a->mediaAsked_ = false;
        } else if (event == aa::AudioEvent::kStop) {
            a->mediaStream_ = false;  // paused: the route stays, as CarPlay keeps it
        } else if (!a->mediaUnknown_) {
            if (a->mediaStream_ && !a->mediaAsked_) {
                // At its first sound, not at its start: a phone may start the stream with nothing to play.
                a->mediaAsked_ = true;
                pthread_mutex_lock(&a->mu_);
                a->routes_.mediaStarted(now);
                pthread_mutex_unlock(&a->mu_);
            }
            // Placed on the phone's clock when it is stamped (`config`, the stamp in ms: platform/music_clock.hpp), at
            // the speed that keeps the car's clock with the phone's; as it comes otherwise.
            const int64_t nowUs = monoUs();
            const unsigned frames = static_cast<unsigned>(len / (2 * kMediaChannels));
            int64_t playAtUs = 0;
            pthread_mutex_lock(&a->clockMu_);
            const bool placed = a->clock_.place(nowUs, config, frames, aa::kMediaRate, playAtUs);
            const double speed = a->clock_.speed();
            const int tolerance = a->clock_.tolerance();
            const bool dropLate = a->clock_.dropsLate();
            const bool changed = placed != a->clocked_;
            a->clocked_ = placed;
            pthread_mutex_unlock(&a->clockMu_);
            if (changed) {
                a->media_.gather(placed ? 0 : kMediaGatherMs);  // on the clock, the start's silence takes its place
            }
            // To the car's 44.1 kHz, as BMW's CarPlay writes its music: the plug then converts nothing.
            a->converter_.setSpeed(placed ? speed : 1.0);
            a->converted_.clear();
            a->converter_.convert(pcm, len, a->converted_);
            a->clipped_ = static_cast<unsigned>(a->converter_.clipped());
            if (!placed) {
                a->media_.push(a->converted_.data(), a->converted_.size());
            } else {
                bool corrected = false;
                const int late =
                    a->media_.pushAt(a->converted_.data(), a->converted_.size(), static_cast<uint32_t>(playAtUs / 1000),
                                     tolerance, dropLate, corrected);
                pthread_mutex_lock(&a->clockMu_);
                a->clock_.heard(nowUs, late == EvoAudioOut::kNoTime ? +MusicClock::kNoError : late, corrected);
                pthread_mutex_unlock(&a->clockMu_);
            }
        }
    } else if (channel == aa::channel::kGuidanceAudio) {
        if (event == aa::AudioEvent::kData) {
            a->guidance_.push(pcm, len);
            return;
        }
        if (event == aa::AudioEvent::kStart) {
            a->guidanceRate_ = guidanceRate(config);
            a->guidance_.format(guidanceRate(config), 1);
            a->guidance_.clear();  // a new prompt: what a dropped or late one left goes
        }
        pthread_mutex_lock(&a->mu_);
        if (event == aa::AudioEvent::kStart) {
            a->routes_.guidanceStarted(now);
        } else {
            a->routes_.guidanceStopped(now);
        }
        pthread_mutex_unlock(&a->mu_);
    }
}

bool CarAudio::takenQuery(uint8_t channel, uint32_t* given, uint32_t* taken, uint32_t* perSecond, void* self) {
    if (channel != aa::channel::kMediaAudio || !given || !taken || !perSecond) {
        return false;
    }
    CarAudio* a = static_cast<CarAudio*>(self);
    a->media_.counts(*given, *taken, *perSecond);
    // The acks' lead follows the music clock's latency: what it is above its base counts as taken, so that a message
    // is still acked about a tenth of a second after it came while the music waits up to 2 s here, and the phone's
    // window never fills (core/played_acks.hpp). The queue keeps room for it (kMediaLeadMostMs). Music that is
    // not stamped waits kMediaGatherMs instead, whatever the link; music that is not played, not at all.
    pthread_mutex_lock(&a->clockMu_);
    const int64_t waitsUs = a->clocked_ ? a->clock_.latencyUs() : static_cast<int64_t>(kMediaGatherMs) * 1000;
    const int64_t aboveUs = a->mediaUnknown_ ? 0 : waitsUs - a->clock_.baseUs();
    pthread_mutex_unlock(&a->clockMu_);
    if (aboveUs > 0) {
        *taken += static_cast<uint32_t>(static_cast<uint64_t>(*perSecond) * static_cast<uint64_t>(aboveUs) / 1000000);
    }
    return true;
}

void CarAudio::onPlaybackState(uint32_t state, void* self) {
    CarAudio* a = static_cast<CarAudio*>(self);
    pthread_mutex_lock(&a->mu_);
    a->resume_.phoneState(state, monoMs());
    a->mute_.phoneState(state);
    pthread_mutex_unlock(&a->mu_);
}

void CarAudio::sessionEnded() {
    mediaStream_ = false;
    mediaAsked_ = false;
    mediaUnknown_ = false;
    converter_.reset();
    pthread_mutex_lock(&clockMu_);
    clock_.reset();  // the next session's phone is placed from scratch
    clocked_ = false;
    pthread_mutex_unlock(&clockMu_);
    media_.gather(kMediaGatherMs);
    pthread_mutex_lock(&mu_);
    routes_.sessionEnded(monoMs());
    resume_.sessionEnded();
    mute_.sessionEnded();
    pthread_mutex_unlock(&mu_);
    media_.clear();
    guidance_.clear();
}

void CarAudio::assistant(bool on) {
    pthread_mutex_lock(&mu_);
    routes_.assistant(on, monoMs());
    pthread_mutex_unlock(&mu_);
}

void CarAudio::capture(bool open) {
    pthread_mutex_lock(&mu_);
    routes_.capture(open, monoMs());
    pthread_mutex_unlock(&mu_);
}

void CarAudio::microphone(bool open) {
    const uint32_t now = monoMs();
    pthread_mutex_lock(&mu_);
    routes_.microphone(open, now);
    resume_.microphone(open, now);
    mute_.microphone(open, now);
    pthread_mutex_unlock(&mu_);
}

void CarAudio::microphoneBlocked() {
    pthread_mutex_lock(&mu_);
    routes_.microphoneBlocked(monoMs());
    pthread_mutex_unlock(&mu_);
}

void CarAudio::callChanged(bool inCall) {
    pthread_mutex_lock(&mu_);
    routes_.callChanged(inCall);
    resume_.callChanged(inCall, monoMs());
    mute_.callChanged(inCall);
    pthread_mutex_unlock(&mu_);
}

void CarAudio::driverInput() {
    pthread_mutex_lock(&mu_);
    routes_.driverInput(monoMs());
    resume_.driverInput();
    pthread_mutex_unlock(&mu_);
}

void CarAudio::phoneInput() {
    pthread_mutex_lock(&mu_);
    resume_.driverInput();
    pthread_mutex_unlock(&mu_);
}

void CarAudio::screenOwned(bool owned) {
    pthread_mutex_lock(&mu_);
    if (owned && !screenOwned_) {
        routes_.pictureShown();
    }
    screenOwned_ = owned;
    pthread_mutex_unlock(&mu_);
}

bool CarAudio::wants(const VmostMsgView& m) const {
    return m.fblock == audio::kConnectionMasterFblock && m.inst == audio::kConnectionMasterInstance;
}

void CarAudio::onMessage(const VmostMsgView& m) {
    pthread_mutex_lock(&mu_);
    routes_.message(m.fkt, m.op, m.data, m.len, monoMs());
    pthread_mutex_unlock(&mu_);
}

int CarAudio::dueInMs(uint32_t nowMs) const {
    if (!shadowAsked_) {
        return 0;
    }
    pthread_mutex_lock(&mu_);
    const int due = routes_.dueInMs(nowMs);
    pthread_mutex_unlock(&mu_);
    return due;
}

void CarAudio::readLeftRoutes() {
    char text[64];
    if (!routesFile_ || readRegularTextFile(routesFile_, text, sizeof(text), true) <= 0) {
        return;
    }
    routesInFile_ = audio::readConnections(text);
    pthread_mutex_lock(&mu_);
    routes_.leftToGiveBack(routesInFile_);
    pthread_mutex_unlock(&mu_);
}

// At best: a file that could not be written leaves the next service where it was without it.
void CarAudio::writeHeldRoutes(const std::vector<uint16_t>& toGiveBack) {
    if (!routesFile_ || toGiveBack == routesInFile_) {
        return;
    }
    routesInFile_ = toGiveBack;
    if (toGiveBack.empty()) {
        unlink(routesFile_);
        return;
    }
    const std::string text = audio::formatConnections(toGiveBack);
    writeAtomicFile(routesFile_, text.data(), text.size());
}

bool CarAudio::send(uint32_t nowMs, VmostPort& port) {
    for (;;) {
        audio::RouteRequest r;
        pthread_mutex_lock(&mu_);
        const bool any = routes_.nextRequest(nowMs, r);
        const std::vector<uint16_t> toGiveBack = routes_.toGiveBack();
        pthread_mutex_unlock(&mu_);
        writeHeldRoutes(toGiveBack);  // before the request goes: the car may grant it to a service killed meanwhile
        if (!any) {
            return true;
        }
        VmostMsgOut m;
        memset(&m, 0, sizeof(m));
        m.addr = 0xFFFF;  // resolved by vmostd
        m.fblock = audio::kConnectionMasterFblock;
        m.inst = audio::kConnectionMasterInstance;
        m.fkt = r.fkt;
        m.op = r.op;
        m.len = r.len;
        m.data = r.data;
        if (port.send(m) != 0) {
            pthread_mutex_lock(&mu_);
            routes_.notSent(r, nowMs);  // not sent: asked again a moment later, never taken as done
            pthread_mutex_unlock(&mu_);
            return false;
        }
    }
}

void CarAudio::sync(uint32_t nowMs) {
    // An output that was allowed and never opened: the route is of no use, everything is given back; on tts, only the
    // speech route is given up, the prompts' route takes the voice.
    const bool mediaFailed = media_.failing(nowMs), promptFailed = guidance_.failing(nowMs);
    pthread_mutex_lock(&mu_);
    const bool speechFailed = promptFailed && routes_.promptOnSpeech();
    if (speechFailed) {
        routes_.speechOutputFailed();
    }
    if (mediaFailed || (promptFailed && !speechFailed)) {
        routes_.outputFailed(nowMs);
    }
    const bool mediaHeld = routes_.mediaHeld(), guidanceHeld = routes_.guidanceHeld();
    const bool onSpeech = routes_.promptOnSpeech();
    const bool promptDropped = routes_.takeGuidanceDropped();
    pthread_mutex_unlock(&mu_);
    if (promptDropped) {
        guidance_.clear();  // not heard: it must not play before the next prompt
    }
    media_.allow(mediaHeld);
    guidance_.device(onSpeech ? kVoicePcm : kGuidancePcm);  // the output of the prompt's route, before it may play
    guidance_.allow(guidanceHeld);
    // A route goes back only once its output is closed (the thread closes within its wait slice): the player the car
    // connects next must be able to open it.
    const bool mediaInUse = media_.inUse(), guidanceInUse = guidance_.inUse();
    const bool draining = guidance_.busy(nowMs);
    pthread_mutex_lock(&mu_);
    routes_.outputsClosed(!mediaInUse, !guidanceInUse);
    routes_.guidanceDraining(draining);
    pthread_mutex_unlock(&mu_);
}

void CarAudio::report(uint32_t nowMs) {
    pthread_mutex_lock(&mu_);
    const bool lost = routes_.takeLost();
    const audio::MusicSwitch music = routes_.musicSwitch();
    resume_.route(music, nowMs);
    mute_.route(music, nowMs);
    const audio::MutePause::Key key = mute_.take(nowMs);
    if (key == audio::MutePause::kPauseKey) {
        resume_.driverInput();  // the pause that follows is the mute's, not the switch's
    }
    const bool play = resume_.takePlay(nowMs);
    const bool refused = routes_.check() == audio::AudioRoutes::kRefused;
    const char* why = routes_.refusal();
    pthread_mutex_unlock(&mu_);
    if (lost && loss_) {
        loss_(lossUser_);
    }
    if (play && play_) {
        ++resumed_;
        play_(true, playUser_);
    } else if (key != audio::MutePause::kNoKey && play_) {
        play_(key == audio::MutePause::kPlayKey, playUser_);
    }
    logDetails();
    if (refused) {
        logRefusal(why ? why : "unknown");
    }
}

void CarAudio::logDetails() {
    if (!details_) {
        return;
    }
    std::vector<std::string> notes;
    pthread_mutex_lock(&mu_);
    routes_.takeEvents(notes);
    pthread_mutex_unlock(&mu_);
    for (size_t i = 0; i < notes.size(); ++i) {
        ELOG("CarAudio", "%s", notes[i].c_str());
    }
    const bool mediaOpen = media_.isOpen(), guidanceOpen = guidance_.isOpen();
    if (mediaOpen != mediaWasOpen_) {
        mediaWasOpen_ = mediaOpen;
        const int priority = media_.priority();
        const char* const written = priority == EvoAudioOut::kPriorityRealTime  ? "written at real-time priority"
                                    : priority == EvoAudioOut::kPriorityRefused ? "real-time priority refused"
                                    : priority == EvoAudioOut::kPriorityGivenUp
                                        ? "real-time priority given up (the writing thread turned without writing)"
                                        : "written at normal priority";
        if (mediaOpen) {
            ELOG("CarAudio", "music output %s opened (%u Hz, %u ch, the phone's %u Hz converted, %s)", kMediaPcm,
                 mediaRate_.load(), kMediaChannels, aa::kMediaRate, written);
            unsigned long buffer = 0, period = 0;
            long writer = 0;
            media_.made(buffer, period, writer);
            ELOG("CarAudio",
                 "trial: ALSA keeps %lu frames, in periods of %lu; processor group of the writing thread %s, of the "
                 "service %s (nice %d)",
                 buffer, period, CutTrace::threadGroup(writer).c_str(), CutTrace::group("/proc/self/cgroup").c_str(),
                 getpriority(PRIO_PROCESS, 0));
            trialAt_ = monoMs();
        } else if (clipped_.load()) {
            ELOG("CarAudio", "music output %s closed (%u samples clipped by the conversion so far, %s)", kMediaPcm,
                 clipped_.load(), written);
        } else {
            ELOG("CarAudio", "music output %s closed (%s)", kMediaPcm, written);
        }
    }
    CutTrace::Cut cut;
    while (media_.takeCut(cut)) {
        if (++trialCuts_ <= 200) {
            ELOG("CarAudio", "%s", CutTrace::describe(cut, trialCuts_).c_str());
            if (cut.readyMs >= 20 || cut.beforeReadyMs >= 20) {
                const std::string group = CutTrace::threadGroup(cut.thread), said = CutTrace::throttled();
                ELOG("CarAudio", "trial: the writing thread's group %s, its real-time budget now: %s; the kernel: %s",
                     group.c_str(), CutTrace::budget(group).c_str(), said.empty() ? "nothing said" : said.c_str());
            }
        }
    }
    if (mediaOpen && monoMs() - trialAt_ >= 60000) {
        CutTrace::Longest l;
        if (media_.takeLongest(l)) {
            trialAt_ = monoMs();
            if (l.betweenMs) {
                ELOG(
                    "CarAudio",
                    "trial: the last minute's writes: %u ms between two at most, %u wake-up(s) lost, the lock %u ms, a "
                    "write %u ms, ready without a processor %u ms at most",
                    l.betweenMs, l.lost, l.lockMs, l.writeMs, l.readyMs);
            }
        }
    }
    if (guidanceOpen != guidanceWasOpen_) {
        guidanceWasOpen_ = guidanceOpen;
        if (guidanceOpen) {
            guidanceOpenOn_ = guidance_.device();
            ELOG("CarAudio", "prompt output %s opened (%u Hz, 1 ch)", guidanceOpenOn_, guidanceRate_.load());
        } else {
            ELOG("CarAudio", "prompt output %s closed", guidanceOpenOn_);
        }
    }
}

void CarAudio::tick(uint32_t nowMs, VmostPort& port) {
    if (!shadowAsked_) {
        // A copy of the ConnectionMaster's messages: its table as it changes, and the answers to our requests.
        shadowAsked_ = true;
        shadowed_ = port.shadow(audio::kConnectionMasterFblock, audio::kConnectionMasterInstance, true) == 0;
        readLeftRoutes();
        pthread_mutex_lock(&mu_);
        if (shadowed_) {
            routes_.begin(nowMs);
        } else {
            routes_.refuse("vmostd refused a copy of the ConnectionMaster's messages");
        }
        pthread_mutex_unlock(&mu_);
    }
    const bool ownSource = sourceOwner() == audio::SourceOwner::kService;
    pthread_mutex_lock(&mu_);
    routes_.setOwnSource(ownSource, nowMs);
    pthread_mutex_unlock(&mu_);
    sync(nowMs);
    send(nowMs, port);
    report(nowMs);
}

void CarAudio::finish(VmostPort& port) {
    const uint32_t start = monoMs();
    pthread_mutex_lock(&mu_);
    routes_.closing(start);
    pthread_mutex_unlock(&mu_);
    media_.allow(false);
    guidance_.allow(false);
    // The outputs closed first, then the routes given back: a few seconds at most, the car answers within one. A send
    // vmostd refuses is tried again (AudioRoutes::notSent) while the connection holds; once it is gone, nothing more.
    while ((media_.inUse() || guidance_.inUse()) && monoMs() - start < kCloseWaitMs) {
        if (port.linked()) {
            port.pump(20);
        } else {
            usleep(20000);
        }
    }
    pthread_mutex_lock(&mu_);
    routes_.outputsClosed(true, true);
    routes_.guidanceDraining(false);
    pthread_mutex_unlock(&mu_);
    for (;;) {
        const uint32_t now = monoMs();
        send(now, port);
        logDetails();
        pthread_mutex_lock(&mu_);
        const bool idle = routes_.idle();
        pthread_mutex_unlock(&mu_);
        if (idle || now - start >= kFinishMs || !port.linked()) {
            break;
        }
        port.pump(100);
    }
    logDetails();
    if (shadowed_ && port.linked()) {
        port.shadow(audio::kConnectionMasterFblock, audio::kConnectionMasterInstance, false);
        shadowed_ = false;
    }
}

bool CarAudio::musicOnRoute(void* self) {
    CarAudio* a = static_cast<CarAudio*>(self);
    pthread_mutex_lock(&a->mu_);
    const bool held = a->routes_.mediaHeld();
    pthread_mutex_unlock(&a->mu_);
    return held;
}

void CarAudio::audioButton() {
    pthread_mutex_lock(&mu_);
    routes_.audioButton(monoMs());
    resume_.driverInput();
    pthread_mutex_unlock(&mu_);
}

void CarAudio::connectionLost() {
    // Nothing can be asked of the car any more: the outputs close at once (a route the car still holds plays nothing,
    // and the Bluetooth or USB player can open them), the phone is told for its music, and the next sessions keep
    // Bluetooth. A route the car holds stays built until the driver picks a source in iDrive, or the next service gives
    // it back (keepRoutes' file is left as it is).
    pthread_mutex_lock(&mu_);
    routes_.linkLost(monoMs());
    pthread_mutex_unlock(&mu_);
    media_.allow(false);
    guidance_.allow(false);
    shadowed_ = false;  // gone with the link
    report(monoMs());
}

}  // namespace evo
