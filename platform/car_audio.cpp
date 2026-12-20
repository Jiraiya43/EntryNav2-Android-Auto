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

#include "evo_log.hpp"
#include "played_acks.hpp"

namespace evo {

namespace {

// Tests: setCarForTest.
std::string g_procDir = "/proc";
// CARPLAY.service's condition (ConditionPathExists): written at the unit's start on a car with Wi-Fi.
std::string g_wlanFlag = "/tmp/startup-mgr/wlan";

// BMW's CARPLAY process (/usr/local/bin/CARPLAY, CARPLAY.service): the AuxiliaryInput source 0x24/0x70 behind
// CarPlay's routes, which answers the car when a route is built. Looked for at each session: the service may start
// before it, and its watchdog restarts it.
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

void CarAudio::setCarForTest(const char* procDir, const char* wlanFlag) {
    g_procDir = procDir ? procDir : "/proc";
    g_wlanFlag = wlanFlag ? wlanFlag : "/tmp/startup-mgr/wlan";
}

CarAudio::CarAudio()
    : media_(kMediaPcm, kMediaWaitMs, false, kMediaGatherMs),
      guidance_(kGuidancePcm, kGuidanceWaitMs, true),
      loss_(nullptr),
      lossUser_(nullptr),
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
      guidanceOpenOn_(kGuidancePcm),
      shadowAsked_(false),
      shadowed_(false),
      mediaStream_(false),
      mediaAsked_(false),
      mediaUnknown_(false),
      converter_(aa::kMediaRate, kCarRate, kMediaChannels),
      clipped_(0) {
    pthread_mutex_init(&mu_, nullptr);
    // The lead the music's acks give the phone, its whole window, and the message the last ack lets in.
    media_.roomFor(aa::PlayedAcks::kWindow + 1, aa::PlayedAcks::kLeadMs);
    media_.realTime(true);  // ALSA holds 46 ms: see platform/evo_audio_out.hpp
}

CarAudio::~CarAudio() {
    stop();
    pthread_mutex_destroy(&mu_);
}

bool CarAudio::start(LossCallback loss, void* user) {
    loss_ = loss;
    lossUser_ = user;
    if (access(g_wlanFlag.c_str(), F_OK) != 0) {
        refuseStart("the car has no Wi-Fi, so no BMW CarPlay to take the sound");
        return false;
    }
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
            if (!carPlay) {
                sessionWhy = "BMW's CarPlay program is not running";  // the next session looks again
            } else {
                ok = a->routes_.sessionAsks(now, sessionWhy);
            }
        }
        // kChecking: the service just started. Bluetooth for this session, nothing said; the answer tells the next.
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
            // To the car's 44.1 kHz, as BMW's CarPlay writes its music: the plug then converts nothing.
            a->converted_.clear();
            a->converter_.convert(pcm, len, a->converted_);
            a->clipped_ = static_cast<unsigned>(a->converter_.clipped());
            a->media_.push(a->converted_.data(), a->converted_.size());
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
    static_cast<CarAudio*>(self)->media_.counts(*given, *taken, *perSecond);
    return true;
}

void CarAudio::sessionEnded() {
    mediaStream_ = false;
    mediaAsked_ = false;
    mediaUnknown_ = false;
    converter_.reset();
    pthread_mutex_lock(&mu_);
    routes_.sessionEnded(monoMs());
    pthread_mutex_unlock(&mu_);
    media_.clear();
    guidance_.clear();
}

void CarAudio::microphone(bool open) {
    pthread_mutex_lock(&mu_);
    routes_.microphone(open, monoMs());
    pthread_mutex_unlock(&mu_);
}

void CarAudio::callChanged(bool inCall) {
    pthread_mutex_lock(&mu_);
    routes_.callChanged(inCall);
    pthread_mutex_unlock(&mu_);
}

void CarAudio::driverInput() {
    pthread_mutex_lock(&mu_);
    routes_.driverInput(monoMs());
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

bool CarAudio::send(uint32_t nowMs, VmostPort& port) {
    for (;;) {
        audio::RouteRequest r;
        pthread_mutex_lock(&mu_);
        const bool any = routes_.nextRequest(nowMs, r);
        pthread_mutex_unlock(&mu_);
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
    const bool mediaOpen = media_.isOpen(), guidanceOpen = guidance_.isOpen();
    const bool draining = guidance_.busy(nowMs);
    pthread_mutex_lock(&mu_);
    routes_.outputsClosed(!mediaOpen, !guidanceOpen);
    routes_.guidanceDraining(draining);
    pthread_mutex_unlock(&mu_);
}

void CarAudio::report() {
    pthread_mutex_lock(&mu_);
    const bool lost = routes_.takeLost();
    const bool refused = routes_.check() == audio::AudioRoutes::kRefused;
    const char* why = routes_.refusal();
    pthread_mutex_unlock(&mu_);
    if (lost && loss_) {
        loss_(lossUser_);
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
        } else if (clipped_.load()) {
            ELOG("CarAudio", "music output %s closed (%u samples clipped by the conversion so far, %s)", kMediaPcm,
                 clipped_.load(), written);
        } else {
            ELOG("CarAudio", "music output %s closed (%s)", kMediaPcm, written);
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
        pthread_mutex_lock(&mu_);
        if (shadowed_) {
            routes_.begin(nowMs);
        } else {
            routes_.refuse("vmostd refused a copy of the ConnectionMaster's messages");
        }
        pthread_mutex_unlock(&mu_);
    }
    sync(nowMs);
    send(nowMs, port);
    report();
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
    while ((media_.isOpen() || guidance_.isOpen()) && monoMs() - start < kCloseWaitMs) {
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
    pthread_mutex_unlock(&mu_);
}

void CarAudio::connectionLost() {
    // Nothing can be asked of the car any more: the outputs close at once (a route the car still holds plays nothing,
    // and the Bluetooth or USB player can open them), the phone is told for its music, and the next sessions keep
    // Bluetooth. A route the car holds stays built until the driver picks a source in iDrive.
    pthread_mutex_lock(&mu_);
    routes_.linkLost(monoMs());
    pthread_mutex_unlock(&mu_);
    media_.allow(false);
    guidance_.allow(false);
    shadowed_ = false;  // gone with the link
    report();
}

}  // namespace evo
