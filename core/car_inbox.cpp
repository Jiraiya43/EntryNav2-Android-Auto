// Copyright (c) 2026 Jiraiya43
// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Car input for the phone: bounded queues under one lock, coalesced where only the latest value matters.
#include "car_inbox.hpp"

#include <fcntl.h>
#include <unistd.h>

#include <cstdio>

#include "mutex_lock.hpp"

namespace aa {
namespace {

const size_t kMaxTouches = 256;
const size_t kMaxKeys = 64;
const size_t kMaxMicrophoneChunks = 64;  // about 1 s of 16 ms chunks: older audio is useless to the Assistant
const size_t kMaxMicrophoneChunk = 8192;
const unsigned kDropsLogged = 5;
const int kTouchMove = 2;  // TouchEventOut::action

}  // namespace

CarInbox::CarInbox()
    : pending_(false),
      touchForwarding_(true),
      inputBound_(false),
      keyDrops_(0),
      rotaryDrops_(0),
      focus_(kFocusNone),
      keyframe_(false),
      newDecoder_(false),
      audioLoss_(false),
      night_(-1),
      nightStarted_(false),
      nightChanged_(false),
      carGuides_(false),
      guidanceChanged_(false),
      carKept_(false),
      microphoneOpen_(false) {
    pthread_mutex_init(&mutex_, nullptr);
    // Not optional, unlike touch: keys, the microphone and the video focus all reach the session through it.
    if (pipe2(wake_, O_NONBLOCK | O_CLOEXEC) != 0) {
        wake_[0] = wake_[1] = -1;
    }
}

CarInbox::~CarInbox() {
    for (int i = 0; i < 2; ++i) {
        if (wake_[i] >= 0) {
            close(wake_[i]);
        }
    }
    pthread_mutex_destroy(&mutex_);
}

void CarInbox::wake() {
    pending_.store(true, std::memory_order_release);
    if (wake_[1] >= 0) {
        const char byte = 1;
        const ssize_t written = write(wake_[1], &byte, 1);
        (void)written;  // a full pipe already wakes the session thread
    }
}

void CarInbox::emptyWake() {
    pending_.store(false, std::memory_order_release);
    if (wake_[0] < 0) {
        return;
    }
    char junk[64];
    while (read(wake_[0], junk, sizeof(junk)) > 0) {
    }
}

void CarInbox::postTouch(const TouchEventOut& touch) {
    if (!touchForwarding_) {
        return;
    }
    {
        MutexLock lock(mutex_);
        if (!inputBound_) {
            return;
        }
        // Moves in a row: only the newest positions matter.
        if (touch.action == kTouchMove && !touches_.empty() && touches_.back().action == kTouchMove) {
            touches_.back() = touch;
        } else if (touches_.size() < kMaxTouches) {
            touches_.push_back(touch);
        }
    }
    wake();
}

unsigned CarInbox::queueKey(const CarKey& key, unsigned& drops) {
    MutexLock lock(mutex_);
    if (!inputBound_ || keys_.size() >= kMaxKeys) {
        return ++drops;
    }
    // Rotary steps not sent yet add up.
    if (key.rotary && !keys_.empty() && keys_.back().rotary && keys_.back().keycode == key.keycode) {
        keys_.back().delta += key.delta;
    } else {
        keys_.push_back(key);
    }
    return 0;
}

void CarInbox::postKey(uint32_t keycode, bool down) {
    const CarKey key = {keycode, down, false, 0};
    const unsigned drops = queueKey(key, keyDrops_);
    if (!drops) {
        wake();
    } else if (drops <= kDropsLogged) {
        printf("[AASession] key %u %s dropped (input channel not bound)\n", keycode, down ? "down" : "up");
    }
}

void CarInbox::postRotary(uint32_t keycode, int delta) {
    const CarKey key = {keycode, false, true, delta};
    const unsigned drops = queueKey(key, rotaryDrops_);
    if (!drops) {
        wake();
    } else if (drops <= kDropsLogged) {
        printf("[AASession] rotary %d dropped (input channel not bound)\n", delta);
    }
}

void CarInbox::postFocus(bool projected) {
    if (wake_[1] < 0) {
        printf("[AASession] video focus %s not sent (no wake pipe)\n", projected ? "PROJECTED" : "NATIVE");
        return;
    }
    {
        MutexLock lock(mutex_);
        focus_ = projected ? kFocusProjected : kFocusNative;
    }
    wake();
}

void CarInbox::postKeyframeRequest(bool newDecoder) {
    bool first;
    {
        MutexLock lock(mutex_);
        first = !keyframe_;
        keyframe_ = true;
        newDecoder_ = newDecoder_ || newDecoder;
    }
    if (first) {  // a stalled decoder loses frame after frame: one wake is enough
        wake();
    }
}

void CarInbox::postNight(bool night) {
    bool due;
    {
        MutexLock lock(mutex_);
        const int state = night ? 1 : 0;
        if (state != night_ && nightStarted_) {
            nightChanged_ = true;
        }
        night_ = state;
        due = nightChanged_;
    }
    if (due) {
        wake();
    }
}

void CarInbox::postCarGuidance(bool guiding) {
    bool changed;
    {
        MutexLock lock(mutex_);
        changed = guiding != carGuides_;
        carGuides_ = guiding;
        guidanceChanged_ = guidanceChanged_ || changed;
    }
    if (changed) {
        wake();
    }
}

void CarInbox::postCarKeptGuidance() {
    {
        MutexLock lock(mutex_);
        carKept_ = true;
    }
    wake();
}

void CarInbox::postLocation(const CarLocation& location) {
    bool started;
    {
        MutexLock lock(mutex_);
        location_.latest = location;
        started = location_.started;
    }
    if (started) {
        wake();
    }
}

void CarInbox::postCarReadings(const CarReadings& readings) {
    bool due;
    {
        MutexLock lock(mutex_);
        due = carSensors_.update(readings);
    }
    if (due) {
        wake();
    }
}

void CarInbox::postMicrophone(const uint8_t* pcm, size_t size) {
    if (!pcm || size == 0 || size > kMaxMicrophoneChunk) {
        return;
    }
    bool queued;
    {
        MutexLock lock(mutex_);
        queued = microphoneOpen_ && microphone_.size() < kMaxMicrophoneChunks;
        if (queued) {
            microphone_.push_back(std::vector<uint8_t>(pcm, pcm + size));
        }
    }
    if (queued) {
        wake();
    }
}

void CarInbox::postAudioLoss() {
    {
        MutexLock lock(mutex_);
        audioLoss_ = true;
    }
    wake();
}

void CarInbox::take(CarBatch& batch) {
    batch.touches.clear();
    batch.keys.clear();
    batch.microphone.clear();
    MutexLock lock(mutex_);
    batch.touches.swap(touches_);
    batch.keys.swap(keys_);
    batch.focus = focus_;
    focus_ = kFocusNone;
    batch.keyframe = keyframe_;
    batch.newDecoder = newDecoder_;
    keyframe_ = newDecoder_ = false;
    batch.audioLoss = audioLoss_;
    audioLoss_ = false;
    batch.nightChanged = nightChanged_ && nightStarted_;
    nightChanged_ = false;
    batch.guidanceChanged = guidanceChanged_;
    guidanceChanged_ = false;
    batch.guidanceKept = carKept_;
    carKept_ = false;
    batch.microphone.swap(microphone_);
}

std::vector<std::vector<uint8_t>> CarInbox::takeLocation(uint64_t nowMs) {
    MutexLock lock(mutex_);
    return location_.take(nowMs);
}

std::vector<std::vector<uint8_t>> CarInbox::takeCarSensors() {
    MutexLock lock(mutex_);
    return carSensors_.take();
}

uint32_t CarInbox::carSensorsGiven() {
    MutexLock lock(mutex_);
    return carSensors_.everGiven;
}

void CarInbox::deferFocus(FocusRequest focus) {
    MutexLock lock(mutex_);
    if (focus_ == kFocusNone) {
        focus_ = focus;
    }
}

FocusRequest CarInbox::takeFocus() {
    MutexLock lock(mutex_);
    const FocusRequest focus = focus_;
    focus_ = kFocusNone;
    return focus;
}

int CarInbox::nightState() {
    MutexLock lock(mutex_);
    return night_;
}

bool CarInbox::carGuides() {
    MutexLock lock(mutex_);
    return carGuides_;
}

void CarInbox::bindInput() {
    MutexLock lock(mutex_);
    inputBound_ = true;
    touches_.clear();
    keys_.clear();
}

void CarInbox::startNightMode() {
    MutexLock lock(mutex_);
    nightStarted_ = true;
    nightChanged_ = false;
}

void CarInbox::startLocation(uint32_t periodMs) {
    MutexLock lock(mutex_);
    location_.subscribe(periodMs);
}

bool CarInbox::startCarSensor(uint32_t type) {
    MutexLock lock(mutex_);
    return carSensors_.start(type);
}

void CarInbox::setMicrophoneOpen(bool open) {
    MutexLock lock(mutex_);
    microphoneOpen_ = open;
    if (!open) {
        microphone_.clear();
    }
}

void CarInbox::stopSensors() {
    MutexLock lock(mutex_);
    location_.reset();
    carSensors_.reset();
}

void CarInbox::reset() {
    MutexLock lock(mutex_);
    inputBound_ = false;
    touches_.clear();
    keys_.clear();
    keyDrops_ = rotaryDrops_ = 0;
    focus_ = kFocusNone;
    keyframe_ = newDecoder_ = false;
    audioLoss_ = false;
    nightStarted_ = nightChanged_ = false;
    // The car's guidance is kept, not its changes: they were for the last phone, a new one is told none.
    guidanceChanged_ = carKept_ = false;
    location_.reset();
    carSensors_.reset();
    microphoneOpen_ = false;
    microphone_.clear();
    emptyWake();
}

}  // namespace aa
