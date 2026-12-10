// Copyright (c) 2026 Jiraiya43
// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Control channel between the iDrive app (PluginApp EntryAad, in HmiMain3D) and the Android Auto service.

// Protocol: a Unix datagram socket with an abstract name (evo::contract::kControlName, control_address.hpp: no file,
// no port another program could be given by chance), one text command per datagram:
//   ping (answered "pong"), show, hide, await, quit, gear <n>, daynight <n>, call <0|1>, popup <0|1>,
//   drivemode [<n>], pdc 0|1 (park assist owns the screen), skip next|prev (iDrive's own skip decision, heard by the
//   app's hook: hmiapp/skip_hook.hpp; arg kSkipNext or kSkipPrevious, iDrive's reasons), voice (the
//   steering wheel's voice key pressed with Android Auto on screen, the app's hook: hmiapp/voice_key.hpp),
//   language <n> (iDrive's language changed: idrive_language.hpp).
// await: from then on a phone that connects is served with its picture aside, until "show" (the app brings iDrive to
// its blank page first) or "hide" (the app gave up).
// State file (evo::contract::kStateFile), read every second by the app: "<connecting|connected> <pid> <overlay>",
// replaced atomically and deleted on stop. overlay 1 = the Android Auto picture is on screen (inputs go to Android
// Auto); 2 = a phone is connected and Android Auto waits aside for that "show".
#ifndef ENTRY_AAD_PLATFORM_EVO_CONTROL_HPP
#define ENTRY_AAD_PLATFORM_EVO_CONTROL_HPP

#include <pthread.h>
#include <stdint.h>
#include <sys/types.h>

#include <atomic>
#include <string>

namespace evo {

struct ControlCommand {
    std::string verb;
    int arg;
    bool hasArg;
};
const int kSkipNext = 1, kSkipPrevious = 2;  // "skip next", "skip prev"
// Pure parser. False for an unknown or malformed command.
bool parseControlCommand(const char* data, size_t len, ControlCommand& out);
// Pure UID check: only root or the service's own effective UID may drive Android Auto.
inline bool controlPeerAllowed(uid_t peerUid, uid_t ownUid) {
    return peerUid == 0 || peerUid == ownUid;
}

class EvoControl {
public:
    using Callback = void (*)(const ControlCommand&, void*);
    EvoControl();
    ~EvoControl();
    // Takes the abstract name. False when it is taken (another service is running).
    bool start(const char* name, const char* stateFile, Callback cb, void* user);
    void stop();
    // Writes only when the content changes, or every 5 s to refresh the file's timestamp.
    void writeState(const char* state, int overlay);

private:
    static void* threadMain(void* self);
    void run();
    int fd_;
    pthread_t thread_;
    bool started_;
    std::atomic<bool> running_;
    std::string stateFile_, last_;
    uint32_t lastWriteMs_;
    unsigned ignoredLogs_;
    Callback cb_;
    void* user_;
};

}  // namespace evo

#endif
