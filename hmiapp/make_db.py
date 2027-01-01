#!/usr/bin/env python3
# Copyright (c) 2026 Jiraiya43
# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
"""Build the iDrive app's text and image databases.

EntryAad_ALL_Texts.zip holds <lang>.txt ("id=text" lines, same format as BMW's PluginsCoded apps) and
EntryAad_ALL_Images.zip holds <imageId>.png, from hmiapp/res. The texts are UTF-8 with their accents, as BMW's own apps
store theirs in the same format (<app>_common_Texts.zip, <app>_mini_Texts.zip: fr-FR.txt "Démarrage du navigateur
Internet échoué"); the letters are limited to Latin-1 and Latin Extended-A (French, German, Spanish, Italian,
Portuguese, Polish, Turkish), which the iDrive's own languages use. Both are reproducible: same input, same bytes.
The Help page's title carries the project's version (VERSION), so a photo of it tells which version a car runs.

Usage: make_db.py <res dir> <output dir>
"""

import struct
import sys
import zipfile
import zlib
from pathlib import Path

LANGS = {
    "de": "Deutsch",
    "en-UK": "English (UK)",
    "en-US": "English (US)",
    "es-ES": "Español",
    "es-US": "Español (US)",
    "fr-FR": "Français",
    "fr-CA": "Français (CA)",
    "it": "Italiano",
    "pt": "Português",
    "ru": "Russian",
    "pl": "Polski",
    "tr": "Türkçe",
}
TEXTS = {
    1: "Android Auto",
    2: "Android Auto: Connecting...",
    10: "Start Android Auto",
    11: "Stop Android Auto",
    13: "Connecting to the phone...",
    14: "Open Android Auto",
    15: "Start automatically",
    16: "Help",
    17: "USB cable instead of wireless",
    18: "Keep logs",
    19: "Use the phone's GPS",
    28: "Android Auto sound (experimental)",
    29: "Larger text and icons",
    31: "Arrows without navigation (exp.)",
    32: "Guidance on the cluster",
    40: "Copy logs to USB stick",
    41: "Copying logs...",
    42: "Logs copied to the USB stick",
    43: "No USB stick found",
    44: "No logs: tick Keep logs",
    45: "Copy failed",
    46: "Update from USB stick",
    47: "Reading the USB stick...",
    48: "Install the update",
    49: "Install the older version",
    50: "Reinstall this version",
    51: "Finish the update",
    52: "Already up to date",
    53: "No update on the USB stick",
    54: "Update not valid",
    55: "Update not for this car",
    56: "Stopping Android Auto...",
    57: "Installing: keep ignition on",
    58: "Installed: iDrive restarting",
    59: "Installed: restart the iDrive",
    60: "Update failed: nothing changed",
    61: "Incomplete: install it again",
    62: "Busy: try again shortly",
    63: "Installation not recognised",
    64: "Not during a call or in reverse",
    20: "NAV, MAP: Android Auto navigation",
    21: "MEDIA: Android Auto media",
    22: "COM: Android Auto phone",
    23: "MENU: iDrive - BACK: back",
    24: "Phone paired, sound over Bluetooth",
    26: "Free: github.com/Jiraiya43",
    30: " ",
}  # blank title of the page held under Android Auto (no "Android Auto" tab during the volume)
LANG_TEXTS = {  # printable ASCII and accented Latin letters (allowed())
    "fr-FR": {
        2: "Android Auto : connexion...",
        10: "Démarrer Android Auto",
        11: "Arrêter Android Auto",
        13: "Connexion au téléphone...",
        14: "Ouvrir Android Auto",
        15: "Démarrage automatique",
        16: "Aide",
        17: "Câble USB au lieu du sans-fil",
        18: "Garder les journaux",
        19: "Utiliser le GPS du téléphone",
        28: "Son par Android Auto (expérimental)",
        29: "Textes et icônes plus grands",
        31: "Flèches sans navigation (expérim.)",
        32: "Guidage sur le combiné",
        40: "Copier les journaux sur clé USB",
        41: "Copie des journaux...",
        42: "Journaux copiés sur la clé USB",
        43: "Aucune clé USB trouvée",
        44: "Aucun journal : cochez Garder",
        45: "Copie impossible",
        46: "Mettre à jour par clé USB",
        47: "Lecture de la clé USB...",
        48: "Installer la mise à jour",
        49: "Installer la version antérieure",
        50: "Réinstaller cette version",
        51: "Terminer la mise à jour",
        52: "Déjà à jour",
        53: "Aucune mise à jour sur la clé",
        54: "Mise à jour non valide",
        55: "Mise à jour incompatible",
        56: "Arrêt d'Android Auto...",
        57: "Installation, laisser le contact",
        58: "Installée : redémarrage iDrive",
        59: "Installée : redémarrer l'iDrive",
        60: "Échec : rien n'a été modifié",
        61: "Incomplète : la réinstaller",
        62: "Occupé : réessayer plus tard",
        63: "Installation non reconnue",
        64: "Pas pendant un appel ni en marche AR",
        20: "NAV, MAP : navigation Android Auto",
        21: "MEDIA : musique Android Auto",
        22: "COM : téléphone Android Auto",
        23: "MENU : iDrive - BACK : retour",
        24: "Téléphone appairé, son en Bluetooth",
        26: "Gratuit : github.com/Jiraiya43",
    },
    "de": {
        2: "Android Auto: Verbinden...",
        10: "Android Auto starten",
        11: "Android Auto beenden",
        13: "Verbindung zum Telefon...",
        14: "Android Auto öffnen",
        15: "Automatisch starten",
        16: "Hilfe",
        17: "USB-Kabel statt kabellos",
        18: "Protokolle speichern",
        19: "GPS des Telefons nutzen",
        28: "Android-Auto-Ton (experimentell)",
        29: "Größere Schrift und Symbole",
        31: "Pfeile ohne Navigation (experim.)",
        32: "Zielführung im Kombiinstrument",
        40: "Protokolle auf USB-Stick kopieren",
        41: "Protokolle werden kopiert...",
        42: "Protokolle auf USB-Stick kopiert",
        43: "Kein USB-Stick gefunden",
        44: "Keine Protokolle: Speichern an",
        45: "Kopieren fehlgeschlagen",
        46: "Update vom USB-Stick",
        47: "USB-Stick wird gelesen...",
        48: "Update installieren",
        49: "Ältere Version installieren",
        50: "Version neu installieren",
        51: "Update abschließen",
        52: "Bereits aktuell",
        53: "Kein Update auf dem USB-Stick",
        54: "Update ungültig",
        55: "Update passt nicht zum Auto",
        56: "Android Auto wird beendet...",
        57: "Installation: Zündung anlassen",
        58: "Installiert: iDrive startet neu",
        59: "Installiert: iDrive neu starten",
        60: "Fehler: nichts geändert",
        61: "Unvollständig: neu installieren",
        62: "Belegt: später erneut",
        63: "Installation nicht erkannt",
        64: "Nicht bei Anruf oder Rückwärts",
        20: "NAV, MAP: Android Auto Navigation",
        21: "MEDIA: Android Auto Medien",
        22: "COM: Android Auto Telefon",
        23: "MENU: iDrive - BACK: zurück",
        24: "Telefon gekoppelt, Ton per Bluetooth",
        26: "Kostenlos: github.com/Jiraiya43",
    },
    "it": {
        2: "Android Auto: Connessione...",
        10: "Avvia Android Auto",
        11: "Arresta Android Auto",
        13: "Connessione al telefono...",
        14: "Apri Android Auto",
        15: "Avvio automatico",
        16: "Aiuto",
        17: "Cavo USB anziché wireless",
        19: "Usa il GPS del telefono",
        28: "Audio Android Auto (sperimentale)",
        29: "Testi e icone più grandi",
        31: "Frecce senza navigatore (sperim.)",
        32: "Indicazioni sul quadro strumenti",
        20: "NAV, MAP: navigazione Android Auto",
        21: "MEDIA: musica Android Auto",
        22: "COM: telefono Android Auto",
        23: "MENU: iDrive - BACK: indietro",
        24: "Telefono abbinato, audio Bluetooth",
        26: "Gratuito: github.com/Jiraiya43",
    },
    "tr": {
        2: "Android Auto: Bağlanıyor...",
        10: "Android Auto'yu başlat",
        11: "Android Auto'yu durdur",
        13: "Telefona bağlanılıyor...",
        14: "Android Auto'yu aç",
        15: "Otomatik başlat",
        16: "Yardım",
        17: "Kablosuz yerine USB kablosu",
        18: "Günlükleri kaydet",
        19: "Telefonun GPS'ini kullan",
        28: "Android Auto sesi (deneysel)",
        29: "Daha büyük metin ve simgeler",
        31: "Navigasyon okları (deneysel)",
        32: "Gösterge panelinde yönlendirme",
        40: "Günlükleri USB belleğe kopyala",
        41: "Günlükler kopyalanıyor...",
        42: "Günlükler USB belleğe kopyalandı",
        43: "USB bellek bulunamadı",
        44: "Günlük yok: Kaydet'i işaretleyin",
        45: "Kopyalama başarısız",
        46: "USB bellekten güncelle",
        47: "USB bellek okunuyor...",
        48: "Güncellemeyi yükle",
        49: "Eski sürümü yükle",
        50: "Bu sürümü yeniden yükle",
        51: "Güncellemeyi tamamla",
        52: "Zaten güncel",
        53: "USB bellekte güncelleme yok",
        54: "Güncelleme geçersiz",
        55: "Güncelleme bu araç için değil",
        56: "Android Auto durduruluyor...",
        57: "Yükleniyor: kontağı açık tutun",
        58: "Yüklendi: iDrive yeniden başlıyor",
        59: "Yüklendi: iDrive'ı yeniden başlatın",
        60: "Güncelleme başarısız: değişiklik yok",
        61: "Eksik: yeniden yükleyin",
        62: "Meşgul: birazdan tekrar deneyin",
        63: "Kurulum tanınmadı",
        64: "Arama veya geri viteste olmaz",
        20: "NAV, MAP: Android Auto navigasyon",
        21: "MEDIA: Android Auto medyası",
        22: "COM: Android Auto telefonu",
        23: "MENU: iDrive - BACK: geri",
        24: "Telefon eşleşmiş, ses Bluetooth ile",
        26: "Ücretsiz: github.com/Jiraiya43",
    },
    "pl": {
        2: "Android Auto: łączenie...",
        10: "Uruchom Android Auto",
        11: "Zatrzymaj Android Auto",
        13: "Łączenie z telefonem...",
        14: "Otwórz Android Auto",
        15: "Automatyczne uruchamianie",
        16: "Pomoc",
        17: "Kabel USB zamiast WiFi",
        18: "Zachowaj logi",
        19: "Używaj GPS telefonu",
        28: "Dźwięk Android Auto (eksperyment)",
        29: "Większy tekst i ikony",
        31: "Strzałki bez nawigacji (eksperym.)",
        32: "Nawigacja na zestawie wskaźników",
        40: "Kopiuj logi na USB",
        41: "Kopiowanie logów...",
        42: "Logi skopiowane na USB",
        43: "Nie znaleziono pamięci USB",
        44: "Brak logów: zaznacz Zachowaj logi",
        45: "Kopiowanie nieudane",
        46: "Aktualizacja z pamięci USB",
        47: "Odczytywanie pamięci USB...",
        48: "Zainstaluj aktualizację",
        49: "Zainstaluj starszą wersję",
        50: "Przeinstaluj tę wersję",
        51: "Zakończ aktualizację",
        52: "Już aktualne",
        53: "Brak aktualizacji na pamięci USB",
        54: "Aktualizacja nieprawidłowa",
        55: "Aktualizacja nie dla tego samochodu",
        56: "Zatrzymywanie Android Auto...",
        57: "Instalowanie: nie wyłączaj zapłonu",
        58: "Zainstalowano: restartowanie iDrive",
        59: "Zainstalowano: zrestartuj iDrive",
        60: "Błąd aktualizacji: nic nie zmieniono",
        61: "Niedokończono: zainstaluj ponownie",
        62: "Zajęty: spróbuj ponownie za chwilę",
        63: "Instalacja nierozpoznana",
        64: "Nie w trakcie rozmowy lub cofania",
        20: "NAV, MAP: nawigacja Android Auto",
        21: "MEDIA: muzyka Android Auto",
        22: "COM: telefon Android Auto",
        23: "MENU: iDrive - BACK: wstecz",
        24: "Telefon sparowany, dźwięk przez BT",
        26: "Darmowe: github.com/Jiraiya43",
    },
}
LANG_TEXTS["fr-CA"] = LANG_TEXTS["fr-FR"]
HELP_TITLE = 27  # "<Help> - <version>": title of the Help page (its six lines are full, the page does not scroll)
FIXED_DATE = (2026, 11, 2, 0, 0, 0)  # the same date in every archive: reproducible files
VERSION_FILE = Path(__file__).resolve().parents[1] / "VERSION"


def add(archive, name, data):
    """Store one member, compressed, with the fixed date."""
    info = zipfile.ZipInfo(name, FIXED_DATE)
    info.compress_type = zipfile.ZIP_DEFLATED
    archive.writestr(info, data)


def project_version():
    """The project's version, as VERSION gives it: one line of ASCII letters, digits, dots and dashes."""
    version = VERSION_FILE.read_text().strip()
    if not version or not all(c.isascii() and (c.isalnum() or c in ".-") for c in version):
        raise SystemExit(f"FAIL: {VERSION_FILE} does not hold a version: {version!r}")
    return version


def allowed(text):
    """Printable ASCII, and the accented Latin letters of the iDrive's own languages (Latin-1, Latin Extended-A): no
    control character, no line break, nothing outside the iDrive's Latin fonts."""
    return (
        all(" " <= c <= "~" or "\u00c0" <= c <= "\u017f" for c in text)
        and "\u00d7" not in text
        and "\u00f7" not in text
    )


def write_texts(path, version):
    """One <lang>.txt per language: English, overridden by the language's own texts."""
    with zipfile.ZipFile(path, "w") as archive:
        for lang, langname in LANGS.items():
            texts = dict(TEXTS)
            texts.update(LANG_TEXTS.get(lang, {}))
            texts[HELP_TITLE] = f"{texts[16]} - {version}"
            body = f"100000={langname}\n" + "".join(f"{key}={value}\n" for key, value in sorted(texts.items()))
            bad = [value for value in [langname, *texts.values()] if not allowed(value)]
            if bad:
                raise SystemExit(f"FAIL: {lang}: characters the iDrive's fonts may lack, or a line break: {bad[0]!r}")
            add(archive, lang + ".txt", body.encode("utf-8"))


def clear_png(w, h):
    # Fully transparent RGBA PNG (no image library): hides the big Android Auto logo of the blank state held under
    # Android Auto (seen while it is dimmed for the volume bar). An opaque black image looked like a window frame.
    def chunk(t, d):
        return struct.pack(">I", len(d)) + t + d + struct.pack(">I", zlib.crc32(t + d) & 0xFFFFFFFF)

    raw = b"".join(bytes(1 + 4 * w) for _ in range(h))  # filter byte 0 + transparent pixels, per row
    return (
        bytes([0x89])
        + b"PNG\r\n\x1a\n"
        + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 6, 0, 0, 0))
        + chunk(b"IDAT", zlib.compress(raw, 9))
        + chunk(b"IEND", b"")
    )


def write_images(path, res):
    """The entry icon, the preview, the clear page background and the 8 frames of the connecting animation."""
    with zipfile.ZipFile(path, "w") as archive:
        add(archive, "55001.png", (res / "aa_row_icon_63x54.png").read_bytes())
        add(archive, "55002.png", (res / "aa_content_preview_549x484.png").read_bytes())
        add(archive, "55003.png", clear_png(549, 484))
        for frame in range(8):
            add(archive, f"{55010 + frame}.png", (res / "spinner" / f"spin_{frame}.png").read_bytes())


def main():
    if len(sys.argv) != 3:
        raise SystemExit("Usage: make_db.py <res dir> <output dir>")
    res, out = Path(sys.argv[1]), Path(sys.argv[2])
    out.mkdir(parents=True, exist_ok=True)
    write_texts(out / "EntryAad_ALL_Texts.zip", project_version())
    write_images(out / "EntryAad_ALL_Images.zip", res)
    print("wrote EntryAad_ALL_Texts.zip, EntryAad_ALL_Images.zip in", out)


if __name__ == "__main__":
    main()
