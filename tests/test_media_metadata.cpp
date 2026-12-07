// Copyright (c) 2026 Jiraiya43
// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The phone's track details (core/media_metadata.hpp) and the Status that carries them to iDrive as CARPLAY's
// (platform/audio_file_info.hpp): fields 1 to 3 read as strings, cut before a character, the rest skipped, a wrong
// type or a cut message refused; the Status byte by byte as CARPLAY writes it, UTF-16 big-endian with its 0x00 and
// 0x0000, 60 code units at most, a surrogate pair never split, what is not UTF-8 replaced.
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include <string>
#include <vector>

#include "audio_file_info.hpp"
#include "media_metadata.hpp"
#include "pb.hpp"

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
    status();
    return 0;
}
