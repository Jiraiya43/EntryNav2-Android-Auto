// Copyright (c) 2026 Jiraiya43
// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Android Auto's next maneuver on the instrument cluster of F-series cars, over MOST.

// On these cars the cluster is a MOST device, not the Ethernet KOMBI of the G-series (kombi_client.hpp): its guidance
// fields belong to the function block HUD_Terminal (FBlock 0x82, instance 0), which the BMW navigation fills. As a
// tester described it on an F52 with the 6WA cluster (#79); not yet tried on a car by this project:
//   - the device's address is in the NetworkMaster's central registry (FBlock 0x02, function 0xA01, Get): records of
//     4 bytes, address (big-endian), FBlock, instance;
//   - every call is a StartResultAck (OpType 6), answered by a ResultAck (0xD) or an ErrorAck (0xF); parameters are
//     big-endian and start with the field's handle;
//   - 6WA fields: 1 the guidance frame, 2 the street, 3 the distance, 4 its unit, 5 and 6 the picture (two buffers,
//     176x126), sizes read with function 0xC04; the right edge of the picture is in the shade;
//   - a picture is filled polygons (0x21D) in a colour (0x21B), drawn into the hidden buffer, then 0x20E swaps the
//     buffers; texts are UTF-16BE (0x210); 0x204 shows or hides a field; 0x220 empties one.
// The fields are created on the cluster only on a car without the BMW navigation (below); otherwise, when they are
// missing or sized otherwise, nothing is drawn. Calls go out
// 20 ms apart at least, at most eight of them waiting for their answers; an answer is the oldest waiting call's of its
// function, of its field when the answer starts with one; after a call left unanswered, one at a time until an answer
// comes back. A refused call stops the drawing until the next Android Auto session; so do five calls in a row left
// unanswered for 10 s. An answer that belongs to none of our calls (a refused size read, an answer nobody waits for) is
// logged once per function and operation, with its first bytes (a text's characters never).
//
// Not every car answers the six reads usably: a MINI F56 (#88), F60 (#316) and Cooper SE (#431) refused them with 0x41,
// an F45, an F34 (#79) and an F31 (#391) with error 05, another F31 too (#319), and an F20 left them unanswered
// (#370).
//
// Error 05 is the one for a call of the wrong length: the read above has a third byte, 01, that the BMW navigation
// doesn't send. A cluster that refuses all its reads so is asked again at once with the field's handle alone, and gets
// that navigation's own calls until the service stops. As read in the head unit's software they differ from the others
// in two more places: a colour is a StartAck (OpType 8), answered by an error only, and a polygon's index is always 0.
// Seen in the F45: the six sizes read that way, no call refused, arrows and street names on the head-up display.
//
// The F34's took those reads without a word, three times over. Its owner had drawn on it before, but only while the
// BMW navigation guided: without that, the cluster's navigation card doesn't come up. And an F20's (#370) ignored every
// well-formed call in the same way, answering only malformed ones, until its guidance fields had been created. So a
// cluster that takes the reads in silence is asked again at once in packets (next paragraph), then told that a guidance
// starts, as the BMW navigation tells it: a Status of FBlock 0x52/00, function 0x276 (RG_GuidanceActive), one byte, 1.
// The cluster asks the navigation for that Status when it starts (seen on the F20); this navigation creates its fields
// when the cluster then offers its display (read in the head unit's software). From then on, for the whole run, the
// cluster is told 1 before the fields are read or drawn on, and 0 once the picture is gone; nothing while the BMW
// navigation guides, whose own word it has. Not tried on a car yet.
//
// A cluster that refuses all six with 0x41, in a car whose coding doesn't rule out the BMW navigation, is asked again
// at once the way that navigation talks to it, through vmostd's packetizer (next paragraph), each call flushed as it
// goes; if it answers there, every later call goes the same way until the service stops, and if not, the next try
// starts with single calls again. Seen on the Cooper SE: six sizes refused, then all six read in packets, and the
// maneuvers drawn on the head-up display. The packet connection to the cluster is the navigation's, which opens it when
// the cluster appears: it is neither opened nor closed here.
//
// The BMW navigation can hide the picture: in that F45, 0.24 s after the car went to night mode, the cluster answered
// two calls that weren't ours, a new text for the street and the frame hidden, and the arrows drawn after that stayed
// inside the hidden frame. Its calls don't reach the service (below), the answers do: an answer that hides one of our
// fields and belongs to no call of ours has the whole picture drawn again, a second after the last one.
//
// The fields of a cluster that doesn't answer cannot be learned from the BMW navigation. As read in the head unit's
// software, it sends its HUD_Terminal calls through
// vmostd's packetizer (vmostMostMsgSend on channel 2), flushed as one 0x300 Start (OpType 0) per batch; and a copy
// (shadow) only gets reports, never another client's request, and of those only the ones whose function this client
// asked itself or set a notification for (vmostd's filter keys on the FBlock plus the function's low byte). So the
// copies of the registry, 82/00 and 52/00 are taken while the fields are looked up and drawn on, dropped as soon as the
// fields are found unusable, and never taken at start. The file (kombi_most_layout.hpp) keeps the cluster's address; a
// layout an older version may have written there is still tried first, the 6WA's when it does not work, and another
// client's calls that reach the service are still summed up in a [KombiMost] line, though in a car none ever has.
//
// A car whose coding has no BMW navigation (nav_coding.hpp, the variant the iDrive app wrote) offers no guidance
// fields: an F52 delivered without the navigation answered the six sizes only once it was coded in the head unit (#79),
// and the F56 and the F20 above have none. As read in the head unit's software, the BMW navigation's cluster adapter
// registers FBlock 0x52/00, answers the cluster's StartResult on function 0xCFF and only then creates its objects on
// the cluster (0x200, with handles of its own; the 6WA's 1 to 6 are very likely those). So, with the menu's box ticked
// (kombi-most-create, experimental and unticked by default: the head unit restarted by itself during the F20's trials,
// cause not found, #381), on a car coded without the navigation (an unknown coding counts as one with it), whose
// registry has no 0x52 entry (any instance) and whose 6WA size reads failed, the service does the same (create(),
// tried on an F20 with the 6WA cluster, #370): it reads the
// registry again right before registering 52/00 (giving up if any 0x52 appeared, with one retry on timeout), registers
// 52/00 (our copy of it dropped), answers the cluster's 0xCFF offer (from the cluster's address, instance 0) with
// Result [00] (or [01] if the offer's display selection, its last byte, is 4 or more), opens the packet connection
// (head unit F1/05,
// function 0x000, copies of F1/06 and F1/00 taken), creates TopFrame, ComingStreet, Distance, Unit, 1.GuidingIcon
// and 2.GuidingIcon (0x200 on channel 2, flushed as one 0x300), adds the five to the frame (0x22B, each answer matched,
// a refusal a failure), keeps the created handles in kombi-most-layout, and reads the sizes of the objects it was
// given; from then on every call goes through the packetizer. 52/00 stays registered while they are drawn on: given
// back right after the creation, the F20's cluster kept the objects but showed nothing on them (#381). Meanwhile the
// head unit's own services poll it (0x440, 0xC17), left unanswered: nothing made up reaches the clock or telematics.
// Any failure, those sizes unusable, or a drawing call refused later (the cluster may have lost them), undoes it on
// the following ticks (no pump during the run): the objects released (0x203, late creation answers waited for, those
// that still come released too), the packet connection closed (function 0x001), the copies dropped, 52/00 given back;
// the service moves to kAbsent so the next Android Auto session looks again. When the Android Auto session ends (after
// a 45 s grace period without a new guiding session), on kombi-off, when the box is unticked, or when the service
// stops (finish(): 52/00 given
// back first, creation answers still to come waited for 2 s at most), the objects are released, the connection closed
// and 52/00 given back too. The F20's cluster takes the releases (ResultAck) but keeps the objects: at the next start
// their sizes read fine on a car that cannot have them. Only handles matching those kept from an earlier creation in
// kombi-most-layout are taken as ours (mayAdopt(), after re-reading the registry for any 0x52): 52/00 registered, the
// offer answered, the packet connection opened, nothing created, released again after the session ends or at the stop.
// With the box unticked, fields that answer there are not drawn on, whoever created them: nothing shows without 52/00.
//
// Seen on F-series cars (F20/F30 with the 6WA cluster): for minutes after a cold iDrive
// start the cluster answers every call, but 1.1 to 7.5 s late. So a call waits 10 s for its answer, and one that came
// later still belongs to it, not to a newer call; a copy of one of our calls is ours while the call waits and for 3 s
// after it was sent or answered; a size is taken whenever it comes, the size reads are judged after 10 s, and missing
// or unusable sizes are asked again 30 s later, three times in all. On a car with a head-up display, the iDrive setting
// moves the guidance between the cluster and the HUD, whose pictures differ (176x126 and 126x77 on an F30); the cluster
// then tells the navigation on FBlock 0x52 instance 0, function 0xCFF (with the factory navigation unlicensed, many
// times a second, unchanged). A new content of that message from the cluster's own address has both picture sizes read
// again, and the arrow is drawn anew at the new size.
//
// It reads the phone's navigation messages itself, as the Ethernet arrows do (kombi_nav.hpp), and shows the same next
// maneuver. Never where the Ethernet KOMBI is: not once it took an arrow, not while its address is in the neighbour
// table, and the MOST registry is asked only after the guidance wanted a picture for ethernetFirstS (the Ethernet
// KOMBI answers within a quarter of a second). Not while the setting (kombi-off) is off, nor while the BMW navigation
// guides (its D-Bus state, or another client drawing on the fields): the fields are left to it, uncleared. A marker
// file says a picture may be up; the next start clears it. The other way round, once the cluster's guidance fields
// answered (fieldsReady(), never cleared: the car does not change), the Ethernet arrows stop trying the KOMBI's address
// for the rest of the run. The first picture's log line says only that no call was refused: whether it shows on the
// cluster cannot be known here.
//
// Threads: onNavStatus() and onSessionEnded() on the session's, setBmwGuiding(), setEthernetSeen() and fieldsReady() on
// the Ethernet arrows', everything else on the controller reader's thread, whose vmostd connection this rides on
// (evo_knob.hpp).
#ifndef ENTRY_AAD_PLATFORM_KOMBI_MOST_HPP
#define ENTRY_AAD_PLATFORM_KOMBI_MOST_HPP

#include <pthread.h>
#include <stddef.h>
#include <stdint.h>

#include <atomic>
#include <deque>
#include <memory>
#include <string>
#include <vector>

#include "kombi_guide.hpp"
#include "kombi_most_layout.hpp"
#include "kombi_phone.hpp"
#include "vmost_client.hpp"

namespace evo {
namespace kombi {

class ClusterProbe;  // test builds: kombi_most_probe.hpp

// The car's navigation variant as the iDrive app wrote it (nav_coding.hpp); -1 when it isn't known.
int codedNavigationVariant(const std::string& path);

const uint8_t kHudFblock = 0x82, kHudInstance = 0x00;
const uint8_t kRegistryFblock = 0x02, kRegistryInstance = 0x00;
const uint16_t kRegistryAddress = 0x0100;  // the NetworkMaster
const uint16_t kRegistryFkt = 0xA01;       // CentralRegistry
const uint8_t kGuidanceFblock = 0x52, kGuidanceInstance = 0x00;
const uint16_t kGuidanceMovedFkt = 0xCFF;   // the cluster tells the navigation the guidance moved (cluster or HUD)
const uint16_t kGuidanceActiveFkt = 0x276;  // the navigation tells the cluster whether it guides: one byte, 0 or 1
// Answers to a StartResultAck (kMostOpStartResultAck, vmost_client.hpp).
const uint32_t kMostOpError = 0x9, kMostOpResultAck = 0xD, kMostOpErrorAck = 0xF;
const uint32_t kMostOpStartAck = 0x8;  // a call answered only by an error

// The 6WA's fields (HudLayout's default): handles 1 to 6.
const size_t kHudFields = 6;
// The six sizes read (handles 1 to 6) fit what is drawn here: a frame, three text fields, two pictures of one size
// large enough for an arrow. False: why says what did not fit.
bool layoutFits(const FieldSize sizes[kHudFields], std::string* why);

// The address of a FBlock instance in the central registry's answer.
bool registryAddress(const uint8_t* data, size_t len, uint8_t fblock, uint8_t inst, uint16_t* address);
// A size answer: the field, its width and height (the last four bytes).
bool fieldSize(const uint8_t* data, size_t len, uint16_t* field, FieldSize* size);

// One call to the cluster: a function and its parameters.
struct HudCall {
    uint16_t fkt;
    std::vector<uint8_t> data;
    bool operator==(const HudCall& o) const { return fkt == o.fkt && data == o.data; }
};
using HudCalls = std::vector<HudCall>;
HudCall hudShow(uint16_t field, bool on);
HudCall hudSwap(uint16_t hide, uint16_t show);
HudCall hudText(uint16_t field, const std::string& utf8);  // code points past U+FFFF become '?'
HudCall hudEmpty(uint16_t field);
HudCall hudSize(uint16_t field, bool handleAlone = false);

// The picture: convex filled polygons, as the stock arrows are drawn. White in the 6WA palette; its grey (3) can hardly
// be seen on an F20's cluster (#508).
const uint8_t kHudWhite = 4;
struct HudPoint {
    int16_t x, y;
};
struct HudShape {
    uint8_t colour;
    std::vector<HudPoint> points;
};
// The arrow for a cluster direction (kombi_display.hpp Direction) in a w x h picture field, within the part left
// clear of the shade. Empty for a direction without a picture. exitDegrees: where a roundabout's exit is
// (roundaboutExitDegrees), its arrow drawn there; 0, not known: the ring with the way round it, and no exit;
// kLeaveRing, not known on the ring itself: an arrow off it on the outer side, as every exit is.
const int kLeaveRing = -1;
std::vector<HudShape> hudPicture(int direction, uint16_t w, uint16_t h, int exitDegrees = 0);
bool convex(const std::vector<HudPoint>& points);
// The calls that draw the shapes into a buffer, from empty.
void pictureCalls(const std::vector<HudShape>& shapes, uint16_t buffer, HudCalls& out);

// What the fields show.
struct HudView {
    int direction;    // 0: no picture
    int exitDegrees;  // a roundabout's exit (roundaboutExitDegrees or kLeaveRing), 0 for any other maneuver
    std::string distance, unit, street;
    HudView() : direction(0), exitDegrees(0) {}
    bool samePicture(const HudView& o) const { return direction == o.direction && exitDegrees == o.exitDegrees; }
    bool operator==(const HudView& o) const {
        return samePicture(o) && distance == o.distance && unit == o.unit && street == o.street;
    }
    bool operator!=(const HudView& o) const { return !(*this == o); }
};
// The calls from what is shown (null: nothing) to view. A new picture goes into the hidden buffer, then the buffers
// swap and visible changes; otherwise only the texts that changed.
void viewCalls(const HudView& view, const HudView* shown, const HudLayout& layout, FieldSize picture, uint16_t& visible,
               HudCalls& out);
void clearCalls(const HudLayout& layout, HudCalls& out);

// The phone's next maneuver as the fields show it, with the Ethernet guide's settings: only within approachMiles
// (hysteresis once shown), a first maneuver waits up to firstDistanceS for its distance, the view stays graceS after
// the guidance stops, the distance text changes at most every distanceEveryS. The step that says to leave a
// roundabout keeps the exit's place given on the way in. Single-threaded.
class HudPresenter {
public:
    explicit HudPresenter(const GuideSettings& settings);
    // True and the view to show; false: nothing.
    bool step(const Maneuver* next, double now, HudView& view);
    void reset();

private:
    void hide();
    int exitPlace(const Maneuver& m);

    const GuideSettings settings_;
    bool showing_;
    HudView view_;
    Maneuver turn_;  // the maneuver shown
    BareZero zero_;
    int ringExit_, ringDirection_;  // the last roundabout's exit and way round, on the way in; 0: none to keep
    bool onRing_;                   // the step that leaves it has come, for the road ringRoad_
    std::string ringRoad_;
    bool gapOn_, noDistanceOn_;
    double gapAt_, noDistanceAt_, distanceAt_;
};

// True when /proc/net/arp (its text) holds a complete entry for ip: the Ethernet KOMBI answers on this car.
bool arpHasNeighbour(const std::string& table, const std::string& ip);
bool ethernetNeighbour(const std::string& ip);

struct MostHudConfig {
    std::string markerFile;      // present: a picture may be up
    std::string offFile;         // present: the arrows are off (the iDrive app's menu), for both clusters
    std::string createFile;      // present: the fields may be created on a car without navigation (the menu's box)
    std::string layoutFile;      // the cluster's address, and a layout an earlier version may have kept
    std::string clusterAddress;  // the Ethernet KOMBI, looked for in the neighbour table
    std::string navigationFile;  // the car's navigation coding variant (nav_coding.hpp); missing: not known
    double ethernetFirstS;       // the guidance wants a picture this long before the MOST registry is asked
    bool trial;                  // a test build: a silent cluster is probed, and every announcement logged
    GuideSettings guide;
    HudLayout layout;
    MostHudConfig();
};

class MostHud : public VmostPeer {
public:
    enum Phase { kIdle, kLookup, kCreate, kSizes, kReady, kAbsent, kStopped };

    explicit MostHud(const MostHudConfig& config = MostHudConfig());
    ~MostHud();

    // The session's nav-status callback, as Arrows::onNavStatus: keeps the message and returns.
    static void onNavStatus(uint16_t id, const uint8_t* body, size_t size, void* hud);
    void onSessionEnded();
    // From the Ethernet arrows: the BMW navigation guides; the Ethernet KOMBI took an arrow (for good).
    void setBmwGuiding(bool guiding) { bmw_ = guiding; }
    void setEthernetSeen() { ethernet_ = true; }
    // To the Ethernet arrows: the cluster's guidance fields answered over MOST, this is an F-series car (for good).
    bool fieldsReady() const { return fieldsReady_; }

    // VmostPeer
    bool wants(const VmostMsgView& m) const override;
    void onMessage(const VmostMsgView& m) override;
    int dueInMs(uint32_t nowMs) const override;
    void tick(uint32_t nowMs, VmostPort& port) override;
    void finish(VmostPort& port) override;

    Phase phase() const { return phase_; }
    bool showing() const { return shown_; }
    const HudLayout& fields() const { return layout_; }

private:
    enum Batch { kNoBatch, kSizesBatch, kRemeasureBatch, kDrawBatch, kClearBatch };
    enum Trial { kTry6wa, kTryLearned };  // whose fields the size reads are for
    struct Measured {                     // a field's size, as the cluster last gave it
        uint16_t field;
        FieldSize size;
        bool in;           // answered since we last asked
        bool ever;         // answered at least once
        uint32_t askedAt;  // 0: never asked by us
    };
    struct Waiting {  // a drawing call sent, its answer not in
        HudCall call;
        uint32_t at;
        unsigned serial;
    };
    struct Sent {
        HudCall call;
        uint32_t at;
        unsigned serial;
        bool answered;
        uint32_t answeredAt;
    };

    void readInputs(uint32_t now);
    void startLookup(uint32_t now, VmostPort& port);
    void onRegistry(uint32_t now);
    void askSizes(bool missingOnly);
    void checkSizes(uint32_t now);
    void onSizes(uint32_t now);
    void onLearnedSizes();
    bool sizesComplete() const;
    void onGuidanceMoved(const VmostMsgView& m);
    void decide(uint32_t now);
    void queue(Batch batch, const HudCalls& calls);
    void sendNext(uint32_t now, VmostPort& port);
    int sendCall(const HudCall& call, VmostPort& port);  // 0: handed to vmostd
    bool packetsWorthTrying() const;                     // the size reads all refused with 0x41, as single calls
    bool navigationCallsWorthTrying() const;             // ... all refused for their length
    void tellCluster(uint32_t now, VmostPort& port);     // whether a guidance is on, on a cluster that waits for it
    int tell(bool on, VmostPort& port);                  // 0: handed to vmostd
    void probeSilent(uint32_t now, VmostPort& port);     // test builds
    bool toldLongEnough(uint32_t now) const;             // or a cluster that needs no telling
    bool unanswered(const HudCall& call) const;          // a call the cluster only answers with an error
    void onRefused(const VmostMsgView& m);
    void endBatch();
    void stop(const char* why);
    void mark(bool up);
    void unshadow(VmostPort& port);
    bool ours(const VmostMsgView& m, uint32_t now) const;
    void onAnswer(const VmostMsgView& m, uint32_t now);
    void oddAnswer(const VmostMsgView& m, const char* what);
    bool hidesOurs(const VmostMsgView& m) const;  // another client's call hid a field drawn on
    void expire(uint32_t now);
    size_t room() const;
    static bool takeAnswer(std::deque<Waiting>& list, const VmostMsgView& m, Waiting& out);
    Measured* measure(uint16_t field);  // found or added; null past the limit
    const Measured* measured(uint16_t field) const;
    FieldSize picture() const;  // the size the arrow is drawn for
    bool giveWay(uint32_t now) const;
    bool withoutNavigation() const;  // the coding says the car has no BMW navigation
    void shadowAll(VmostPort& port);
    void loadKept();
    void keep();
    void learn(uint32_t now, bool closing = false);
    void try6wa();
    void tryLearned();
    void sizesFailed(uint32_t now, const std::string& why);
    void to6wa();  // the 6WA's own fields, not asked yet
    // Creating the fields, on a car whose cluster has none (no BMW navigation): see kombi_most.cpp, create().
    bool mayCreate() const;
    bool adoptCandidate() const;
    void startCreate(uint32_t now, bool adopt = false);
    bool mayAdopt() const;
    void create(uint32_t now, VmostPort& port);
    void failCreate(uint32_t now, const std::string& why);
    void undoCreate(const std::string& why);  // done by teardown() on the following ticks
    void teardown(uint32_t now, VmostPort& port);
    void teardownNow(VmostPort& port);  // the service stops: at once, the port pumped
    void releaseCreated(VmostPort& port);
    void closePacket(VmostPort& port);
    void giveGuidanceBack(VmostPort& port);
    bool creationAnswersDue() const;
    int sendTo(VmostPort& port, uint16_t addr, uint8_t fblock, uint8_t inst, uint16_t fkt, uint32_t op,
               const std::vector<uint8_t>& data, uint32_t channel);
    void sendFailed(const char* what, int rc);

    const MostHudConfig config_;

    // From the session's thread, under mu_
    pthread_mutex_t mu_;
    NavInbox inbox_;
    unsigned messages_, generation_;
    // From the Ethernet arrows
    std::atomic<bool> bmw_, ethernet_;
    // To the Ethernet arrows: set with layoutVerified_ the first time, never cleared
    std::atomic<bool> fieldsReady_;

    // The controller reader's thread
    uint32_t clock_;  // the last tick's time, for the messages that arrive between ticks
    bool started_;
    int navigationVariant_;  // read at the first tick; -1: not known
    uint32_t startedAt_, inputsAt_, settingAt_, arpAt_, messageAt_, wantSince_;
    unsigned seenMessages_, seenGeneration_;
    unsigned inboxRevision_;  // of the inbox last read
    bool guiding_;            // what it said: a guidance with a next maneuver,
    Maneuver next_;           // this one
    bool settingOn_, arpSeen_, ethernetLogged_, allowed_, bmwNow_, has_, wantOn_;
    bool createOn_;  // the menu's box: the fields may be created, or kept ones taken again (kombi-most-create)
    HudView view_;
    HudPresenter presenter_;
    Phase phase_;
    bool layoutVerified_;
    bool shadowed_;
    uint16_t address_;
    int lookupTries_;
    uint32_t lookupAt_, retryAt_;
    bool retryArmed_;
    bool registryIn_;
    std::vector<uint8_t> registry_;
    std::vector<Measured> measured_;
    Trial trial_;
    std::vector<uint16_t> reads_;  // the fields the size reads are for
    HudLayout layout_;             // the fields drawn on
    FieldSize keptPicture_;        // the kept layout's picture size; 0x0: not known
    bool sizesWaiting_;            // the size reads went out: answers until sizesAskedAt_ + 10 s
    uint32_t sizesAskedAt_;
    int sizeTries_;
    unsigned sizeRefusals_;
    unsigned sizesAsked_, sizesUnavailable_;  // the size reads of the last asking, and those refused with 0x41
    unsigned sizesTooLong_;                   // and those refused for their length
    bool navigationCalls_;                    // the calls take the BMW navigation's exact form, until the service stops
    bool canFlush_;                           // the car's library has the packetizer's flush
    bool packets_;                            // the calls go through the packetizer
    bool hushed_;                             // the reads in that navigation's form got no word at all, as single calls
    bool tells_, told_;  // the cluster is told when a guidance is on (52/00 0x276); whether it was last told so
    bool retell_;        // told so again though it was
    uint32_t toldAt_;
    unsigned tellings_;
    std::unique_ptr<ClusterProbe> probe_;  // test builds
    bool probedTold_, probedBmw_;
    bool infoTold_;      // the navigation's other word for a guidance sent too
    uint32_t bmwSince_;  // the BMW navigation guides since then; 0: it does not
    // The kept file, and another client's calls that reach the service (kombi_most_layout.hpp)
    HudObserver observer_;
    KeptLayout kept_;
    bool learnedReady_;  // kept_ holds a layout other than the 6WA's: tried first
    bool learnedTried_;  // and it was tried this run: not again before a newer one is deduced
    bool sixWaFailed_;   // the 6WA's fields were judged unusable this run
    unsigned stretchChecks_, summaries_;
    std::vector<uint32_t> oddLogged_;  // function << 8 | operation of the answers logged
    bool remeasureDue_, remeasuring_, haveMovedTo_;
    uint32_t remeasureAt_;
    std::vector<uint8_t> movedTo_;  // the last place the cluster named for the guidance
    unsigned remeasures_, lateSizes_;
    FieldSize drawnPicture_, pendingPicture_;  // the picture size the arrow on the cluster was drawn for
    std::deque<HudCall> queue_;
    Batch batch_;
    bool batchFailed_;
    HudView pending_;
    std::deque<Waiting> waiting_;  // oldest first
    std::deque<Waiting> givenUp_;  // no answer within 10 s: one that still comes is theirs
    unsigned serial_;
    bool refused_;  // a drawing call was refused since the last tick
    unsigned refusals_, slowAnswers_, lateAnswers_;
    uint32_t lastSendAt_;
    bool sentOnce_;
    uint32_t colourAt_;  // the last colour nothing waits for (navigationCalls_), 0: none
    int missed_;
    std::deque<Sent> recent_;  // our last calls: their copies on the shadow are not another client
    uint32_t foreignUntil_;
    bool foreignActive_;
    bool foreignLogged_;
    bool shown_, unsure_, marked_, staleMarker_, firstAcked_;
    uint32_t hiddenAt_;      // another client last hid the picture then, since it was drawn; 0: it did not
    uint32_t hiddenWaitMs_;  // and it is drawn again this long after
    uint32_t restoredAt_;    // the last time it was; 0: never
    HudView shownView_;
    uint16_t visible_;
    unsigned drawn_;
    // Created fields (create())
    enum Created { kObjNone, kObjSent, kObjCreated, kObjRefused };
    bool registryGuidance_;  // the registry lists any 0x52 instance: a navigation of the car's own
    bool guidanceCopy_;      // our copy (shadow) of 52/00, apart from the other two: dropped while 52/00 is ours
    int createStep_, createRegistryTries_;
    uint32_t createAt_, createSentAt_, sessionEndedAt_;
    bool createTried_;            // this Android Auto session
    bool createUndone_;           // undone this run: a new session may try again
    bool sessionReleasePending_;  // waiting out the grace period before releasing 52/00
    bool sessionEnding_;          // the session ended while created/adopted fields were active: clear, then undo
    bool registered_;             // 52/00 is ours
    bool packetCopies_;           // copies of F1/06 and F1/00 taken
    bool packetOpen_;             // the packet connection to the cluster
    bool cffPending_, cffAnswered_, haveCffLogged_;
    std::vector<uint8_t> cffData_, lastCffLogged_;
    bool fieldsCreated_;  // the objects exist and the drawing uses them
    bool unrecognizedFieldsLogged_, firstLookupDone_;
    bool tearing_;  // undoing, on the following ticks
    int tearStep_;
    uint32_t tearAt_;
    std::string tearWhy_;
    unsigned released_;                      // objects released by the undo under way
    unsigned releasesOk_, releasesRefused_;  // their answers
    bool adopting_;        // fields an earlier run left on the cluster: 52/00 registered for them, nothing created
    bool retryAfterUndo_;  // a session started during an undo
    bool createSent_, addsSent_;  // ever this run: their late answers are ours
    uint32_t channel_;            // 0: calls go out one by one; 2: through the packetizer, flushed after each
    uint16_t createdId_[kHudFields];
    uint8_t createdState_[kHudFields];  // Created
    uint8_t addState_[kHudFields];      // the FrameAddItem of each child (1 to 5): Created
    HudLayout createdLayout_;
    unsigned createsLogged_, sendFailures_, flushFailures_, cffLogged_;
};

}  // namespace kombi
}  // namespace evo

#endif
