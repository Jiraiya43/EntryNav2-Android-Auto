// Copyright (c) 2026 Jiraiya43
// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Car microphone for the Android Auto Assistant (AA mic channel 14, 16 kHz mono S16LE).
#ifndef ENTRY_AAD_PLATFORM_EVO_MIC_HPP
#define ENTRY_AAD_PLATFORM_EVO_MIC_HPP
// Reads the HU's shared capture PCM "mic1" (/etc/asound.conf: dsnoop ipc_key 1025 on the Dirana capture, channel 0,
// shared with natp, so no conflict with BMW telephony), through the HU's own libasound.so.2 loaded with dlopen.
// Read-only on the car: nothing is sent on vMOST/MOST. Samples go to the phone as read. A capture another client holds
// (the open answers busy) is opened again while the phone wants the microphone, for busyForMs at most. One that is open
// stays ours, whatever sound route the car connects meanwhile (audio_routes.hpp).
#include <pthread.h>
#include <stddef.h>
#include <stdint.h>

namespace evo {

class MicLevel;

class EvoMic {
public:
    using DataCallback = void (*)(const uint8_t*, size_t, void*);
    using BusyCallback = void (*)(void*);
    using CaptureCallback = void (*)(bool, void*);
    static const uint32_t kBusyForMs = 10000;
    // busyForMs: how long a busy capture is opened again before it is left until the phone's next request (kBusyForMs
    // in the service, shorter in the tests).
    explicit EvoMic(uint32_t busyForMs = kBusyForMs);
    ~EvoMic();
    // Starts the worker thread (idle until request(true)). False when libasound or one of its functions is missing,
    // or when the thread cannot be created. busy (may be null): called at each open that finds the capture busy.
    // capture (may be null): called with true once the capture is open, with false when it fails while the phone wants
    // it; not when the phone closes it.
    bool start(DataCallback cb, void* user, BusyCallback busy = nullptr, CaptureCallback capture = nullptr);
    // Phone opened/closed the mic. Never blocks (called on the AA session thread).
    void request(bool open);
    // Returns within about a wait slice (100 ms), whatever the microphone does.
    void stop();

private:
    static void* threadStub(void* arg);
    void loop();
    bool load();
    void listen();
    void* openCapture(uint32_t& busyMs);
    bool captureUntilClosed(void* pcm, unsigned long& frames, unsigned& errors, MicLevel& level);
    bool wanted();
    bool pauseWhileWanted(unsigned ms);
    void restUntilAskedAgain(unsigned seen);
    const uint32_t busyForMs_;
    DataCallback cb_;
    BusyCallback busy_;
    CaptureCallback capture_;
    void* user_;
    void* lib_;
    pthread_t thread_;
    pthread_mutex_t mu_;
    pthread_cond_t cv_;
    bool started_, quit_, want_;
    unsigned asks_;  // open requests from the phone, counted
    // libasound entry points (resolved with dlsym)
    int (*open_)(void**, const char*, int, int);
    int (*setParams_)(void*, int, int, unsigned, unsigned, int, unsigned);
    long (*readi_)(void*, void*, unsigned long);
    int (*wait_)(void*, int);
    int (*recover_)(void*, int, int);
    int (*close_)(void*);
    const char* (*strerror_)(int);
};

}  // namespace evo

#endif  // ENTRY_AAD_PLATFORM_EVO_MIC_HPP
