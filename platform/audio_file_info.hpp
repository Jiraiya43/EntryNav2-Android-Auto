// Copyright (c) 2026 Jiraiya43
// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The track's details as BMW's CARPLAY gives them to iDrive: AuxiliaryInput 0x24/0x70, CurrentAudioFileInfo 0xC9D,
// Status. Pure, tested on the PC (tests/test_media_metadata.cpp); sent by carplay_source.cpp (experimental).

// What the car's files show (software 202111011321):
//   - CARPLAY writes it (CStbAuxiliaryInput::CAuxIn_CurrentAudioFileInfo::status @0x2a0f44): RelativeObjectPosition
//     (a UWord, big-endian), then ResultData, then the media data, each stream as it is; sent with sendStatus to
//     0xFFFF. The media data holds one field per bit set in ResultData (StreamUtils::writeTrackToStream @0x3b04c4,
//     StreamUtils::isBitSet @0x3ad988: bit 0 in ResultData's last byte): bit 1 the title, bit 3 the artist, bit 5 the
//     album, each a string (StreamUtils::writeStringToStream @0x3b03a8: UTF-8 turned into UTF-16, then
//     writeMOSTString(stream, text, 255, encoding 0)), which libvmostcpp writes as the byte 0x00, the UTF-16 code
//     units big-endian, and 0x0000 (writeMOSTString @0x40edc, writeUInt16 @0x602f8).
//   - iDrive reads it so (libhmil6services CAuxIn_CurrentAudioFileInfo's status @0x31baeb): the UWord, then ResultData
//     as a short stream (one length byte, 16 at most, then those bytes; readSvcShortStreamBitfield<16> @0x327e2b),
//     then the fields of the bits set (readPRMediaData @0x494ffd). HmiMain3D shows the title on the cluster's list
//     (CICCarPlaySkipController::updateTitleDetails).
// So: [00 01] (position 1), [01 2A] (ResultData: one byte, bits 1, 3 and 5), then the title, the artist and the album,
// each [00] [UTF-16BE] [00 00], kTextUnitsMax code units at most (CARPLAY's own limit is 255): a character past it is
// left out whole, a surrogate pair never split; U+0000 is left out, a byte that is not UTF-8 becomes '?'.
#ifndef ENTRY_AAD_PLATFORM_AUDIO_FILE_INFO_HPP
#define ENTRY_AAD_PLATFORM_AUDIO_FILE_INFO_HPP

#include <stddef.h>
#include <stdint.h>

#include <string>
#include <vector>

namespace evo {
namespace carplay {

const uint16_t kCurrentAudioFileInfoFkt = 0xC9D;
const uint16_t kRelativeObjectPosition = 1;
const uint8_t kResultTitleArtistAlbum = 0x2A;  // bits 1 (title), 3 (artist), 5 (album)
const size_t kTextUnitsMax = 60;

// The next code point of a UTF-8 text at i, and its length in *n; '?' (length 1) for a byte that does not start a
// whole, shortest-form sequence of a scalar value.
inline uint32_t nextCodePoint(const std::string& s, size_t i, size_t* n) {
    const uint8_t b = static_cast<uint8_t>(s[i]);
    *n = 1;
    if (b < 0x80) {
        return b;
    }
    const size_t len = (b & 0xE0) == 0xC0 ? 2 : (b & 0xF0) == 0xE0 ? 3 : (b & 0xF8) == 0xF0 ? 4 : 0;
    if (!len) {
        return '?';
    }
    static const uint32_t kLeast[5] = {0, 0, 0x80, 0x800, 0x10000};  // the shortest form's floor, per length
    uint32_t cp = b & (0x7F >> len);
    if (i + len > s.size()) {
        return '?';
    }
    for (size_t k = 1; k < len; ++k) {
        const uint8_t t = static_cast<uint8_t>(s[i + k]);
        if ((t & 0xC0) != 0x80) {
            return '?';
        }
        cp = cp << 6 | (t & 0x3F);
    }
    if (cp < kLeast[len] || cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) {
        return '?';
    }
    *n = len;
    return cp;
}

// One string as writeMOSTString writes it with encoding 0: [00], the UTF-16 code units big-endian, [00 00]. Returns
// the code units written (maxUnits at most).
inline size_t appendMostString(std::vector<uint8_t>& out, const std::string& utf8, size_t maxUnits) {
    out.push_back(0x00);
    size_t units = 0;
    for (size_t i = 0, n = 1; i < utf8.size(); i += n) {
        uint32_t cp = nextCodePoint(utf8, i, &n);
        if (cp == 0) {
            continue;
        }
        const size_t need = cp > 0xFFFF ? 2 : 1;
        if (units + need > maxUnits) {
            break;
        }
        uint16_t u[2] = {static_cast<uint16_t>(cp), 0};
        if (need == 2) {
            cp -= 0x10000;
            u[0] = static_cast<uint16_t>(0xD800 | cp >> 10);
            u[1] = static_cast<uint16_t>(0xDC00 | (cp & 0x3FF));
        }
        for (size_t k = 0; k < need; ++k) {
            out.push_back(static_cast<uint8_t>(u[k] >> 8));
            out.push_back(static_cast<uint8_t>(u[k] & 0xFF));
        }
        units += need;
    }
    out.push_back(0x00);
    out.push_back(0x00);
    return units;
}

// The code units of each text, for the log (never the texts themselves).
struct TrackUnits {
    size_t title, artist, album;
};

// The Status's data for a track.
inline std::vector<uint8_t> currentAudioFileInfo(const std::string& title, const std::string& artist,
                                                 const std::string& album, TrackUnits* units) {
    std::vector<uint8_t> out;
    out.push_back(static_cast<uint8_t>(kRelativeObjectPosition >> 8));
    out.push_back(static_cast<uint8_t>(kRelativeObjectPosition & 0xFF));
    out.push_back(0x01);  // ResultData: one byte, bits 0 to 7
    out.push_back(kResultTitleArtistAlbum);
    const size_t t = appendMostString(out, title, kTextUnitsMax);
    const size_t a = appendMostString(out, artist, kTextUnitsMax);
    const size_t b = appendMostString(out, album, kTextUnitsMax);
    if (units) {
        units->title = t;
        units->artist = a;
        units->album = b;
    }
    return out;
}

}  // namespace carplay
}  // namespace evo

#endif
