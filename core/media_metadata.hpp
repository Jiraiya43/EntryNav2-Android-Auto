// Copyright (c) 2026 Jiraiya43
// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The phone's track details on the media status channel (12): message 0x8003, its fields 1 (the title), 2 (the
// artist) and 3 (the album) as strings; the others (the album art, the playlist, the duration...) are skipped. Pure,
// tested on the PC (tests/test_media_metadata.cpp).
//
// Each text is kept up to kMetadataTextMax bytes, cut before a UTF-8 character, never inside one; what it holds is
// the phone's (its UTF-8 is checked where it is turned into another encoding). Never logged: a song's title is the
// driver's business.
#ifndef ENTRY_AAD_CORE_MEDIA_METADATA_HPP
#define ENTRY_AAD_CORE_MEDIA_METADATA_HPP

#include <cstddef>
#include <cstdint>
#include <string>

#include "pb.hpp"

namespace aa {

const size_t kMetadataTextMax = 256;

struct MediaMetadata {
    std::string title, artist, album;
    bool operator==(const MediaMetadata& o) const { return title == o.title && artist == o.artist && album == o.album; }
    bool operator!=(const MediaMetadata& o) const { return !(*this == o); }
};

// The first max bytes of a UTF-8 text at most, never half a character: a cut inside a sequence moves back to its
// lead byte.
inline std::string utf8Cut(const uint8_t* data, size_t size, size_t max) {
    size_t n = size;
    if (n > max) {
        n = max;
        while (n > 0 && (data[n] & 0xC0) == 0x80) {
            --n;
        }
    }
    return std::string(reinterpret_cast<const char*>(data), n);
}

// The body of a 0x8003 message (after its id). False when it is malformed, when field 1, 2 or 3 is not a string, or
// when none of the three is there (nothing to show); out is then unchanged.
inline bool decodeMediaMetadata(const uint8_t* body, size_t size, MediaMetadata& out) {
    pb::FieldReader reader(body, size);
    pb::Field field;
    MediaMetadata m;
    bool any = false;
    while (reader.next(field)) {
        if (field.number < 1 || field.number > 3) {
            continue;
        }
        if (field.type != pb::kBytes) {
            return false;
        }
        std::string& text = field.number == 1 ? m.title : field.number == 2 ? m.artist : m.album;
        text = utf8Cut(field.data, field.size, kMetadataTextMax);
        any = true;
    }
    if (reader.malformed() || !any) {
        return false;
    }
    out = m;
    return true;
}

}  // namespace aa

#endif
