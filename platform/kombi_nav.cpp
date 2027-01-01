// Copyright (c) 2026 Jiraiya43
// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The arrows in the service: worker thread, setting and marker files, session hooks, the BMW navigation watch.
#include "kombi_nav.hpp"

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <csignal>
#include <cstdio>

#include "evo_log.hpp"
#include "kombi_most.hpp"
#include "nav_coding.hpp"
#include "service_contract.hpp"

namespace evo {
namespace kombi {

namespace {

const char* const kTag = "KombiNav";
const double kTickS = 0.25;
const double kSettingEveryS = 1.0;  // how often the off file is looked at
const double kWatchEveryS = 2.0;    // how often the BMW navigation is asked
// The navigation answers a stop once its guidance controller has stopped, so the next read should find no guidance:
// still guiding this long after the stop, it gets one more.
const double kBmwStopCheckS = 5.0;
const useconds_t kSliceUs = 50000;  // sleeps are cut in slices, so stop() is quick
const double kRetryLinkS = 30.0;
const int kLinkTries = 5;              // failed sends in a row without ever drawing: no KOMBI there
const double kCancelRetryForS = 60.0;  // the cancel goes on through a link blip, except when quitting
const double kCancelPauseS = 5.0;
const int kExitTimeoutMs = 1500;  // Force Stop sends SIGKILL 10 s after 'quit': a short exit cancel
const int kOfferSliceMs = 250;    // the wait for the announced port, in slices, so stop() is quick

volatile sig_atomic_t g_arrowMayBeUp = 0;  // read by the fatal-signal handler

// Sleeps `seconds` in slices, as long as `self` isn't quitting.
void doze(double seconds, bool (*quitting)(void*), void* self) {
    for (double slept = 0; slept < seconds && !quitting(self); slept += kSliceUs / 1e6) {
        usleep(kSliceUs);
    }
}

}  // namespace

ArrowsConfig::ArrowsConfig()
    : clusterAddress("160.48.199.96"),
      clusterPort(30502),
      offerWaitS(10.0),
      handle(0xC8),
      offFile(evo::contract::kKombiOff),
      menuOffFile(evo::contract::kKombiNavOff),
      markerFile(evo::contract::kKombiShown),
      navigationFile(evo::contract::kNavigationFile),
      bmwStopCheckS(kBmwStopCheckS) {}

SendOutcome Arrows::Output::send(const std::vector<Request>& requests, std::string* why, size_t* failedAt) {
    Arrows& a = arrows_;
    const SendOutcome outcome = a.link_.send(requests, why, failedAt);
    a.nothingThere_ = a.newInstance_ = false;
    if (outcome == kSent || *failedAt > 1) {
        a.handleAccepted_ = true;
    } else if (outcome == kRefused && a.link_.handleRefused()) {
        a.instanceMissing(why);
    }
    return outcome;
}

bool Arrows::Output::cancel(std::string* why) {
    if (arrows_.nothingThere_) {
        return true;  // the cluster would refuse it, for a minute
    }
    const double retryFor = quitting(&arrows_) ? 0.0 : kCancelRetryForS;
    return arrows_.link_.cancel(arrows_.graph_, retryFor, kCancelPauseS, &Arrows::quitting, &arrows_, why);
}

Arrows::Arrows(const ArrowsConfig& config)
    : config_(config),
      graph_(config_.handle, config_.guide.hideBar ? 255 : RouteGraph::kTemplateBar),
      link_(config_.clusterAddress, config_.clusterPort),
      output_(*this),
      guide_(graph_, output_, config_.guide),
      probe_(nullptr),
      lastMessageAt_(0),
      sessionEnded_(false),
      quit_(false),
      started_(false),
      inboxRevision_(0),
      guiding_(false),
      enabled_(false),
      settingCheckedAt_(-1e9),
      offUntilNextSession_(false),
      retryAt_(0),
      linkFailures_(0),
      marked_(false),
      ownInstance_(false),
      handleAccepted_(false),
      nothingThere_(false),
      newInstance_(false),
      most_(nullptr),
      mostOwns_(false),
      offers_(nullptr),
      port_(config_.clusterPort),
      bmwGuiding_(false),
      watching_(false),
      stop_(nullptr),
      bmwStop_(config_.bmwStopCheckS),
      bmwKept_(false) {
    pthread_mutex_init(&mu_, nullptr);
    pthread_mutex_init(&watchMu_, nullptr);
}

Arrows::~Arrows() {
    stop();
    pthread_mutex_destroy(&watchMu_);
    pthread_mutex_destroy(&mu_);
}

bool Arrows::settingOn() const {
    return access(config_.offFile.c_str(), F_OK) != 0 && access(config_.menuOffFile.c_str(), F_OK) != 0;
}

bool Arrows::bmwGuiding() {
    pthread_mutex_lock(&watchMu_);
    const bool guiding = bmwGuiding_;
    pthread_mutex_unlock(&watchMu_);
    return guiding;
}

bool Arrows::stopBmwGuidance() {
    pthread_mutex_lock(&watchMu_);
    const bool stops = stop_ && bmwStop_.want();
    pthread_mutex_unlock(&watchMu_);
    return stops;
}

bool Arrows::takeBmwKept() {
    pthread_mutex_lock(&watchMu_);
    const bool kept = bmwKept_;
    bmwKept_ = false;
    pthread_mutex_unlock(&watchMu_);
    return kept;
}

bool Arrows::quitting(void* self) {
    Arrows* a = static_cast<Arrows*>(self);
    pthread_mutex_lock(&a->mu_);
    const bool quit = a->quit_;
    pthread_mutex_unlock(&a->mu_);
    return quit;
}

bool Arrows::watchWakes(void* self) {
    Arrows* a = static_cast<Arrows*>(self);
    pthread_mutex_lock(&a->watchMu_);
    const bool due = a->bmwStop_.dueIn(upSec()) == 0;
    pthread_mutex_unlock(&a->watchMu_);
    return due || quitting(self);
}

void Arrows::start(BmwProbe probe, BmwStop stop) {
    if (started_) {
        return;
    }
    probe_ = probe;
    link_.armEmergencyCancel(graph_);
    if (pthread_create(&worker_, nullptr, &Arrows::workerMain, this) != 0) {
        ELOG(kTag, "cannot start the worker thread: arrows disabled");
        return;
    }
    started_ = true;
    if (probe_) {
        pthread_mutex_lock(&watchMu_);
        stop_ = stop;  // before the watch starts: its thread then reads it without the lock
        pthread_mutex_unlock(&watchMu_);
        if (pthread_create(&watcher_, nullptr, &Arrows::watchMain, this) == 0) {
            watching_ = true;
        } else {
            ELOG(kTag, "cannot start the BMW guidance watch: no yield");
            pthread_mutex_lock(&watchMu_);
            stop_ = nullptr;
            pthread_mutex_unlock(&watchMu_);
        }
    }
}

void Arrows::stop() {
    if (!started_) {
        return;
    }
    pthread_mutex_lock(&mu_);
    quit_ = true;
    pthread_mutex_unlock(&mu_);
    if (watching_) {
        pthread_join(watcher_, nullptr);
        watching_ = false;
        pthread_mutex_lock(&watchMu_);
        stop_ = nullptr;
        pthread_mutex_unlock(&watchMu_);
    }
    pthread_join(worker_, nullptr);
    started_ = false;
}

void* Arrows::watchMain(void* self) {
    static_cast<Arrows*>(self)->watchBmwGuidance();
    return nullptr;
}

// A thread of its own: the probe and the stop may block on D-Bus, the worker must not. Every 2 s, sooner when a stop of
// the BMW guidance is wanted or due to be checked: each stop is sent on a state read just before, as iDrive's.
void Arrows::watchBmwGuidance() {
    int last = -2;
    while (!quitting(this)) {
        const int state = probe_();
        if (state != last) {
            ELOG(kTag, "BMW navigation: %s",
                 state == 1   ? "guiding, Android Auto arrows paused"
                 : state == 0 ? "not guiding"
                              : "state unknown (Android Auto arrows allowed)");
            last = state;
        }
        pthread_mutex_lock(&watchMu_);
        bmwGuiding_ = state == 1;
        const BmwGuidanceStop::Step step = bmwStop_.next(upSec(), state);
        bmwKept_ = bmwKept_ || step == BmwGuidanceStop::kKept;
        pthread_mutex_unlock(&watchMu_);
        if (most_) {
            most_->setBmwGuiding(state == 1);
        }
        if (step == BmwGuidanceStop::kSend) {
            sendBmwStop();
        } else if (step == BmwGuidanceStop::kKept) {
            ELOG(kTag, "BMW navigation still guides %g s after stop %u of %u: left guiding, the phone told so",
                 config_.bmwStopCheckS, BmwGuidanceStop::kMaxStops, BmwGuidanceStop::kMaxStops);
        }
        doze(kWatchEveryS, &Arrows::watchWakes, this);
    }
}

// One stop of the BMW guidance for the phone's, and one line with what the navigation said.
void Arrows::sendBmwStop() {
    std::string why;
    const bool answered = stop_(&why);
    pthread_mutex_lock(&watchMu_);
    bmwStop_.sent(upSec());
    const unsigned sent = bmwStop_.sentCount();
    pthread_mutex_unlock(&watchMu_);
    ELOG(kTag, "BMW guidance stop %u of %u for the phone's guidance: %s%s", sent, BmwGuidanceStop::kMaxStops,
         answered ? "the navigation answered" : "no answer from the navigation, ", answered ? "" : why.c_str());
}

void Arrows::onNavStatus(uint16_t id, const uint8_t* body, size_t size, void* arrows) {
    Arrows* a = static_cast<Arrows*>(arrows);
    if (!a) {
        return;
    }
    pthread_mutex_lock(&a->mu_);
    if (a->inbox_.keep(id, body ? body : reinterpret_cast<const uint8_t*>(""), body ? size : 0)) {
        a->lastMessageAt_ = upSec();
    }
    pthread_mutex_unlock(&a->mu_);
}

void Arrows::onSessionEnded() {
    pthread_mutex_lock(&mu_);
    inbox_.clear();
    sessionEnded_ = true;
    pthread_mutex_unlock(&mu_);
}

void Arrows::onFatalSignal() {
    if (g_arrowMayBeUp) {
        ClusterLink::emergencyCancel();
    }
}

// The marker file and the fatal-signal flag follow whether an arrow may be up. They go only after an acknowledged
// cancel, or with force (a yield: the factory graph owns the models), so the next start retries a cancel that failed.
// The file stays when it holds an instance of ours.
void Arrows::markArrow(bool up, bool force) {
    if (up == marked_) {
        return;
    }
    if (up) {
        writeMarker();
        g_arrowMayBeUp = 1;
        marked_ = true;
    } else if (force || guide_.lastCancelOk()) {
        if (!ownInstance_) {
            unlink(config_.markerFile.c_str());
        }
        g_arrowMayBeUp = 0;
        marked_ = false;
    }
}

void Arrows::writeMarker() const {
    const int fd = open(config_.markerFile.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0) {
        return;
    }
    if (ownInstance_) {
        dprintf(fd, "0x%X\n", graph_.handle());
    }
    close(fd);
}

// The instance an earlier run created, from the marker file; 0: none.
uint32_t Arrows::markedInstance() const {
    FILE* f = fopen(config_.markerFile.c_str(), "re");
    if (!f) {
        return 0;
    }
    unsigned handle = 0;
    if (fscanf(f, "%10x", &handle) != 1) {
        handle = 0;
    }
    fclose(f);
    return handle;
}

// Known not to have BMW's navigation, whose instance ours could otherwise take the place of.
bool Arrows::withoutNavigation() const {
    const int variant = codedNavigationVariant(config_.navigationFile);
    return variant >= 0 && !aa::factoryNavigation(variant);
}

void Arrows::useOwnInstance(uint32_t handle) {
    ownInstance_ = true;
    graph_.setHandle(handle);
    link_.armEmergencyCancel(graph_);
}

// The cluster knows no instance of the graph's handle. Ours is gone with a restart of the cluster, or this car has no
// BMW navigation to create one: the service does. why gets what came of it, for the line that says the send failed.
void Arrows::instanceMissing(std::string* why) {
    if (!ownInstance_ && handleAccepted_) {
        return;  // BMW's, gone with a restart of the cluster: its navigation creates it again
    }
    if (!withoutNavigation()) {
        *why += "; no instance created: the car's coding doesn't say it has no BMW navigation";
        return;
    }
    nothingThere_ = true;
    uint32_t handle = 0;
    std::string said;
    newInstance_ = link_.createInstance(&handle, &said);
    if (newInstance_) {
        useOwnInstance(handle);
        writeMarker();
    }
    *why += "; " + said;
}

void* Arrows::workerMain(void* self) {
    static_cast<Arrows*>(self)->work();
    return nullptr;
}

// The port the link uses: the announced one, else the configured one; says which and why.
std::string Arrows::resolvePort() {
    if (!offers_) {
        return "configured";
    }
    const std::string unreadable = offers_->unreadable();
    if (!unreadable.empty()) {
        return "configured, the announcements can't be read: " + unreadable;
    }
    const double end = upSec() + config_.offerWaitS;
    do {
        const uint16_t announced = offers_->offeredPort(kOfferSliceMs);
        if (announced) {
            usePort(announced);
            return "announced by the cluster";
        }
    } while (upSec() < end && !quitting(this));
    char why[64];
    snprintf(why, sizeof(why), "configured, no announcement in %g s", config_.offerWaitS);
    return why;
}

// Later connections, and the emergency cancel, go to this port.
void Arrows::usePort(uint16_t port) {
    port_ = port;
    link_.setPort(port);
    link_.armEmergencyCancel(graph_);
}

void Arrows::work() {
    // The guidance service's port before anything is sent, the cancel of a killed run's arrow included.
    const std::string portFrom = resolvePort();
    const GuideSettings& s = config_.guide;
    const uint32_t ours = markedInstance();
    if (ours && withoutNavigation()) {
        useOwnInstance(ours);
    }
    ELOG(kTag,
         "cluster/HUD arrows %s; KOMBI %s:%u (%s) handle 0x%X%s, approach %g mi, bar %s, BMW-guidance yield %s, lanes "
         "%s, in-place %d",
         settingOn()                                  ? "ON"
         : access(config_.offFile.c_str(), F_OK) == 0 ? "off (kombi-off)"
                                                      : "off (kombi-nav-off)",
         config_.clusterAddress.c_str(), static_cast<unsigned>(port_), portFrom.c_str(), graph_.handle(),
         ownInstance_ ? " (created by an earlier run)" : "", s.approachMiles, s.hideBar ? "hidden" : "factory",
         probe_ ? "on" : "off", s.lanes ? "on" : "off", s.inPlace);
    // An arrow left up by a killed service (SIGKILL after Force Stop, or the head unit alone losing power): one cancel.
    if (access(config_.markerFile.c_str(), F_OK) == 0) {
        std::string why;
        const bool ok = link_.cancel(graph_, 0.0, kCancelPauseS, &Arrows::quitting, this, &why);
        ELOG(kTag, "arrow possibly left by the previous run: cancel %s%s%s", ok ? "OK" : "FAILED", ok ? "" : ": ",
             ok ? "" : why.c_str());
        if (ok) {
            handleAccepted_ = true;
            if (!ownInstance_) {
                unlink(config_.markerFile.c_str());
            }
        } else {
            g_arrowMayBeUp = 1;  // the file stays: the crash handler and the next start try again
        }
    }
    while (!quitting(this)) {
        tick(upSec());
        doze(kTickS, &Arrows::quitting, this);
    }
    link_.setTimeoutMs(kExitTimeoutMs);
    if (guide_.showing() || guide_.sentAny()) {
        guide_.clear("entry-aad exiting");
    }
    markArrow(false);
}

void Arrows::tick(double now) {
    // The cluster announced another port (it restarted, or its first offer came late): the whole graph goes there.
    const uint16_t announced = offers_ ? offers_->offeredPort(0) : 0;
    if (announced && announced != port_) {
        usePort(announced);
        guide_.restartOnNewLink();
        linkFailures_ = 0;
        retryAt_ = 0;
    }
    if (now - settingCheckedAt_ >= kSettingEveryS) {
        settingCheckedAt_ = now;
        const bool on = settingOn();
        if (on != enabled_) {
            ELOG(kTag, "cluster/HUD arrows turned %s", on ? "ON" : "off");
            enabled_ = on;
            if (!on && (guide_.showing() || guide_.sentAny())) {
                guide_.clear("turned off");
            }
        }
    }
    markArrow(guide_.showing() || guide_.sentAny());
    if (!enabled_) {
        return;
    }

    // The messages are copied and read again only when one came in, not on every tick.
    pthread_mutex_lock(&mu_);
    const bool newMessages = inbox_.revision() != inboxRevision_;
    NavInbox inbox;
    if (newMessages) {
        inbox = inbox_;
        inboxRevision_ = inbox_.revision();
    }
    const double lastMessageAt = lastMessageAt_;
    const bool ended = sessionEnded_;
    sessionEnded_ = false;
    pthread_mutex_unlock(&mu_);
    if (newMessages) {
        guiding_ = inbox.guiding() && inbox.nextManeuver(next_);
    }

    if (ended) {
        if (guide_.showing() || guide_.sentAny()) {
            guide_.clear("Android Auto session ended");
        }
        guide_.newSession();  // the next session tries the whole route and the lane row again
        offUntilNextSession_ = false;
        retryAt_ = 0;
        linkFailures_ = 0;
        markArrow(guide_.showing() || guide_.sentAny());
        return;
    }
    // An F-series car: the cluster is on MOST, nobody answers at the Ethernet KOMBI's address (a try waits seconds).
    if (!mostOwns_ && most_ && most_->fieldsReady() && !guide_.showing() && !guide_.sentAny()) {
        mostOwns_ = true;
        ELOG(kTag,
             "the cluster's guidance fields answered over MOST: the Ethernet KOMBI %s is not tried again this run",
             config_.clusterAddress.c_str());
    }
    if (mostOwns_) {
        return;
    }
    if (offUntilNextSession_ || now < retryAt_) {
        return;
    }
    if (bmwGuiding()) {
        guide_.yieldToFactory();
        markArrow(false, true);
        return;
    }
    const Maneuver* shown = nullptr;
    const char* why = "guidance ended";
    if (guiding_) {
        if (now - lastMessageAt > config_.guide.staleS) {
            why = "navigation status frozen";
        } else {
            shown = &next_;
        }
    }
    guide_.step(shown, now, why);
    if (guide_.showing()) {
        linkFailures_ = 0;
        if (most_) {
            most_->setEthernetSeen();  // a G-series KOMBI: the MOST cluster is left alone
        }
    }
    if (guide_.stopped() == Guide::kStoppedRefused) {
        // At the lane row: the same graph without it, sent at the next tick. Past the next maneuver's part, which the
        // cluster took: that part alone, likewise. For want of an instance, now created: the whole graph on it. Any
        // other refusal, the part's own included, turns the arrows off.
        const bool lanes = guide_.refusedLaneRow();
        const bool part = !lanes && guide_.refusedPastNextManeuver();
        ELOG(kTag, "the KOMBI rejected a frame: %s",
             newInstance_ ? "the whole graph again on the instance just created"
             : lanes      ? "no lanes until the next Android Auto session"
             : part       ? "the next maneuver's graph alone until the next Android Auto session"
                          : "arrows off until the next Android Auto session (another instance handle on this car?)");
        if (part) {
            guide_.useExtent(RouteGraph::kNextManeuver);
        } else if (!lanes && !newInstance_) {
            offUntilNextSession_ = true;
        }
        guide_.resumeAfterStop();
    } else if (guide_.stopped() == Guide::kStoppedLink) {
        guide_.resumeAfterStop();
        if (++linkFailures_ >= kLinkTries) {
            ELOG(kTag, "no KOMBI at %s:%u after %d tries: arrows off until the next Android Auto session",
                 config_.clusterAddress.c_str(), static_cast<unsigned>(port_), linkFailures_);
            offUntilNextSession_ = true;
        } else {
            // From the end of the send: it may have waited seconds for the connection (now is the tick's start).
            ELOG(kTag, "KOMBI link failed: retrying in %.0f s", kRetryLinkS);
            retryAt_ = upSec() + kRetryLinkS;
        }
    }
    markArrow(guide_.showing() || guide_.sentAny());
}

}  // namespace kombi
}  // namespace evo
