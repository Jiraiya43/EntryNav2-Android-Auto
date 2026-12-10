// Copyright (c) 2026 Jiraiya43
// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The phone's track details (core/media_metadata.hpp) and the Status that carries them to iDrive as CARPLAY's
// (platform/audio_file_info.hpp): fields 1 to 3 read as strings, cut before a character, the rest skipped, a wrong
// type or a cut message refused; the Status byte by byte as CARPLAY writes it, UTF-16 big-endian with its 0x00 and
// 0x0000, 60 code units at most, a surrogate pair never split, what is not UTF-8 replaced. The music's jumps just after
// a key sent to the phone (core/track_jump.hpp).
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include <string>
#include <vector>

#include "audio_file_info.hpp"
#include "media_metadata.hpp"
#include "pb.hpp"
#include "track_jump.hpp"

#define CHECK(c)                                                 \
    do {                                                         \
        if (!(c)) {                                              \
            fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #c); \
            _exit(1);                                            \
        }                                                        \
    } while (0)

namespace {

namespace C = evo::carplay;
typedef std::vector<uint8_t> Bytes;

Bytes metadata(const char* title, const char* artist, const char* album) {
    Bytes b;
    if (title) {
        aa::pb::appendString(b, 1, title);
    }
    aa::pb::appendUint(b, 6, 215);  // the duration, skipped
    if (artist) {
        aa::pb::appendString(b, 2, artist);
    }
    const uint8_t art[3] = {0x89, 0x50, 0x4e};
    aa::pb::appendBytes(b, 4, art, sizeof(art));  // the album art, skipped
    if (album) {
        aa::pb::appendString(b, 3, album);
    }
    return b;
}

void decode() {
    aa::MediaMetadata m;
    Bytes b = metadata("Title", "Artist", "Album");
    CHECK(aa::decodeMediaMetadata(b.data(), b.size(), m) && m.title == "Title" && m.artist == "Artist" &&
          m.album == "Album");
    b = metadata(nullptr, "Artist", nullptr);
    CHECK(aa::decodeMediaMetadata(b.data(), b.size(), m) && m.title.empty() && m.artist == "Artist" && m.album.empty());
    // None of the three, a varint where a string goes, a cut message: refused, the last details kept.
    b = metadata(nullptr, nullptr, nullptr);
    CHECK(!aa::decodeMediaMetadata(b.data(), b.size(), m) && m.artist == "Artist");
    Bytes wrong;
    aa::pb::appendUint(wrong, 1, 2);
    CHECK(!aa::decodeMediaMetadata(wrong.data(), wrong.size(), m) && m.artist == "Artist");
    b = metadata("Title", "Artist", "Album");
    CHECK(!aa::decodeMediaMetadata(b.data(), b.size() - 2, m) && m.title.empty());
    CHECK(!aa::decodeMediaMetadata(nullptr, 0, m));
    // A long text: 256 bytes at most, never half a character.
    std::string longText(255, 'a');
    longText += "\xc3\xa9\xc3\xa9";  // two 2-byte characters across the limit
    b.clear();
    aa::pb::appendString(b, 1, longText);
    CHECK(aa::decodeMediaMetadata(b.data(), b.size(), m) && m.title.size() == 255 && m.title == std::string(255, 'a'));
    longText = std::string(254, 'a') + "\xc3\xa9\xc3\xa9";
    b.clear();
    aa::pb::appendString(b, 1, longText);
    CHECK(aa::decodeMediaMetadata(b.data(), b.size(), m) && m.title.size() == 256 &&
          m.title.compare(254, 2, "\xc3\xa9") == 0);
    aa::MediaMetadata x, y;
    x.title = "a";
    CHECK(x != y && !(x == y));
    y.title = "a";
    CHECK(x == y);
    puts(
        "PASS track details: title, artist and album read, the rest skipped, cut before a character, bad ones refused");
}

aa::MediaMetadata titled(const char* title) {
    aa::MediaMetadata m;
    m.title = title;
    m.artist = "Artist";
    return m;
}

// The phone's music jumping just after a key sent to it (core/track_jump.hpp, #298): the controller's centre push sent
// as key 23, then the phone back to the track before, or back to its track's start; told once per sign and press,
// with the key, how long after its press and whether its release went; nothing later than 3 s, nothing at the first
// details or position of a session, nothing for the playing position moving on.
void jumps() {
    const uint32_t kCenter = 23;
    aa::TrackJumpWatch w;
    aa::TrackJump j = aa::TrackJump();
    // A session's first details and position: no jump, a key pressed or not.
    w.key(kCenter, true, 1000);
    CHECK(!w.track(titled("T1"), 1010, j) && !w.position(95, 1020, j));
    w.key(kCenter, false, 1140);
    CHECK(!w.track(titled("T2"), 9000, j));  // later than 3 s after the press: not told
    CHECK(!w.position(96, 9010, j) && !w.position(97, 10010, j));
    // #298 as it was reported: the centre push, then the phone back to the track before.
    w.key(kCenter, true, 20000);
    w.key(kCenter, false, 20140);
    CHECK(w.track(titled("T1"), 20380, j));
    CHECK(j.trackChanged && j.toTrackBefore && j.keycode == kCenter && j.afterPressMs == 380 && j.heldMs == 140);
    CHECK(w.position(0, 20400, j) && !j.trackChanged && j.fromS == 97 && j.toS == 0 && j.afterPressMs == 400);
    // Each sign once per press.
    CHECK(!w.track(titled("T3"), 20500, j) && !w.position(1, 21400, j));
    CHECK(!w.position(30, 21500, j) && !w.position(0, 21600, j));
    // The next press: another track, while the key is still down.
    w.key(kCenter, true, 30000);
    CHECK(w.track(titled("T4"), 30050, j) && j.trackChanged && !j.toTrackBefore && j.heldMs == -1);
    // Back in the same track, from 40 s: told; a second of jitter or less than 3 s back is not.
    CHECK(!w.position(40, 30100, j));
    w.key(66, true, 31000);
    CHECK(!w.position(39, 31100, j) && !w.position(37, 31200, j));
    CHECK(w.position(30, 31300, j) && j.fromS == 37 && j.toS == 30 && j.keycode == 66 && j.heldMs == -1);
    // A release of another key does not end this press; its own does.
    w.key(kCenter, false, 31400);
    w.key(66, false, 31500);
    CHECK(w.track(titled("T5"), 31600, j) && j.heldMs == 500 && j.afterPressMs == 600);
    // A new session forgets the details, the position and the key.
    w.reset();
    CHECK(!w.track(titled("T4"), 31700, j) && !w.position(0, 31700, j));
    w.key(kCenter, true, 32000);
    CHECK(w.track(titled("T5"), 32100, j) && !j.toTrackBefore);
    puts(
        "PASS track jumps: told with the key just pressed, each sign once per press, nothing past 3 s or at the start");
}

void status() {
    C::TrackUnits u;
    Bytes s = C::currentAudioFileInfo("Ab", "", "\xc3\xa9", &u);
    const uint8_t want[] = {0x00, 0x01, 0x01, 0x2A,                    // position 1, ResultData [2A]: bits 1, 3, 5
                            0x00, 0x00, 0x41, 0x00, 0x62, 0x00, 0x00,  // title "Ab"
                            0x00, 0x00, 0x00,                          // artist ""
                            0x00, 0x00, 0xE9, 0x00, 0x00};             // album U+00E9
    CHECK(s == Bytes(want, want + sizeof(want)) && u.title == 2 && u.artist == 0 && u.album == 1);
    // Outside the BMP: a surrogate pair; U+0000 left out; a byte that is not UTF-8, an overlong form, a surrogate
    // written in UTF-8 and a cut sequence each become '?'.
    Bytes one;
    CHECK(C::appendMostString(one, "\xf0\x9f\x8e\xb5", 60) == 2);
    const uint8_t pair[] = {0x00, 0xD8, 0x3C, 0xDF, 0xB5, 0x00, 0x00};
    CHECK(one == Bytes(pair, pair + sizeof(pair)));
    one.clear();
    CHECK(C::appendMostString(one, std::string("a\0b", 3), 60) == 2);
    const uint8_t nul[] = {0x00, 0x00, 0x61, 0x00, 0x62, 0x00, 0x00};
    CHECK(one == Bytes(nul, nul + sizeof(nul)));
    one.clear();
    CHECK(C::appendMostString(one, "\xff\xc0\xaf\xed\xa0\x80\xe2\x82", 60) == 8);
    for (size_t i = 0; i < 8; ++i) {
        CHECK(one[1 + 2 * i] == 0x00 && one[2 + 2 * i] == '?');
    }
    // 60 code units at most: the 61st character left out, and a pair that would end past 60 left out whole.
    one.clear();
    CHECK(C::appendMostString(one, std::string(70, 'x'), C::kTextUnitsMax) == 60 && one.size() == 1 + 120 + 2);
    one.clear();
    CHECK(C::appendMostString(one, std::string(59, 'x') + "\xf0\x9f\x8e\xb5", C::kTextUnitsMax) == 59 &&
          one.size() == 1 + 118 + 2 && one[119] == 0x00 && one[120] == 0x00);
    // The longest Status: three texts of 60 units.
    const std::string big(300, 'z');
    s = C::currentAudioFileInfo(big, big, big, &u);
    CHECK(s.size() == 4 + 3 * (1 + 120 + 2) && u.title == 60 && u.artist == 60 && u.album == 60);
    puts(
        "PASS CurrentAudioFileInfo status: CARPLAY's layout, UTF-16BE with 0x00 and 0x0000, 60 units, pairs kept "
        "whole");
}

}  // namespace

int main() {
    decode();
    jumps();
    status();
    return 0;
}
