// Copyright (c) 2026 Jiraiya43
// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Android Auto's turn-by-turn arrows on the instrument cluster and the head-up display, without any iDrive route.

// The phone's navigation messages (channel 10, from the session's nav-status callback) drive the guide
// (kombi_guide.hpp), whose requests go from the head unit straight to the cluster (kombi_client.hpp), on the address,
// service and instance handle seen on the car. A worker thread ticks every 0.25 s.
//   - The instance is the one BMW's navigation creates on the cluster, handle 0xC8 on every car seen. Without that
//     navigation nobody creates one, and the cluster refuses the first request with 0x21, invalid handle (an F40,
//     #305): the service then creates one (ClusterLink::createInstance) and sends the whole graph again on it. Only
//     when the car's coding says it has no BMW navigation: with one, or when the coding isn't known, the navigation may
//     only be late, and an instance taken before it could cost the driver BMW's own guidance. Not after the cluster
//     took 0xC8 in this run either. Our instance is never disposed of, as the navigation leaves its own: the marker
//     file holds its handle, and the next run goes on with it instead of creating a second one. Refused in turn (the
//     cluster restarted), it is replaced. Tested on PC only.
//   - The port is the one the cluster announces for its guidance service (kombi_offer.hpp): waited for up to 10 s
//     when the worker starts, then followed while it runs. Without an announcement, the configured port (30502, the
//     G20's), as before.
//   - On by default; the off file (kombi-off, set over SSH) or the menu's file (kombi-nav-off) turns the arrows off,
//     checked once a second.
//   - Cleared when the guidance stops for 8 s, the Android Auto session ends, the setting goes off, the service exits,
//     or a fatal signal arrives (async-signal-safe cancel).
//   - Fail closed: a request the cluster refuses stops the arrows until the next Android Auto session (a wrong car or a
//     stale instance handle is refused at the first request). Five link failures in a row without an arrow do the
//     same; otherwise the link is tried again 30 s after the failed send ended. Two refusals cost less, until the
//     session ends. A whole route start refused past its next maneuver's part (kombi_graph.hpp), every request of that
//     part acknowledged, gets that part alone instead: an X3 G01 of software 146 and a G20 of iDrive 202402191339
//     refuse the template's second road, request 18, and showed the arrows with the part. A graph refused at its lane
//     row goes again without lanes: the cluster of that same G20 refuses the lane model. A cluster that takes both
//     sees no change.
//   - The BMW navigation wins: while it guides (the probe given to start(), a read-only D-Bus getter), the arrows stop
//     writing without a cancel, and come back when it ends.
//   - Except over the phone's own guidance: when the phone starts guiding, the watch stops the BMW guidance (the stop
//     given to start(), bmw_guidance_stop.hpp), as iDrive stops it for CarPlay.
//   - The marker file says an arrow may be up, or an instance of ours is on the cluster; it survives a SIGKILL, and the
//     next start sends the cancel again.
//   - The F-series cluster over MOST (kombi_most.hpp), once attached, is told when the Ethernet KOMBI took an arrow
//     (it then stays alone) and whether the BMW navigation guides. Once its guidance fields answered, with nothing
//     sent to the Ethernet KOMBI, the KOMBI is not tried again until the service exits: an F-series car has none,
//     and each try waits seconds for an address nobody answers.
#ifndef ENTRY_AAD_PLATFORM_KOMBI_NAV_HPP
#define ENTRY_AAD_PLATFORM_KOMBI_NAV_HPP

#include <pthread.h>
#include <stddef.h>
#include <stdint.h>

#include <string>

#include "bmw_guidance_stop.hpp"
#include "kombi_client.hpp"
#include "kombi_graph.hpp"
#include "kombi_guide.hpp"
#include "kombi_offer.hpp"
#include "kombi_phone.hpp"

namespace evo {
namespace kombi {

// Where the arrows go and where their files are; the defaults are the car's.
struct ArrowsConfig {
    std::string clusterAddress;  // the KOMBI on the car's network
    uint16_t clusterPort;        // its route-guidance service when the cluster announces no port
    double offerWaitS;           // how long the worker waits for the announced port when it starts
    uint32_t handle;             // the guidance instance of BMW's navigation, 0xC8 on every boot seen
    std::string offFile;         // present: the arrows are off
    std::string menuOffFile;     // present: the menu's box is unticked, the arrows are off too
    std::string markerFile;      // present: an arrow may be up; it holds the handle of our instance, if there is one
    std::string navigationFile;  // the car's navigation variant
    double bmwStopCheckS;        // after a stop, how long the BMW navigation may still guide before the next one
    GuideSettings guide;
    ArrowsConfig();
};

class MostHud;

class Arrows {
public:
    // 1: the BMW navigation guides (the arrows give way), 0: it doesn't, -1: unknown (the arrows stay).
    using BmwProbe = int (*)();
    // Stops the BMW guidance, on the watch's thread: true when the navigation answered, else why not.
    using BmwStop = bool (*)(std::string* why);

    explicit Arrows(const ArrowsConfig& config = ArrowsConfig());
    ~Arrows();

    // The MOST cluster of the F-series cars, told what concerns it; before start().
    void attachMost(MostHud* most) { most_ = most; }
    // The cluster's announcements of its guidance port; before start(). Without them, the configured port.
    void attachOffers(OfferSource* offers) { offers_ = offers; }
    // Starts the worker, idle while the setting is off. probe: null never gives way. stop: null never stops the BMW
    // guidance; without a probe it is never stopped either. Once, from main().
    void start(BmwProbe probe = nullptr, BmwStop stop = nullptr);
    // Stops the threads and clears the arrow, one quick attempt. Safe to call twice.
    void stop();

    // The session's nav-status callback (session thread): keeps the message and returns.
    static void onNavStatus(uint16_t id, const uint8_t* body, size_t size, void* arrows);
    // The Android Auto session ended (session thread).
    void onSessionEnded();
    // From the fatal-signal handler: the emergency cancel when an arrow may be up. Async-signal-safe.
    static void onFatalSignal();

    // On unless the off file or the menu's file exists.
    bool settingOn() const;
    // The BMW navigation guides, as the watch last read it (every 2 s): false when unknown, or without a probe. Any
    // thread; the service also leaves the phone's navigation focus and iDrive's map key to iDrive meanwhile.
    bool bmwGuiding();
    // The phone starts guiding while the BMW navigation guides: the watch stops the BMW guidance, as iDrive stops it
    // for CarPlay (bmw_guidance_stop.hpp: once, a second time if it still guides, never without a BMW guidance). Any
    // thread, never blocks. False when it stays: no stop or no watch was given, or the
    // navigation kept its guidance through the last stops.
    bool stopBmwGuidance();
    // True once after the BMW navigation kept its guidance through the stops: the phone is told so. Any thread.
    bool takeBmwKept();

private:
    class Output : public GuideOutput {
    public:
        explicit Output(Arrows& arrows) : arrows_(arrows) {}
        SendOutcome send(const std::vector<Request>& requests, std::string* why, size_t* failedAt) override;
        bool cancel(std::string* why) override;

    private:
        Arrows& arrows_;
    };

    static void* workerMain(void* self);
    static void* watchMain(void* self);
    static bool quitting(void* self);
    static bool watchWakes(void* self);  // quitting, or a stop of the BMW guidance wanted or due to be checked
    void work();
    void watchBmwGuidance();
    void sendBmwStop();
    void tick(double now);
    void markArrow(bool up, bool force = false);
    bool withoutNavigation() const;
    void instanceMissing(std::string* why);
    void useOwnInstance(uint32_t handle);
    void writeMarker() const;
    uint32_t markedInstance() const;
    std::string resolvePort();
    void usePort(uint16_t port);

    const ArrowsConfig config_;
    RouteGraph graph_;
    ClusterLink link_;
    Output output_;
    Guide guide_;
    BmwProbe probe_;

    // From the session thread, under mu_
    pthread_mutex_t mu_;
    NavInbox inbox_;
    double lastMessageAt_;
    bool sessionEnded_;
    bool quit_;

    bool started_;
    pthread_t worker_;

    // The worker's own
    unsigned inboxRevision_;  // of the inbox last read
    bool guiding_;            // what it said: a guidance with a next maneuver,
    Maneuver next_;           // this one
    bool enabled_;
    double settingCheckedAt_;
    bool offUntilNextSession_;  // the cluster refused a request, or never answered
    double retryAt_;
    int linkFailures_;
    bool marked_;
    bool ownInstance_;     // the graph's handle is an instance the service created
    bool handleAccepted_;  // the cluster took a request with the graph's handle in this run
    bool nothingThere_;    // the last send found no instance of ours: there is nothing to cancel on the cluster
    bool newInstance_;     // and one was created: the whole graph goes to it at the next tick
    MostHud* most_;
    bool mostOwns_;  // the MOST cluster's fields answered: the Ethernet KOMBI is not tried again this run
    OfferSource* offers_;
    uint16_t port_;  // where the link connects: announced, else configured

    // The BMW navigation watch, under watchMu_
    pthread_mutex_t watchMu_;
    bool bmwGuiding_;
    bool watching_;
    pthread_t watcher_;
    BmwStop stop_;  // set while the watch runs with a stop
    BmwGuidanceStop bmwStop_;
    bool bmwKept_;  // the navigation kept its guidance through the stops, not taken yet
};

}  // namespace kombi
}  // namespace evo

#endif
