# Maintenance and settings

Everything is set through small files in `/var/local/data/AA`, on the data partition: nothing to remount read-write.
A change applies at the next start of Android Auto (menu *Stop Android Auto* then *Start Android Auto*). The commands
are typed in an SSH session on the unit ([installation](INSTALLATION.md#1-copy-the-archive-to-the-car)).

## Settings

The service reads no setting from its environment: its values are fixed, in the code.

| File | Effect |
|---|---|
| `vehicle` | The car announced to the phone, one line per setting: `model=…`, `year=…`, `side=left` or `side=right` (driver's side: Android Auto lays out its screen for that side), `fuel=petrol` or `fuel=diesel`. Without this file or without a line: the series coded in the car ("G20", "F56"; "iDrive" if the coding does not say), 2019, petrol, and the side coded in the car (left-hand drive if it is unreadable); a `side=` line wins over the coding. The brand (BMW or MINI) comes from iDrive's coding |
| `usb` | Present: Android Auto over a USB cable instead of wireless (the menu's *USB cable instead of wireless* box). Empty, or the name of the only socket to watch: see [USB](USB.md) |
| `autostart` | Present: Android Auto starts with iDrive (the menu's *Start automatically* box) |
| `entry-direct` | Present: iDrive's *Android Auto* row opens Android Auto directly, instead of its menu |
| `kombi-off` | Present: nothing is sent to the cluster or the head-up display (Ethernet on the G series or MOST on the F series) |
| `kombi-most-layout` | Written by the service on an F series with a MOST cluster: the cluster's address and the fields the BMW navigation uses on it, learned during guidance ([compatibility](COMPATIBILITY.md#arrows-on-the-f-series-cluster)). Deleted, it is learned again at the next BMW guidance; damaged, it is ignored then written again |
| `kombi-single-maneuver` | Present at start: graph limited to the next maneuver, for a cluster that refuses the full route (see below). Without this file: historical graph |
| `gps-telephone` | Present: the phone keeps its own GPS, the car's is not passed on (the menu's *Use the phone's GPS* box) |
| `buttons` | What the controller keys and the steering wheel buttons send to Android Auto, short press and long press (see [Buttons](#buttons-short-press-and-long-press)). Without this file: as before |
| `maintenance` | Present: the app and the service keep their logs (the menu's *Keep logs* box, see [Logs](#logs)) |
| `update-report.txt` | Written by the update from a USB stick ([installation](INSTALLATION.md#from-a-usb-stick-without-a-pc)): what its last check or installation found and did. Copied with the logs |
| `update-pending` | Present during the few seconds when an update from a USB stick puts its files in place, or after a power cut at that moment: the next update reads it to finish. Do not touch it, except after a reinstallation over SSH, which makes it useless |

Example, turn the guidance on the cluster off, then back on:

```sh
touch /var/local/data/AA/kombi-off
rm /var/local/data/AA/kombi-off
```

### Buttons: short press and long press

The `buttons` file, written by hand, changes what the buttons send to Android Auto. One setting per line, upper or
lower case, `#` starts a comment:

```sh
cat > /var/local/data/AA/buttons <<'EOF'
COM.long = assistant
MEDIA.long = playpause
BACK.long = home
WHEEL_PHONE.long = assistant
EOF
```

- `BUTTON = action` changes the short press, `BUTTON.long = action` adds a long press; `long-ms = 700` sets how long
  a press must last to be long (300 to 3000 ms, 700 by default).
- Buttons: `COM`, `MEDIA`, `NAV`, `MAP`, `BACK` (the controller keys that already go to Android Auto), `WHEEL_PHONE`
  (the steering wheel phone button), `WHEEL_VOICE` (the steering wheel voice button). *MENU* and *OPTION* stay
  iDrive's: they are how one leaves Android Auto.
- Actions: `assistant` (Google Assistant), `playpause`, `next`, `previous`, `home` (Android Auto's home), `back`,
  `nav`, `media`, `phone`, `default` (what the button does without the file).
- A button with a long press no longer acts on its press: on its release if it was short, after `long-ms` if it is
  held. The other buttons act on their press, as before. During a call, COM and the phone button stay iDrive's, long
  press included.
- The steering wheel voice button stays iDrive's unless the file names it: when it went to the Assistant, iDrive also
  answered "function not available" ([known limits](../ROADMAP.md#known-limits)). Only its long press can be set
  (`WHEEL_VOICE.long = assistant`), never its short press, which opens iDrive's own voice dialog: a `WHEEL_VOICE = …`
  line is refused. Its long press waits at least 1200 ms, whatever `long-ms` says: iDrive takes a press as long after
  1000 ms (`TIMESPAN_LONG_PRESS` in its HMI). The voice button is then read at the service's start, as the phone
  button already is (a read request on the car's MOST bus, nothing written). The car may also start the phone's own
  assistant on a long press (Bluetooth hands-free): check in the car before relying on it. The voice button also sends
  2 (ignored) and 3 (the press cancelled: nothing is sent); a 3 from the phone button decides nothing, the length of
  the press does.
- *MODE* and the thumbwheel of an F-series steering wheel are not buttons here: iDrive changes the audio source and
  drives the cluster's lists with them (with Bluetooth audio, the thumbwheel already skips Android Auto's tracks over
  AVRCP); sent to Android Auto as well, both would act.
- The messages of the steering wheel and centre console controls that the service does not decode go to the log
  (`control element not decoded: 15.02 fkt=…`), only when they change, 200 lines at most per start. `wheel-log = on`
  also reads *MODE*, the thumbwheel and the voice button (read only: nothing is sent for them; read requests on the
  car's MOST bus, nothing written) and writes the bytes of the decoded buttons too (`control element status: …`): a
  way to record what a car's steering wheel sends.
- A line that is not understood is ignored and named in the service's log (`buttons: line N not understood`); the
  `buttons from …` line of the log says what was read.

The change applies at the next start of Android Auto (*Stop Android Auto*, then *Start Android Auto*). Removing the
file gives the buttons their original role back.

### Graph limited to the next maneuver

If the cluster refuses the graph with several routes with `0x26`, stop Android Auto in its menu,
then select the graph limited to the next maneuver:

```sh
mkdir -p /var/local/data/AA && touch /var/local/data/AA/kombi-single-maneuver
```

Start Android Auto again from its menu to apply this choice. To go back to the historical graph,
stop Android Auto, remove the file, then start Android Auto again:

```sh
rm -f /var/local/data/AA/kombi-single-maneuver
```

No restart of iDrive and no coding change is needed. Result and limits:
[compatibility](COMPATIBILITY.md#arrows-on-the-g01-cluster--software-146).

## Back to Android Auto with MEDIA

When the phone is connected and iDrive is on screen, press MEDIA twice briefly: each
press lasts 500 ms at most, and the two releases are 500 ms apart at most. No settings file to create.
A single press keeps its BMW action; when the Android Auto picture is visible, MEDIA keeps its usual action.

The shortcut starts no session. It is ignored during a call, in reverse gear, during the stop or if the
session has ended. Holds, a mere touch and repeated copies of the same state are not two presses.
The service passes a single-use request to the iDrive app; the app checks the state again before showing
the picture. A request older than two seconds or coming from another process is deleted.

The service log, in the maintenance profile, writes `double MEDIA: guarded iDrive recall request written`;
the app writes `double MEDIA` in its log when it handles the request. The gesture was tried in a car on
the reference G20, an X3 G01, an F20 with the older controller and an F22. NAV and the native CarLife button are not part of this shortcut.

## Logs

Without the `maintenance` file, nothing is logged, neither to the flash memory nor to RAM. To look for a
fault: turn the logs on, reproduce, fetch them, then turn them off.

### Without a PC, from iDrive's Android Auto menu

1. Tick *Keep logs*, which creates the `maintenance` file. The app's log starts at once, the service's
   at the next *Start Android Auto* (or at the next start of iDrive).
2. Reproduce the fault. The logs stay after the car goes to sleep.
3. Plug in a USB stick (FAT32, exFAT or NTFS), then choose *Copy logs to USB stick*. The row says what
   happened: *Copying logs...*, then *Logs copied to the USB stick*, *No USB stick found*,
   *No logs: tick Keep logs* or *Copy failed* (stick full, write-protected or removed). The logs are in the stick's
   `EntryAA-logs/<date>` folder, with the version of the unit's software, the report of the last update from a
   USB stick if there was one ([installation](INSTALLATION.md#from-a-usb-stick-without-a-pc)) and an `info.txt` that lists them.
   Nothing is deleted or changed on the unit.
4. Untick *Keep logs*. The logs already written stay on the unit, for a later copy.

The logs contain no password and no Wi-Fi or Bluetooth address; they may contain the phone's Bluetooth
name.

### Over SSH

```sh
touch /var/local/data/AA/maintenance
```

| Log | Location | Size |
|---|---|---|
| iDrive app | `/var/local/data/AA/app.log`, and `app.old.log` after rotation | 512 KB at most each |
| Android Auto service | `/var/local/data/AA/service.log`, and `service.old.log`; `/tmp/entry-aa-service.log` is a link to it | 512 KB at most each, kept after the car goes to sleep |

The service log is on the data partition, like the app's: the supervisor watches it every
5 s, and beyond 512 KB it copies it to `service.old.log` then empties it. If the partition refuses to open it, it
goes to RAM in `/tmp/entry-aa-service.log`, as before (lost when the car goes to sleep).

From the PC:

```sh
scp 'root@169.254.1.0:/var/local/data/AA/*.log' .
```

### Wi-Fi quality

With the logs on, the service writes a `[WifiLink]` line when the phone connects wirelessly, then one every
10 seconds until the end of the session:

```text
[WifiLink] 2462 MHz; signal -52 dBm (average -51); from the phone 65.0 Mbit/s;
in 10 s: 812 frames sent, 0 lost; on the Wi-Fi for 135 s; TCP round trip 4.2 ms, 0 segment(s) sent again;
BMW Apps Bluetooth link idle
```

| Part | Meaning |
|---|---|
| `2462 MHz` | Frequency of the car's Wi-Fi: 2462 MHz is channel 11 of the 2.4 GHz band, shared with Bluetooth. The EntryNav2's hotspot only has this band (`hw_mode=g`, one 2.4 GHz antenna) |
| `signal` | Level received from the phone, and its average. The lower the number, the weaker the link (-50: good, -80: weak). When the chip did not measure the last frame, only the average is written (`average signal`) |
| `from the phone` | Radio rate chosen by the phone. The rate towards the phone is not written: the Wi-Fi chip chooses it alone and the driver does not know it |
| `frames sent, lost` | Frames sent to the phone since the previous line, then those given up (never acknowledged). The number of frames sent again is not written: the driver of the EntryNav2's Wi-Fi chip counts a single send per frame, so this number was always 0 |
| `on the Wi-Fi for` | Time since the phone joined the Wi-Fi. If it starts again from zero, the phone left it then joined again |
| `TCP round trip`, `sent again` | Round-trip time of the Android Auto connection, and pieces that had to be sent again |
| `chip firmware restarted` | The driver restarted the Wi-Fi chip's firmware (transmission stuck, watchdog) since the previous line, or since the unit started on the first line. Read from the driver's state (`driver_state` in debugfs), without asking the chip anything. Absent when there was none |
| `BMW Apps Bluetooth link` | Bluetooth link of the BMW Apps (My BMW, AAIdrive, the phone's *Apps* option in the car's settings): `connected` when a phone holds it, `idle` otherwise; another state is written as numbers (`slot state`, `link state`). It goes through the same chip as the Wi-Fi |

A part the car's Wi-Fi does not give is missing from the line. These figures are read from the kernel, as
the `iw` command does: nothing is set, and the phone's address is not written. The Wi-Fi chip's own statistics (`fw_stats` in debugfs) are not read: the driver asks the chip for them, and on an X1 F48 two reads 5 s apart were followed by two restarts of its firmware ([#256](https://github.com/Jiraiya43/EntryNav2-Android-Auto/pull/256)). Do not read them by hand either. The state of the BMW
Apps link is read in the memory of the BMW Bluetooth stack, as at start, without changing anything there; it is
missing when Android Auto itself takes the BMW Apps' slot (`takes SPP 0` in the supervisor's log). Over a USB cable,
there is no `[WifiLink]` line.

Before each Wi-Fi exchange with the phone, the service asks the car's hotspot to no longer offer
U-APSD, a power saving of the phone, nor 802.11n (on an X1 F48, frames acknowledged by the car were
lost inside it during the stutters, [#203](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/203);
the setting holds for the car's whole Wi-Fi and caps its rate at 54 Mbit/s), and writes a
`car access point:` line (service log, always):

| End of the line | Meaning |
|---|---|
| `beacon rebuilt: the phone joins without them` | Done: the phone joins the Wi-Fi without U-APSD or 802.11n |
| `disconnected once and joins again without it` | Done: a device was already on the car's Wi-Fi (a phone that joined it by itself, a phone that came back, a computer, an iPhone on CarPlay); it is disconnected once and joins it again at once without U-APSD |
| `beacon already rebuilt for this hostapd start` | Already done since the last start of the hotspot, even by a service stopped and started again since: the setting alone, without rebuilding the beacon a second time |
| `beacon left, nobody disconnected` | A device was already on the Wi-Fi, but the start of the hotspot could not be recognised: nobody is disconnected (otherwise it would be at every exchange), and that device keeps U-APSD until its next connection |
| `RELOAD refused` | hostapd took the setting but refused to rebuild its beacon, without disconnecting anyone: the phone can still ask for U-APSD; asked again at the next exchange |
| `RELOAD not answered` | hostapd did not answer in time: the beacon may have been rebuilt; not asked again before the next start of the hotspot, so as not to disconnect the phone at every exchange |
| `left on` | hostapd refused one of the two settings or did not answer: the beacon is not rebuilt |
| `no station on 802.11n` | Checked when the phone connects: nobody on the car's Wi-Fi is on 802.11n |
| `a station on 802.11n (rebuild …)` | A device is on 802.11n when the phone connects: the beacon is rebuilt, the connection refused, the phone comes back (twice in a row at most) |
| `still on 802.11n after 2 rebuilds` | Still on 802.11n after two rebuilds: the session starts that way |
| `802.11n not checked` | The list of stations (debugfs) is unreadable: nothing is checked |

The line is written when the service starts, before each Wi-Fi exchange with a phone and, for the check, at
each wireless connection of the phone.

The setting is made in hostapd's memory, never in a file of the car: a restart of the unit, or
of hostapd by the system, puts BMW's back.

This setting is not always enough: this hostapd still grants 802.11n to a device that asks for it (a phone that
kept the old beacon), hence the check when the phone connects.

### The phone's silences and the spacing of pictures

With the logs on, the service also writes a `[Session]` line every 10 seconds of a session, wireless or USB:

```text
[Session] in 10 s: the phone's longest silence 120 ms; video: 298 frames, 41 within 25 ms of the previous one,
38 held (longest 23 ms)
```

| Part | Meaning |
|---|---|
| `longest silence` | Longest time without receiving anything from the phone. Several seconds: the link got stuck |
| `frames` | Pictures received from the phone |
| `within 25 ms of the previous one` | Pictures that arrived less than 25 ms after the previous one: pictures in pairs, of which the screen only draws the second |
| `held`, `longest` | Wireless only: pictures held until 25 ms after the previous one, and the longest wait. Always 0 over USB |

### Clearing the logs

To go back to no logs at all:

```sh
cd /var/local/data/AA && rm -f maintenance app.log app.old.log service.log service.old.log /tmp/entry-aa-service.log
```

## Crash guard

If iDrive goes down three times in 15 minutes less than 30 seconds after loading the app, the app no longer starts
and iDrive comes back without it: the file `/var/local/data/AA/app-guard` counts these loads, and clears itself
after 2 minutes without incident. A load followed by 30 seconds of running no longer counts, unless iDrive
then restarts without the unit restarting: a parked car wakes the unit up for about a minute several times
a night, and these wake-ups turned the app off by the morning ([#261](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/261)). Each line of the file gives the date, the start
of the unit (`/proc/sys/kernel/random/boot_id`) and 1 if the load held. Only those of the last 15 minutes
count: the app starts again by itself at an iDrive start 15 minutes later (and if the cause is
still there, iDrive may go down three more times). The automatic start has the same guard (`bootguard`), a
start followed by 15 seconds of running no longer counting. The file `app.disable`, put there by hand, keeps the app off. To enable it again at once,
after finding the cause:

```sh
rm -f /var/local/data/AA/app.disable /var/local/data/AA/app-guard
reboot
```

## Restarting the unit (trial)

With the car stopped, `aa-supervisor --reboot` restarts the unit as after an update from a USB stick: a reset
asked of the unit's processor (Cortex-M4), as a BMW diagnostic tool does, else the restart from before
(`/sbin/reboot`, about 3 minutes of black screen); refused during an update or after a cut update
(`update-pending`). Tried on the reference G20: the unit restarts about a second after the request, without stopping
the services, as after coding with a BMW tool; everything is written to the flash just before. What it does
is shown at each step. After an update from a USB stick, these lines are also added to
`/var/local/data/AA/update-report.txt` ("restart:").

```sh
LD_LIBRARY_PATH=/usr/local/lib:/opt/hmi/lib:/usr/lib:/lib /opt/aa/aa-supervisor --reboot
```

## Installation status

```sh
ls -la /opt/aa /opt/hmi/data/ro/Plugins/EntryAad /var/local/data/AA
grep -c libEntryAad /proc/$(pidof HmiMain3D)/maps   # plus de 0 : l'iDrive a chargé l'appli
pidof aa-supervisor entry-aad                           # Android Auto en marche
```
