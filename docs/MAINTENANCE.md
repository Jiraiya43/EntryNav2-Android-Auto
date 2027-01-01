# Maintenance and settings

Everything is set through small files in `/var/local/data/AA`, on the data partition: nothing to remount read-write.
A change applies at the next start of Android Auto (menu *Stop Android Auto* then *Start Android Auto*). The commands
are typed in an SSH session on the unit ([installation](INSTALLATION.md#1-copy-the-archive-to-the-car)).

## Settings

The service reads no setting from its environment: its values are fixed, in the code.

| File | Effect |
|---|---|
| `usb` | Present: Android Auto over a USB cable instead of wireless (the menu's *USB cable instead of wireless* box). Empty, or the name of the only socket to watch: see [USB](USB.md) |
| `autostart` | Present: Android Auto starts with iDrive (the menu's *Start automatically* box) |
| `kombi-off` | Present: nothing is sent to the cluster or the head-up display (Ethernet on the G series or MOST on the F series); on an F series without BMW navigation, `0x52/00` is given back and the created fields are released so they stop showing (the F20 cluster keeps the objects). Removing `kombi-off` takes effect at the next Android Auto session ([compatibility](COMPATIBILITY.md#arrows-on-the-f-series-cluster)) |
| `kombi-nav.shown` | Written by the service: an arrow may still be on the Ethernet cluster, which the next start clears. Not empty on a car without BMW navigation: the handle of the guidance instance the service created there, used again at the next start ([below](#a-guidance-instance-on-the-cluster)). Deleted, a new instance is asked for |
| `kombi-most-layout` | Written by the service on an F series with a MOST cluster: the cluster's MOST address, and on a car without BMW navigation the handles of the guidance fields the service created. A field layout an older version may have written there is still tried first; nothing is learned from a BMW route ([compatibility](COMPATIBILITY.md#arrows-on-the-f-series-cluster)). Deleted, it is written again once the cluster is found; damaged, it is ignored then written again. On a car without navigation whose cluster keeps the created objects (the F20's does), deleting it, or going back to a version older than the box below (which drops the handles), leaves the arrows blank until the cluster drops the objects |
| `kombi-most-create` | Present: experimental, on an F series coded without BMW navigation whose MOST cluster has no guidance fields, the service creates them itself once Android Auto guides (the menu's *Arrows without navigation (exp.)* box, off by default: the head unit restarted by itself during the trials, cause not found; [compatibility](COMPATIBILITY.md#arrows-on-the-f-series-cluster)). Read every second: unticked, what was created goes at once and nothing more is sent to it; ticked, Android Auto restarts so that it takes effect. Changes nothing on a car with the navigation or on a G series |
| `gps-telephone` | Present: the phone keeps its own GPS, the car's is not passed on (the menu's *Use the phone's GPS* box). Worth trying on a car without BMW factory navigation whose position drifts: such a car may have no GPS antenna (the service log says which, [below](#the-cars-speed-engine-type-and-navigation-coding)). Never ticked by the service itself |
| `larger-text` | Present: Android Auto draws its text and icons larger, the density told to the phone being 160 instead of 140 (the menu's *Larger text and icons* box) |
| `android-auto-sound` | Present: experimental, the car plays the phone's music and guidance itself, as it plays CarPlay's, instead of over Bluetooth; uncompressed over the same Wi-Fi as the picture (the menu's *Android Auto sound (experimental)* box, see [below](#android-auto-sound-experimental)). Absent: over the car's Bluetooth, as always |
| `maintenance` | Present: the app and the service keep their logs (the menu's *Keep logs* box, see [Logs](#logs)) |
| `vehicle-id` | Written by the service at its first start: the identity the phone files this car under (a random UUID; nothing read from the car, never its VIN), sent at every connection. Deleted or damaged, a new one is drawn at the next start and the phone meets the car as a new car. Before each installation had its own, every installation sent `3b9e7d52-1c4f-4a8e-b6d0-5f2a9c81e4b3`: written in the file by hand, the car stays the one the phone knew, for a single equipped car only (two cars under it are one car for the phone). A file that cannot be read is left as it is; when none can be kept, that old identity is sent. The service log's `[SDR] ServiceDiscovery identity` line says which: `own vehicle id` or `shared vehicle id` |
| `update-report.txt` | Written by the update from a USB stick ([installation](INSTALLATION.md#from-a-usb-stick-without-a-pc)): what its last check or installation found and did. Copied with the logs |
| `update-pending` | Present during the few seconds when an update from a USB stick puts its files in place, or after a power cut at that moment: the next update reads it to finish. Do not touch it, except after a reinstallation over SSH, which makes it useless |

Example, turn the guidance on the cluster off, then back on:

```sh
touch /var/local/data/AA/kombi-off
rm /var/local/data/AA/kombi-off
```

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

## One guidance at a time

**Tested on PC only.** iDrive lets CarPlay and the BMW navigation guide one at a time: it tells the iPhone when a BMW
guidance starts or ends, its map key does not open the iPhone's maps during a BMW guidance, and it stops the BMW
guidance when the iPhone's starts. The service does all three the Android Auto way, from the question the cluster
arrows already ask the BMW navigation every 2 s (D-Bus `getGuidanceActiveAttribute`).

When the phone starts guiding while the BMW navigation guides (Google Maps or Waze asks the navigation focus, or its
guidance state turns active), the service stops the BMW guidance and the phone keeps the focus (*projected*):

- The stop is the one iDrive's own request becomes inside the navigation. For the iPhone, iDrive sends `StopGuidance`
  to the navigation over MOST (function `0x275`, *StartResultAck*, its sender handle as the only parameter), and only
  while the navigation says it guides; the navigation's vMOST adapter turns it into the D-Bus call `stopGuiding` on
  the object the cluster arrows already read, and answers iDrive once that call is answered. The service makes that
  D-Bus call itself: nothing is sent on the car's MOST network, and iDrive learns that the guidance ended as for any
  other end (the navigation's adapter reports the change).
- Once per start of the phone's guidance (a rerouting is no start), on a reading of the BMW navigation just before,
  and only if it guides: never without a BMW guidance. iDrive does not look at a route calculation in progress for
  CarPlay's stop either: a destination only being calculated is no guidance, nothing is stopped.
- If it still guides 5 s later, one more stop; if it still guides 5 s after that, it is left guiding, the phone is
  told *native* once, unrequested, and nothing more is stopped until that BMW guidance ends.
- iDrive's map key follows the BMW guidance, as iDrive's own rule for CarPlay does: with iDrive while it guides, back
  to Android Auto's navigation once it is stopped.
- A BMW route started while the phone guides is the user's: it wins as before (the phone is told *native*), until the
  phone's next start of guidance.

While the BMW navigation guides and is not stopped (a guidance kept through the stops):

- The phone's navigation focus requests are answered *native*: the car's navigation guides. A phone given the focus
  during this session is told so once, unrequested, when the BMW guidance starts.
- iDrive's map key stays with iDrive, which opens the BMW map; Android Auto steps aside as for MENU, and its row in
  iDrive's menu brings it back. That key is MAP on a G-style controller and NAV on an F-style one, as iDrive decides
  for CarPlay; a G-style NAV still opens Android Auto's navigation.
- The cluster arrows give way, as before.

When the BMW guidance ends, nothing is sent: the phone's next request gets the focus back, and the map key opens
Android Auto's navigation again. An unknown state (the navigation does not answer) counts as no guidance: nothing is
stopped, everything is as before. On the car's buses, the stop is the only new message: one D-Bus call, at most two per
start of the phone's guidance.

| Line | When |
|---|---|
| `[KombiNav] BMW navigation: guiding, Android Auto arrows paused`, `[KombiNav] BMW navigation: not guiding` | The BMW guidance starts or ends (read every 2 s; after a stop, the end shows here) |
| `[AASession] >>> NavigationFocusRequest (type=2) -> NavigationFocusResponse(PROJECTED, the car's navigation stops guiding for the phone's) sent` | The phone starts guiding during a BMW guidance: its stop is asked |
| `[AASession] the phone guides, the car's navigation stops guiding for it: navigation focus PROJECTED, told to the phone unrequested` | The same, started by the phone's guidance state, for a phone told `NATIVE` before |
| `[KombiNav] BMW guidance stop 1 of 2 for the phone's guidance: the navigation answered` | The stop sent and answered; `no answer from the navigation, ` and the D-Bus error otherwise |
| `[KombiNav] BMW guidance stop 2 of 2 for the phone's guidance: …` | Still guiding 5 s after the first |
| `[KombiNav] BMW navigation still guides 5 s after stop 2 of 2: left guiding, the phone told so`, then `[AASession] the car's navigation kept guiding: navigation focus NATIVE, told to the phone unrequested` | Still guiding 5 s after the second: left guiding |
| `[AASession] the car's navigation guides: navigation focus NATIVE, told to the phone unrequested` | A BMW guidance starts while the phone holds the focus |
| `[AASession] >>> NavigationFocusRequest (type=2) -> NavigationFocusResponse(NATIVE, the car's navigation guides) sent` | A request of the phone during a BMW guidance not stopped (`PROJECTED` without a BMW guidance, as before) |
| `[AASession] the car's navigation stopped guiding: navigation focus PROJECTED again at the phone's next request` | It ends after the phone was told `NATIVE` |
| `[Knob] key MAP left to iDrive (not sent to AA)`, then `[ServiceApp] key MAP: AA picture aside, iDrive takes the screen back (the Android Auto row brings it back)` | The map key pressed during a BMW guidance (`NAV` on an F-style controller) |

To be checked in a car, with *Keep logs* ticked:

1. A BMW route guiding, then a guidance started in Google Maps: the `PROJECTED, the car's navigation stops guiding`
   line, then `BMW guidance stop 1 of 2 for the phone's guidance: the navigation answered` and, within 2 s,
   `BMW navigation: not guiding`. Does iDrive's map drop its route and the BMW voice stop? Does Maps guide, with its
   voice prompts, and do the cluster arrows come back?
2. The same with Waze (its `nav status ch10: msg 0x8003 (… bytes) guidance ACTIVE` line may come first).
3. Then the map key: Android Auto's navigation. Then a BMW route started again in iDrive while Maps guides: the
   `navigation focus NATIVE, told to the phone unrequested` line, no stop; the map key stays with iDrive.
4. Any `stop 2 of 2` or `still guides` line: please send the logs (and what iDrive showed).
5. A Google Maps guidance, then a BMW route started in iDrive: the `told to the phone unrequested` line within a few
   seconds; nothing stopped. Does Maps end its guidance and its voice prompts, or carry on?
6. No BMW route during the whole drive: only `PROJECTED` answers, no stop line, the map key as before.

## A guidance instance on the cluster

On a car with an Ethernet cluster and without BMW navigation, the cluster has no guidance instance to draw the arrows
on, and the service asks it for one. An F40's cluster gave it, took the whole route, and showed nothing for want of
coding ([compatibility](COMPATIBILITY.md#arrows-on-an-ethernet-cluster-without-bmw-navigation)).
What came of it is at the end of the `[KombiNav] graph: … FAILED at request 1` line, after the refusal
(`method 0x0009: reply type 0x81 return code 0x21`):

| End of the line | Meaning |
|---|---|
| `; instance created: handle 0x…, … configuration(s), answer of … byte(s): 0000…` | Created. The answer's first 256 bytes follow in hexadecimal; nothing in them is personal. The next line says `the whole graph again on the instance just created`, then `graph: 97 request(s) sent` means the cluster took the whole route |
| `; instance refused: method 0x0001: reply type 0x81 return code 0x…, …` | Refused, with the cluster's code: `0x22` for the names or the version, `0x09` for a message it cannot read |
| `; instance not created: no reply (…)`, `connection closed by the KOMBI` | No usable answer |
| `; instance created without a handle, answer of …` | An answer too short to hold a handle |
| `; no other instance asked for` | One was already asked for on this connection, or three since the service started |
| `; no instance created: the car's coding doesn't say it has no BMW navigation` | Nothing was asked: see `navigation coding:` in `app.log` |

At the next start, the `cluster/HUD arrows ON; KOMBI … handle 0x…` line adds `(created by an earlier run)`.

When the whole route is sent and nothing shows, look at the cluster's coding
([compatibility](COMPATIBILITY.md#arrows-on-an-ethernet-cluster-without-bmw-navigation)).

To be checked in a car without BMW navigation, with *Keep logs* ticked: a Google Maps guidance, the arrow and the
distance on the cluster; Android Auto stopped then started from the menu, and a guidance again; the same after the car
slept. Both logs are needed.

## The roundabout exit on the cluster

**Tested on PC only.** At a roundabout, the road line of the cluster and the head-up display starts with the exit to
take: `Sortie 2 - Rue A`. Its word follows iDrive's language, as the app's menu does: *Ausfahrt* in German, *Exit* in
English, *Salida* in Spanish, *Uscita* in Italian, *Sortie* in French, *Saída* in Portuguese, *Zjazd* in Polish, *Çıkış* in Turkish.
In iDrive's other languages it is in English, Russian included (the app's menu is in English there too), and so it is
until the app has read the language. The words are short and come first: the road name after them is what the field
cuts (30 characters on the F series' MOST cluster).

The app reads iDrive's language where iDrive publishes it for apps, the car data property `vehicle.language` (only
read), writes it to `/tmp/entry-aad-language` for a service started later, and tells a running service at once. A
language changed in iDrive's settings shows at the next drawing of the arrow, on the same roundabout too.

| Line | When |
|---|---|
| `CDS vehicle.language = '{"language":6}' -> language 6 (fr-FR), written, told to the service` (`app.log`) | The language when the app starts, then at each change: 8 lines at most per start of iDrive. `no service to tell` while Android Auto is off |
| `[ServiceApp] iDrive language 6 (fr-FR) from the iDrive app, was 3: the cluster's roundabout exit reads "Sortie <n>"` | The service hears a change; `from the last known state` when it starts. 8 lines at most per start |
| `[Main] iDrive language not read from /tmp/entry-aad-language: …` | The service starts without it (the app has not read the language): English until the app gives it |

iDrive numbers its languages: 1 German, 2 English (UK), 3 English (US), 4 Spanish, 5 Italian, 6 French, 14 Russian,
15 French (Canada), 16 Spanish (US), 17 Portuguese, 18 Polish, 20 Turkish; `other` in the lines for the rest.

On the F series' MOST cluster, where the service draws the arrow itself, the exit's arrow leaves the ring where the exit
is, to the nearest 45 degrees, and the way to it is thick on the ring: seen on an F20's cluster on the way in
([#508](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/508)). Once on the ring, the phone only says to leave
it, without the exit's angle: the arrow of the way in stays until then (tested on PC only; in 1.2.0-rc.12 it went, and
three triangles took its place). When the phone never gave the angle, the picture on the way in has three arrows round
the ring and no exit, and on the ring an arrow off it. The line `[KombiMost] maneuver: direction 15 (exit at 90), …` has
the angle: 90 is the right in right-hand traffic, 180 ahead, 270 the left; `(leave it)` is the arrow off the ring, and
without either the phone gave none on the way in.

To be checked in a car, with *Keep logs* ticked: the `CDS vehicle.language` line in `app.log` with iDrive's language;
a roundabout during a Google Maps guidance, its exit in that language on the cluster; iDrive's language changed during
the guidance, the next arrow in the new one.

## Android Auto sound (experimental)

Off by default, experimental, tried in several cars since 0.13.0-rc.22. Ticked, the phone sends its music and its
guidance prompts over the Android Auto link instead of Bluetooth audio, and the service plays them through the car the way BMW's
CarPlay plays its own: it asks the car's ConnectionMaster (MOST block `0x03`) for CarPlay's routes, `0x315` for the
music, `0x31A` for each prompt and `0x319` for the Assistant's voice, then writes the sound to the ALSA outputs CarPlay
writes to (`entertainment`, `carplay_alt` and `tts`, `/etc/asound.conf`). Calls stay on Bluetooth. The service reads
the box when it starts: changed while Android Auto runs, it stops Android Auto and starts it again.

The sound travels over the same 2.4 GHz Wi-Fi link as the picture, uncompressed: about 1.5 Mbit/s for the music
(48 kHz stereo) and up to 0.8 Mbit/s more during a prompt. That is little for a good link, but
it may make a link that already lags (see [Wi-Fi quality](#wi-fi-quality)) lag more: with a slow wireless picture,
leave the box unticked.

The music's rate. The car's DSP runs at 44.1 kHz (`pcm_slave.dirana_slave` in `/etc/asound.conf`: 8 channels, S32), and
`entertainment` is a `plug` on its channels 0 and 1: written at 44.1 kHz it only converts the sample format, at any
other rate it resamples with ALSA's linear converter (the car has no other). CarPlay asks for 44.1 kHz (`CARPLAY`'s
table of streams, `?samplerate=44100&channels=2`). The phone, though, sends its music at 48 kHz only: offered 44.1 kHz
first, then 48 kHz, an Android phone closed every session before setting its sound up, with an error on its screen (a
G20, December 2026). So the box's description offers the music the template's one configuration, 48 kHz stereo, byte
for byte, and a start that names another configuration is not played. Without the box, the description is the one of
before, byte for byte.

The service then converts the music to 44.1 kHz itself and opens the output at 44.1 kHz, as BMW's CarPlay writes its
own, so that the `plug` converts nothing. ALSA's linear interpolation, which the `plug` would use on 48 kHz, dulls the
high notes and folds what lies above them back into the music: a 10 kHz tone comes out with a 6.1 kHz one only 22 dB
below it. The service's converter (`core/rate_converter.hpp`) is a polyphase filter of 64 input frames per output
frame: flat to 20 kHz within 0.05 dB, and what would fold below 20 kHz at least 85 dB down (measured on the PC by
`tests/test_rate_converter.cpp`: 90 dB clean at 10 kHz, 92 dB at 15 kHz). The music is half a millisecond later, for
about 5.6 million multiply-adds a second. With *Keep logs*, the `music output entertainment opened (44100 Hz, 2 ch, the
phone's 48000 Hz converted, written at real-time priority)` line, and at the output's closing how many samples the
conversion clipped so far, if any (a loud recording's peaks between its samples, beyond 16 bits). The music's acks count
in bytes of 44.1 kHz.

The music's writing thread runs at a real-time priority from the output's first opening: `SCHED_RR` 71 in the processor
group `cgUserTwo`, which the car's `/etc/bootwart.conf` gives to the thread that does the same job in BMW's CarPlay
(each group of `/etc/cgconfig.conf` has so much real-time running a second, after which its real-time threads are
stopped; the service itself runs in the system programs' group, `cgSystem`). The car's outputs hold only 46
ms of sound (`/etc/asound.conf`: a buffer of 2048 frames at 44.1 kHz), and at a normal priority that thread came 30 ms
late or more 47 times in two evenings in a car, which cuts the music; never at a real-time one there. On an F20
([#393](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/393)) it still let the output run dry, 39 times in
four minutes with 100 ms of sound or more waiting, for a cause not found. So nothing should hold it up: it waits for
room 15 ms at most at a time (a wake-up that ALSA's timer loses costs that, no longer a cut), it takes the sound from a
queue that never allocates, its lock lends its priority to the thread that holds it, and it asks for both again after a
cut if the system took the priority back. In an F45 and an F40 (1.2.0-alpha.5, 27 minutes of music), never more than
23 ms went by between two writes. The opening and closing lines say `written at real-time priority`, `real-time
priority refused` (the system's answer: it then writes at a normal priority), or `real-time priority given up` (the
thread turned without writing, a wait that said "room" while the write took nothing: it would starve every other
thread, so it gives the priority up for good and sleeps at each such turn).

The Assistant's voice. The phone sends it on the same channel as the navigation prompts (channel 8: the description
has no other sink for speech). A prompt that starts while the phone's microphone is open (the Assistant listens), or
within 5 s after it closed (its answer), is taken for the Assistant's voice: it asks `0x319`, CarPlay's route for Siri
(source `0x86`, speech class in iDrive's table of sources), and plays on `tts` (the DSP's channel 5, mono), as Siri
does; every other prompt asks `0x31A` and plays on `carplay_alt` as before. `0x319` is given back 1.5 s after the
voice, as a prompt's route. A route already held keeps the prompt that starts within its 1.5 s, whichever it is. During
a call (iDrive's call status), or when someone else holds `0x319` (an iPhone's Siri), the voice takes `0x31A`, as
before. If the car refuses `0x319`, does not answer for it, or `tts` does not open within 10 s (another player holding
it), the voice of the moment goes on with `0x31A` and `0x319` is not asked again until Android Auto restarts; sound
through Android Auto itself is not refused for that.

`0x319` is also what silences the radio. The phone says when its Assistant starts and ends (`VoiceSessionRequest`), so
from the moment the car's capture is open to that end the service keeps the route, whether the Assistant speaks,
listens or thinks, as CarPlay keeps Siri's. Before 1.2.0 it went back 1.5 s after the Assistant's tone, and the radio
played over the question ([#530](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/530)). It is not asked
before the capture is open: with `0x319` in the table the car's microphone is busy (19 times in 20 in a G20's logs),
while a capture opened first goes on under it (21 times in 21 there). When the Assistant asks something back, the route
goes back first, the capture opens, and the route is asked again: for that moment, 0.7 s on a PC with the car's delays,
the radio is heard and the microphone is not. The phone's tone starts meanwhile, and plays on `0x31A`: on `0x319` it
would keep the microphone waiting until its end. A call ends it, as does a capture that fails under it (then for good,
until Android Auto restarts), or, should the phone never say the end, 30 s after the Assistant last spoke or listened
(two minutes after it last spoke, if the phone leaves its microphone open). In an F45, one question went as meant, over
the phone's music; with the radio on, or with a question the Assistant asks back, only on a PC so far.

Bluetooth stays the fallback. The phone is offered its sound over Android Auto only when the car's sound library loads,
the controller reader runs, the ConnectionMaster has given its table at the start of the service without CarPlay's
routes in use (an iPhone on CarPlay), the last table read shows them still free, and something serves CarPlay's audio
source when the session starts (next paragraph); otherwise the session is described as without the box. One line of the
service log says why, once per start of the service: `[CarAudio] sound through Android Auto refused: <reason>; media and
guidance over Bluetooth`. A reason that holds for one session only (`CARPLAY` not running, nothing serving the source
yet, CarPlay's routes held, the controller reader not started 5 s after the service) is said once too, in the same line,
without taking the place of the first. For each session, the `[SDR]` line says `dropped channel 9 (media over
Bluetooth)` or `kept channel 9 (media over Android Auto)`.

Cars without BMW's CarPlay (no Wi-Fi in the unit, or CarPlay not activated). The car connects those routes only to a
source that answers, AuxiliaryInput `24.70`, which BMW's `CARPLAY` serves. Where nobody does, the service serves it. It
is never taken from CarPlay: activated in a unit with Wi-Fi, or once anything came from it, the source is `CARPLAY`'s
for the whole run, and `vmostd` refuses a source another program owns. Otherwise the service reads it at its start, and
registers it as its own when it stays silent: for 3 s (1 s in a unit without Wi-Fi) when iDrive says that CarPlay is not
activated (`BMW's CarPlay: off` in the `brand:` line of `app.log`), and not before the unit's first minute when that is
not known. Phones are connected only once that is settled, 5 s after the service's start at the latest, so that the
first session has its sound; one that connects before the source is ready keeps Bluetooth until it is connected again.
The `[CarPlay] copy of CarPlay's source 24.70: ...` line then comes a second time: `given back, nobody answered there
(CarPlay is not activated in this car): the source is ours`, or `OK (0); ...; nobody answered there, but it is not ours:
` with why. When Android Auto stops, the car's last requests are answered, then the source is given back. Tried in an
F20 and an F30 without CarPlay: the music, the prompts over the FM radio, a call
([#454](https://github.com/Jiraiya43/EntryNav2-Android-Auto/pull/454)); the reading of CarPlay's activation, on PC only.

With *Keep logs* ticked as well (the `maintenance` file), the service log follows the exchange with the car, one
`[CarAudio]` line per step; without it, nothing more than the line above. Connection numbers are in hexadecimal.

| Line | When |
|---|---|
| `table at start: 001 058`, `table at session start: 001 058` | The ConnectionMaster's table, at the service's start and at each session. `table at start: 315 058; left by the last service: 315 001`: the last service was killed, its music's route (`0x315`, taken from the radio `0x001`) is given back next |
| `table changed: 315 058` | While a route is held, when the table read every 3 s has changed (not every 3 s) |
| `asks 0x315 (handle 0xea00)` | A route asked: `0x315` music, `0x31a` prompt, `0x319` the Assistant's voice |
| `build of 0x315 granted after 5230 ms, 3 ProcessingAck`, `build of 0x315 refused after 40 ms: ErrorAck 41` | The car's answer, its delay, its `ProcessingAck`s or the bytes of its error. `(nothing connected in the last table)` after it: the car's sound was probably off, and then the refusal does not count |
| `0x315: no answer 15000 ms after the request, 2 ProcessingAck`, `0x315: vmostd never took the request` | No answer in time |
| `0x315 took the place of 0x001`, `0x315: what it took the place of is not known (2 entertainment sources left)` | The source the music replaced |
| `0x315 left the table, not asked again: another source took it`, `... the audio knob was pressed`, `... asked again 3 times already`, `... no table to compare`; `0x31a left the table: another source took it` | A route gone by the driver's doing, or left gone: the phone is told |
| `0x315 left the table, no other source in its place: asked again in 2000 ms (1 of 3)`, `... the source iDrive brought back in its place: ...` | The car dropped the music's route, or iDrive brought its last source back in its place just after the phone came: asked again. A source that comes while it waits shows in the next `table changed` line |
| `gives back 0x315: builds 0x001 again (handle 0xea01)`, `gives back 0x315: removes it (handle 0xea02, try 1 of 3)` | A route given back |
| `rebuild of 0x001 granted after 480 ms, 0 ProcessingAck`, `removal of 0x315 refused after 30 ms: ErrorAck 41` | Its answer |
| `0x315 gone from the table`, `0x315 still listed after giving it back`, `0x315: no table after giving it back` | The check that follows |
| `build of 0x315 given up (handle 0xea00): granted all the same, removed again` | A build answered after it was given up |
| `vmostd did not take the request (build): again in 500 ms` | A request `vmostd` refused to send |
| `vMOST link lost: nothing more can be asked` | The link gone |
| `music output entertainment opened (44100 Hz, 2 ch, the phone's 48000 Hz converted, written at real-time priority)`, `music output entertainment closed (written at real-time priority)` (or `closed (12 samples clipped by the conversion so far, ...)`), `prompt output carplay_alt opened (16000 Hz, 1 ch)`, `prompt output tts opened (16000 Hz, 1 ch)`, `prompt output tts closed` | An output opened or closed: the music at the car's 44.1 kHz, with the samples a loud recording's peaks took beyond 16 bits if any, a prompt at the phone's rate; `tts` for the Assistant's voice |
| `0x319 not asked again: the car refused its speech route; the Assistant's voice on 0x31a` (`the car did not answer for its speech route`, `the car's speech output did not open`) | `0x319` given up until Android Auto restarts |
| `music: the phone named configuration 2, not offered: not played` | The phone's music started at a configuration the description did not offer |

During a session the sound never ends or delays Android Auto:

- While a route is held, the ConnectionMaster's table is read every 3 s. Another source picked in iDrive (radio,
  Bluetooth audio, USB, or anything else) takes the music's route: once the route has been seen in the table, its
  leaving it with a connection that was not there (of any class, CarPlay's prompt route and ours aside), or within 5 s
  of the audio knob pressed (the sound switched off), closes the output at once and tells the phone it lost the sound,
  so it pauses. Playing again on the phone asks for the route again. A music route granted but never listed within
  10 s is given back, as below.
- The music's route leaving the table with nothing new in its place is the car dropping it (its sound system
  restarted, the engine stopped and started with the phone connected): the output closes, and the route is asked for
  again 2 s later, three times per session at most; after that, the phone is told it lost the sound. Until it is
  asked, every table that comes is compared the same way, the one read just before asking included: a new connection,
  the audio knob, or no table at all leaves it gone and tells the phone. Asked again, the source it first took the
  place of stays the one connected again at the end; left gone, nothing is connected for it, now or at the end
  (silence is safer than overriding a driver who switched the sound off).
- One new connection is not taken for the driver's choice. iDrive brings its last source back by itself once the
  phone's Bluetooth audio is there, a few seconds after the phone came: when the music had already started, that
  source took its route and the music stopped until the driver played it again (#393). An entertainment source in
  the route's place within 30 s of the session's start is taken for that, once per session, when the driver did
  nothing iDrive takes since Android Auto last took the screen, nor in the last 5 s: no key left to iDrive, no turn,
  push or tilt of the controller and no touch while Android Auto was not on screen, no audio knob. The route is then
  asked for again 2 s later, as when the car drops it, and that source is the one connected again at the end. The
  service does not see a favourite key, the steering wheel's source key or a spoken command: a source picked that
  way in those 30 s is taken back once, and stays the second time.
- The music that the switch itself paused plays on. A phone that plays over the car's Bluetooth when it comes goes on
  over Android Auto: the service asks for `0x315`, Bluetooth audio (`0x0C7`) loses its place, and the phone pauses its
  music 0.05 to 0.4 s later, before the car even answered, until the driver plays it again. So on a G20 at 17 of 20
  such starts, and on another G20 and a MINI F55; at none of 15 with the radio, or no source, before. The service then
  sends the phone the "play" key once (Android's `KEYCODE_MEDIA_PLAY`, 126, never the toggle), 0.4 s after the car's
  table lists `0x315` (`platform/music_resume.hpp`): the phone plays again about a second after it paused. Only when
  the phone said it was playing at the request (`media status ch12: state 2`) and paused within 2 s of it (`state 3`),
  at the start of a session (its first 30 s), and nothing else may be behind that pause: no touch, key or controller
  since, in Android Auto or in iDrive, no call (nor in the last 10 s), no Assistant, the route not refused, taken or
  lost. A phone that was not playing, or says nothing of it, is sent nothing. When iDrive brings its Bluetooth audio
  back (above), the second switch may pause the phone too: once per switch then, twice a session at most. In the log,
  the session's `key -> phone: key=126 down (sent)`, and with *Keep logs* `played on after
  Bluetooth` on the next `[Session]` line. Seen in an F40, over the cable.
- The music pauses while the car is muted, and plays on when the sound comes back, as iDrive does with its own Bluetooth
  audio ([#393](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/393), `platform/mute_pause.hpp`). The mute is
  read, not guessed from the audio knob: it is connection `0x008` in the car's table, beside `0x315`, 0.2 to 0.5 s after
  the press (21 presses out of 21 in the logs of two G20s). The phone is sent the "pause" key
  (`KEYCODE_MEDIA_PAUSE`, 127), then the "play" key once `0x008` has left, by a second press or a volume step. Only if
  the phone said it was playing, and only what the mute did is undone: played on, stopped or changed by the driver
  meanwhile, another source picked in iDrive or the end of the session, and nothing is sent. A car already muted
  when the music comes is left alone. While the Assistant listens or answers, and during a call, the play waits: a
  phone paused by this key before a call stays paused after it
  ([#545](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/545), an F20, where the music never came back). A
  phone told to play that says it does and pauses again by itself within 2 s (the same F20) is told once more, 0.4 s
  after that pause, unless the driver, a call or the Assistant had a hand in it. In the log: `table
  changed: 008 …`, then `key -> phone: key=127 down (sent)` and `key=126`. Works in an F20 and an F40.
- The phone's music is acked as the car plays it, not as it arrives: a message is acked once what the car's output
  still has to take, up to the end of that message, is the music's base latency (below) less 100 ms or less: 700 ms over
  the unit's own Wi-Fi, 100 ms over USB (in bytes of the music's format). What the music clock's latency is above its
  base is added, so that a message stays acked about a tenth of a second after it came as that latency grows. With that
  lead, its music's window is widened to 32 messages (`max_unacked`, the music only, only with the box): ten messages
  of 10 ms are 100 ms of music per round trip of the link, too little once round trips reach 100 ms. The phone keeps
  the lead and its window ahead of the car and no more, and sends as fast as the car plays, whatever its own clock;
  over the Wi-Fi, round trips up to 300 ms are not heard. A message the car cannot take yet (its route not
  granted, its output closed) is acked a second after it came, so that the phone slows down but never stops; how many,
  with *Keep logs*, ends the `[Session]` line (below). Prompts are acked as they arrive (their route may keep them
  waiting); the picture as before.
- The music is played on the phone's clock, as CarPlay plays its own (`platform/music_clock.hpp`): the phone stamps
  each message of its music when it reads it, and the service has each one heard a base latency after the quickest way it
  could have come through the link (the least "arrived less stamp" seen), silence where sound the phone lost is
  missing, the playing rate within 0.5 % of the phone's clock so that the two never drift apart. That base is 0.8 s
  over the unit's own Wi-Fi, whose music comes 0.3 to 1.7 s late a few times per drive, and 0.2 s over USB, a cable or
  a wireless dongle: not less, as the phone sends its music in pieces of about 43 ms and the car's output holds only
  46 ms. A stall of the link shorter than that is not heard; a pause, a skip or a new track is heard that much later.
  Sound that comes later than that is not dropped: after the gap, it is heard late, and the latency grows by what it
  was late (CarPlay's jitter buffer re-buffers the same way), up to 2 s, so that the same stall does not cut the music
  twice. A phone whose radio slowed may send its music slower than it plays for a few seconds: at the second message
  that comes late within 3 s, no less late than the first, 0.2 s more of sound is waited for, once, instead of a hole
  before every message ([#79](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/79); on the arrivals of 33 such
  dips logged in a G20, 14 cuts instead of 33). 30 s after the last such message the latency comes back to its base, a
  millisecond each second (the music a thousandth faster meanwhile, which is not heard). Past 2 s, what comes late is
  dropped. A new stream (after a pause) starts at the base. A phone whose music is not stamped is played as it comes,
  after a second gathered. How many cuts, with *Keep logs*, ends the `[Session]` line, with the clock's figures (below).
- While the phone's picture weighs what a video does (150 kB a second or more for 3 s: a map or a list weighs a few
  tens, `platform/picture_load.hpp`) and the car stands still (in park, the parking brake on, or its wheels at 0 at a
  red light in a car with BMW's GPS; what the picture weighs is counted again at each stop), each picture waits
  until the sound read with it is heard (`platform/picture_delay.hpp`): the phone stamps its picture and its music on
  one clock (measured on a G20: 22 to 24 ms apart, steady), so a video's lips and sound come out together. Touches on
  the picture then act 0.8 s later over the Wi-Fi, 0.2 s over USB. A map in motion weighs as much as a video: in
  drive, pictures are never held.
  Lists and menus gone through weigh as much too: nothing is a video while the driver turns, presses or touches
  something in Android Auto, nor in the 2 s after, so that its screens follow at once.
  `[Session]` says `a video: N frame(s) held, N ms at most, on the music's clock`, or `a video (the car not standing
  still)`.
- A route refused or not answered (15 s for the music, 4 s for a prompt or the Assistant's voice, whose `0x319` only
  falls back to `0x31A` as said above; each `ProcessingAck` gives the car that time
  again, 30 s at most; a request `vmostd` keeps refusing counts from its first try), or an output that does not open
  within 10 s: what was asked is given back and the session goes on. The music stops and the phone is told it lost the
  sound; a prompt refused is not heard, nor are the next prompts of the session (the phone is not told: Android Auto
  has no loss for its prompts alone). The next sessions use Bluetooth until Android Auto is started again. Which
  `ErrorAck` codes would mean a passing refusal (during a call, an announcement) is not known on this car: every
  refusal counts, but one.
- The car's sound switched off is that one: with the ignition off and the phone still connected, the car drops every
  connection, its table is empty, and a route asked then is refused (seen twice on a G20: `ErrorAck 07 01 03 15`). The
  phone is told it lost the sound, and that is all: with the ignition on again, playing on the phone asks for the route
  as before, and the next prompts ask for theirs. The tables of the 2 s after a refusal decide: one read at once, one
  at the end, and those the car sends as its connections go; one of them empty, or a route granted meanwhile, and the
  refusal does not count.
- The steering wheel's track buttons (ControlElementsMFL `15.02` function `0x511`): while the car plays the phone's
  music, iDrive counts it as CarPlay's and hands them to CarPlay, where no phone is, so the service sends the phone
  the next or previous track itself, when the button is released, as iDrive does with Bluetooth audio; a press held a
  second or more changes nothing (iDrive seeks then; seeking is not done). Their status is read only with the box
  ticked (one `Get` at the start, which opens `vmostd`'s filter, in the same `[Knob]` line as the phone button's), and
  sent only while the music's route is held: never with Bluetooth audio, where iDrive skips by itself. Each one sent
  gives a `[Knob] -> AA WHEEL_NEXT code=87` (or `WHEEL_PREVIOUS code=88`) line. With the box ticked, the log also
  says what the wheel sends, a few lines each per start: the buttons' statuses (`[Knob] track rocker: status 2 (up),
  op 0xc`), an error the car gives to a read (`steering wheel 15.02 function 0x511: error 0x03 from the car`), the
  wheel's other functions, and why a press was not sent (`track rocker: WHEEL_NEXT not sent, ...`). No status line
  at all: the car sent nothing on that function. The other inputs iDrive skips with are read once too (one `[Knob]
  the other skip inputs, read (Get) ...` line), so that a car whose track buttons are not `0x511` shows which they
  are: the wheel's `0x512` (voice), `0x513`, `0xC30` and `0xC31` (its thumbwheel) among its other functions, and the
  centre console's skip buttons (`centre console skip buttons 15.0c function 0xc07: status 2 (right), op 0xc`).
- The steering wheel's thumbwheel, and the track buttons of a MINI, which send the same (`0xC30`, below `7f` one way,
  above it the other; `0xC31`, `01` pressed), are iDrive's in a car whose BMW CarPlay is activated: they open its own
  track selection on the cluster or the head-up display, a press confirms, and
  [iDrive's skip decision](#idrives-own-skip-decision) reaches the phone. The service sends nothing for them. Seen with
  the phone's music in a G20, an X2 F39 and an F31; on a MINI F56 the selection opens too, no log has its press yet. How
  it opens depends on the car: on an F20, with Bluetooth audio, a press opens it and a turn chooses.
- Where BMW's CarPlay is not activated (`app.log`: `brand: … BMW's CarPlay: off`), iDrive has no player for this music,
  so no selection to open: nothing at all happened on a MINI F56
  ([#516](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/516)). There the service takes them, on the terms
  of the track buttons above: one turn, however long, or one press of a MINI's button changes one track, the way iDrive
  does it with Bluetooth audio (below `7f` the next track, above it the previous), and the next one counts once the
  wheel has been still for 0.4 s. Each one sent gives a `[Knob] -> AA THUMBWHEEL_NEXT code=87` (or
  `THUMBWHEEL_PREVIOUS code=88`) line. A short press of the wheel, or OK, pauses the music or plays it on when released
  (`THUMBWHEEL_PRESS code=85`); held a second or more, or pressed while turning, it does nothing. iDrive scrolls the
  cluster's lists with the wheel, and they open from its phone, MODE and voice buttons: for 12 s after one of those, and
  after each turn or press meanwhile, the wheel leaves the music alone; so it does during a call. Tried in an F20.
- The first music of a start, when nothing played in the car before it: `0x315` is given back as soon as the car lists
  it, and asked again at once, the output closed meanwhile. It takes about 0.6 s, once per start of the service, and
  that music may lose a fraction of a second at its start. Without it, that track selection shows no track until the
  music takes the route again, a whole drive long on a G20: iDrive tells the cluster what plays when its current player
  changes or when a player comes or goes, and after a drive that ended on the phone's music it starts with CarPlay as
  its current player already, waiting for an iPhone. Read in iDrive's program (`202111011321`), not measured in a car.
  In line with that G20's logs: the selection showed *Apple CarPlay* and the tracks where the music took the place of a
  source, nothing where it took the place of none. An X2 F39 (`202402191339`) showed them in that case too, its music
  having come 53 s after the start, when iDrive's players still come. On that G20 with 1.2.0-rc.14, at two starts out
  of two, `0x315` was back 0.4 and 0.7 s later, and each turn and press of the wheel then changed the track, which it
  had not done with 1.2.0-rc.12 the same evening. Not where the service
  serves CarPlay's source itself. A car that keeps `0x315` plays it as it is, a second request it refuses is sent once
  more 2 s later, and a source picked meanwhile is left alone. The `[CarAudio]` line: `gives back 0x315: removes it
  (…), asked again at once for iDrive's track menu`.
- What `CARPLAY` tells iDrive while the music plays (CarPlay's source `0x24/0x70`), since iDrive sends its own skips
  there and the service cannot read them (a copy of a block only gives what the block says, never what is asked of
  it): one `[CarPlay]` line with its device record, which says how iDrive skips (`iAP2PlaybackControl 0xce0`, which
  `CARPLAY` never answers, with an iPhone met since the car started; `TrackInformation 0x434 increment and decrement`
  otherwise), then each `TrackInformation 24.70 0x434: status, ...` line with the time since the wheel's last
  release, 20 lines at most: such a status right after each press shows iDrive's skip reached `CARPLAY`.
- The vMOST link lost: nothing can be sent to the car any more. The outputs close, the phone is told it lost the sound,
  and the next sessions use Bluetooth; a route the car holds stays built until the driver picks a source in iDrive, or
  Android Auto starts again (below).
- A prompt is played at once or not at all: what waited more than 1.5 s for its route (a slow `ProcessingAck`) is
  dropped when its output opens, and a new prompt drops what the last one left.
- An output closes as soon as its route goes, and after 1.5 s without sound (music paused), so that the Bluetooth or USB
  player can open it. A route is given back only once its output is closed.
- At the end of the session or when Android Auto stops, the entertainment source the music's route took the place of
  (read from the ConnectionMaster's table; a navigation prompt or an announcement leaving the table meanwhile does not
  count) is connected again; if it is not known, `0x315` is removed. A prompt's route is given back 1.5 s after the
  prompt, once its output has played it. A route being asked when Android Auto stops is removed at once, and its
  build remembered until 30 s after it was sent: granted after its removal (the car answering out of order), it is
  removed again; Android Auto's stop waits for it, 6 s at most. After each giving back the table is read: a route still
  listed, or one whose answer never came, is removed again, three requests in all; still listed, or never a table,
  after the third, sound through Android Auto is refused for what follows.
- A service that is killed gives nothing back: its routes stay in the car's table, and the next one took them for an
  iPhone's on CarPlay, so there was no sound through Android Auto until the unit restarted
  ([#521](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/521)). The service now keeps the routes the car
  holds for it in `/tmp/entry-aad-sound-routes` (`315 001`: `0x315`, taken from the radio), written before each route is
  asked for and removed once the last is seen gone; in memory, so it goes with the unit's power, as the car's table
  does. The next service gives back the ones its first table still lists, as at a stop, before anything else, and then
  asks for its own. It cannot tell one case: an iPhone that took CarPlay's route since the crash has its sound cut once
  when Android Auto starts.

What it sends on the car's network, all over MOST through `vmostd`, on the controller reader's connection; nothing else,
and no BMW file is changed:

| Message | When |
|---|---|
| Shadow registration of block `0x03` instance `0` (a copy of its messages) | When the service starts; removed when it stops |
| `15.02.511` Get (SearchSwitch1, the wheel's track buttons, read only) | When the controller reader starts |
| `15.02.512`, `15.02.513`, `15.02.C30`, `15.02.C31` and `15.0C.C07` Get (the other skip inputs, read only) | When the controller reader starts |
| Shadow registration of block `0x24` instance `0x70` (CarPlay's source, a copy of its messages); `24.70.434` Get and `24.70.CC8` Get `[00 00]` (TrackInformation, DeviceInfo2, read only) | When the controller reader starts; the copy removed when it stops |
| Registration of block `0x24` instance `0x70` as the service's own, and shadow registration of `F3.08` (the audio stream manager), instead of that copy; the answers to the car's requests on `24.70` (`0xCE5`, `0x101`, `0x102`, `0x103`, an error to the others); `F3.08.200` and `F3.08.201` StartResult `[24 70][source][...]` (a source's channels taken, given back) | With the box ticked, only where nobody answered those reads: once per start of the service (above). The channels, then the block, given back when Android Auto stops |
| `24.70.C9D` Get (CurrentAudioFileInfo, read only) | With the box ticked: when the controller reader starts; once the music leaves the route, at the end of the session and when Android Auto stops, if ours was shown (`CARPLAY` then gives iDrive its own) |
| `24.70.C9D` Status to `0xFFFF` `[00 01][01 2A]` then the title, artist and album (`[00]`, UTF-16BE, `[00 00]` each) | With the box ticked, while the phone's music is on the route: each new track, a second apart at most; again after `CARPLAY`'s own |
| `03.00.C03` Get `[00 00]` (HighSyncConnectionTableExt) | When the service starts, at each session, before asking `0x315`, after a route is granted (again 0.5 s later while it is not listed), every 3 s while a route is held, after each giving back |
| `03.00.053` StartResultAck `[handle][03 15]` (BuildHighSyncConnection) | The phone's music starts; again at once after the first one of a start that took the place of nothing (above); 2 s after the car dropped it with nothing new in its place (3 times a session at most) |
| `03.00.053` StartResultAck `[handle][03 1A]` | A prompt starts |
| `03.00.053` StartResultAck `[handle][03 19]` | The Assistant listens (its microphone open, until its end) or its voice starts (the microphone open, or its answer within 5 s), not during a call, until the car refuses it once (as `CARPLAY` builds it for Siri) |
| `03.00.053` StartResultAck `[handle][previous connection]` | End, or the start after a service was killed: the entertainment source `0x315` took the place of, connected again |
| `03.00.054` StartResultAck `[handle][03 15]`, `[handle][03 1A]` or `[handle][03 19]` (RemoveHighSyncConnection) | End, failure, 1.5 s after a prompt or the Assistant's voice, the Assistant's end; the first `0x315` of a start that took the place of nothing (above); again (3 requests at most) while the table still lists it; again when a build given up is granted late; at the start, those a killed service left |

The handles are `0xEA00` to `0xEAFF` (CarPlay's are `0xC3nn`). A request `vmostd` does not take is sent again 500 ms
later, while the connection holds. The sound itself goes to the ALSA outputs, and the phone gets an unsolicited audio focus loss over Android Auto
when the car takes the sound back.

To be checked in a car first, in this order, car parked:

1. Music: `0x315` granted (`ProcessingAck` then `ResultAck`), its delay, the sound heard, the volume knob acting on it.
2. Stop Android Auto: the source from before (radio, Bluetooth audio, USB) comes back by itself.
3. A guidance prompt over the radio, then over the phone's music: its delay, whether the music is lowered under it.
4. A call during the music: on Bluetooth as before, the music back after it.
5. Radio picked in iDrive while the phone's music plays: the phone pauses.
6. Car switched off with the music playing, then started without the phone: the source iDrive takes back.
7. Engine stopped and started with the phone connected and its music playing: `0x315` asked again (the
   `[CarAudio]` line above with *Keep logs*), the music back by itself. Then the audio knob pressed with the music
   playing: if the car removes `0x315`, the phone pauses and nothing is asked again.
8. The music's first sound with Android Auto on screen: Android Auto stays. Should iDrive raise its own media screen
   when `0x315` is built, Android Auto would step aside as for a hard key: `app.log` names the screen
   (`hmi.graphicalContext`).
9. The steering wheel's track buttons with the phone's music: next and previous track, once each per press; its
   thumbwheel, or a MINI's track buttons: iDrive's track selection opens, a press confirms, one track; the same on the
   drive after one that ended on the phone's music, with nothing played in the car before it. In a car without BMW's
   CarPlay: one turn, or one press of a MINI's button, one track, and the wheel pressed, or OK, pauses the music, then
   plays it on. With the box unticked (Bluetooth audio), as before, one track per press. If nothing skips: the `[Knob]`
   lines say what the wheel and the centre console sent, and the `[CarPlay]` lines whether iDrive's skip reached
   `CARPLAY`.
10. An iPhone on CarPlay in the same car: CarPlay unchanged.
11. MEDIA and the cluster while the phone's music plays: iDrive believes CarPlay plays, so MEDIA may open CarPlay's
    empty screen and the cluster may show no source.
12. The music's rate, with *Keep logs*: `kept channel 9 (media over Android Auto)`, then `music output entertainment
    opened (44100 Hz, 2 ch, the phone's 48000 Hz converted)`; Android Auto starts as with 0.13.0-rc.23, and the music
    plays at its right speed and pitch, without crackles or gaps. A phone that names a configuration not offered: `music: the phone named configuration …, not offered: not
    played`.
13. The Assistant, radio playing, with *Keep logs*: a question, then its answer heard, the radio silent from the tone to
    the end; the lines `asks 0x319`, `build of 0x319 granted after … ms`, `prompt output tts opened (16000 Hz, 1 ch)`,
    then, once the Assistant is over, `gives back 0x319: removes it` and `0x319 gone from the table`. The same with a
    question it asks back. The answer's volume (the knob during the answer) and how the radio is lowered, against
    a navigation prompt (`asks 0x31a`, `carplay_alt`) and BMW's own voice control. A navigation prompt more than 5 s
    after the Assistant closed: `asks 0x31a`.
14. If `build of 0x319 refused` or `0x319 not asked again` shows: the answer still heard (`asks 0x31a`), and the music
    and the prompts as before; the line's `ErrorAck` bytes tell why.
15. The Assistant during a call, if the phone allows it: `asks 0x31a` only, no `0x319`, the call unchanged.
16. The service killed while the phone's music plays (`pkill -9 entry-aad`), then Android Auto started from the menu:
    `table at start: 315 …; left by the last service: 315 …`, `gives back 0x315 …`, then the music through the car again.

To turn it off: untick the box, or `rm /var/local/data/AA/android-auto-sound` then stop and start Android Auto.

### iDrive's own skip decision

**Tried in a G20**, always on with the *Android Auto sound* box ticked. It is for a car where the track buttons skip
nothing (a rocker that is not `0x511`, statuses that never reach the service). iDrive decides each skip itself,
whatever the input (the wheel's rocker, the centre console's buttons, the cluster's list), and posts it inside
`HmiMain3D` as an event (`CHmiSkipEvent`). When iDrive loads it, the app adds a listener of that event the way iDrive's own skip service does (through
its thread's proc unit, whose two functions are checked in its vtable first; nothing else is touched), reads next or
previous from it and tells the service (`skip next`, `skip prev` on the control channel). The service sends it to the
phone on the rocker's terms: input forwarded, the box ticked, the phone's music on the car's route. The rocker and this
share one gate: the same key from the other one within 700 ms is dropped, and once iDrive's decision has sent a key,
the rocker sends nothing more until Android Auto stops. A long push (iDrive seeks) is not sent. The listener is taken
off when iDrive closes the app.

What it logs:

- `app.log`, once per load: `iDrive skip hook: registered, CHmiSkipEvent group 0x…`, or `not registered, …` with why (`getHmiProcUnit not found`, `no proc unit on this thread`, `CHmiSkipEvent's group not
  found`, `the proc unit's vtable is another layout`). Then one line per skip, 50 at most: `iDrive skip decision: next
  (reason 1), told to the service` (`previous (reason 2)`; `no service to tell` without Android Auto; `reason 3`, `4`
  or `5`: a long push or its end, not sent).
- The service's log: `[Knob] -> AA IDRIVE_NEXT code=87 down=1 delta=0 (iDrive's own skip decision)` (or
  `IDRIVE_PREVIOUS code=88`) for each one sent, 50 at most; `[Knob] iDrive's skip: IDRIVE_NEXT not sent, …` with why,
  16 at most (`sound through Android Auto is off`, `the phone's music is not on the car's sound route`, `the steering
  wheel sent it N ms before`); `track rocker: WHEEL_NEXT not sent, iDrive's own skip sent it N ms before`, and once
  `track rocker: … not sent, nor any rocker key from now on: iDrive's own skip decision reaches the phone (this run)`.

What to check in a car, the box ticked and the phone's music playing: the `registered` line; one track per press of
the wheel's buttons, of the centre console's and of the cluster's list, each with its `IDRIVE_…` line; with Bluetooth
audio (the box unticked), iDrive skipping by itself as before; CarPlay with an iPhone unchanged.

### The steering wheel's voice key: the phone's Assistant

**Tried in a G20**, always on. The steering wheel's voice key reaches iDrive as
`CHmiMFLControllerEvent` key `0x3a`: its press, the same press marked long after 750 ms if still held, then its
release. iDrive's voice command listens to these events and starts at the release of a short press. It ignores a long
press on purpose (its code says so): BMW uses that one for the phone's own voice recognition over Bluetooth. BMW's
CarPlay takes the short press itself, its screen being in front, for Siri.

The app listens to these events the way it listens to iDrive's skip decision, and does what CarPlay does while
Android Auto is on screen:

- At the key's press, which iDrive's voice command ignores, the app takes that command's listener off iDrive's event
  dispatcher. The release never reaches it.
- The release of a short press asks the service for the Assistant: the phone gets its key `SEARCH` (84), which the
  description already declares, pressed and released. Not while the input is not forwarded to Android Auto, nor during
  a call (the phone's keys are iDrive's then).
- The listener is given back at the first press with Android Auto off screen, before the release it acts on: the key
  starts iDrive's voice command again.

Taking it off and giving it back are iDrive's own calls (`doUnregisterEvent`, `doRegisterEvent`), made from inside the
app's listener: iDrive's dispatcher holds its lock there, and defers a removal to the end of the event. The app first
checks that the dispatcher lists that listener, and leaves the key to iDrive when it does not. No iDrive code is changed
and nothing is sent on the car's network. The long press stays iDrive's.

The app asks iDrive for that dispatcher (`CHmiProcUnit::getDispatcher`), and uses it only if it carries the vtable of
iDrive's `CHmiDispatcher`. Its place in the proc unit depends on the iDrive software: `+0xCC` on `202111011321`,
`+0x1AC` on `201811150004`. 1.0.0 read it at `+0xCC` on every software: on an F22 with `201811150004` that was other
memory, and iDrive froze at the press of the voice key with Android Auto on screen and had to be restarted by hand.
1.1.0 then left the key to iDrive on that software and older ones. Asking iDrive for the dispatcher, since 1.2.0-rc.2,
opens the Assistant without a freeze on an F20 and an F22 with that software.

What it logs:

- `app.log`, once per load: `steering wheel voice key: registered, CHmiMFLControllerEvent group 0x…`, or `not
  registered` and why. Then `iDrive's voice dialog listener 0x…, its singleton 0x… (for now), its dispatcher at proc
  unit +0x…, …`, or `not found` and what was missing among its singleton, its function and its dispatcher (the key
  then stays iDrive's).
- `app.log`, the first 30 events of the voice key: `steering wheel voice key: pressed`, `held`, `released after a long
  press` or `released`. A press says what became of iDrive's voice command: `Android Auto on screen: iDrive's voice
  dialog set aside, …`, `Android Auto on screen: a short press asks for the Assistant`, `Android Auto off screen:
  iDrive's voice dialog given back`, `Android Auto off screen: left to iDrive's voice dialog`, or `… not listed on this
  proc unit: left to it`. A release that asks ends with `, the Assistant asked of the service`.
- `service.log`, 30 lines at most: `-> AA VOICE code=84 (the steering wheel's voice key): the Assistant asked`, or
  `steering wheel voice key: the Assistant not asked, …` and why.

What to check in a car:

- Android Auto on screen, a short press: the Assistant (Gemini) opens on the phone and listens, and iDrive's voice
  command does not start.
- Held down: whatever iDrive does with a long press.
- Back on an iDrive screen, a short press: iDrive's voice command, as before.
- During a call: nothing for the phone.

### The track's title on the cluster

**Tried in a G20**, always on with the *Android Auto sound* box ticked. While the car plays the phone's music
(`0x315` held), iDrive believes CarPlay plays, and shows on the cluster's list what `CARPLAY` gives it:
CurrentAudioFileInfo (`0x24/0x70` function `0xC9D`). The service sends the phone's title, artist and
album there itself, as `CARPLAY` writes them (a status to `0xFFFF`: position 1, ResultData `2A`, then the three texts
in UTF-16, 60 characters each at most): at each new track, at most once a second, and again 100 ms after `CARPLAY`'s
own replaced them (a second after the last at the soonest). Once the music leaves the route, the session ends or
Android Auto stops, one read (`Get`) of `0xC9D` asks `CARPLAY` for its own again. The texts never go to a log.

What it logs (`[CarPlay]` lines in the service's log):

- At the start: `the track's details on iDrive's CarPlay source: on; read (Get) 0xc9d sent (0), …`.
- Each track, 50 at most: `track details sent to iDrive as CarPlay's (24.70 0xc9d status, N bytes): title, artist
  and album of N, N and N characters`.
- `CARPLAY`'s own, 5 lines at most, by their header only: `its track details (24.70 0xc9d status), N byte(s),
  position 1, result data …: they replaced ours, sent again` (or `ours kept (the music is not on the route)`, `ours
  not shown`), or `its track details (24.70 0xc9d): error 0x…`. The result data bytes say which fields `CARPLAY`
  sends: other bytes than ours (`2a`: title, artist, album) are worth reporting.
- `CarPlay's own track details asked back (Get 24.70 0xc9d) sent (0): …` with why, 10 at most.

What to check in a car, the phone's music playing through the car: the title on the cluster's list and the head-up
display, a new title at each track; another source picked in iDrive, then CarPlay with an iPhone: their own titles,
nothing left of the phone's.

## The car's speed, engine type and navigation coding

What BMW's CarPlay reads of the car for the iPhone, read the same way for the phone, and what iDrive reads of it for its
own screens, given to the phone's sensors. Seen in the logs of a G20, an F40 and an F45, and on the phone in a MINI
([#259](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/259)):

- **The wheel speed** (Vehicle block `0x05` instance `0`, function `0x621` CarSpeed2: one 16-bit value in 1/64 km/h,
  `0xFFFF` none), the speed CarPlay sends the iPhone ten times a second with its position. CarPlay never reads it:
  it asks the block to notify it of each change, and every 100 ms takes the last value it received, however old.
  The service keeps the last value the same way, from the car's own messages (it asks for no notification: the copy
  of the block and the one read at the start only). While the last value says 0, the position sent stays where the
  car stopped (the last valid fix then, with its altitude), with speed 0 and no heading, until the car sends another
  speed: a receiver drifting at a standstill no longer moves the car on the phone (#265). Some cars send the speed
  only when it changes (an M2 F87 sent none for 70 s at a stop): the 0 then holds the position for the whole stop,
  where a limit of one second let it go a second after each stop. While the value says more, it is the speed sent
  with the receiver's position. `0xFFFF`, no value yet, or the controller reader's connection lost or the reader
  stopped (the last value is forgotten then) changes nothing: the receiver's fix as before. Read only where the
  car's position goes to the phone (its GNSS ring there, the *Use the phone's GPS* box unticked).

  Nothing checks the receiver's own speed against a 0 the car has not renewed: at a standstill, a receiver without a
  good antenna gives jumps, from which the service estimates speeds of several metres a second when the receiver gives
  none, so no threshold was found that a drifting receiver could never pass at a stop. Were a car to stop sending its
  speed while the connection holds, the position would stay where the car last stopped until the next value: report
  it, with the logs.
- **The engine type** (same block, function `0x701` VehiclePartType, its fourth byte), told to the phone as its fuel
  the way CarPlay tells the iPhone: `0`, `4`, `5` petrol, `6`, `7` diesel, `8`, `9` electric (no charging connector:
  the car does not say which); any other value says nothing, and petrol stays.
- **The gear, the parking brake, the odometer, the outside temperature and the fuel**, each to the phone's sensor of
  that name (GEAR, PARKING_BRAKE, ODOMETER, ENVIRONMENT, FUEL), read as iDrive reads them:
  - the gear from `GearBox` (same block, `0x228`: `1` neutral, `2` reverse, `3` park; `4` to `14`, which the car's
    files do not name, as drive; `0` and `15` say nothing) and `ReverseGear` (`0x22C`, `2` reverse);
  - the parking brake from `HandBrake` (`0xCB5`: `2` applied, `1` released), and when it says nothing (`0`, `3`) from
    `StateStandstillFunctions` (`0xD01`, first byte `1` applied), as iDrive's speed lock does;
  - the odometer from `MileageKM` (`0xCA0`, in km);
  - the outside temperature from the Climate block (`0x71` instance `0`, function `0x256` TemperatureExterior: value
    / 2 - 40 degrees Celsius, up to `250`, so -40 to +85);
  - the fuel from the cluster (KombiInterface block `0xE0` instance `0`, function `0x512` RangeTankStatus): the range in
    km (`0xFFF` none) and the reserve warning, both only when its reserve byte is `0` (no) or `1` (reserve), as iDrive's
    on-board computer takes them. The tank's level comes too, but nothing in the car's files gives its unit, and
    nothing on the unit knows the tank's size: it is logged, not sent (the phone wants a percentage).

  A sensor is declared to the phone only once the car gave a value for it since the service started (a value that
  comes after a phone connected is declared at its next connection). While a value says nothing, or once the controller
  reader lost its connection, the phone is told the sensor is unavailable, never left on a stale value. The driving
  status stays unrestricted (a project choice).
- **The way the car faces**, to the phone's COMPASS sensor (`core/car_heading.hpp`). At a standstill Android Auto
  turns its map with a compass, the phone's own unless the car gives one. Google Maps is known to follow the car's
  compass at a stop, rather than the way the phone lies in the car, only after some driving; not yet seen on our cars.
  The position keeps no heading at a standstill: nothing shows the phone would use one at speed 0. On the unit only the BMW navigation knows the way the car faces at a standstill (its dead reckoning, from a
  gyroscope and the wheel ticks, where it is coded), the receiver's course means nothing below 0.5 m/s, and iDrive's
  files read no compass from any other unit (a compass mirror included). So the compass is the course of the car's
  fixes while the gear says drive, and while the wheel speed holds the position at a standstill (above) that course is
  kept, sent again with each new fix, about once a second (about 1.5 s of validity in Google Maps, about 1 Hz asked by
  Android Auto's integration guide). BMW's CarPlay also keeps the last valid course in the sentence it gives the iPhone
  (`cbCourseSend` @0x1c0320). The heading is forgotten, and the phone told the compass is unavailable, when the fix
  goes, or when the car moves without a course (at each start from a stop for a second or two: it may turn), in
  reverse (the course points behind the car), in neutral, in park or with its gear unknown. It is declared with the
  position, whenever the car's GNSS ring is there, so that it works from the first connection: until the car first
  drives forward with a fix, and whenever the heading is forgotten, the phone is told the compass is unavailable, as
  it is told for the position before its first fix, and keeps its own. It is from true north: the car knows no
  magnetic north, which the phone's own compass gives.
- **The navigation coding**, read by the iDrive app as CarPlay reads it when it starts (the car's persistence key
  `coding/NAVIGATION`, byte 9, low half): variants `1`, `2`, `4`, `6`, `7` and `9` have BMW factory navigation; on any
  other, CarPlay switches the GPS receiver on itself, and the car may have no GPS antenna. Then, if the position
  drifts, tick *Use the phone's GPS*: the service never ticks it, and never switches the receiver on.

The blocks are read on the controller reader's vMOST connection: without that reader (`--input off`), nothing of
this runs. What it sends on the car's network, nothing else, and no BMW file is changed:

| Message | When |
|---|---|
| Shadow registration of block `0x05` instance `0` (a copy of its messages) | When the controller reader starts; removed when it stops |
| `05.00.621` Get (CarSpeed2, read only) | Once, when the controller reader starts, if the car's position goes to the phone: it opens `vmostd`'s filter for the speed's messages |
| `05.00.701` Get (VehiclePartType, read only) | Once, when the controller reader starts |
| `05.00.228`, `05.00.22C`, `05.00.CB5`, `05.00.D01`, `05.00.CA0` Get (GearBox, ReverseGear, HandBrake, StateStandstillFunctions, MileageKM, read only) | Once each, when the controller reader starts |
| Shadow registration of block `0x71` instance `0` (Climate) and of block `0xE0` instance `0` (the cluster's KombiInterface) | When the controller reader starts; removed when it stops |
| `71.00.256` Get (TemperatureExterior, read only) | Once, when the controller reader starts |
| `E0.00.512` Get, position `0x0000` (RangeTankStatus, read only, the position iDrive's car data asks) | Once, when the controller reader starts |

Service log, always (one line each at most per start, a summary at the end):

| Line | Meaning |
|---|---|
| `[GPS] car GNSS source (BMW navigation, CarPlay): present, read only; no BMW factory navigation (coding variant 0): if the position drifts, tick Use the phone's GPS` | The navigation coding the iDrive app read (`BMW factory navigation (coding variant 4)`, or `factory navigation not read` without the app's file) |
| `[Vehicle] 05.00: shadow OK (0); read (Get) of 0x621 wheel speed sent (0), 0x701 engine type sent (0)` | The copy and the reads at the start |
| `[Vehicle] car data: 05.00 read (Get) of 0x228 0x22c 0xcb5 0xd01 0xca0 sent (0); 71.00 shadow OK (0), read of 0x256 sent (0); e0.00 shadow OK (0), read of 0x512 sent (0)` | The other reads and copies at the start |
| `[Vehicle] first wheel speed: 0x0000 = 0.0 km/h, sent with the car's position` | The first speed came: `vmostd` lets the copy through |
| `[Vehicle] engine type 6: diesel, told to the phone` | The engine type, and the fuel it gives |
| `[Vehicle] first gear: GearBox 3, ReverseGear none = park (101), for the phone's sensor` | The first status of each kind of value (`gear`, `parking brake`, `outside temperature`, `odometer`, `tank`), and what it gives the phone (`no information, nothing sent`) |
| `[Vehicle] first tank: reserve 0 (no), range 523 km, level 42 (no unit known: not sent), for the phone's sensor` | The cluster's tank: its reserve, its range and its level as they come |
| `[Vehicle] 05.00 function 0x621 (wheel speed) answered an error: …` | A block refused a read (one line per function) |
| `[GPS] compass: the car's heading known (its course driving forward, kept while it stands still)` | The first heading since the start: a course with the gear in drive |
| `[AASession] car heading (compass) unavailable: no fix, or no course driving forward since the car last moved` | The compass went (`back`: it came back), 20 lines at most per connection: when the phone starts it before the first drive forward, at each start from a stop, and after reversing until the car drives forward |
| `[SDR] sensor source: fuel diesel (read in the car), no EV connector` | At each session: the fuel told to the phone, and where it came from |
| `[SDR] sensors: 7 removed, 1 added, day/night + driving status + the car's odometer, fuel, parking brake, gear, outside temperature; car GPS missing (phone GPS)` | At each session: the car's readings declared to the phone (`1 added`: ENVIRONMENT, which the template lacks) |
| `[AASession] gear: the phone subscribed to the car's reading` | The phone started one of them |
| `[GPS] layout external: speed sent 13.9 m/s (x3.6 = 50 km/h), … (the car's wheel speed)` | Every 30 s with a fix: where the speed sent comes from (`the car stands still: position held`, `the receiver's speed`, `no speed`) |
| `[GPS] wheel speed 0 not renewed for 1000 ms: the position stays held until the car sends another speed, its last value kept as CarPlay keeps it` | Once per stop, 20 at most: the car sends its speed only when it changes, and the hold keeps its last 0 |
| `[Vehicle] summary: wheel_speeds=1234 longest_gap_ms=110 engine_type=6 statuses=57 gear_box=3 reverse_gear=1 hand_brake=2 standstill_brake=-1 outside_raw=110 odometer_km=48213 tank_level=42 reserve=0 range_km=523` | At the end: speeds received, the longest wait between two, the engine type (`-1`: none came), the other statuses received and each one's last raw value (`-1`: none came, or the connection was lost) |

With *Keep logs*, a `[GPS]` line each time the speed starts or stops counting (`wheel speed 0: the position is held
while the car stands still`, `wheel speed 48.3 km/h: sent with the receiver's position`, `no wheel speed (none came,
0xffff, or the controller reader's connection is gone): the receiver's speed, as without it`), 200 at most, and a
`[Vehicle]` line at each change of the gear, the parking
brake, the outside temperature, the odometer or the tank (`gear: GearBox 2, ReverseGear 1 = reverse (102)`), 200 at
most. The app's log says `navigation coding: variant 4, BMW factory navigation` when iDrive starts.

To be checked in a car first, in this order:

1. Car parked, Android Auto started: the `[Vehicle] first wheel speed` line (`vmostd` lets the copy of `0x621` through
   after the read), then the summary's `wheel_speeds` and `longest_gap_ms` after a few minutes. A `longest_gap_ms` of
   tens of seconds is a car that sends its speed only when it changes: at each stop the `[GPS] wheel speed 0 not
   renewed` line, and the position held until the car moves off.
2. Driving at a steady speed with *Keep logs*: the speed in the `[GPS]` lines against the speedometer (the unit: 1/64
   km/h).
3. Stopped at a light with Google Maps open: the arrow stays still, then follows the car as soon as it moves; on the
   M2 F87 of #265 with the *Use the phone's GPS* box unticked, the drift gone.
4. The `[Vehicle] engine type` line on a petrol, a diesel and an electric or plug-in car (i3, a 330e), and the fuel
   Maps proposes.
5. The navigation coding on a car with BMW navigation (the reference G20) and on one without (the M2 F87 of #265): the
   `[GPS] car GNSS source` line and `@info|navigation|` in `aa-supervisor --compat`.
6. An iPhone on CarPlay in the same car: CarPlay unchanged.
7. Car parked, Android Auto started: the `[Vehicle] car data` line (both copies OK, every read sent), then a `[Vehicle]
   first …` line for the gear, the parking brake, the outside temperature, the odometer and the tank. A kind without its
   line does not reach the unit on this car (a block or a function `vmostd` does not let through): the `[SDR] sensors`
   line of the next connection leaves it out.
8. With *Keep logs*, an automatic gearbox through P, R, N, D, then S or M: the `[Vehicle] gear:` lines say park,
   reverse, neutral, drive, and which `GearBox` values S and M give; on a manual car, reverse.
9. The parking brake applied and released, with *Keep logs*: the `[Vehicle] parking brake:` lines, on a car with a
   lever and on one with an electric brake (a G20: through `StateStandstillFunctions` when the contact says nothing).
10. Against the cluster: the outside temperature (`outside_raw` / 2 - 40), the odometer, the range; and the tank's
    `level` against the gauge (full, half, near empty): its unit, litres or a share of the tank, decides whether it can
    go to the phone as its fuel level.
11. Low fuel: `reserve 1 (reserve)` when the cluster warns, and what Google Maps then proposes.
12. The compass, on a car whose position goes to the phone: at the first connection the `[SDR] sensors` line says
    `car GPS available: position and compass`, and parked before any drive the phone keeps its own compass (the
    `[AASession] car heading (compass) unavailable` line). Drive forward 5 to 10 minutes with Google Maps open, the
    phone lying across the car, then stop: the arrow must point the way the car faces, not the phone. Then reverse into
    a space: the `unavailable` line again, and the phone's own compass until the car drives forward. Where the magnetic
    declination is large, how far the map turns from the road at a stop.

## The volume level

Tried in cars: on an F45 and the reference G20, the level came within a fraction of a second of the request below. The
volume pill over Android Auto shows what iDrive's own volume bar shows: the AudioMaster's `VisibleVolumeIndicator` (block `0x20` instance `0`, function `0xC08`), the front screen's
record. The car refuses to have it read: a `Get` is answered with error `0x03` (*function not available*), three times,
at each start of every car whose log we have
([#288](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/288)). iDrive never reads it either: it subscribes
to it, with its own address on the bus, and expects the level in answer, then at each change. The service asks for it
the same way, on the controller reader's connection, so that the first turn of the knob shows the pill; until the
service has a level, a turn dims Android Auto's picture for a moment instead.

The level carries its range. From 0, it is the volume of the music; from 25, the volume of what interrupts it: a call,
a guidance prompt, the Assistant. The pill shows that second one during a call, and when the knob just changed it while
a voice speaks ([#79](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/79)), as iDrive's bar does; it also
comes by itself, without the knob, and then shows nothing. The crossed-out speaker follows the audio knob. With
*Android Auto sound*, the car's own mute, read in its sound table ([`0x008`](#android-auto-sound-experimental)), puts
it right: for a car muted since the last drive, and after the volume of a voice was turned while the music was muted
([#545](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/545)).

What it sends on the car's network, nothing else, and no BMW file is changed:

| Message | When |
|---|---|
| Shadow registration of block `0x20` instance `0` (a copy of its messages) | When the controller reader starts; removed when it stops |
| `20.00.001` Set `[01][the unit's address][0C 08]` (Notification, SetFunction for `0xC08`: the level sent to the unit, as iDrive already asked) | When the controller reader starts; again 16 s, then 32 s, later while no level came, three times in all. Never cleared: that would end iDrive's own |
| `20.00.C08` Get `[01 00]` (the level's first record, read only) | Instead, only when the car's vMOST library does not give the unit's address (`vmostOwnAddrGet`), as before: refused, it still lets the level's changes through, the first one at the first turn of the knob |

Service log:

| Line | Meaning |
|---|---|
| `[Knob] volume level 20.00 function 0xc08: shadow OK; Notification.Set for this unit (0x0100), as iDrive asks for it: sent (0)` | The level asked at the start |
| `[Knob] volume level: 30 (0 to 100)` | A level came: right after the line above, then at each change, 50 lines at most |
| `[ServiceApp] volume level received from the car: pill on` | The first one: from then on a turn of the knob shows the pill (`pill unavailable`: the pill could not be drawn) |
| `[Knob] volume level 20.00 function 0xc08: none 16 s after asking, asked again (2 of 3); …` | No level yet: asked again |
| `[Knob] volume level 20.00 function 0xc08: shadow OK; this unit's address not in the library (-1, 0x0000): read (Get) sent (0), the level comes at its first change` | The read of before, without the unit's address |
| `[Knob] volume level: the AudioMaster answered function 0xc08 with error 0x03 (1 byte(s))` | The car's answer to that read, once; with function `0x001`, an error to a `Notification.Set`, the service's or iDrive's own |
| `[Knob] summary: … volume_levels=12 volume_level_asks=1` | At the end: the levels received, and how many times the level was asked for |

To be checked in a car first:

1. Android Auto started, no key touched: the `Notification.Set` line, then within a second a `volume level:` line and
   `pill on`; `volume_level_asks=1` in the summary.
2. The first turn of the knob with Android Auto on screen: the pill, the picture not dimmed.
3. iDrive's own screens: its volume bar as before, and no bar opening by itself when Android Auto starts.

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
| Android Auto service | `/var/local/data/AA/service.log`, and `service.old.log`; `/tmp/entry-aa-service.log` is a link to it | 2 MB at most each where the partition has 32 MB free (512 KB otherwise), kept after the car goes to sleep |

The service log is on the data partition, like the app's: the supervisor watches it every
5 s, and beyond that size it copies it to `service.old.log` then empties it. One video frame line in 3000, one music
frame line in 900, and past the first 40 the lines of the phone's other serial links (not Android Auto's own) that
close and open again every 12 s one in 40: a kept log lasts an evening's drive. If the partition refuses to open it, it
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
| `held`, `longest` | Pictures held until 25 ms after the previous one, and the longest wait |
| `music: N acked by force` | Only with the *Android Auto sound (experimental)* box: the phone's music messages acked a second after they came, before the car played them (its route not granted, its output closed). Several while the music plays: the car's output is not keeping up |
| `N cut(s)` | Same box: the times the car's music output ran out of sound and more came less than 1.5 s later: the music was cut. With a `longest silence` above 500 ms on the same line, a stall of the link; without, a pause, a skip or the gap between two tracks |
| `played on after Bluetooth` | Same box: the switch from the car's Bluetooth audio paused the phone's music, and the phone was told to play on (see [Android Auto sound](#android-auto-sound-experimental)) |
| `clock +2 ms +70 ppm` | Same box, the music on the phone's clock: heard that late of its time (smoothed), and its playing rate against the car's |
| `latency 800 ms (0 kept late)` | The time after the quickest way at which the music is heard: 800 ms over the unit's own Wi-Fi, 200 ms over USB, more for a while after sound came late and was kept (how many messages since the session started) |
| `silence N ms (N)`, `dropped N ms (N)` | Silence put in where the phone's sound was missing (the start of the music, sound the phone lost), and sound dropped to stay on time (as a rule the start's silence, when the phone reads a burst at once) |
| `moved N`, `jumps N`, `starts N`, `exact N` | Places moved to the phone's stamps, pauses or losses longer than half a second, the phone's clock started over, errors put right exactly once they stayed |
| `picture N kB/s` | What the phone's picture weighed over the last second |
| `a video: N frame(s) held, N ms at most, on the music's clock` | The picture weighed a video and the car stood still: its frames waited for their sound (`(the car not standing still)`: shown as they came) |
| `floors N ms apart` | How far apart the phone's picture and music stamps are: a few tens of ms means one clock |

### The phone's music jumping after a key

With the logs on, the service writes a line when the phone's music jumps less than 3 seconds after the press of a key
it sent to the phone (rotary steps are not keys here), 16 at most per session. The phone tells Android Auto's media
status every second; the service compares it with what it last sent, and never writes the track's title:

```text
[AASession] media status ch12: the phone's music went back to the track before, 380 ms after the car pressed key 23
for it (released after 140 ms)
```

| Part | Meaning |
|---|---|
| `went back to the track before` | The track's details (title, artist, album) are again those shown before the current ones |
| `went to another track` | The track's details changed to others |
| `went back in its track from 95 s to 0 s` | The position in the track went back 3 s or more. A previous track pressed late in a track restarts it; a track change also brings the position back, on a line of its own. Each of the two signs is told once per press |
| `key 23` | The key sent last: 23 the controller's push (`KEYCODE_DPAD_CENTER`), 19 to 22 its tilts, 4 BACK, 84 the voice key, 85 pause or play (the steering wheel's thumbwheel pressed, or a MINI's OK, Android Auto sound without BMW's CarPlay only), 87 and 88 next and previous track (the steering wheel's track buttons, its thumbwheel in the same case, or iDrive's own skip, Android Auto sound only), 65537 MEDIA, 65538 NAV, 65540 COM or the steering wheel's phone button |
| `380 ms after`, `released after 140 ms` | How long after that key's press the sign came, and when its release went (`still held`: not yet) |

It is a diagnostic for [#298](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/298): pressing the
controller on one icon of Android Auto's side bar (the notifications, or the one that swaps the two views) also went to
the previous track. For that press the service only sends the phone key 23, a press then its release; nothing in it
asks for a track. Tick *Keep logs*, start Android Auto, make it happen once, then send `service.log` and `app.log`
together, the time it happened noted. With this line at that moment:

- `iDrive skip decision: previous (reason 2)` in `app.log` (1.0.0 and later): iDrive's own skip service decided it,
  skipping over Bluetooth itself, or through the service with the *Android Auto sound (experimental)* box (key 88 on
  the line then).
- `app.log` with iDrive off Android Auto's blank page then (its last `hold: state 13 focus` line says 0, `Android Auto
  stays, without the hold`, or an iDrive screen in `CDS hmi.graphicalContext` since): the press also reached an iDrive
  screen under Android Auto, whose media buttons skip over Bluetooth.
- Key 88: the service sent the previous track itself; the `[Knob]` lines before it say why (`WHEEL_PREVIOUS`,
  `IDRIVE_PREVIOUS`).
- None of these, iDrive on its blank page (`hold: state 13 focus -> 1` last): the phone's Android Auto skipped by itself
  on key 23.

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
sync
LD_LIBRARY_PATH=/usr/local/lib:/opt/hmi/lib:/usr/lib:/lib /opt/aa/aa-supervisor --reboot || reboot
```

## Restarting the unit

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
grep -c libEntryAad /proc/$(pidof HmiMain3D)/maps   # more than 0: iDrive loaded the app
pidof aa-supervisor entry-aad                           # Android Auto running
```
