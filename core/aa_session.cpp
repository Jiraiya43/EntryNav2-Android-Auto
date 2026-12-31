// Copyright (c) 2026 Jiraiya43
// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The session's thread and wire: start and stop, frames in and out, the silence limit, the car input sent out.
#include "aa_session.hpp"

#include <poll.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

#include <cerrno>
#include <cstdio>
#include <cstring>
#include <ctime>

#include "aa_protocol.hpp"
#include "crash_handler.hpp"
#include "mutex_lock.hpp"

namespace aa {
namespace {

// Silence from the phone after which it is gone: a wireless phone can vanish without closing the socket, and its last
// picture would stay on screen. Measured on the clock (tests/test_session_silence): car input wakes the thread about
// 10 times a second. 5 s, so that a short Wi-Fi gap does not end the session.
const uint64_t kSilenceMs = 5000;
// A phone does not always speak by itself. Some ping every second; others stop once iDrive has the screen and no
// music plays (X3 G01 over USB: the session ended 5 s after MENU or MAP, PR #40). So after kPingAfterMs of silence,
// once TLS is up, the head unit asks with a ping of its own, then again every kPingEveryMs. The answer is data like
// any other; unanswered, the silence limit above still ends the session. Only data from the phone resets it.
const uint64_t kPingAfterMs = 2000;
const uint64_t kPingEveryMs = 1000;
// The phone's whole TLS handshake, from the connection: a version exchange and two flights, under a second even on a
// slow Wi-Fi. The head unit takes one connection at a time; a peer that keeps it busy with frames (an empty one resets
// the silence above) without ever finishing TLS would keep the phone out for good.
const uint64_t kTlsDeadlineMs = 10000;
// The longest wait on the phone's socket before the clock is read again, when nothing wakes the session thread.
const int kLookMs = 1000;
// The same while some of the phone's music waits for its ack (PlayedAcks): the car takes it at its own pace, and the
// phone sends the next message only once acked.
const int kPlayedLookMs = 10;
const unsigned kOwnPingsLogged = 5;  // then one in kOwnPingsLogEvery
const unsigned kOwnPingsLogEvery = 300;
const unsigned kFramesLoggedFirst = 40;    // per channel, then one frame in kFramesLoggedEvery
const unsigned kFramesLoggedEvery = 3000;  // the kept log lasts a drive
const unsigned kKeysLogged = 200;          // evo_knob logs every key anyway
const unsigned kMovesLogged = 40;
const unsigned kCompassLogged = 20;  // its changes
const unsigned kMicrophoneLogEvery = 250;
// Encrypted frames in a row that give nothing to read without breaking TLS: bytes of a record that never completes (a
// part lost on the way). The session ends rather than wait for the silence limit with a frozen picture. A record that
// fails its check breaks TLS at once (TlsClient::broken): the session ends at that frame.
const unsigned kUnreadableLimit = 16;
const int kTouchMove = 2;

uint64_t monotonicUs() {
    timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return static_cast<uint64_t>(now.tv_sec) * 1000000ULL + static_cast<uint64_t>(now.tv_nsec / 1000);
}

bool allowedPlainBeforeTls(uint8_t channel, uint16_t id) {
    return channel == channel::kControl &&
           (id == msg::kVersionResponse || id == msg::kTlsHandshake || id == msg::kPingRequest ||
            id == msg::kPingResponse || id == msg::kByeByeRequest);
}

void printHead(const Message& message) {
    printf("            Data: ");
    for (size_t i = 0; i < message.size() && i < 16; ++i) {
        printf("%02X ", message[i]);
    }
    printf(message.size() > 16 ? "...\n" : "\n");
}

}  // namespace

AASession::AASession()
    : socket_(-1),
      running_(false),
      thread_(0),
      lookMs_(kLookMs),
      softwareVersion_(nullptr),
      carMake_(nullptr),
      videoWindow_(kMaxUnacked),
      codedSide_(DriverPosition::kLeft),
      codedModel_(nullptr),
      vehicleId_(nullptr),
      audioPath_(nullptr),
      audioTaken_(nullptr),
      audioLeadMs_(0),
      longestSilenceMs_(0),
      forcedAcks_(0),
      goodbye_(false),
      lastReceivedMs_(0),
      connectedMs_(0),
      givenUp_(false),
      videoReady_(false),
      audioOverAa_(false),
      projected_(false),
      navigationFocus_(0),
      phoneGuides_(false),
      carYields_(false),
      unreadableInARow_(0),
      sendBroken_(false),
      mediaMessages_(0),
      microphoneChunks_(0),
      versionTaken_(false),
      rxPos_(0),
      rxEnd_(0) {
    pthread_mutex_init(&lifecycleLock_, nullptr);
    pthread_mutex_init(&socketLock_, nullptr);
    memset(mediaSessions_, 0, sizeof(mediaSessions_));
    audioMessages_[0] = audioMessages_[1] = 0;
    resetCounters();
}

AASession::~AASession() {
    stop();
    pthread_mutex_destroy(&socketLock_);
    pthread_mutex_destroy(&lifecycleLock_);
}

void AASession::setDisconnectCallback(SessionEndedCallback cb, void* user_data) {
    ended_.fn = cb;
    ended_.user = user_data;
}

void AASession::setVideoFrameCallback(VideoFrameCallback cb, void* user_data) {
    video_.fn = cb;
    video_.user = user_data;
}

void AASession::setCodecConfigCallback(CodecConfigCallback cb, void* user_data) {
    codec_.fn = cb;
    codec_.user = user_data;
}

void AASession::setVideoFocusCallback(VideoFocusCallback cb, void* user_data) {
    focus_.fn = cb;
    focus_.user = user_data;
}

void AASession::setMicRequestCallback(MicRequestCallback cb, void* user_data) {
    microphone_.fn = cb;
    microphone_.user = user_data;
}

void AASession::setVoiceSessionCallback(VoiceSessionCallback cb, void* user_data) {
    voiceSession_.fn = cb;
    voiceSession_.user = user_data;
}

void AASession::setNavStatusCallback(NavStatusCallback cb, void* user_data) {
    navigation_.fn = cb;
    navigation_.user = user_data;
}

void AASession::setMediaMetadataCallback(MediaMetadataCallback cb, void* user_data) {
    metadataCb_.fn = cb;
    metadataCb_.user = user_data;
}

void AASession::setPlaybackStateCallback(PlaybackStateCallback cb, void* user_data) {
    playbackCb_.fn = cb;
    playbackCb_.user = user_data;
}

void AASession::setClock(MonotonicClock clock, void* user_data, int lookMs) {
    clock_.fn = clock;
    clock_.user = user_data;
    lookMs_ = clock && lookMs > 0 ? lookMs : kLookMs;
}

uint64_t AASession::nowUs() const {
    return clock_.fn ? clock_.fn(clock_.user) : monotonicUs();
}

uint64_t AASession::nowMs() const {
    return clock_.fn ? clock_.fn(clock_.user) / 1000 : locationClockMs();
}

void AASession::setAudioPath(AudioPathQuery query, AudioCallback cb, void* user_data, AudioTakenQuery taken,
                             uint32_t takenLeadMs) {
    audioPath_ = query;
    audioTaken_ = taken;
    audioLeadMs_ = takenLeadMs;
    audio_.fn = cb;
    audio_.user = user_data;
}

void AASession::postAudioLoss() {
    inbox_.postAudioLoss();
}

void AASession::postTouchEvent(const TouchEventOut& ev) {
    inbox_.postTouch(ev);
}

void AASession::postKeyEvent(uint32_t keycode, bool down) {
    inbox_.postKey(keycode, down);
}

void AASession::postRelativeEvent(uint32_t keycode, int delta) {
    inbox_.postRotary(keycode, delta);
}

void AASession::postVideoFocus(bool projected) {
    inbox_.postFocus(projected);
}

void AASession::postKeyframeRequest(bool newDecoder) {
    inbox_.postKeyframeRequest(newDecoder);
}

void AASession::postNightMode(bool night) {
    inbox_.postNight(night);
}

void AASession::postCarGuidance(bool guiding) {
    inbox_.postCarGuidance(guiding);
}

void AASession::postCarKeptGuidance() {
    inbox_.postCarKeptGuidance();
}

void AASession::postCarLocation(const CarLocation& location) {
    inbox_.postLocation(location);
}

void AASession::postCarReadings(const CarReadings& readings) {
    inbox_.postCarReadings(readings);
}

void AASession::postMicData(const uint8_t* pcm, size_t len) {
    inbox_.postMicrophone(pcm, len);
}

// ---- lifecycle ----------------------------------------------------------------------------------------------------

bool AASession::running() const {
    MutexLock lock(socketLock_);
    return running_;
}

void AASession::setRunning(bool on) {
    MutexLock lock(socketLock_);
    running_ = on;
}

bool AASession::clearRunning() {
    MutexLock lock(socketLock_);
    const bool was = running_;
    running_ = false;
    return was;
}

void AASession::interrupt() {
    MutexLock lock(socketLock_);
    if (socket_ >= 0) {
        shutdown(socket_, SHUT_RDWR);  // a recv() or send() blocked in the session thread returns
    }
}

void AASession::closeSocket() {
    int fd;
    {
        MutexLock lock(socketLock_);
        fd = socket_;
        socket_ = -1;
    }
    if (fd >= 0) {
        shutdown(fd, SHUT_RDWR);
        close(fd);
    }
}

void AASession::resetCounters() {
    keysLogged_ = movesLogged_ = navigationLogged_ = compassLogged_ = pings_ = pingsAsked_ = pingAnswers_ = 0;
    playbackState_ = kNoField;
    metadata_ = MediaMetadata();
    metadataRead_ = metadataRefused_ = false;
    trackJump_.reset();
    trackJumpsLogged_ = 0;
    memset(framesSeen_, 0, sizeof(framesSeen_));
    plainAfterTls_ = refusedBeforeTls_ = plainKindCount_ = 0;
    plainKindsFull_ = false;
}

bool AASession::start(int client_fd) {
    MutexLock lifecycle(lifecycleLock_);
    // A session still there (the phone came back before its silence was noticed, or one that ended and was never
    // joined): wake it and join it. Clearing the flag first keeps its thread from running the ended callback; it runs
    // here, for a session that was still running only.
    const bool wasRunning = clearRunning();
    interrupt();
    if (thread_) {
        pthread_join(thread_, nullptr);
        thread_ = 0;
    }
    closeSocket();
    if (wasRunning && ended_.fn) {
        ended_.fn(ended_.user);
    }

    {
        MutexLock lock(socketLock_);
        socket_ = client_fd;
        // A send to a vanished phone must not hold the session thread for minutes: it also watches the silence.
        timeval sendLimit;
        sendLimit.tv_sec = kSilenceMs / 1000;
        sendLimit.tv_usec = 0;
        setsockopt(client_fd, SOL_SOCKET, SO_SNDTIMEO, &sendLimit, sizeof(sendLimit));
    }
    assembler_.clear();
    assembler_.setMaxPending(frame::kMaxPreTlsPending);
    // The previous phone's TLS is no use to this one, and while it stayed established nothing waited for this
    // phone's handshake (kTlsDeadlineMs), and a silent phone could get pings sealed with it.
    tls_.reset();
    inbox_.reset();
    videoReady_ = false;
    audioOverAa_ = false;
    projected_ = false;
    navigationFocus_ = 0;
    phoneGuides_ = false;
    carYields_ = false;
    keyframe_.reset();
    playedAcks_.reset();
    unreadableInARow_ = 0;
    sendBroken_ = false;
    microphoneChunks_ = 0;
    mediaMessages_ = 0;
    memset(mediaSessions_, 0, sizeof(mediaSessions_));
    audioMessages_[0] = audioMessages_[1] = 0;
    lastReceivedMs_ = 0;  // the previous thread is joined
    givenUp_ = false;
    versionTaken_ = false;
    rxBuf_.resize(kRxBufferSize);
    rxPos_ = rxEnd_ = 0;
    txRecords_.clear();
    txFrame_.clear();
    longestSilenceMs_.store(0);
    forcedAcks_.store(0);
    goodbye_.store(false);  // after the ended callback of a session replaced above
    resetCounters();
    setRunning(true);
    if (pthread_create(&thread_, nullptr, &AASession::threadMain, this) != 0) {
        perror("[AASession] Failed to spawn session thread");
        setRunning(false);
        closeSocket();
        thread_ = 0;
        return false;
    }
    return true;
}

void AASession::stop() {
    MutexLock lifecycle(lifecycleLock_);
    setRunning(false);
    interrupt();
    // Joined even when the session ended by itself, or its thread's resources would leak.
    if (thread_) {
        pthread_join(thread_, nullptr);
        thread_ = 0;
    }
    closeSocket();
}

void* AASession::threadMain(void* self) {
    static_cast<AASession*>(self)->run();
    return nullptr;
}

void AASession::run() {
    connectedMs_ = nowMs();
    printf("[AASession] Protocol thread active on fd %d.\n", socket_);
    printf("[AASession] Sending VersionRequest (v%u.%u)...\n", kVersionMajor, kVersionMinor);
    if (!sendPlain(channel::kControl, message::versionRequest())) {
        printf("[AASession] Error: Failed to send VersionRequest.\n");
        finish();
        TlsClient::cleanupThread();
        return;
    }
    Message wire, plain, message;
    const size_t kMaxRetainedMessage = 1u << 20;
    while (running()) {
        uint8_t channel = 0;
        const Received received = receive(channel, wire, plain, message);
        const bool keepRunning = received != kMessage || dispatch(channel, message);
        // A large fragmented message may be valid, but need not occupy memory for the rest of the connection.
        if (message.capacity() > kMaxRetainedMessage) {
            Message().swap(message);
        }
        if (received == kLost || !keepRunning || sendBroken_) {
            break;
        }
        if (givenUp_) {
            printf("[AASession] The car gave the session up.\n");
            break;
        }
    }
    if (refusedBeforeTls_ > 0) {
        printf("[AASession] %u message(s) in clear before TLS refused in this session\n", refusedBeforeTls_);
    }
    if (plainAfterTls_ > 0) {
        printf("[AASession] %u message(s) other than pings came in clear after TLS in this session\n", plainAfterTls_);
    }
    printf("[AASession] Session loop terminated.\n");
    g_trail.stage = kTrailIdle;
    finish();
    TlsClient::cleanupThread();
}

void AASession::finish() {
    inbox_.stopSensors();
    // This thread alone closes the socket, whether the session ended by itself or stop() asked; the ended callback
    // runs only in the first case.
    const bool endedByItself = clearRunning();
    closeSocket();
    if (endedByItself && ended_.fn) {
        ended_.fn(ended_.user);
    }
}

// ---- the wire -----------------------------------------------------------------------------------------------------

bool AASession::receiveExactly(uint8_t* to, size_t size) {
    size_t got = 0;
    uint64_t lastDataMs = nowMs();
    uint64_t lastPingMs = 0;  // our last ping in this silence, 0: none yet
    unsigned unanswered = 0;  // our pings sent in this silence
    const int wakeFd = inbox_.wakeFd();
    // The car input and our pings are sent from this loop: a send that fails there ends it too.
    while (got < size && running() && !sendBroken_) {
        // Checked at every turn, data or not: bytes that trickle in keep the silence from ever counting.
        if (!tls_.established() && nowMs() - connectedMs_ >= kTlsDeadlineMs) {
            printf("[AASession] TLS still not established %u s after the connection: session ends.\n",
                   static_cast<unsigned>(kTlsDeadlineMs / 1000));
            return false;
        }
        // Car input (touches, rotary, mic, focus) preempts buffered frames so it never waits behind a Wi-Fi burst.
        if (inbox_.hasPending()) {
            inbox_.emptyWake();
            sendCarInput();
            if (!running() || sendBroken_) {
                return false;
            }
        }
        if (!sendPlayedAcks()) {
            return false;
        }
        if (rxPos_ < rxEnd_) {
            const size_t avail = rxEnd_ - rxPos_;
            const size_t take = (size - got) < avail ? (size - got) : avail;
            memcpy(to + got, &rxBuf_[rxPos_], take);
            rxPos_ += take;
            got += take;
            continue;
        }
        const int fd = socket_;
        if (fd < 0) {
            return false;
        }
        struct pollfd fds[2];
        fds[0].fd = fd;
        fds[0].events = POLLIN;
        fds[0].revents = 0;
        nfds_t nfds = 1;
        if (wakeFd >= 0) {
            fds[1].fd = wakeFd;
            fds[1].events = POLLIN;
            fds[1].revents = 0;
            nfds = 2;
        }
        const int ready = poll(fds, nfds, playedAcks_.empty() || lookMs_ < kPlayedLookMs ? lookMs_ : kPlayedLookMs);
        if (ready < 0) {
            if (errno == EINTR) {
                continue;
            }
            return false;
        }
        if (ready > 0 && nfds == 2 && (fds[1].revents & POLLIN)) {
            inbox_.emptyWake();
            sendCarInput();
            if (!running() || sendBroken_) {
                return false;
            }
        }
        if (ready == 0 || !(fds[0].revents & (POLLIN | POLLERR | POLLHUP | POLLNVAL))) {
            // Silence is measured on the clock: car input wakes this loop far more often than once a second.
            const uint64_t now = nowMs();
            const uint64_t silentMs = now - lastDataMs;
            if (silentMs >= kSilenceMs) {
                printf(
                    "[AASession] No data from phone for %u s (%u pings of ours unanswered): treating session as "
                    "dead.\n",
                    static_cast<unsigned>(silentMs / 1000), unanswered);
                return false;
            }
            if (silentMs >= kPingAfterMs && (!lastPingMs || now - lastPingMs >= kPingEveryMs) && askPhone(silentMs)) {
                lastPingMs = now;
                ++unanswered;
            }
            continue;
        }
        const bool direct = (size - got) >= rxBuf_.size();
        const ssize_t n = direct ? recv(fd, to + got, size - got, 0) : recv(fd, &rxBuf_[0], rxBuf_.size(), 0);
        if (n < 0 && errno == EINTR) {
            continue;
        }
        if (n <= 0) {
            return false;
        }
        lastDataMs = nowMs();
        if (lastReceivedMs_ && lastDataMs - lastReceivedMs_ > longestSilenceMs_.load()) {
            longestSilenceMs_.store(static_cast<uint32_t>(lastDataMs - lastReceivedMs_));
        }
        lastReceivedMs_ = lastDataMs;
        if (direct) {
            got += static_cast<size_t>(n);
        } else {
            rxPos_ = 0;
            rxEnd_ = static_cast<size_t>(n);
        }
    }
    return got == size;
}

// A frame that did not go out whole breaks the stream for good: the phone reads the next frame as the rest of this one,
// and a sealed frame moved the TLS sequence on even when none of it left. Most callers cannot do anything about a
// failure, so the first one ends the session here, as lost rather than a goodbye (the service then calls the phone
// back), and nothing more is sent. Seen with a Wi-Fi link that stalls past the send limit set in start(). Every send
// runs on the session thread (car input is queued, then sent from its loop), so the flag needs no lock, and the
// socket is closed by finish() as for any other end.
bool AASession::sendExactly(const uint8_t* data, size_t size) {
    if (sendBroken_) {
        return false;
    }
    size_t sent = 0;
    while (sent < size && running()) {
        const int fd = socket_;
        if (fd < 0) {
            return false;
        }
        const ssize_t n = send(fd, data + sent, size - sent, MSG_NOSIGNAL);
        if (n < 0 && errno == EINTR) {
            continue;
        }
        if (n <= 0) {
            const int error = n < 0 ? errno : 0;
            sendBroken_ = true;
            if (running()) {  // not stop() or start() shutting the socket down
                printf(
                    "[AASession] Send to the phone failed after %u of %u bytes (%s): the stream is broken, session "
                    "ends.\n",
                    static_cast<unsigned>(sent), static_cast<unsigned>(size),
                    error == EAGAIN || error == EWOULDBLOCK ? "timed out"
                    : error                                 ? strerror(error)
                                                            : "nothing sent");
            }
            return false;
        }
        sent += static_cast<size_t>(n);
    }
    return sent == size;
}

bool AASession::sendFrame(uint8_t channel, uint8_t flags, const uint8_t* payload, size_t size) {
    const bool ok = encodeFrame(channel, flags, payload, size, txFrame_) && sendExactly(&txFrame_[0], txFrame_.size());
    if (txFrame_.capacity() > kMaxRetainedTx) {
        std::vector<uint8_t>().swap(txFrame_);
    }
    return ok;
}

bool AASession::sendPlain(uint8_t channel, const Message& message) {
    return sendFrame(channel, frame::kPlain, &message[0], message.size());
}

bool AASession::sendSealed(uint8_t channel, const Message& message, uint8_t flags) {
    if (!tls_.seal(&message[0], message.size(), txRecords_)) {
        return false;
    }
    const bool ok = sendFrame(channel, flags, &txRecords_[0], txRecords_.size());
    if (txRecords_.capacity() > kMaxRetainedTx) {
        std::vector<uint8_t>().swap(txRecords_);
    }
    if (!ok) {
        // tls_.seal() already moved the TLS sequence on: the wire can no longer match the engine.
        sendBroken_ = true;
        return false;
    }
    return true;
}

// The phone's music acked as the car plays it (sound through Android Auto, core/played_acks.hpp): what came within the
// lead of what the output took, and what waited a second. The acks carry the stream's session id, like those sent as
// messages come.
bool AASession::sendPlayedAcks() {
    if (playedAcks_.empty()) {
        return true;
    }
    uint32_t given = 0, taken = 0, perSecond = 0;
    const bool counted = audioTaken_ && audioTaken_(channel::kMediaAudio, &given, &taken, &perSecond, audio_.user);
    const unsigned forcedBefore = playedAcks_.forced();
    unsigned due =
        counted ? playedAcks_.due(taken, PlayedAcks::leadBytes(perSecond, audioLeadMs_), static_cast<uint32_t>(nowMs()))
                : playedAcks_.flush();
    forcedAcks_ += playedAcks_.forced() - forcedBefore;
    while (due-- > 0) {
        if (!sendSealed(channel::kMediaAudio, message::mediaAck(mediaSessions_[channel::kMediaAudio]))) {
            return false;
        }
    }
    return true;
}

void AASession::flushPlayedAcks() {
    unsigned due = playedAcks_.flush();
    while (due-- > 0 && sendSealed(channel::kMediaAudio, message::mediaAck(mediaSessions_[channel::kMediaAudio]))) {
    }
}

// Encrypted, as the phone sends its own. False before the TLS handshake ended: nothing can be sealed yet, and the
// phone is busy with it anyway. A ping that could not be sealed counts as asked: the silence limit decides. One that
// could not be sent ends the session, as any failed send does.
bool AASession::askPhone(uint64_t silentMs) {
    if (!tls_.established()) {
        return false;
    }
    const bool sent = sendSealed(channel::kControl, message::pingRequest(nowUs()));
    ++pingsAsked_;
    if (!sent || pingsAsked_ <= kOwnPingsLogged || pingsAsked_ % kOwnPingsLogEvery == 0) {
        printf("[AASession] phone silent for %u ms: PingRequest %u of ours %s\n", static_cast<unsigned>(silentMs),
               pingsAsked_, sent ? "sent" : "SEND FAILED");
    }
    return true;
}

AASession::Received AASession::receive(uint8_t& channel, Message& wire, Message& plain, Message& message) {
    uint8_t raw[frame::kHeaderSize];
    // After a failed send, which logged its own line, the reads below end quietly.
    if (!receiveExactly(raw, sizeof(raw))) {
        if (running() && !sendBroken_) {
            printf("[AASession] Phone closed socket or read error.\n");
        }
        return kLost;
    }
    FrameHeader header = decodeFrameHeader(raw);
    channel = header.channel;
    g_trail.stage = kTrailFrame;
    g_trail.channel = channel;
    const unsigned seen = framesSeen_[channel]++;
    const bool logged = seen < kFramesLoggedFirst || seen % kFramesLoggedEvery == 0;
    if (header.announcesSize()) {
        uint8_t total[frame::kTotalSizeSize];
        if (!receiveExactly(total, sizeof(total))) {
            if (!sendBroken_) {
                printf("[AASession] Failed to read extended total_size header.\n");
            }
            return kLost;
        }
        header.totalSize = decodeTotalSize(total);
        if (logged) {
            printf("[AASession] Frame RX (EXTENDED FIRST): Ch=%u, Flags=0x%02X, Len=%u, Total=%u\n", channel,
                   header.flags, header.length, header.totalSize);
        }
    } else if (logged) {
        printf("[AASession] Frame RX: Ch=%u, Flags=0x%02X, Len=%u\n", channel, header.flags, header.length);
    }
    if (header.length == 0) {
        return kNothing;
    }
    wire.resize(header.length);
    if (!receiveExactly(wire.data(), wire.size())) {
        if (!sendBroken_) {
            printf("[AASession] Failed to read payload bytes (%u bytes).\n", header.length);
        }
        return kLost;
    }
    g_trail.stage = kTrailDecrypt;
    const bool encrypted = header.encrypted();
    if (encrypted) {
        const bool opened = tls_.open(wire.data(), wire.size(), plain);
        if (tls_.broken()) {
            // No later frame can decrypt, and nothing more can be sealed: no ack, no ping, the session ends. Also when
            // the frame gave a message first: its next record failed its check, or was the phone's close_notify.
            printf("[AASession] Encrypted frame on channel %u (%u bytes) broke TLS: session ends.\n", channel,
                   header.length);
            return kLost;
        }
        if (!opened) {
            printf("[AASession] Failed to decrypt encrypted frame (%u bytes).\n", header.length);
            assembler_.lose(header);
            ackDropped(header);
            if (++unreadableInARow_ >= kUnreadableLimit) {
                printf(
                    "[AASession] %u encrypted frames in a row did not decrypt: the stream is broken, session ends.\n",
                    unreadableInARow_);
                return kLost;
            }
            return kNothing;
        }
        unreadableInARow_ = 0;
    }
    const MessageAssembler::Outcome outcome = assembler_.add(header, encrypted ? plain : wire, message);
    switch (outcome) {
        case MessageAssembler::kComplete:
        case MessageAssembler::kPending:
        case MessageAssembler::kRestOfLost:  // the rest of a message dropped and logged before
            break;
        case MessageAssembler::kOverflow:
            printf("[AASession] Reassembly overflow on channel %u: dropping its message.\n", channel);
            break;
        case MessageAssembler::kNoFirst:
            printf("[AASession] Continuation fragment on channel %u with no FIRST: dropping its message\n", channel);
            break;
        case MessageAssembler::kShortOfSize:
            printf("[AASession] channel %u reassembled %u wire bytes, phone announced %u: dropping\n", channel,
                   assembler_.receivedBytes(), assembler_.announcedBytes());
            break;
        case MessageAssembler::kMixed:
            printf("[AASession] fragment on channel %u %s, unlike its FIRST: dropping its message\n", channel,
                   encrypted ? "encrypted" : "in clear");
            break;
    }
    if (outcome != MessageAssembler::kComplete) {
        if (outcome != MessageAssembler::kPending) {
            ackDropped(header);
        }
        return kNothing;
    }
    if (message.size() < kMessageIdSize) {
        // Not even an id: read as id 0 it was media data, acked even on the control channel. No phone sends one.
        if (logged) {
            printf("[AASession] message of %u byte(s) on channel %u, shorter than its id: dropped\n",
                   static_cast<unsigned>(message.size()), channel);
        }
        return kNothing;
    }
    // The phone's navigation carries street names, which say where the driver is: its bytes are never logged.
    if (logged && channel != channel::kNavigation) {
        printHead(message);
    }
    if (!tls_.established()) {
        if (!allowedPlainBeforeTls(channel, messageId(message))) {
            notePlain(channel, message, true);
            return kNothing;
        }
    } else if (!encrypted && versionTaken_) {
        notePlain(channel, message, false);  // logged; handled as before until car logs say what phones send
    }
    return kMessage;
}

// Before TLS only the control handshake (and pings, ByeBye) may come in clear: anything else is refused. Once TLS is
// up a phone encrypts what it sends; only its pings may come in clear (the fake phone of the tests pings in clear;
// what real phones do is not known). Anything else in clear is still handled as before, only logged: car logs will
// tell whether real phones ever send any before such messages are refused. Each kind logged once (channel and id).
void AASession::notePlain(uint8_t channel, const Message& message, bool beforeTls) {
    const uint16_t id = messageId(message);
    if (!beforeTls && channel == channel::kControl && (id == msg::kPingRequest || id == msg::kPingResponse)) {
        return;
    }
    ++(beforeTls ? refusedBeforeTls_ : plainAfterTls_);
    const uint32_t kind = (beforeTls ? 0x1000000u : 0u) | (static_cast<uint32_t>(channel) << 16) | id;
    for (unsigned i = 0; i < plainKindCount_; ++i) {
        if (plainKinds_[i] == kind) {
            return;
        }
    }
    if (plainKindCount_ == kPlainKindsLogged) {
        if (!plainKindsFull_) {
            plainKindsFull_ = true;
            printf("[AASession] more kinds of messages came in clear: no longer logged one by one\n");
        }
        return;
    }
    plainKinds_[plainKindCount_++] = kind;
    printf("[AASession] channel %u message 0x%04X (%u bytes) %s\n", channel, id, static_cast<unsigned>(message.size()),
           beforeTls ? "in clear before TLS: refused" : "came in clear after TLS: handled as before");
}

// ---- car input ----------------------------------------------------------------------------------------------------

void AASession::sendCarFocus(FocusRequest focus) {
    const bool projected = focus == kFocusProjected;
    const bool sent = sendVideoFocus(projected, true);
    printf("[AASession] video focus -> phone: %s (unrequested) %s\n",
           projected ? "FOCUSED/projected" : "UNFOCUSED/native", sent ? "sent" : "SEND FAILED");
}

// Everything the car posted since the last turn, in a fixed order: location, the car's other readings, microphone,
// night mode, video focus, navigation focus, keys, touches.
void AASession::sendCarInput() {
    CarBatch batch;
    inbox_.take(batch);
    if (!sendLocation()) {
        printf("[AASession] location -> phone: SEND FAILED\n");
    }
    if (!sendCarSensors()) {
        printf("[AASession] car readings -> phone: SEND FAILED\n");
    }
    for (size_t i = 0; i < batch.microphone.size(); ++i) {
        if (!sendSealed(channel::kMicrophone, message::micData(nowUs(), batch.microphone[i]))) {
            printf("[AASession] mic -> phone: SEND FAILED\n");
            break;
        }
        if ((microphoneChunks_++ % kMicrophoneLogEvery) == 0) {
            printf("[AASession] mic -> phone: %u chunks sent (%u bytes each)\n", microphoneChunks_,
                   static_cast<unsigned>(batch.microphone[i].size()));
        }
    }
    if (batch.nightChanged && !sendSensorEvent(sensor::kNightMode)) {
        printf("[AASession] NIGHT_MODE event: SEND FAILED\n");
    }
    if (batch.focus != kFocusNone && !videoReady_) {
        // Before the phone set the video up, a focus would mean nothing to it; onSetup() flushes it once ready.
        inbox_.deferFocus(batch.focus);
    } else if (batch.focus != kFocusNone) {
        sendCarFocus(batch.focus);
    }
    if (batch.guidanceChanged) {
        onCarGuidance();
    }
    if (batch.guidanceKept) {
        onCarKeptGuidance();
    }
    if (batch.keyframe) {
        askKeyframe(batch.newDecoder);
    }
    if (batch.audioLoss && audioOverAa_) {
        sendSealed(channel::kControl, message::audioFocusLoss());  // a failed send ends the session (sendExactly)
    }
    for (size_t i = 0; i < batch.keys.size(); ++i) {
        const CarKey& key = batch.keys[i];
        const Message event = key.rotary ? message::rotaryEvent(nowUs(), key.keycode, key.delta)
                                         : message::keyEvent(nowUs(), key.keycode, key.down);
        const bool sent = sendSealed(channel::kInput, event);
        if (!sent || keysLogged_++ < kKeysLogged) {
            if (key.rotary) {
                printf("[AASession] rotary -> phone: key=%u delta=%d (%s)\n", key.keycode, key.delta,
                       sent ? "sent" : "SEND FAILED");
            } else {
                printf("[AASession] key -> phone: key=%u %s (%s)\n", key.keycode, key.down ? "down" : "up",
                       sent ? "sent" : "SEND FAILED");
            }
        }
        if (!sent) {
            return;
        }
        if (!key.rotary) {
            trackJump_.key(key.keycode, key.down, nowMs());
        }
    }
    for (size_t i = 0; i < batch.touches.size(); ++i) {
        const TouchEventOut& touch = batch.touches[i];
        const bool sent = sendSealed(channel::kInput, message::touchEvent(nowUs(), touch));
        if (touch.action != kTouchMove || movesLogged_ < kMovesLogged) {
            if (touch.action == kTouchMove) {
                ++movesLogged_;
            }
            printf("[AASession] touch -> phone: action=%d idx=%d n=%d first=(%d,%d) (%s)\n", touch.action, touch.index,
                   touch.n, touch.n ? touch.p[0].x : -1, touch.n ? touch.p[0].y : -1, sent ? "sent" : "SEND FAILED");
        }
        if (!sent) {
            break;
        }
    }
}

bool AASession::sendLocation() {
    const std::vector<std::vector<uint8_t>> messages = inbox_.takeLocation(nowMs());
    for (size_t i = 0; i < messages.size(); ++i) {
        if (!sendSealed(channel::kSensors, messages[i])) {
            return false;
        }
        if (messageId(messages[i]) == msg::kSensorError) {
            printf("[AASession] car position %s\n", messages[i].back() == 1 ? "back" : "unavailable or stale");
        }
    }
    return true;
}

// The compass goes and comes back at each start from a stop (no course yet): its changes are logged, a few only.
bool AASession::sendCarSensors() {
    const std::vector<std::vector<uint8_t>> messages = inbox_.takeCarSensors();
    for (size_t i = 0; i < messages.size(); ++i) {
        if (!sendSealed(channel::kSensors, messages[i])) {
            return false;
        }
        const bool back = messages[i] == sensorState(sensor::kCompass, true);
        if ((back || messages[i] == sensorState(sensor::kCompass, false)) && compassLogged_ < kCompassLogged) {
            ++compassLogged_;
            printf("[AASession] car heading (compass) %s\n",
                   back ? "back" : "unavailable: no fix, or no course driving forward since the car last moved");
        }
    }
    return true;
}

// Sensors with a source: the car's location, its other readings, its day or night, and a driving status that never
// restricts.
bool AASession::sendSensorEvent(uint32_t type) {
    if (type == sensor::kLocation) {
        return sendLocation();
    }
    if (carSensorIndex(type) < kCarSensorCount) {
        return sendCarSensors();
    }
    if (type == sensor::kNightMode) {
        const int state = inbox_.nightState();
        const bool night = state > 0;
        printf("[AASession] >>> Sensor NIGHT_MODE event (is_night=%u, %s)\n", night ? 1 : 0,
               state < 0 ? "car state unknown yet: day" : "car day/night");
        return sendSealed(channel::kSensors, message::nightModeEvent(night));
    }
    if (type == sensor::kDrivingStatus) {
        printf("[AASession] >>> Sensor DRIVING_STATUS event (status=%u)\n", sensor::kDrivingUnrestricted);
        return sendSealed(channel::kSensors, message::drivingStatusEvent(sensor::kDrivingUnrestricted));
    }
    return true;  // no source: the start response alone
}

bool AASession::sendVideoFocus(bool projected, bool unrequested) {
    const bool sent = sendSealed(channel::kVideo, message::videoFocusIndication(projected, unrequested));
    if (sent) {
        projected_ = projected;
        printf("[AASession] >>> Sent VideoFocusIndication (%s%s) on Channel %u!\n", projected ? "FOCUSED" : "UNFOCUSED",
               unrequested ? ", unrequested" : "", channel::kVideo);
    }
    return sent;
}

bool AASession::sendNavigationFocus(bool projected) {
    const bool sent = sendSealed(channel::kControl, message::navigationFocus(projected));
    if (sent) {
        navigationFocus_ = projected ? focus::kNavigationProjected : focus::kNavigationNative;
    }
    return sent;
}

// One guidance at a time, as iDrive keeps it with CarPlay: it tells the iPhone when its own navigation starts or stops
// guiding. A phone given the navigation focus in this session is told NATIVE at once, unrequested; the end sends
// nothing, the phone's next request gets PROJECTED. One line when the phone's focus changes for it, none otherwise.
// Any change ends a stop asked for the phone's guidance: the car's stopped, or one that started since is the user's.
void AASession::onCarGuidance() {
    const bool guides = inbox_.carGuides();
    carYields_ = false;
    const uint32_t held = guides ? focus::kNavigationProjected : focus::kNavigationNative;
    if (navigationFocus_ != held) {
        return;
    }
    const bool sent = !guides || sendNavigationFocus(false);
    printf("[AASession] the car's navigation %s: navigation focus %s\n", guides ? "guides" : "stopped guiding",
           !guides ? "PROJECTED again at the phone's next request"
           : sent  ? "NATIVE, told to the phone unrequested"
                   : "NATIVE, SEND FAILED");
}

// The car kept its guidance through the stops: one guidance at a time as before, the phone told NATIVE once if it holds
// the focus. Not asked again before the phone's next start. A yield lasts only while the car guides: any change of its
// guidance ends it first (sendCarInput takes the change before this).
void AASession::onCarKeptGuidance() {
    if (!carYields_) {
        return;
    }
    carYields_ = false;
    if (navigationFocus_ != focus::kNavigationProjected) {
        return;
    }
    const bool sent = sendNavigationFocus(false);
    printf("[AASession] the car's navigation kept guiding: navigation focus %s\n",
           sent ? "NATIVE, told to the phone unrequested" : "NATIVE, SEND FAILED");
}

// As iDrive stops its own guidance when the iPhone takes turn-by-turn (HmiMain3D CHmiCarPlayService::onModesChanged):
// a start of the phone's guidance while the car's navigation guides asks the car, once per start. Rerouting is no
// start; the end of the phone's guidance (its state inactive, or its focus given back) makes the next one a start.
bool AASession::onPhoneGuidance(bool guides) {
    if (guides == phoneGuides_) {
        return false;
    }
    phoneGuides_ = guides;
    carYields_ = guides && inbox_.carGuides() && carStop_.fn && carStop_.fn(carStop_.user);
    return carYields_;
}

// A lost frame leaves the picture broken until the phone's next keyframe: the focus is taken away and given back at
// once, which restarts the phone's encoder with one (keyframe_request.hpp). Only while the picture is projected.
void AASession::askKeyframe(bool newDecoder) {
    if (!videoReady_ || !projected_ || !keyframe_.allow(nowMs(), newDecoder)) {
        return;
    }
    const bool sent = sendVideoFocus(false, true) && sendVideoFocus(true, true);
    printf("[AASession] %s: keyframe asked of the phone (focus off and on) %s\n",
           newDecoder ? "new video decoder" : "video frame lost", sent ? "sent" : "SEND FAILED");
}

}  // namespace aa
