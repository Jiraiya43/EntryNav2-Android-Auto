// Copyright (c) 2026 Jiraiya43
// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// What the car posts for the phone, from any thread, kept until the session thread sends it.
#ifndef ENTRY_AAD_CORE_CAR_INBOX_HPP
#define ENTRY_AAD_CORE_CAR_INBOX_HPP

#include <pthread.h>
#include <stddef.h>
#include <stdint.h>

#include <atomic>
#include <vector>

#include "aa_input.hpp"
#include "car_location.hpp"
#include "car_sensors.hpp"

namespace aa {

// A key press or release, or rotary steps.
struct CarKey {
    uint32_t keycode;
    bool down;
    bool rotary;
    int delta;
};

enum FocusRequest { kFocusNone = 0, kFocusProjected = 1, kFocusNative = 2 };

// One turn's worth, taken at once by the session thread.
struct CarBatch {
    std::vector<TouchEventOut> touches;
    std::vector<CarKey> keys;
    FocusRequest focus;
    bool keyframe;         // the decoder lost a video frame since the last turn
    bool newDecoder;       // or a new one was started, which needs a keyframe
    bool audioLoss;        // the car took the sound back since the last turn (sound through Android Auto)
    bool nightChanged;     // the phone started night mode and the car changed since the last event
    bool guidanceChanged;  // the car's own navigation started or stopped guiding since the last turn
    bool guidanceKept;     // it kept guiding through the stops asked for the phone's guidance
    std::vector<std::vector<uint8_t>> microphone;
};

// One lock guards everything; a pipe wakes the session thread, which waits on it next to the phone's socket. Car
// input waits for the phone to bind the input channel and is dropped before; microphone audio flows while the phone
// keeps the microphone open; the location, night mode and the car's other readings go once the phone started those
// sensors.
class CarInbox {
public:
    CarInbox();
    ~CarInbox();

    // Set before the session starts. Touches are dropped when off; keys still go.
    void setTouchForwarding(bool on) { touchForwarding_ = on; }

    // Any thread.
    void postTouch(const TouchEventOut& touch);
    void postKey(uint32_t keycode, bool down);
    void postRotary(uint32_t keycode, int delta);
    void postFocus(bool projected);
    // A video frame was lost, or a new decoder needs its first one: the session decides whether to ask the phone.
    void postKeyframeRequest(bool newDecoder);
    void postAudioLoss();        // the phone is to pause its media: the car took the sound back
    void postNight(bool night);  // kept across sessions
    // The car's own navigation guides or not: kept across sessions, the session woken on a change only.
    void postCarGuidance(bool guiding);
    // It kept guiding through the stops asked for the phone's guidance: for this session only.
    void postCarKeptGuidance();
    void postLocation(const CarLocation& location);
    // The car's gear, parking brake, outside temperature, odometer and fuel (car_sensors.hpp): the session is woken
    // only when a sensor the phone started has something new.
    void postCarReadings(const CarReadings& readings);
    void postMicrophone(const uint8_t* pcm, size_t size);

    // Session thread.
    int wakeFd() const { return wake_[0]; }
    bool hasPending() const { return pending_.load(std::memory_order_acquire); }
    void emptyWake();
    void take(CarBatch& batch);
    std::vector<std::vector<uint8_t>> takeLocation(uint64_t nowMs);
    std::vector<std::vector<uint8_t>> takeCarSensors();
    // The car's sensors it gave a value for since the program started (bits 1 << sensor type), kept across sessions.
    uint32_t carSensorsGiven();
    // The video is not set up yet: keep the focus until video setup completes, unless a newer one came meanwhile.
    void deferFocus(FocusRequest focus);
    FocusRequest takeFocus();
    int nightState();  // -1 not known yet, 0 day, 1 night
    bool carGuides();  // the car's own navigation guides (postCarGuidance)
    void bindInput();  // the phone bound the input channel: car input is accepted from now on
    void startNightMode();
    void startLocation(uint32_t periodMs);
    bool startCarSensor(uint32_t type);  // false for a sensor the car's readings do not feed
    void setMicrophoneOpen(bool open);
    // The session ends: the position and the car's other readings no longer wake it.
    void stopSensors();
    // A new phone: everything of the previous session is forgotten but the car's day or night, its own navigation's
    // guidance, its last position and its other readings.
    void reset();

private:
    void wake();
    unsigned queueKey(const CarKey& key, unsigned& drops);  // 0 when queued, else the drops of that kind so far

    pthread_mutex_t mutex_;
    int wake_[2];  // read end, write end; -1 when the pipe could not be made
    std::atomic<bool> pending_;
    bool touchForwarding_;
    // Guarded by mutex_.
    bool inputBound_;
    std::vector<TouchEventOut> touches_;
    std::vector<CarKey> keys_;
    unsigned keyDrops_, rotaryDrops_;
    FocusRequest focus_;
    bool keyframe_, newDecoder_;
    bool audioLoss_;
    int night_;
    bool nightStarted_, nightChanged_;
    bool carGuides_, guidanceChanged_, carKept_;
    LocationFeed location_;
    CarSensorFeed carSensors_;
    bool microphoneOpen_;
    std::vector<std::vector<uint8_t>> microphone_;
};

}  // namespace aa

#endif  // ENTRY_AAD_CORE_CAR_INBOX_HPP
