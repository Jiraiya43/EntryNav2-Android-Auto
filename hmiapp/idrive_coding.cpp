// Copyright (c) 2026 Jiraiya43
// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "idrive_coding.hpp"

#include <dlfcn.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include "../platform/atomic_file.hpp"
#include "../platform/car_brand.hpp"
#include "../platform/car_series.hpp"
#include "../platform/controller_layout.hpp"
#include "../platform/driver_side.hpp"
#include "../platform/nav_coding.hpp"
#include "../platform/service_contract.hpp"
#include "app_log.hpp"
#include "posted_task.hpp"
#include "vtable_check.hpp"

namespace evo {
namespace app {

namespace {

// iDrive's lookups below go through its per-thread instance cache: refused inside one of the app's posted tasks
// (posted_task.hpp), where they would stop the thread. Logged once per caller; the caller keeps what it knew.
bool lookupRefused(const char* what, bool& logged) {
    if (idriveLookupSafe()) {
        return false;
    }
    if (!logged) {
        logged = true;
        alog("iDrive %s: not read inside a posted task (iDrive's per-thread lookup would stop its thread), kept as is",
             what);
    }
    return true;
}

// HmiMain3D's exported template instances (nm -D: weak, defined). The usage object is one pointer-sized value,
// returned in r0 (read in pushbuttonToKeycode: the result of get() is stored, then its address is passed to get()).
const char kGetUsage[] = "_ZN9hmiplugin3getI17IHmiVariantServerEENS_25CPluginInstanceCacheUsageIT_EEv";
const char kUsageGet[] = "_ZNK9hmiplugin25CPluginInstanceCacheUsageI17IHmiVariantServerE3getEv";
const unsigned kIsVariantSetSlot = 3;  // CHmiVariantServer vtable (libhmicoding.so): isVariantSet(unsigned)
const unsigned kGetRoleSlot = 21;      // getRole()
// What those two slots hold on the car (R_ARM_ABS32 against these symbols, readelf -r on libhmicoding.so): a slot
// holding anything else is another layout, and calling it could bring HmiMain3D down.
const char kIsVariantSet[] = "_ZN17CHmiVariantServer12isVariantSetEj";
const char kGetRole[] = "_ZN17CHmiVariantServer7getRoleEv";

typedef uintptr_t (*GetUsageFn)();
typedef void* (*UsageGetFn)(const uintptr_t* usage);
typedef bool (*IsVariantSetFn)(void* server, unsigned id);
typedef int (*GetRoleFn)(void* server);

// iDrive's variant server and the two calls asked of it.
class VariantServer {
public:
    VariantServer() : usage_(0), self_(nullptr), isSet_(nullptr), role_(nullptr) {}
    // False when HmiMain3D does not give it (logged when logMissing).
    bool find(bool logMissing = true) {
        GetUsageFn getUsage = reinterpret_cast<GetUsageFn>(dlsym(RTLD_DEFAULT, kGetUsage));
        UsageGetFn usageGet = reinterpret_cast<UsageGetFn>(dlsym(RTLD_DEFAULT, kUsageGet));
        if (getUsage && usageGet) {
            usage_ = getUsage();
            self_ = usageGet(&usage_);
        }
        void** vtable = self_ ? *reinterpret_cast<void***>(self_) : nullptr;
        const VtableSlot expected[] = {
            {static_cast<int>(kIsVariantSetSlot), dlsym(RTLD_DEFAULT, kIsVariantSet)},
            {static_cast<int>(kGetRoleSlot), dlsym(RTLD_DEFAULT, kGetRole)},
        };
        if (!vtableSlotsHold(vtable, expected, 2)) {
            if (logMissing) {
                alog(
                    "iDrive coding: variant server not found or another layout (%s %s %s): the service keeps "
                    "G-style keys and a BMW",
                    getUsage ? "get" : "no get", usageGet ? "usage" : "no usage", vtable ? "vtable" : "no vtable");
            }
            return false;
        }
        isSet_ = reinterpret_cast<IsVariantSetFn>(vtable[kIsVariantSetSlot]);
        role_ = reinterpret_cast<GetRoleFn>(vtable[kGetRoleSlot]);
        return true;
    }
    bool isSet(unsigned id) const { return isSet_(self_, id); }
    int role() const { return role_(self_); }

private:
    uintptr_t usage_;  // Keep the usage handle alive for as long as self_ is used.
    void* self_;
    IsVariantSetFn isSet_;
    GetRoleFn role_;
};

// iDrive's driving mode device. hmiplugin::get<IDevCarFES>() is not exported, but its steps are, the same as in
// get<IHmiVariantServer>() @0x2526d38 and CCarFesModeService::init @0x2c49b38 (G20, 202111011321): the instance cache
// of that name (libhmiplugin.so), this thread's entry (cache vtable slot 2), filled on demand by request(), and the
// instance at entry + 8.
const char kCacheByName[] = "_ZN9hmiplugin28getInstanceCacheByIdentifierEPKc";
const char kRequestFes[] = "_ZN9hmiplugin23CPluginInstanceCacheTLS7requestI10IDevCarFESEEvv";
const unsigned kCacheEntrySlot = 2;
const size_t kEntryInstanceOffset = 8;
// IDevCarFES::isPopupAvailable(), slot 23: this thunk in the vtables of CDevCarFES, CDevCarFES35 and CDevCarFESRueko.
// It reads the setting (CDevCarFES + 0x178), then isDeviceCoded(), which asks the variant server as above.
const char kIsPopupAvailable[] = "_ZThn28_NK10CDevCarFES16isPopupAvailableEv";
const unsigned kIsPopupAvailableSlot = 23;
const unsigned kVariantForcedPopup = 0x519d;  // CDevCarFES35::onFESVehicleDynamicSwitchHMIStatus: popup anyway

typedef void* (*CacheByNameFn)(const char* name);
typedef void* (*CacheEntryFn)(void* cache);
typedef void (*RequestFn)(void* entry);
typedef bool (*IsPopupAvailableFn)(const void* device);

// The setting: 1, 0, or -1 when the device or the function is not found.
int readPopupSetting() {
    CacheByNameFn byName = reinterpret_cast<CacheByNameFn>(dlsym(RTLD_DEFAULT, kCacheByName));
    RequestFn request = reinterpret_cast<RequestFn>(dlsym(RTLD_DEFAULT, kRequestFes));
    void* const isAvailable = dlsym(RTLD_DEFAULT, kIsPopupAvailable);
    if (!byName || !request || !isAvailable) {
        return -1;
    }
    void* const cache = byName("IDevCarFES");
    void** const cacheVtable = cache ? *static_cast<void***>(cache) : nullptr;
    if (!cacheVtable || !cacheVtable[kCacheEntrySlot]) {
        return -1;
    }
    void* const entry = reinterpret_cast<CacheEntryFn>(cacheVtable[kCacheEntrySlot])(cache);
    if (!entry) {
        return -1;
    }
    void** const instance = reinterpret_cast<void**>(static_cast<char*>(entry) + kEntryInstanceOffset);
    if (!*instance) {
        request(entry);
    }
    void* const device = *instance;
    void** const vtable = device ? *static_cast<void***>(device) : nullptr;
    if (!vtable || vtable[kIsPopupAvailableSlot] != isAvailable) {
        return -1;  // another device, or another layout: not called
    }
    return reinterpret_cast<IsPopupAvailableFn>(isAvailable)(device) ? 1 : 0;
}

const char* readText(int value) {
    return value < 0 ? "unread" : (value ? "on" : "off");
}

// One line to path, through a temporary file renamed over it: the service never reads half a line. On failure the
// file is removed, so the service falls back to its default rather than an old value.
bool writeLine(const char* path, const char* line) {
    char buf[160];
    const int n = snprintf(buf, sizeof(buf), "%s\n", line);
    if (n <= 0 || n >= static_cast<int>(sizeof(buf)) || !writeAtomicFile(path, buf, static_cast<size_t>(n))) {
        unlink(path);
        return false;
    }
    return true;
}

bool writeControllerCoding(const VariantServer& server) {
    aa::ControllerCoding coding = aa::defaultControllerCoding();
    coding.known = true;
    coding.gStyle = server.isSet(aa::kVariantGStyle);
    coding.v5141 = server.isSet(aa::kVariant5141);
    coding.v4e59 = server.isSet(aa::kVariant4E59);
    coding.v4f1e = server.isSet(aa::kVariant4F1E);
    coding.v5486 = server.isSet(aa::kVariant5486);
    coding.role = server.role();
    char line[96];
    aa::formatControllerCoding(coding, line, sizeof(line));
    const bool written = writeLine(contract::kControllerFile, line);
    alog("controller coding: %s (%s controller)%s", line, coding.gStyle ? "G-style" : "F-style",
         written ? "" : ", not written");
    return written;
}

bool writeBrand(const VariantServer& server) {
    const aa::CarBrand brand = server.isSet(aa::kVariantBrandMini) ? aa::CarBrand::kMini : aa::CarBrand::kBmw;
    const bool written = writeLine(contract::kBrandFile, aa::brandName(brand));
    alog("brand: %s%s", aa::brandName(brand), written ? "" : ", not written");
    return written;
}

// Both variants are asked: a coding with neither or both says nothing sure, and the file is not written.
bool writeDriverSide(const VariantServer& server) {
    const bool left = server.isSet(aa::kVariantLeftHandDrive);
    const bool right = server.isSet(aa::kVariantRightHandDrive);
    if (left == right) {
        unlink(contract::kDriverSideFile);
        alog("driver side: coding unclear (left %d, right %d): left", left ? 1 : 0, right ? 1 : 0);
        return false;
    }
    const bool written = writeLine(contract::kDriverSideFile, aa::driverSideName(right));
    alog("driver side: %s%s", aa::driverSideName(right), written ? "" : ", not written");
    return written;
}

// Every series is asked: exactly one set, and not "unknown", is written; anything else says nothing sure.
bool writeSeries(const VariantServer& server) {
    const char* series = nullptr;
    unsigned set = 0;
    for (size_t i = 0; i < aa::kSeriesVariantCount; ++i) {
        if (server.isSet(aa::kSeriesVariants[i].id)) {
            series = aa::kSeriesVariants[i].series;
            ++set;
        }
    }
    const bool unknown = server.isSet(aa::kVariantSeriesUnknown);
    if (set != 1 || unknown) {
        unlink(contract::kSeriesFile);
        alog("series: coding unclear (%u series set%s): iDrive", set, unknown ? ", unknown set" : "");
        return false;
    }
    const bool written = writeLine(contract::kSeriesFile, series);
    alog("series: %s%s", series, written ? "" : ", not written");
    return written;
}

// The navigation variant, read as BMW's CarPlay reads it (nav_coding.hpp): the car's persistence library, which
// HmiMain3D links and has set up for its own coding blocks (libhmicoding reads them the same way), asked for the
// public key "coding/NAVIGATION". Only a read; only the variant's nibble is kept, the block is wiped.
typedef int (*PclKeyReadDataFn)(unsigned int ldbid, const char* resource, unsigned int user, unsigned int seat,
                                unsigned char* buffer, int size);
const char kPclKeyReadData[] = "pclKeyReadData";

bool writeNavigationCoding() {
    PclKeyReadDataFn keyRead = reinterpret_cast<PclKeyReadDataFn>(dlsym(RTLD_DEFAULT, kPclKeyReadData));
    unsigned char block[aa::kNavigationCodingRead];
    memset(block, 0, sizeof(block));
    const int size = keyRead ? keyRead(0, aa::kNavigationCodingKey, 0, 0, block, sizeof(block)) : -1;
    const int variant = aa::navigationVariant(block, size);
    memset(block, 0, sizeof(block));
    if (variant < 0) {
        unlink(contract::kNavigationFile);
        alog("navigation coding: not read (%s, %d)", keyRead ? "persistence read" : "no persistence library", size);
        return false;
    }
    char line[4];
    snprintf(line, sizeof(line), "%d", variant);
    const bool written = writeLine(contract::kNavigationFile, line);
    alog("navigation coding: variant %d, %s%s", variant,
         aa::factoryNavigation(variant) ? "BMW factory navigation" : "no BMW factory navigation",
         written ? "" : ", not written");
    return written;
}

}  // namespace

bool writeIdriveCoding() {
    static bool refusalLogged = false;
    if (lookupRefused("coding", refusalLogged)) {
        return false;  // the files written before stay
    }
    const bool navigation = writeNavigationCoding();  // not through the variant server: read even without it
    VariantServer server;
    if (!server.find()) {
        unlink(contract::kControllerFile);
        unlink(contract::kBrandFile);
        unlink(contract::kDriverSideFile);
        unlink(contract::kSeriesFile);
        return false;
    }
    const bool keys = writeControllerCoding(server);
    const bool brand = writeBrand(server);
    const bool side = writeDriverSide(server);
    const bool series = writeSeries(server);
    return keys && brand && side && series && navigation;
}

DriveModePopup readDriveModePopup() {
    DriveModePopup popup = {-1, -1};
    static bool refusalLogged = false;
    if (lookupRefused("driving mode popup", refusalLogged)) {
        return popup;  // unread: Android Auto steps aside for the popup, as before the setting was read
    }
    popup.setting = readPopupSetting();
    VariantServer server;
    popup.forced = server.find(false) ? (server.isSet(kVariantForcedPopup) ? 1 : 0) : -1;
    alog("iDrive driving mode popup: setting %s, forced by coding %s", readText(popup.setting), readText(popup.forced));
    return popup;
}

namespace {
// HmiMain3D's exported names (nm -D on the G20's copy): the instance cache's two steps for CHmiInputManager, as for the
// variant server above, and the two member functions (this in r0, then the arguments).
const char kInputGetUsage[] = "_ZN9hmiplugin3getI16CHmiInputManagerEENS_25CPluginInstanceCacheUsageIT_EEv";
const char kInputUsageGet[] = "_ZNK9hmiplugin25CPluginInstanceCacheUsageI16CHmiInputManagerE3getEv";
const char kEnableTouchDevice[] = "_ZN16CHmiInputManager17enableTouchDeviceEb12ETouchDevice";
const char kIsTouchDeviceEnabled[] = "_ZN16CHmiInputManager20isTouchDeviceEnabledE12ETouchDevice";
const unsigned kVariantCidSpeedLock = 0x5389;  // the screen's speed lock (CTouchService::onSpeedLockChanged)
}  // namespace

IdriveTouchSwitch findTouchSwitch() {
    IdriveTouchSwitch sw = {nullptr, nullptr, nullptr, -1};
    static bool refusalLogged = false;
    if (lookupRefused("touchscreen switch", refusalLogged)) {
        return sw;  // nothing found: iDrive's touch is left as it is
    }
    GetUsageFn getUsage = reinterpret_cast<GetUsageFn>(dlsym(RTLD_DEFAULT, kInputGetUsage));
    UsageGetFn usageGet = reinterpret_cast<UsageGetFn>(dlsym(RTLD_DEFAULT, kInputUsageGet));
    if (getUsage && usageGet) {
        const uintptr_t usage = getUsage();
        sw.manager = usageGet(&usage);
    }
    sw.enable = reinterpret_cast<void (*)(void*, bool, int)>(dlsym(RTLD_DEFAULT, kEnableTouchDevice));
    sw.isEnabled = reinterpret_cast<bool (*)(void*, int)>(dlsym(RTLD_DEFAULT, kIsTouchDeviceEnabled));
    VariantServer server;
    sw.speedLockCoded = server.find(false) ? (server.isSet(kVariantCidSpeedLock) ? 1 : 0) : -1;
    alog("iDrive touchscreen switch: %s, %s; speed lock coding (0x5389) %s",
         sw.manager ? "manager found" : "no manager",
         sw.enable && sw.isEnabled ? "its functions found" : "its functions missing", readText(sw.speedLockCoded));
    return sw;
}

namespace {
// The exported names (nm -D, software 202111011321): the thread's proc unit (libhmicom, from iDrive's instance cache),
// CHmiProcUnit's two member functions, which the vtables of HmiMain3D's proc units (CHmiAppProcUnit, CHmiICProcUnit)
// hold at slots 9 and 10, and the events' groups (HmiMain3D, 2 bytes each, set by its start-up code); for the steering
// wheel's keys, CHmiMFLControllerEvent's vtable too, whose address point (past the offset to top and the type info)
// every such event carries; and iDrive's voice dialog listener of those keys: its singleton's pointer and its function
// (with the Thumb bit, as CDevControllerInteraction::init registers it); the dispatcher that lists it, which
// CHmiProcUnit::getDispatcher() returns (the proc unit in r0; an inline function: HmiMain3D's copy is found first, the
// same code as libhmicom's); and CHmiDispatcher's vtable, defined by libhmicom only, whose address point
// CHmiDispatcher's constructor stores in every dispatcher (the vtable's address read from libhmicom's global offset
// table, which the loader fills with the address dlsym gives).
const char kGetHmiProcUnit[] = "_Z14getHmiProcUnitv";
const char kDoRegisterEvent[] = "_ZN12CHmiProcUnit15doRegisterEventEPvM15CDelegateTargetFvPK9CHmiEventEtt";
const char kDoUnregisterEvent[] = "_ZN12CHmiProcUnit17doUnregisterEventEPvM15CDelegateTargetFvPK9CHmiEventEtt";
const char kSkipEventGroup[] = "_ZN13CHmiSkipEvent10EVENTGROUPE";
const char kMflEventGroup[] = "_ZN22CHmiMFLControllerEvent10EVENTGROUPE";
const char kMflEventVtable[] = "_ZTV22CHmiMFLControllerEvent";
const char kCtrlEventGroup[] = "_ZN19CHmiControllerEvent10EVENTGROUPE";
const char kCtrlEventVtable[] = "_ZTV19CHmiControllerEvent";
const char kHomeCtrlListener[] = "_ZN19CHmiHomeApplication15controllerEventEPK9CHmiEvent";
const char kHomeAppVtable[] = "_ZTV19CHmiHomeApplication";
const char kDialogKeysInstance[] = "_ZN16TDeviceSingletonIN6Speech25CDevControllerInteractionEE11s_pInstanceE";
const char kDialogKeysListener[] = "_ZN6Speech25CDevControllerInteraction20onMFLControllerEventEPK9CHmiEvent";
const char kGetDispatcher[] = "_ZN12CHmiProcUnit13getDispatcherEv";
const char kDispatcherVtable[] = "_ZTV14CHmiDispatcher";
const unsigned kDoRegisterSlot = 9;
const unsigned kDoUnregisterSlot = 10;
typedef void* (*GetProcUnitFn)();
typedef void* (*GetDispatcherFn)(void* procUnit);
SkipHook g_skipHook;
SkipHook g_voiceKeyHook;
DialogKeyListener g_dialogKeys;  // iDrive's thread only, once armed
SkipHook g_mediaKeyHook;

// The proc unit a hook was registered on, as found then.
struct ProcUnitAccess {
    void* unit;
    EventListenerFn reg;
    EventListenerFn unreg;
    uint16_t group;
};

// A listener of that group of events on this thread's proc unit. `what` names it in the one line logged. access, if
// given, is filled once it is registered.
bool armHook(SkipHook& hook, const char* what, const char* groupSymbol, const char* eventName, SkipCallback callback,
             EventDecode decode, ProcUnitAccess* access = nullptr) {
    GetProcUnitFn getUnit = reinterpret_cast<GetProcUnitFn>(dlsym(RTLD_DEFAULT, kGetHmiProcUnit));
    const uint16_t* const group = static_cast<const uint16_t*>(dlsym(RTLD_DEFAULT, groupSymbol));
    void* const unit = getUnit ? getUnit() : nullptr;
    void** const vtable = unit ? *static_cast<void***>(unit) : nullptr;
    const VtableSlot expected[] = {
        {static_cast<int>(kDoRegisterSlot), dlsym(RTLD_DEFAULT, kDoRegisterEvent)},
        {static_cast<int>(kDoUnregisterSlot), dlsym(RTLD_DEFAULT, kDoUnregisterEvent)},
    };
    const char* why = !getUnit                                ? "getHmiProcUnit not found"
                      : !unit                                 ? "no proc unit on this thread"
                      : !group || !*group                     ? "the event's group not found"
                      : !vtableSlotsHold(vtable, expected, 2) ? "the proc unit's vtable is another layout"
                                                              : nullptr;
    if (!why && !hook.arm(unit, reinterpret_cast<EventListenerFn>(vtable[kDoRegisterSlot]),
                          reinterpret_cast<EventListenerFn>(vtable[kDoUnregisterSlot]), *group, callback, decode)) {
        why = "already registered";
    }
    if (why) {
        alog("%s: not registered, %s", what, why);
        return false;
    }
    alog("%s: registered, %s group 0x%x on proc unit %p", what, eventName, static_cast<unsigned>(*group), unit);
    if (access) {
        access->unit = unit;
        access->reg = reinterpret_cast<EventListenerFn>(vtable[kDoRegisterSlot]);
        access->unreg = reinterpret_cast<EventListenerFn>(vtable[kDoUnregisterSlot]);
        access->group = *group;
    }
    return true;
}
}  // namespace

bool armSkipHook(SkipCallback callback) {
    static bool refusalLogged = false;
    if (lookupRefused("skip hook", refusalLogged)) {
        return false;
    }
    return armHook(g_skipHook, "iDrive skip hook", kSkipEventGroup, "CHmiSkipEvent", callback, &skipReason);
}

void disarmSkipHook() {
    if (g_skipHook.disarm()) {
        alog("iDrive skip hook: taken off");
    }
}

bool armVoiceKeyHook(SkipCallback callback) {
    static bool refusalLogged = false;
    if (lookupRefused("voice key hook", refusalLogged)) {
        return false;
    }
    const char* const vtable = static_cast<const char*>(dlsym(RTLD_DEFAULT, kMflEventVtable));
    if (!vtable) {
        alog("steering wheel voice key: not registered, CHmiMFLControllerEvent's vtable not found");
        return false;
    }
    mflEventVptr() = vtable + 2 * sizeof(void*);  // the offset to top, the type info, then the functions
    ProcUnitAccess access = {nullptr, nullptr, nullptr, 0};
    if (!armHook(g_voiceKeyHook, "steering wheel voice key", kMflEventGroup, "CHmiMFLControllerEvent", callback,
                 &voiceKeyEvent, &access)) {
        return false;
    }
    // Its proc unit is a CHmiProcUnit (armHook checked its vtable): its dispatcher as that class's own function gives
    // it, wherever this software has it, and taken only if it is a CHmiDispatcher.
    void* const* const instance = static_cast<void* const*>(dlsym(RTLD_DEFAULT, kDialogKeysInstance));
    void* const listener = dlsym(RTLD_DEFAULT, kDialogKeysListener);
    GetDispatcherFn getDispatcher = reinterpret_cast<GetDispatcherFn>(dlsym(RTLD_DEFAULT, kGetDispatcher));
    const char* const dispatcherVtable = static_cast<const char*>(dlsym(RTLD_DEFAULT, kDispatcherVtable));
    void* const dispatcher = getDispatcher ? getDispatcher(access.unit) : nullptr;
    const bool dispatcherChecked = dispatcherVtable && isDispatcher(dispatcher, dispatcherVtable + 2 * sizeof(void*));
    if (!g_dialogKeys.set(access.unit, access.reg, access.unreg, dispatcherChecked ? dispatcher : nullptr, access.group,
                          instance, reinterpret_cast<uintptr_t>(listener))) {
        alog(
            "steering wheel voice key: iDrive's voice dialog listener not found (%s, %s, %s): the key "
            "stays iDrive's",
            instance ? "singleton" : "no singleton", listener ? "function" : "no function",
            !getDispatcher       ? "no getDispatcher"
            : !dispatcher        ? "no dispatcher"
            : !dispatcherVtable  ? "no CHmiDispatcher vtable"
            : !dispatcherChecked ? "dispatcher of another class"
                                 : "dispatcher");
        return true;
    }
    alog(
        "steering wheel voice key: iDrive's voice dialog listener %p, its singleton %p (for now), its dispatcher at "
        "proc unit +0x%lx, set aside at a press with Android Auto on screen",
        listener, *instance,
        static_cast<unsigned long>(static_cast<const char*>(dispatcher) - static_cast<const char*>(access.unit)));
    return true;
}

int voiceKeyDialogAtPress(bool aaOnScreen) {
    return g_dialogKeys.onPress(aaOnScreen);
}

void disarmVoiceKeyHook() {
    if (g_voiceKeyHook.disarm()) {
        alog("steering wheel voice key: taken off");
    }
}

bool armMediaKeyHook(SkipCallback callback, bool (*isOnScreen)()) {
    static bool refusalLogged = false;
    if (lookupRefused("media key hook", refusalLogged)) {
        return false;
    }
    const char* const vtable = static_cast<const char*>(dlsym(RTLD_DEFAULT, kCtrlEventVtable));
    if (!vtable) {
        alog("centre-console media key: not registered, CHmiControllerEvent's vtable not found");
        return false;
    }
    controllerEventVptr() = vtable + 2 * sizeof(void*);
    mediaKeyOnScreen() = isOnScreen;
    ProcUnitAccess access = {nullptr, nullptr, nullptr, 0};
    if (!armHook(g_mediaKeyHook, "centre-console media key", kCtrlEventGroup, "CHmiControllerEvent", callback,
                 &mediaKeyEvent, &access)) {
        return false;
    }
    void* const listener = dlsym(RTLD_DEFAULT, kHomeCtrlListener);
    const char* const homeVtable = static_cast<const char*>(dlsym(RTLD_DEFAULT, kHomeAppVtable));
    GetDispatcherFn getDispatcher = reinterpret_cast<GetDispatcherFn>(dlsym(RTLD_DEFAULT, kGetDispatcher));
    const char* const dispatcherVtable = static_cast<const char*>(dlsym(RTLD_DEFAULT, kDispatcherVtable));
    void* const dispatcher = getDispatcher ? getDispatcher(access.unit) : nullptr;
    const bool dispatcherChecked = dispatcherVtable && isDispatcher(dispatcher, dispatcherVtable + 2 * sizeof(void*));
    void* target = nullptr;
    if (dispatcherChecked && listener && homeVtable) {
        target = dispatcherListener(dispatcher, skipEventKey(access.group), homeVtable + 2 * sizeof(void*),
                                    reinterpret_cast<uintptr_t>(listener));
        if (target) {
            access.unreg(access.unit, target, reinterpret_cast<uintptr_t>(listener), 0, access.group, kAnyEventId);
            access.reg(access.unit, target, reinterpret_cast<uintptr_t>(listener), 0, access.group, kAnyEventId);
        }
    }
    alog("centre-console media key: %s (listener %p, vtable %s, dispatcher %s)",
         target ? "iDrive's home handler heard after the app" : "iDrive's home handler not listed on this proc unit",
         listener, homeVtable ? "found" : "not found", dispatcherChecked ? "found" : "not found");
    return true;
}

void disarmMediaKeyHook() {
    if (g_mediaKeyHook.disarm()) {
        alog("centre-console media key: taken off");
    }
}

}  // namespace app
}  // namespace evo
