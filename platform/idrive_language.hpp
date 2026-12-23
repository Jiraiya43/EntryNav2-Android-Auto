// Copyright (c) 2026 Jiraiya43
// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// iDrive's language, for the one text the service writes itself: the roundabout exit on the cluster's road line
// (kombi_display.hpp, exitLabel).
//
// HmiMain3D publishes it as the CDS property vehicle.language (libhmiremoting.so, software 202111011321:
// CCdsPropertyVehicleLanguage::onStatus @0x1e4a40 formats '{"language":%d}'). The number is the CurrentLanguage of the
// head unit's ManMachineInterface (CPxyManMachineInterface::CCurrentLanguage), the language iDrive shows: its language
// setting writes that very property (HmiMain3D, CDevCarLanguages::setDisplayLanguage @0x2aebeca), and iDrive's own
// texts on the cluster follow it (CHmiICRicResourceManager::onStatusCurrentLanguage @0x3533616). The numbers below are
// the ones HmiMain3D's CLanguageCode::getCode @0x25ef9e0 names; the text databases number their languages otherwise
// (Russian 17 and Portuguese 14 there: CHmiInternationalization::getLanguageDataBaseID @0x30b70f0).
//
// The iDrive app follows the property as it follows day and night (hmiapp/car_signals.cpp): at each change it writes
// contract::kLanguageFile and tells the service "language <n>" (evo_control.hpp). The service reads the file at start,
// for a language given before it ran. Only read: the property can also be set, which nothing here does. Pure: no I/O.
// tests/test_kombi_display.cpp.
#ifndef ENTRY_AAD_PLATFORM_IDRIVE_LANGUAGE_HPP
#define ENTRY_AAD_PLATFORM_IDRIVE_LANGUAGE_HPP

#include <stdio.h>
#include <string.h>

namespace aa {

const char kLanguageProperty[] = "vehicle.language";

// The languages of the iDrive app's texts (hmiapp/make_db.py, LANGS), as iDrive numbers them.
enum IdriveLanguage {
    kLanguageUnknown = 0,
    kLanguageGerman = 1,
    kLanguageEnglishUk = 2,
    kLanguageEnglishUs = 3,
    kLanguageSpanish = 4,
    kLanguageItalian = 5,
    kLanguageFrench = 6,
    kLanguageRussian = 14,
    kLanguageFrenchCanada = 15,
    kLanguageSpanishUs = 16,
    kLanguagePortuguese = 17,
    kLanguagePolish = 18,
    kLanguageTurkish = 20,
};
const int kHighestLanguage = 255;  // one byte on MOST; 0 names none

inline bool validLanguage(int language) {
    return language > kLanguageUnknown && language <= kHighestLanguage;
}

// For the log: the name of the iDrive app's text file in that language ("fr-FR"), "other" for a language it has no
// file for (iDrive then shows its English texts).
inline const char* languageName(int language) {
    switch (language) {
        case kLanguageGerman:
            return "de";
        case kLanguageEnglishUk:
            return "en-UK";
        case kLanguageEnglishUs:
            return "en-US";
        case kLanguageSpanish:
            return "es-ES";
        case kLanguageItalian:
            return "it";
        case kLanguageFrench:
            return "fr-FR";
        case kLanguageRussian:
            return "ru";
        case kLanguageFrenchCanada:
            return "fr-CA";
        case kLanguageSpanishUs:
            return "es-US";
        case kLanguagePortuguese:
            return "pt";
        case kLanguagePolish:
            return "pl";
        case kLanguageTurkish:
            return "tr";
        default:
            return validLanguage(language) ? "other" : "none";
    }
}

// The file's line and the control message: "language <n>". False, out empty, for a language that is not valid or an
// out too small.
inline bool formatLanguage(int language, char* out, size_t size) {
    if (!out || size == 0) {
        return false;
    }
    out[0] = 0;
    if (!validLanguage(language)) {
        return false;
    }
    const int n = snprintf(out, size, "language %d", language);
    if (n <= 0 || static_cast<size_t>(n) >= size) {
        out[0] = 0;
        return false;
    }
    return true;
}

// The file's line: "language <n>", n valid and in decimal without a leading zero, an end of line allowed; false
// otherwise (language unchanged).
inline bool parseLanguage(const char* text, int& language) {
    static const char kPrefix[] = "language ";
    const size_t prefix = sizeof(kPrefix) - 1;
    if (!text || strncmp(text, kPrefix, prefix) != 0) {
        return false;
    }
    const char* digits = text + prefix;
    const size_t len = strcspn(digits, "\r\n");
    if (len < 1 || len > 3 || digits[0] == '0') {
        return false;
    }
    int value = 0;
    for (size_t i = 0; i < len; ++i) {
        if (digits[i] < '0' || digits[i] > '9') {
            return false;
        }
        value = value * 10 + (digits[i] - '0');
    }
    if (!validLanguage(value)) {
        return false;
    }
    language = value;
    return true;
}

}  // namespace aa

#endif  // ENTRY_AAD_PLATFORM_IDRIVE_LANGUAGE_HPP
