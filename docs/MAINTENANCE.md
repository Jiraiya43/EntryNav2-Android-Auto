# Maintenance and settings

Everything is set through small files in `/var/local/data/AA`, on the data partition: nothing to remount read-write.
A change applies at the next start of Android Auto (menu *Stop Android Auto* then *Start Android Auto*). The commands
are typed in an SSH session on the unit ([installation](INSTALLATION.md#1-copy-the-archive-to-the-car)).

## Settings

The service reads no setting from its environment: its values are fixed, in the code.

| File | Effect |
|---|---|
| `vehicle` | The car announced to the phone, one line per setting: `model=…`, `year=…`, `side=left` or `side=right` (driver's side: Android Auto lays out its screen for that side), `fuel=petrol` or `fuel=diesel`. Without this file or without a line: the series coded in the car ("G20", "F56"; "iDrive" if the coding does not say), 2019, the fuel of the car's engine type (petrol, diesel or electric, [below](#the-cars-speed-engine-type-and-navigation-coding); petrol if the car says none), and the side coded in the car (left-hand drive if it is unreadable); a `side=` or `fuel=` line wins over the car. The brand (BMW or MINI) comes from iDrive's coding |
| `usb` | Present: Android Auto over a USB cable instead of wireless (the menu's *USB cable instead of wireless* box). Empty, or the name of the only socket to watch: see [USB](USB.md) |
| `autostart` | Present: Android Auto starts with iDrive (the menu's *Start automatically* box) |
| `entry-direct` | Present: iDrive's *Android Auto* row opens Android Auto directly, instead of its menu |
| `kombi-off` | Present: nothing is sent to the cluster or the head-up display (Ethernet on the G series or MOST on the F series) |
| `kombi-most-layout` | Written by the service on an F series with a MOST cluster: the cluster's address and the fields the BMW navigation uses on it, learned during guidance ([compatibility](COMPATIBILITY.md#arrows-on-the-f-series-cluster)). Deleted, it is learned again at the next BMW guidance; damaged, it is ignored then written again |
| `kombi-single-maneuver` | Present at start: graph limited to the next maneuver, for a cluster that refuses the full route (see below). Without this file: historical graph |
| `gps-telephone` | Present: the phone keeps its own GPS, the car's is not passed on (the menu's *Use the phone's GPS* box). Worth trying on a car without BMW factory navigation whose position drifts: such a car may have no GPS antenna (the service log says which, [below](#the-cars-speed-engine-type-and-navigation-coding)). Never ticked by the service itself |
| `android-auto-sound` | Present: experimental, the car plays the phone's music and guidance itself, as it plays CarPlay's, instead of over Bluetooth; uncompressed over the same Wi-Fi as the picture (the menu's *Android Auto sound (experimental)* box, see [below](#android-auto-sound-experimental)). Absent: over the car's Bluetooth, as always |
| `assistant-car-mic` | Present: experimental, set by hand (no menu box yet), the Assistant hears the car's processed microphone (its echo cancellation and noise reduction, as Siri on CarPlay) instead of the raw one, see [below](#assistant-microphone-processed-by-the-car-experimental). Absent: the raw microphone `mic1`, as always |
| `skip-hook-experimental` | Present: set by hand (no menu box), experimental, read when iDrive loads the app (at the unit's start): the app hears iDrive's own skip decision (wheel, centre console, cluster) and tells the service, which sends it to the phone with the *Android Auto sound (experimental)* box ticked, see [below](#idrives-own-skip-decision-experimental). Absent: as before, only the wheel's track buttons read on vMOST |
| `hud-title-experimental` | Present: set by hand (no menu box), experimental, read when the service starts: with the *Android Auto sound (experimental)* box ticked, the phone's title, artist and album shown on the cluster's list as CarPlay's while the car plays its music, see [below](#the-tracks-title-on-the-cluster-experimental). Absent: nothing sent there, as before |
| `bmw-guidance-keep` | Present: set by hand (no menu box), the BMW guidance is never stopped when the phone starts guiding, as in 0.13.0-rc.23; read at each start of the phone's guidance, no restart needed, see [below](#one-guidance-at-a-time). Absent: the phone's guidance stops the BMW one, as iDrive stops it for CarPlay |
| `maintenance` | Present: the app and the service keep their logs (the menu's *Keep logs* box, see [Logs](#logs)) |
| `update-report.txt` | Written by the update from a USB stick ([installation](INSTALLATION.md#from-a-usb-stick-without-a-pc)): what its last check or installation found and did. Copied with the logs |
| `update-pending` | Present during the few seconds when an update from a USB stick puts its files in place, or after a power cut at that moment: the next update reads it to finish. Do not touch it, except after a reinstallation over SSH, which makes it useless |

Example, turn the guidance on the cluster off, then back on:

```sh
touch /var/local/data/AA/kombi-off
rm /var/local/data/AA/kombi-off
```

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

The `bmw-guidance-keep` file, set by hand and read at each start of the phone's guidance, keeps the BMW guidance:
nothing is ever stopped, everything is as in 0.13.0-rc.23. To try one way and then the other, no restart needed:

```sh
touch /var/local/data/AA/bmw-guidance-keep
rm /var/local/data/AA/bmw-guidance-keep
```

While the BMW navigation guides and is not stopped (the keep file, or a guidance kept through the stops):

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
5. With `touch /var/local/data/AA/bmw-guidance-keep`: a BMW route, then Maps: the
   `NATIVE, the car's navigation guides` line and no `BMW guidance stop` line, as in 0.13.0-rc.23; does the phone
   refuse to guide, or guide anyway (two voices)? Then `rm /var/local/data/AA/bmw-guidance-keep`.
6. A Google Maps guidance, then a BMW route started in iDrive: the `told to the phone unrequested` line within a few
   seconds; nothing stopped. Does Maps end its guidance and its voice prompts, or carry on?
7. No BMW route during the whole drive: only `PROJECTED` answers, no stop line, the map key as before.

## Android Auto sound (experimental)

Off by default, **tested on PC only**: never tried in a car yet. Ticked, the phone sends its music and its guidance
prompts over the Android Auto link instead of Bluetooth audio, and the service plays them through the car the way BMW's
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
phone's 48000 Hz converted)` line, and at the output's closing how many samples the conversion clipped so far, if any
(a loud recording's peaks between its samples, beyond 16 bits). The music's acks count in bytes of 44.1 kHz.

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

Bluetooth stays the fallback. The phone is offered its sound over Android Auto only when the car has Wi-Fi (BMW's
CarPlay runs only there), the car's sound library loads, the controller reader runs, the ConnectionMaster has given its
table at the start of the service without CarPlay's routes in use (an iPhone on CarPlay), the last table read shows
them still free, and BMW's `CARPLAY` program runs when the session starts; otherwise the session is described as
without the box. One line of the service log says why, once per start of the service:
`[CarAudio] sound through Android Auto refused: <reason>; media and guidance over Bluetooth`. A reason that holds for
one session only (`CARPLAY` not running yet, CarPlay's routes held, the controller reader not started 5 s after the
service) is said once too, in the same line, without taking the place of the first. For each session, the `[SDR]` line says `dropped channel 9 (media over Bluetooth)` or
`kept channel 9 (media over Android Auto)`.

With *Keep logs* ticked as well (the `maintenance` file), the service log follows the exchange with the car, one
`[CarAudio]` line per step; without it, nothing more than the line above. Connection numbers are in hexadecimal.

| Line | When |
|---|---|
| `table at start: 001 058`, `table at session start: 001 058` | The ConnectionMaster's table, at the service's start and at each session |
| `table changed: 315 058` | While a route is held, when the table read every 3 s has changed (not every 3 s) |
| `asks 0x315 (handle 0xea00)` | A route asked: `0x315` music, `0x31a` prompt, `0x319` the Assistant's voice |
| `build of 0x315 granted after 5230 ms, 3 ProcessingAck`, `build of 0x315 refused after 40 ms: ErrorAck 41` | The car's answer, its delay, its `ProcessingAck`s or the bytes of its error |
| `0x315: no answer 15000 ms after the request, 2 ProcessingAck`, `0x315: vmostd never took the request` | No answer in time |
| `0x315 took the place of 0x001`, `0x315: what it took the place of is not known (2 entertainment sources left)` | The source the music replaced |
| `0x315 left the table, not asked again: another source took it`, `... the audio knob was pressed`, `... asked again 3 times already`, `... no table to compare`; `0x31a left the table: another source took it` | A route gone by the driver's doing, or left gone: the phone is told |
| `0x315 left the table, no other source in its place: asked again in 2000 ms (1 of 3)` | The car dropped the music's route |
| `gives back 0x315: builds 0x001 again (handle 0xea01)`, `gives back 0x315: removes it (handle 0xea02, try 1 of 3)` | A route given back |
| `rebuild of 0x001 granted after 480 ms, 0 ProcessingAck`, `removal of 0x315 refused after 30 ms: ErrorAck 41` | Its answer |
| `0x315 gone from the table`, `0x315 still listed after giving it back`, `0x315: no table after giving it back` | The check that follows |
| `build of 0x315 given up (handle 0xea00): granted all the same, removed again` | A build answered after it was given up |
| `vmostd did not take the request (build): again in 500 ms` | A request `vmostd` refused to send |
| `vMOST link lost: nothing more can be asked` | The link gone |
| `music output entertainment opened (44100 Hz, 2 ch, the phone's 48000 Hz converted)`, `music output entertainment closed` (or `closed (12 samples clipped by the conversion so far)`), `prompt output carplay_alt opened (16000 Hz, 1 ch)`, `prompt output tts opened (16000 Hz, 1 ch)`, `prompt output tts closed` | An output opened or closed: the music at the car's 44.1 kHz, with the samples a loud recording's peaks took beyond 16 bits if any, a prompt at the phone's rate; `tts` for the Assistant's voice |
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
- The phone's music is acked as the car plays it, not as it arrives: a message is acked once what the car's output
  still has to take, up to the end of that message, is 400 ms or less (in bytes of the music's format). With that
  lead, its music's window is widened to 32 messages (`max_unacked`, the music only, only with the box): ten messages
  of 10 ms are 100 ms of music per round trip of the link, too little once round trips reach 100 ms. The phone keeps
  the lead and its window ahead of the car and no more, and sends as fast as the car plays, whatever its own clock;
  round trips up to 300 ms and a stall of 400 ms are not heard. A message the car cannot take yet (its route not
  granted, its output closed) is acked a second after it came, so that the phone slows down but never stops; how many,
  with *Keep logs*, ends the `[Session]` line (below). Prompts are acked as they arrive (their route may keep them
  waiting); the picture as before.
- A route refused or not answered (15 s for the music, 4 s for a prompt or the Assistant's voice, whose `0x319` only
  falls back to `0x31A` as said above; each `ProcessingAck` gives the car that time
  again, 30 s at most; a request `vmostd` keeps refusing counts from its first try), or an output that does not open
  within 10 s: what was asked is given back and the session goes on. The music stops and the phone is told it lost the
  sound; a prompt refused is not heard, nor are the next prompts of the session (the phone is not told: Android Auto
  has no loss for its prompts alone). The next sessions use Bluetooth until Android Auto is started again. Which
  `ErrorAck` codes would mean a passing refusal (during a call, an announcement) is not known on this car: every
  refusal counts.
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
- What `CARPLAY` tells iDrive while the music plays (CarPlay's source `0x24/0x70`), since iDrive sends its own skips
  there and the service cannot read them (a copy of a block only gives what the block says, never what is asked of
  it): one `[CarPlay]` line with its device record, which says how iDrive skips (`iAP2PlaybackControl 0xce0`, which
  `CARPLAY` never answers, with an iPhone met since the car started; `TrackInformation 0x434 increment and decrement`
  otherwise), then each `TrackInformation 24.70 0x434: status, ...` line with the time since the wheel's last
  release, 20 lines at most: such a status right after each press shows iDrive's skip reached `CARPLAY`.
- The vMOST link lost: nothing can be sent to the car any more. The outputs close, the phone is told it lost the sound,
  and the next sessions use Bluetooth; a route the car holds stays built until the driver picks a source in iDrive.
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

What it sends on the car's network, all over MOST through `vmostd`, on the controller reader's connection; nothing else,
and no BMW file is changed:

| Message | When |
|---|---|
| Shadow registration of block `0x03` instance `0` (a copy of its messages) | When the service starts; removed when it stops |
| `15.02.511` Get (SearchSwitch1, the wheel's track buttons, read only) | When the controller reader starts |
| `15.02.512`, `15.02.513`, `15.02.C30`, `15.02.C31` and `15.0C.C07` Get (the other skip inputs, read only) | When the controller reader starts |
| Shadow registration of block `0x24` instance `0x70` (CarPlay's source, a copy of its messages); `24.70.434` Get and `24.70.CC8` Get `[00 00]` (TrackInformation, DeviceInfo2, read only) | When the controller reader starts; the copy removed when it stops |
| `24.70.C9D` Get (CurrentAudioFileInfo, read only) | Only with `hud-title-experimental`: when the controller reader starts; once the music leaves the route, at the end of the session and when Android Auto stops, if ours was shown (`CARPLAY` then gives iDrive its own) |
| `24.70.C9D` Status to `0xFFFF` `[00 01][01 2A]` then the title, artist and album (`[00]`, UTF-16BE, `[00 00]` each) | Only with `hud-title-experimental`, while the phone's music is on the route: each new track, a second apart at most; again after `CARPLAY`'s own |
| `03.00.C03` Get `[00 00]` (HighSyncConnectionTableExt) | When the service starts, at each session, before asking `0x315`, after a route is granted (again 0.5 s later while it is not listed), every 3 s while a route is held, after each giving back |
| `03.00.053` StartResultAck `[handle][03 15]` (BuildHighSyncConnection) | The phone's music starts; 2 s after the car dropped it with nothing new in its place (3 times a session at most) |
| `03.00.053` StartResultAck `[handle][03 1A]` | A prompt starts |
| `03.00.053` StartResultAck `[handle][03 19]` | The Assistant's voice starts (the microphone open, or its answer within 5 s), not during a call, until the car refuses it once (as `CARPLAY` builds it for Siri) |
| `03.00.053` StartResultAck `[handle][previous connection]` | End: the entertainment source `0x315` took the place of, connected again |
| `03.00.054` StartResultAck `[handle][03 15]`, `[handle][03 1A]` or `[handle][03 19]` (RemoveHighSyncConnection) | End, failure, 1.5 s after a prompt or the Assistant's voice; again (3 requests at most) while the table still lists it; again when a build given up is granted late |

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
9. The steering wheel's track buttons with the phone's music: next and previous track, once each per press; with the
   box unticked (Bluetooth audio), as before, one track per press. If nothing skips: the `[Knob]` lines say what the
   wheel and the centre console sent, and the `[CarPlay]` lines whether iDrive's skip reached `CARPLAY`.
10. An iPhone on CarPlay in the same car: CarPlay unchanged.
11. MEDIA and the cluster while the phone's music plays: iDrive believes CarPlay plays, so MEDIA may open CarPlay's
    empty screen and the cluster may show no source.
12. The music's rate, with *Keep logs*: `kept channel 9 (media over Android Auto)`, then `music output entertainment
    opened (44100 Hz, 2 ch, the phone's 48000 Hz converted)`; Android Auto starts as with 0.13.0-rc.23, and the music
    plays at its right speed and pitch, without crackles or gaps. A phone that names a configuration not offered: `music: the phone named configuration …, not offered: not
    played`.
13. The Assistant, radio playing, with *Keep logs*: a question, then its answer heard; the lines `asks 0x319`, `build of
    0x319 granted after … ms`, `prompt output tts opened (16000 Hz, 1 ch)`, then `gives back 0x319: removes it` and
    `0x319 gone from the table`. The answer's volume (the knob during the answer) and how the radio is lowered, against
    a navigation prompt (`asks 0x31a`, `carplay_alt`) and BMW's own voice control. A navigation prompt more than 5 s
    after the Assistant closed: `asks 0x31a`.
14. If `build of 0x319 refused` or `0x319 not asked again` shows: the answer still heard (`asks 0x31a`), and the music
    and the prompts as before; the line's `ErrorAck` bytes tell why.
15. The Assistant during a call, if the phone allows it: `asks 0x31a` only, no `0x319`, the call unchanged.

To turn it off: untick the box, or `rm /var/local/data/AA/android-auto-sound` then stop and start Android Auto.

### iDrive's own skip decision (experimental)

**Tested on PC only**, off unless set by hand, for a car where the track buttons skip nothing with the box ticked
(a rocker that is not `0x511`, statuses that never reach the service):

```sh
touch /var/local/data/AA/skip-hook-experimental
```

then restart the unit: the app reads the file when iDrive loads it. iDrive decides each skip itself, whatever the input
(the wheel's rocker, the centre console's buttons, the cluster's list), and posts it inside `HmiMain3D` as an event
(`CHmiSkipEvent`). With the file, the app adds a listener of that event the way iDrive's own skip service does (through
its thread's proc unit, whose two functions are checked in its vtable first; nothing else is touched), reads next or
previous from it and tells the service (`skip next`, `skip prev` on the control channel). The service sends it to the
phone on the rocker's terms: input forwarded, the box ticked, the phone's music on the car's route. The rocker and this
share one gate: the same key from the other one within 700 ms is dropped, and once iDrive's decision has sent a key,
the rocker sends nothing more until Android Auto stops. A long push (iDrive seeks) is not sent. The listener is taken
off when iDrive closes the app.

What it logs:

- `app.log`, once per load: `iDrive skip hook (experimental): registered, CHmiSkipEvent group 0x…`, or `not
  registered, …` with why (`getHmiProcUnit not found`, `no proc unit on this thread`, `CHmiSkipEvent's group not
  found`, `the proc unit's vtable is another layout`). Then one line per skip, 50 at most: `iDrive skip decision: next
  (reason 1), told to the service` (`previous (reason 2)`; `no service to tell` without Android Auto; `reason 3`, `4`
  or `5`: a long push or its end, not sent).
- The service's log: `[Knob] -> AA IDRIVE_NEXT code=87 down=1 delta=0 (iDrive's own skip decision)` (or
  `IDRIVE_PREVIOUS code=88`) for each one sent, 50 at most; `[Knob] iDrive's skip: IDRIVE_NEXT not sent, …` with why,
  16 at most (`sound through Android Auto is off`, `the phone's music is not on the car's sound route`, `the track
  rocker sent it N ms before`); `track rocker: WHEEL_NEXT not sent, iDrive's own skip sent it N ms before`, and once
  `track rocker: … not sent, nor any rocker key from now on: iDrive's own skip decision reaches the phone (this run)`.

To be checked in a car, the box ticked and the phone's music playing: the `registered` line; one track per press of the
wheel's buttons, of the centre console's and of the cluster's list, each with its `IDRIVE_…` line; with Bluetooth audio
(the box unticked), iDrive skipping by itself as before; CarPlay with an iPhone unchanged. To turn it off:
`rm /var/local/data/AA/skip-hook-experimental`, then restart the unit.

### The track's title on the cluster (experimental)

**Tested on PC only**, off unless set by hand:

```sh
touch /var/local/data/AA/hud-title-experimental
```

then stop and start Android Auto (the service reads the file at its start). While the car plays the phone's music
(the box ticked, `0x315` held), iDrive believes CarPlay plays, and shows on the cluster's list what `CARPLAY` gives it:
CurrentAudioFileInfo (`0x24/0x70` function `0xC9D`). With the file, the service sends the phone's title, artist and
album there itself, as `CARPLAY` writes them (a status to `0xFFFF`: position 1, ResultData `2A`, then the three texts
in UTF-16, 60 characters each at most): at each new track, at most once a second, and again 100 ms after `CARPLAY`'s
own replaced them (a second after the last at the soonest). Once the music leaves the route, the session ends or
Android Auto stops, one read (`Get`) of `0xC9D` asks `CARPLAY` for its own again. The texts never go to a log.

What it logs (`[CarPlay]` lines in the service's log):

- At the start: `the track's details on iDrive's CarPlay source (experimental): on; read (Get) 0xc9d sent (0), …`.
- Each track, 50 at most: `track details sent to iDrive as CarPlay's (24.70 0xc9d status, N bytes): title, artist
  and album of N, N and N characters`.
- `CARPLAY`'s own, 5 lines at most, by their header only: `its track details (24.70 0xc9d status), N byte(s),
  position 1, result data …: they replaced ours, sent again` (or `ours kept (the music is not on the route)`, `ours
  not shown`), or `its track details (24.70 0xc9d): error 0x…`. The result data bytes say which fields `CARPLAY`
  sends: other bytes than ours (`2a`: title, artist, album) are worth reporting.
- `CarPlay's own track details asked back (Get 24.70 0xc9d) sent (0): …` with why, 10 at most.

To be checked in a car, the phone's music playing through the car: the title on the cluster's list (and the head-up
display, if it shows the source), a new title at each track; another source picked in iDrive, then CarPlay with an
iPhone: their own titles, nothing left of the phone's. To turn it off: `rm /var/local/data/AA/hud-title-experimental`,
then stop and start Android Auto.

## The car's speed, engine type and navigation coding

**Tested on PC only**: never tried in a car yet. What BMW's CarPlay reads of the car for the iPhone, read the same way
for the phone, and what iDrive reads of it for its own screens, given to the phone's sensors:

- **The wheel speed** (Vehicle block `0x05` instance `0`, function `0x621` CarSpeed2: one 16-bit value in 1/64 km/h,
  `0xFFFF` none), the speed CarPlay sends the iPhone ten times a second with its position. While a value less than a
  second old says 0, the position sent stays where the car stopped (the last valid fix then, with its altitude), with
  speed 0 and no heading: a receiver drifting at a standstill no longer moves the car on the phone (#265). While it
  says more, it is the speed sent with the receiver's position. A value a second old or more, `0xFFFF`, or none at all
  changes nothing: the receiver's fix as before. Read only where the car's position goes to the phone (its GNSS ring
  there, the *Use the phone's GPS* box unticked).
- **The engine type** (same block, function `0x701` VehiclePartType, its fourth byte), told to the phone as its fuel
  the way CarPlay tells the iPhone: `0`, `4`, `5` petrol, `6`, `7` diesel, `8`, `9` electric (no charging connector:
  the car does not say which); any other value says nothing, and petrol stays. A `fuel=` line in the `vehicle` file
  wins.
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
| `[Vehicle] engine type 6: diesel, told to the phone unless the vehicle file says fuel=` | The engine type, and the fuel it gives |
| `[Vehicle] first gear: GearBox 3, ReverseGear none = park (101), for the phone's sensor` | The first status of each kind of value (`gear`, `parking brake`, `outside temperature`, `odometer`, `tank`), and what it gives the phone (`no information, nothing sent`) |
| `[Vehicle] first tank: reserve 0 (no), range 523 km, level 42 (no unit known: not sent), for the phone's sensor` | The cluster's tank: its reserve, its range and its level as they come |
| `[Vehicle] 05.00 function 0x621 (wheel speed) answered an error: …` | A block refused a read (one line per function) |
| `[SDR] sensor source: fuel diesel (read in the car), no EV connector` | At each session: the fuel told to the phone, and where it came from |
| `[SDR] sensors: 7 removed, 1 added, day/night + driving status + the car's odometer, fuel, parking brake, gear, outside temperature; car GPS missing (phone GPS)` | At each session: the car's readings declared to the phone (`1 added`: ENVIRONMENT, which the template lacks) |
| `[AASession] gear: the phone subscribed to the car's reading` | The phone started one of them |
| `[GPS] layout external: speed sent 13.9 m/s (x3.6 = 50 km/h), … (the car's wheel speed)` | Every 30 s with a fix: where the speed sent comes from (`the car stands still: position held`, `the receiver's speed`, `no speed`) |
| `[Vehicle] summary: wheel_speeds=1234 longest_gap_ms=110 engine_type=6 statuses=57 gear_box=3 reverse_gear=1 hand_brake=2 standstill_brake=-1 outside_raw=110 odometer_km=48213 tank_level=42 reserve=0 range_km=523` | At the end: speeds received, the longest wait between two, the engine type (`-1`: none came), the other statuses received and each one's last raw value (`-1`: none came, or the connection was lost) |

With *Keep logs*, a `[GPS]` line each time the speed starts or stops counting (`wheel speed 0: the position is held
while the car stands still`, `wheel speed 48.3 km/h: sent with the receiver's position`, `no wheel speed within 1000
ms: the receiver's speed, as without it`), 200 at most, and a `[Vehicle]` line at each change of the gear, the parking
brake, the outside temperature, the odometer or the tank (`gear: GearBox 2, ReverseGear 1 = reverse (102)`), 200 at
most. The app's log says `navigation coding: variant 4, BMW factory navigation` when iDrive starts.

To be checked in a car first, in this order:

1. Car parked, Android Auto started: the `[Vehicle] first wheel speed` line (`vmostd` lets the copy of `0x621` through
   after the read), then the summary's `wheel_speeds` and `longest_gap_ms` after a few minutes: the speed must come at
   least once a second, car stopped included, or nothing is ever held (CarPlay reads it every 100 ms).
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

## Assistant microphone processed by the car (experimental)

Off by default, set by hand (no box in the menu yet), **tested on PC only**: never tried in a car yet. The Assistant
normally hears `mic1`, the car's raw microphone. With this file, at each request of the phone's microphone, the service
asks the car's own speech service for the processed microphone BMW's CarPlay gives Siri: echo cancellation (the music
and the prompts the car plays, above all with *Android Auto sound*) and noise reduction. The service reads the file
when it starts, and needs the controller reader (the default).

What the copy of the car's system shows:

- `micin` (`/usr/local/bin/micin`) serves `SUP_ENT_MICROPHONE`, MOST block `0xF9` instance `0x09`, function `0x200`
  (`AUDIO_CTRL`): a StartResultAck `[handle][type][ctrl][rate][channels][resolution]`, `ctrl` 1 to start a processing
  scenario, 0 to stop it. It answers whoever asked with a ResultAck `[handle][type][ctrl]`, `ctrl` `0xFF` when the
  scenario did not open.
- Its scenarios, by type: 0 `Handsfree_BT` and 1 `Handsfree_Siri` (a call and the voice control of a Bluetooth phone),
  2 `Handsfree_VoIP`, 3 `AmxServerRecognition`, 4 to 6 CarPlay's call, Siri and FaceTime. The speech service (`natp`)
  does the processing and, for type 2, writes the result at 16 kHz mono to the ALSA loopback whose other end,
  `proxy_voip_in`, has Android Auto's microphone format. Type 2 is the one used: it fits that format (CarPlay's run at
  44.1 kHz) and does not claim to be CarPlay.
- `micin` holds one scenario at a time: a start while one is open changes nothing and still answers yes; a stop closes
  only the type it names. A call on the car's Bluetooth opens its own from `btmtel`'s downlink (`0xF9.06.200`): while
  ours is open, `micin` would skip it.

So the service:

- asks nothing during a call (iDrive's call status, or `btmtel`'s downlink on), while CarPlay's routes (`0x315`,
  `0x317` to `0x31A`) are in the ConnectionMaster's table (an iPhone on CarPlay; with *Android Auto sound*, its own
  routes aside), or while `proxy_voip_in` is busy (CarPlay or BMW's telematics using `micin`): `mic1` for that request;
- otherwise starts type 2, reads `proxy_voip_in` once `micin` says yes, and stops it when the phone closes the
  microphone;
- keeps `mic1` until the next start of Android Auto when `micin` refuses, does not answer within 1 s (the stop is sent
  all the same), or `proxy_voip_in` gives only silence for 1 s after the yes;
- gives the rest of the request to `mic1` and stops the scenario at once when a call begins; a call's downlink seen
  while ours may still be open is started again after our stop, as `micin` would have started it;
- at its start, when the loopback is free, no call is in progress and `btmtel` says no downlink is on, stops a type 2
  scenario that an earlier run, killed during a request, may have left.

What it sends on the car's network, all over MOST through `vmostd`, on the controller reader's connection; nothing
else, and no BMW file is changed:

| Message | When |
|---|---|
| Shadow registration of `0xF9.09` (`micin`), `0xF9.06` (`btmtel`) and, without *Android Auto sound*, `0x03.00` | When the service starts; removed when it stops |
| `F9.06.200` Get (`btmtel`'s downlink, read only) | When the service starts |
| `03.00.C03` Get `[00 00]` (the ConnectionMaster's table, read only) | At each request, without *Android Auto sound* (with it, that box's last table is used) |
| `F9.09.200` StartResultAck `[handle][02][01][10][01][02]` | Each request, once the checks pass |
| `F9.09.200` StartResultAck `[handle][02][00][00][00][00]` | The microphone closed, a failure, a call, Android Auto stopping; once at the start for an earlier run's leftover |
| `F9.09.200` StartResultAck `[handle][type][01][10][01][02]` | A call's downlink seen while ours may still have been open: its scenario, after our stop |

The handles are `0xEB00` to `0xEBFF` (CarPlay's are `0xC3nn`, *Android Auto sound*'s `0xEAnn`). A request `vmostd`
does not take is sent again 200 ms later.

To turn it on, then stop and start Android Auto from its menu:

```sh
touch /var/local/data/AA/assistant-car-mic
```

To turn it off: `rm /var/local/data/AA/assistant-car-mic`, then stop and start Android Auto.

With *Keep logs*, the service log says which microphone each request of the phone got, in one line:

```text
[Mic] request: proxy_voip_in, the car's processed microphone (micin answered in 80 ms, first sound after 40 ms; 4200 ms captured, 0 error(s))
[Mic] request: mic1, not the car's processed microphone: a phone call is in progress
[Mic] request: proxy_voip_in for 980 ms, then mic1: proxy_voip_in gave only silence for 1 s (off until Android Auto restarts)
```

A request on `mic1` also has the usual `open for the phone (mic1)` and `closed (…)` lines. At the start, the `[Mic]`
ready line names `proxy_voip_in`, and `[CarMic]` lines follow the exchange step by step: `copies: micin on, btmtel on,
…`, `start sent (0xEB00)`, `micin started the scenario in 80 ms`, `stop sent`, `btmtel's downlink 1 on`, `the
downlink's scenario (type 0) asked again`, `refused: …`, `taken back: …`.

To be checked in a car first, car parked, *Keep logs* ticked, in this order:

1. Start: the `ready` line names `proxy_voip_in`; `[CarMic] copies: micin on, btmtel on`; a `stop of a scenario an
   earlier run may have left sent` line.
2. The Assistant, radio off: `[Mic] request: proxy_voip_in, …`, the question understood; the delay of `micin`'s answer
   and of the first sound; the first words said right after the tone heard. `micin` rewrites `/tmp/imctrl` (5 bytes,
   `00 10 01 02 …` for ours) each time it opens a scenario: `ls -l /tmp/imctrl` and `od -An -tx1 /tmp/imctrl` show it
   followed the request.
3. The same with loud music (radio, then with *Android Auto sound*), then with the windows open or the fan high:
   recognition compared with the file removed.
4. The car's sound during the Assistant: music volume, prompts and chimes as without the file.
5. The Assistant during a call: `a phone call is in progress`, the call unchanged.
6. A call coming in while speaking to the Assistant, then "call <a contact>" said to the Assistant: each call heard
   both ways as usual; with the first, `taken back` and, if the call's downlink came while ours was open, `the
   downlink's scenario (type 0) asked again`.
7. The phone's voice control from the steering wheel, if it opens: as before.
8. An iPhone on CarPlay in the same car: Siri and CarPlay's calls unchanged.

What is not proven from the copy, and is checked by the steps above: that `micin`'s answers reach the service through
`vmostd`'s copy, as the ConnectionMaster's do (otherwise each first request ends with `micin did not answer within 1 s`
and `mic1`); that the speech service writes type 2's sound to the loopback and cancels the echo of what the speakers
play (otherwise `gave only silence`, or no gain in step 3). If the service is killed during a request, the scenario
stays open in `micin` until the next start of Android Auto, which stops it; a Bluetooth call in between could get no
processing.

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
| `music: N acked by force` | Only with the *Android Auto sound (experimental)* box: the phone's music messages acked a second after they came, before the car played them (its route not granted, its output closed). Several while the music plays: the car's output is not keeping up |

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
