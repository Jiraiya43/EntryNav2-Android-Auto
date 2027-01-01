# Changelog

> [!NOTE]
> Up to 0.13.0-rc.19 the project was documented in French, and this changelog was a translation. The French
> changelog, no longer updated, is in the
> [1.0.0 sources](https://github.com/Jiraiya43/EntryNav2-Android-Auto/blob/v1.0.0/CHANGELOG.fr.md).

All notable changes to this project. Format inspired by [Keep a Changelog](https://keepachangelog.com/en/1.1.0/),
versions follow [SemVer](https://semver.org/).

Each version states whether it was **tried in a car** or only **tested on a PC** (PC tests and ARM programs under
QEMU with the car's libraries).

## [Unreleased]

## [1.2.0] - 2027-01-01 · PC

Stable version: the programs of 1.2.0-rc.16, nothing added. Since 1.1.0, for a driver: Android Auto's arrows show on the
cluster or the head-up display of many more F-series cars and MINIs. *Android Auto sound* plays the phone's music as
BMW's CarPlay plays an iPhone's, works in cars without BMW's CarPlay or without Wi-Fi too, and its tracks are changed
with iDrive's own selection on the steering wheel. Android Auto keeps the screen and the controller when the phone
arrives, and the steering wheel's voice key opens the Assistant on iDrive software of 2018 too. Tested on PC, and
published before a drive with this version, at the maintainer's decision. More than twenty cars ran one of its release
candidates or test builds: the reference G20 (iDrive software `202111011321`, wireless) up to 1.2.0-rc.14; an F31, an
F45, an X2 F39 and two F20 1.2.0-rc.15. The five fixes of 1.2.0-rc.16 have not been seen in a car yet. Each line below
says in which car a change was seen; the sections of the release candidates, from 1.2.0-rc.2 on, have the details.
Installs from a USB stick on a car that runs 0.13.0-rc.10 or later.

### Added

- *Arrows without navigation (exp.)* box, off by default: Android Auto's arrow, street and distance on the cluster of an
  F-series car coded without BMW navigation. By oguzkarcan. Tried in an F20 and a MINI F56 JCW
  ([#381](https://github.com/Jiraiya43/EntryNav2-Android-Auto/pull/381)).
- *Android Auto sound* in cars without BMW's CarPlay, and with units without Wi-Fi: the box had no effect there. First
  written by oguzkarcan. Tried in an F20 and an X2 F39
  ([#488](https://github.com/Jiraiya43/EntryNav2-Android-Auto/pull/488)).
- With *Android Auto sound*, the phone's music pauses while the car is muted and plays on when the sound comes back.
  Idea of xexu059. Tried in two F20 and an F40 ([#512](https://github.com/Jiraiya43/EntryNav2-Android-Auto/pull/512)).
- *Larger text and icons* box, for the 6.5" screens. Idea of oguzkarcan. Tested on PC only
  ([#437](https://github.com/Jiraiya43/EntryNav2-Android-Auto/pull/437)).
- Turkish in the menu. By oguzkarcan, tried in his F20
  ([#444](https://github.com/Jiraiya43/EntryNav2-Android-Auto/pull/444)).

### Changed

- *Android Auto sound*: the music keeps to the phone's clock, 0.8 s late over Wi-Fi and 0.2 s over USB, so that a short
  stall of the link is not heard, and a video on the car's screen waits for its sound while the car stands still. Tried
  in a G20 ([#421](https://github.com/Jiraiya43/EntryNav2-Android-Auto/pull/421),
  [#456](https://github.com/Jiraiya43/EntryNav2-Android-Auto/pull/456)).
- With *Android Auto sound*, the steering wheel opens iDrive's own list of tracks and a press confirms, as with the
  car's players. In a car without BMW's CarPlay, which has no such list, one turn is one track. Tried in a G20, an F31,
  an X2 F39 and an F20 ([#514](https://github.com/Jiraiya43/EntryNav2-Android-Auto/pull/514),
  [#524](https://github.com/Jiraiya43/EntryNav2-Android-Auto/pull/524),
  [#526](https://github.com/Jiraiya43/EntryNav2-Android-Auto/pull/526)).
- Wireless Android Auto comes sooner when the phone's Bluetooth audio connects late. Found by xexu059. Tried in a G20
  ([#499](https://github.com/Jiraiya43/EntryNav2-Android-Auto/pull/499)).
- Opening the menu never starts Android Auto by itself: *Start automatically* or *Start Android Auto* does. Tried in a
  G20 ([#506](https://github.com/Jiraiya43/EntryNav2-Android-Auto/pull/506)).
- With *Keep logs*, a whole evening's drive fits in the log, which also says why a USB connection ended. Tried in a G20
  and an X2 F39 ([#423](https://github.com/Jiraiya43/EntryNav2-Android-Auto/pull/423),
  [#479](https://github.com/Jiraiya43/EntryNav2-Android-Auto/pull/479),
  [#495](https://github.com/Jiraiya43/EntryNav2-Android-Auto/pull/495)).

### Fixed

- Arrows on F-series clusters that refused the way the app asked for them, MINIs included; they also come back when
  something else hides them. Tried in a MINI Cooper SE, an F45 and an F31
  ([#476](https://github.com/Jiraiya43/EntryNav2-Android-Auto/pull/476),
  [#536](https://github.com/Jiraiya43/EntryNav2-Android-Auto/pull/536),
  [#537](https://github.com/Jiraiya43/EntryNav2-Android-Auto/pull/537)).
- Arrows on a G20 with iDrive software `202402191339`, whose cluster refuses a part of each route. Found with xexu059,
  tried in that car ([#426](https://github.com/Jiraiya43/EntryNav2-Android-Auto/pull/426),
  [#446](https://github.com/Jiraiya43/EntryNav2-Android-Auto/pull/446)).
- A roundabout's exit is drawn where it is on the F series' cluster, and stays until the car has left the roundabout.
  Tried in an F20 on the way in ([#511](https://github.com/Jiraiya43/EntryNav2-Android-Auto/pull/511),
  [#519](https://github.com/Jiraiya43/EntryNav2-Android-Auto/pull/519)).
- When the phone arrived after a drive that had ended on Android Auto, the controller could go on acting on iDrive's
  screen underneath. Tried in a G20 ([#419](https://github.com/Jiraiya43/EntryNav2-Android-Auto/pull/419)).
- The steering wheel's voice key no longer freezes iDrive on software of 2018, and opens the Assistant there. Tried in
  an F20 and an F22 ([#418](https://github.com/Jiraiya43/EntryNav2-Android-Auto/pull/418)).
- The Assistant: with *Android Auto sound*, the radio stays silent until its answer is over; a busy microphone is opened
  again. Tried in an X2 F39 and a G20 ([#425](https://github.com/Jiraiya43/EntryNav2-Android-Auto/pull/425),
  [#539](https://github.com/Jiraiya43/EntryNav2-Android-Auto/pull/539)).
- The phone's calls and Bluetooth audio that drop during a drive are connected again. Tried in a G20
  ([#497](https://github.com/Jiraiya43/EntryNav2-Android-Auto/pull/497)).
- *Android Auto sound*: the music goes on when the car takes it over from Bluetooth, and is handed to the car in time.
  Tried in an F40 and an F45 ([#466](https://github.com/Jiraiya43/EntryNav2-Android-Auto/pull/466),
  [#538](https://github.com/Jiraiya43/EntryNav2-Android-Auto/pull/538)). It also comes back after the ignition was off
  and after a mute with a call in between, and a slow Wi-Fi leaves one short pause instead of a crackle. Tested on PC
  only ([#447](https://github.com/Jiraiya43/EntryNav2-Android-Auto/pull/447),
  [#551](https://github.com/Jiraiya43/EntryNav2-Android-Auto/pull/551),
  [#554](https://github.com/Jiraiya43/EntryNav2-Android-Auto/pull/554)).
- Android Auto no longer stays off when the car's Bluetooth is slow to answer. Tested on PC only
  ([#550](https://github.com/Jiraiya43/EntryNav2-Android-Auto/pull/550)).
- iDrive's call screen and its source list no longer take the controller from Android Auto while its picture shows. By
  oguzkarcan, tried in his F20 in a first form ([#457](https://github.com/Jiraiya43/EntryNav2-Android-Auto/pull/457)).
- The volume display: nothing grey before the car gives its level, the voice's own volume while guidance or the
  Assistant speaks, the crossed-out speaker as the car has it. Tested on PC only
  ([#438](https://github.com/Jiraiya43/EntryNav2-Android-Auto/pull/438),
  [#552](https://github.com/Jiraiya43/EntryNav2-Android-Auto/pull/552),
  [#553](https://github.com/Jiraiya43/EntryNav2-Android-Auto/pull/553)).
- Round icons are round on the 6.5" screens. By oguzkarcan, tried in his F20
  ([#409](https://github.com/Jiraiya43/EntryNav2-Android-Auto/pull/409)).
- Over USB, a phone that answers late, or that the car's own service keeps, is tried again. Tested on PC only
  ([#351](https://github.com/Jiraiya43/EntryNav2-Android-Auto/pull/351),
  [#480](https://github.com/Jiraiya43/EntryNav2-Android-Auto/pull/480)).
- The update from a USB stick no longer refuses a unit whose system partition is nearly full. Tested on PC only
  ([#494](https://github.com/Jiraiya43/EntryNav2-Android-Auto/pull/494)).

## [1.2.0-rc.16] - 2027-01-01 · PC

Release candidate, fixes only. For a driver: Android Auto no longer stays off when the car's Bluetooth is slow to
answer. With *Android Auto sound*, the phone's music plays on after a mute even when a call came in between, and a slow
Wi-Fi leaves one short pause in the music instead of a crackle. The app's volume display also follows the voice's volume
and the car's own mute. Everything here was tested on PC only, with the logs of the cars that reported it. Installs from
a USB stick on a car that runs 0.13.0-rc.10 or later.

### Changed

- The compatibility page has two more cars, an F20 of 2017 and a US-market X1 F48 LCI of 2020, and four lines brought up
  to date. Seen in cars since 1.2.0-rc.15: arrows on the cluster of TheDoctor85's F31
  ([#391](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/391)), arrows that stay as skha-max's F45 goes to
  night mode ([#79](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/79)), and a radio that stays silent for a
  whole question to the Assistant in findleybc's X2 F39
  ([#530](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/530))
  ([#555](https://github.com/Jiraiya43/EntryNav2-Android-Auto/pull/555)).

### Fixed

- The car's Bluetooth can say nothing for five or six seconds, while the unit starts or as a phone walks away. The app
  gave up after two: Android Auto then stayed off until it was started by hand, or stopped for good. It now waits for
  the car. Reported by findleybc, X2 F39 ([#530](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/530))
  ([#550](https://github.com/Jiraiya43/EntryNav2-Android-Auto/pull/550)).
- With *Android Auto sound*, the phone's music could stay paused once the sound was back: when a call had come in while
  the car was muted, and when the phone paused again by itself just after it had played on. Reported by MD931, F20
  ([#545](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/545))
  ([#551](https://github.com/Jiraiya43/EntryNav2-Android-Auto/pull/551)).
- While a guidance prompt or the Assistant speaks, the knob turns the voice's own volume, and the app showed nothing. It
  now shows that volume as the knob changes it, as iDrive does. Reported by skha-max, F45
  ([#79](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/79))
  ([#552](https://github.com/Jiraiya43/EntryNav2-Android-Auto/pull/552)).
- The app's volume display had the crossed-out speaker the wrong way round in a car that was already muted when it
  started, 13 starts out of 31 in the logs. With *Android Auto sound*, it now follows the car's own mute
  ([#545](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/545))
  ([#553](https://github.com/Jiraiya43/EntryNav2-Android-Auto/pull/553)).
- With *Android Auto sound*, a phone whose Wi-Fi slows down may send its music a little slower than it plays, and the
  music then broke up into tiny cuts: ten of them in ten seconds in skha-max's F45
  ([#79](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/79)). The app now waits once, for 0.2 s. On 33 slow
  moments recorded in a G20 and played again on a PC, 14 cuts are left out of 33
  ([#554](https://github.com/Jiraiya43/EntryNav2-Android-Auto/pull/554)).

## [1.2.0-rc.15] - 2026-12-31 · PC

Release candidate, fixes only. For a driver: Android Auto's arrows show on the cluster or the head-up display of more
F-series cars, and come back by themselves when something else hides them. With *Android Auto sound*, the radio stays
silent for a whole question to the Assistant, and the music should no longer cut while the phone sends it on time. All
but the arrows coming back were tried with the test build 1.2.0-alpha.5 in an F45 (`202402191339`, wireless), the music
also in an F40 (`202003311616`, USB). It replaces that test build. Installs from a USB stick on a car that runs
0.13.0-rc.10 or later.

### Changed

- The compatibility page has two more cars, an F40 118i of 2020, added by mimedo
  ([#535](https://github.com/Jiraiya43/EntryNav2-Android-Auto/pull/535)), and a MINI Cooper F56 of 2019, and five lines
  made more precise. The installation guide asks for a steady battery: an old one fell to 8 V during an installation
  ([#540](https://github.com/Jiraiya43/EntryNav2-Android-Auto/pull/540)).

### Fixed

- Some F-series clusters refused the way the app asks the size of their guidance fields (error `05`, invalid length),
  and no arrow ever showed there. The app now asks again as BMW's navigation does, and draws with that navigation's
  exact calls. Reported by amwoolmer and skha-max ([#79](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/79))
  and TheDoctor85 ([#391](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/391)). Tried in skha-max's F45 with
  1.2.0-alpha.5: arrows and street names on the head-up display. Not tried yet in the F34 and the F31
  ([#536](https://github.com/Jiraiya43/EntryNav2-Android-Auto/pull/536)).
- On an F-series cluster, the arrows could go away in the middle of a route and stay away for minutes: seen in the F45
  as it switched to night mode, very likely BMW's navigation tidying up. The app now sees it and draws everything again
  a second later. Tested on PC only, with that car's log
  ([#79](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/79))
  ([#537](https://github.com/Jiraiya43/EntryNav2-Android-Auto/pull/537)).
- With *Android Auto sound*, the music could cut again and again while the phone sent it on time: 39 times in four
  minutes in an F20 (emrecann59, [#393](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/393)), for a cause
  not found. The part of the app that hands it to the car now runs with the priority that BMW's CarPlay has for the same
  job, and waits for as little as possible. Tried in the F45 and the F40 with 1.2.0-alpha.5: never more than 23 ms
  between two deliveries, where the car holds 46 ms. When the phone itself falls silent for longer than the music's
  delay, the music still cuts ([#538](https://github.com/Jiraiya43/EntryNav2-Android-Auto/pull/538)).
- With *Android Auto sound*, the radio came back half a second after the Assistant's tone and played over the question
  (findleybc, [#530](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/530)). It now stays silent until the
  conversation ends; when the Assistant asks something back, it may be heard for less than a second. Tried in the F45
  with 1.2.0-alpha.5, one question over the phone's music; with the radio on, tested on PC only
  ([#539](https://github.com/Jiraiya43/EntryNav2-Android-Auto/pull/539)).

## [1.2.0-rc.14] - 2026-12-30 · PC

Release candidate. For a driver: a new box, off by default, draws Android Auto's arrows on the cluster of an F-series
car without BMW navigation. With *Android Auto sound*, the steering wheel's track buttons work again in the cars whose
BMW CarPlay is not activated, and in the others iDrive's track selection shows the tracks from the first music on. On
the F series' cluster, a roundabout keeps its exit until the car has left it. The arrows without navigation were tried
in an F20; the rest was tested on PC only. 1.2.0-rc.13 was a car test build, not published. Installs from a USB stick on
a car that runs 0.13.0-rc.10 or later.

### Added

- *Arrows without navigation (exp.)* box in the Android Auto menu, off by default: on an F-series car coded without BMW
  navigation, Android Auto's arrow, street and distance on the cluster. The service creates there what BMW's navigation
  would have created, and gives everything back when the session ends or the box is unticked. Experimental: the head
  unit restarted by itself four times during the first two days of trials, cause not found, and not since. Contributed
  by oguzkarcan, who tried it in an F20 ([#381](https://github.com/Jiraiya43/EntryNav2-Android-Auto/pull/381)).

### Changed

- The compatibility check no longer warns about a 1920x720 screen: MGD4096 runs one, fitted in an F44, over Wi-Fi and
  over the cable ([#520](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/520))
  ([#528](https://github.com/Jiraiya43/EntryNav2-Android-Auto/pull/528)).
- The compatibility page has two more cars, an F31 and a MINI F56 without Wi-Fi, both of 2019, and seven lines made more
  precise.

### Fixed

- With *Android Auto sound* in a car whose BMW CarPlay is not activated, the steering wheel's thumbwheel and a MINI's
  track buttons did nothing in 1.2.0-rc.12, which left them to iDrive: it has no track selection for the phone's music
  there. The app takes them again in those cars: one turn, or one press of a MINI's button, is one track, and a short
  press of the wheel, or OK, pauses the music or plays it on. With BMW's CarPlay they stay iDrive's. Reported by RubanZ
  ([#516](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/516)). Tested on PC only
  ([#524](https://github.com/Jiraiya43/EntryNav2-Android-Auto/pull/524)).
- With *Android Auto sound* in a car with BMW's CarPlay, iDrive's track selection on the cluster or the head-up display
  could stay empty for a whole drive, when the drive before had ended on the phone's music: seen on the reference G20.
  The first music of a start is now handed to the car twice in a row, about 0.6 s, which tells iDrive about it; it may
  lose a fraction of a second at its start. The cause was read in iDrive's program. Tested on PC only
  ([#526](https://github.com/Jiraiya43/EntryNav2-Android-Auto/pull/526)).
- With *Android Auto sound*, after a crash of the service while the music played, the car kept the music's route and the
  next start took it for an iPhone's: no sound through Android Auto until the unit restarted. The next start now gives
  that route back first. An iPhone that took over CarPlay's sound in between has it cut once. Reported by oguzkarcan
  ([#521](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/521)), whose idea the fix is, co-author. Tested on
  PC only ([#527](https://github.com/Jiraiya43/EntryNav2-Android-Auto/pull/527)).
- With *Android Auto sound*, a session that ended in the few milliseconds while the car's sound output was being opened
  gave the car's route back too early. Found by the PC tests, never seen in a car
  ([#525](https://github.com/Jiraiya43/EntryNav2-Android-Auto/pull/525)).
- On the F series' MOST cluster, a roundabout's exit went once the car was on the ring: three triangles took its place.
  The arrow of the way in now stays until the car has left the roundabout, and the ring, hardly visible on that cluster,
  is drawn in white. Reported by emagt00 ([#508](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/508)).
  Tested on PC only ([#519](https://github.com/Jiraiya43/EntryNav2-Android-Auto/pull/519)).

## [1.2.0-rc.12] - 2026-12-30 · PC

Release candidate: 1.2.0-rc.11 with the steering wheel's thumbwheel, and a MINI's track buttons, given back to iDrive.
It replaces 1.2.0-rc.11, where a press of that wheel would pause the phone's music and change the track at once. Tested
on PC only. 1.2.0-alpha.4 is the test build of [#381](https://github.com/Jiraiya43/EntryNav2-Android-Auto/pull/381) with
this fix, published from a side branch and not part of this version. Installs from a USB stick on a car that runs
0.13.0-rc.10 or later.

### Fixed

- With *Android Auto sound*, the steering wheel's thumbwheel and a MINI's track buttons work as with the car's own
  players again: iDrive opens the previous, current and next tracks on the cluster or the head-up display, and a press
  confirms. Since 1.2.0-rc.7 the service changed the track at each turn as well, before the driver had chosen, and in
  1.2.0-rc.11 a press would also pause the music; both are taken back, the pause contributed by oguzkarcan included.
  Shown by rahsaanrees-star's logs of an X2 F39
  ([#391](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/391)), where iDrive's selection already worked in
  1.1.0, as it does in the reference G20. The installation guide says how to use it. Tested on PC only
  ([#514](https://github.com/Jiraiya43/EntryNav2-Android-Auto/pull/514)).

## [1.2.0-rc.11] - 2026-12-29 · PC

Release candidate. For a driver, with *Android Auto sound*: the phone's music pauses while the car is muted and plays on
when the sound comes back, and a short press of the steering wheel's thumbwheel pauses it too. On the F series' cluster,
a roundabout shows its exit where it is. Opening the menu no longer starts Android Auto by itself. The thumbwheel's
press was tried in an F20; the rest was tested on PC only. 1.2.0-alpha.3 was a test build of
[#381](https://github.com/Jiraiya43/EntryNav2-Android-Auto/pull/381), published from a side branch and not part of this
version. Installs from a USB stick on a car that runs 0.13.0-rc.10 or later.

### Added

- With *Android Auto sound*, the phone's music pauses while the car is muted, and plays on when the sound comes back, as
  with the car's own Bluetooth audio. The mute is read in the car, not guessed from the volume knob, and only a pause it
  caused is undone. Proposed by xexu059, co-author, and asked for by emrecann59
  ([#393](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/393)). Tested on PC only
  ([#512](https://github.com/Jiraiya43/EntryNav2-Android-Auto/pull/512)).
- With *Android Auto sound*, a short press of the steering wheel's thumbwheel pauses the phone's music, and the next one
  plays it on. Not during a call, nor for 12 seconds after the wheel's phone, MODE or voice button, whose list on the
  cluster it moves through. Contributed by oguzkarcan, who tried it in an F20
  ([#504](https://github.com/Jiraiya43/EntryNav2-Android-Auto/pull/504)).

### Changed

- Opening the Android Auto menu never starts Android Auto: *Start automatically* starts it with the car, and without
  that box *Start Android Auto* in the menu does. Selecting the row used to start it, which switched a two-in-one USB
  adapter over to Android Auto. Reported by oguzkarcan
  ([#455](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/455)). Tested on PC only
  ([#506](https://github.com/Jiraiya43/EntryNav2-Android-Auto/pull/506)).
- The installation guide restarts the unit as the update from a USB stick does: at once, instead of after a black screen
  of up to three minutes; the plain restart follows by itself if the unit refuses
  ([#501](https://github.com/Jiraiya43/EntryNav2-Android-Auto/pull/501)).
- The log no longer quotes a BMW program's refused read when a USB connection ends: it comes every tenth of a second and
  was never the cause ([discussion #463](https://github.com/Jiraiya43/EntryNav2-Android-Auto/discussions/463))
  ([#509](https://github.com/Jiraiya43/EntryNav2-Android-Auto/pull/509)).
- The compatibility page has four more F20s, an X1 F48 LCI of 2020 made more precise, and the thumbwheel seen working in
  an X2 F39.

### Fixed

- On the F series' MOST cluster, every roundabout showed an exit straight ahead. The arrow now leaves the ring where the
  phone says the exit is; when it doesn't say, the ring shows which way round it goes and no exit. Reported by emagt00
  ([#508](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/508)). Tested on PC only
  ([#511](https://github.com/Jiraiya43/EntryNav2-Android-Auto/pull/511)).

## [1.2.0-rc.10] - 2026-12-28 · PC

Release candidate. For a driver: wireless Android Auto should come about 5 seconds sooner on the starts where the phone
reaches the car late; calls and Bluetooth audio that drop during a drive are asked for in the way the car accepts, which
was not the case until now; the Assistant should no longer miss the first words of an answer to its own question; the
update from a USB stick no longer refuses a unit whose system partition is nearly full. All of it was tested on PC only.
Installs from a USB stick on a car that runs 0.13.0-rc.10 or later.

### Added

- Wireless Android Auto sooner when the phone's Bluetooth audio comes late: the car refuses the phone's Android Auto
  link until that audio is connected, and the phone tries again every 5 seconds only. The service now asks for the audio
  when the car refuses the link. Never for a phone that didn't try to open Android Auto, nor while another phone plays.
  Found by xexu059, co-author ([#496](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/496)). Tested on PC
  only ([#499](https://github.com/Jiraiya43/EntryNav2-Android-Auto/pull/499)).

### Changed

- When the phone leaves the USB bus, the log says what the car's kernel saw on the port, such as interference or a
  reset, in the line that was already there, and never the phone's name or serial number. Asked for by Tishkin
  ([#487](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/487)). Tested on PC only
  ([#495](https://github.com/Jiraiya43/EntryNav2-Android-Auto/pull/495)).
- The compatibility page says that *Android Auto sound* works in an X2 F39 of 2018 without Wi-Fi, tried by amartinp55
  with 1.2.0-alpha.2 ([discussion #463](https://github.com/Jiraiya43/EntryNav2-Android-Auto/discussions/463)).

### Fixed

- The phone's calls and Bluetooth audio, when they drop while wireless Android Auto runs, are connected again: the
  request sent since 0.13.0-rc.12 is one the car refuses for calls and audio, every time in the logs received. The
  service now asks as BMW's own Bluetooth service does. Tested on PC only
  ([#497](https://github.com/Jiraiya43/EntryNav2-Android-Auto/pull/497)).
- With *Android Auto sound*, the Assistant hears the first words of an answer to its own question: the car's microphone
  stayed busy while the route of its voice was kept, 1.5 seconds too long. Reported by xexu059, co-author
  ([#415](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/415),
  [#496](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/496)). Tested on PC only
  ([#498](https://github.com/Jiraiya43/EntryNav2-Android-Auto/pull/498)).
- The update from a USB stick no longer refuses a unit whose system partition is nearly full: it counts the space that
  Linux keeps for the system, which it may use, and the installation guide says how to read it ([discussion
  #486](https://github.com/Jiraiya43/EntryNav2-Android-Auto/discussions/486)). Tested on PC only
  ([#494](https://github.com/Jiraiya43/EntryNav2-Android-Auto/pull/494)).

## [1.2.0-rc.9] - 2026-12-27 · PC

Release candidate. For a driver: the *Android Auto sound* box now works in cars without BMW's CarPlay, those without
Wi-Fi included, so that music plays through the car's own route and guidance is heard over the radio. An earlier form of
it was tried in three such cars; this one was tested on PC only. Nothing changes in a car whose CarPlay is activated.
1.2.0-alpha.2 was a test build with that earlier form, published from a side branch. Installs from a USB stick on a car
that runs 0.13.0-rc.10 or later.

### Added

- *Android Auto sound* in a car without BMW's CarPlay, or with a unit without Wi-Fi: the box had no effect there, as the
  car plays that sound only from a source that BMW's CarPlay serves. The service now serves it where CarPlay doesn't,
  and gives it back when Android Auto stops; CarPlay, where it is activated, is never touched. After a cold start the
  phone waits for it, 5 seconds at most, instead of staying on Bluetooth for the drive. Found and first written by
  oguzkarcan, co-author. The earlier form was tried in an F20 (oguzkarcan), an F30 of 2017 (kolosov: music, prompts over
  FM, a call) and an X2 F39 of 2019 (Tishkin); how the car's CarPlay setting is read was tested on PC only
  ([#488](https://github.com/Jiraiya43/EntryNav2-Android-Auto/pull/488)).

### Changed

- The log line that ends each capture for the Assistant says how loud the car's microphone was, in dB; no sound is
  written. Tested on PC only ([#491](https://github.com/Jiraiya43/EntryNav2-Android-Auto/pull/491)).
- Troubleshooting says to check the phone's Bluetooth audio when wireless Android Auto never comes, and two cars join
  the compatibility page: an X1 F48 LCI of 2020 ([discussion
  #483](https://github.com/Jiraiya43/EntryNav2-Android-Auto/discussions/483)) and an X2 F39 of 2019
  ([#487](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/487))
  ([#492](https://github.com/Jiraiya43/EntryNav2-Android-Auto/pull/492)).

## [1.2.0-rc.8] - 2026-12-26 · PC

Release candidate. For a driver: Android Auto's arrow, street and distance on the head-up display of a MINI whose
cluster refused them until now, seen by the owner of a Cooper SE with the test build 1.2.0-alpha.1. On every cluster, no
more "0 m" before a maneuver's distance. Over USB, a phone that the car's own service keeps after a drop is tried again,
and the log says which USB error ended a session. All of it but the MINI's arrows was tested on PC only. 1.2.0-alpha.1
was that test build, published from a side branch. Installs from a USB stick on a car that runs 0.13.0-rc.10 or later.

### Changed

- The service log says which USB error ended a session over the cable, as in "read failed (Protocol error)", and the USB
  guide says what to try when Android Auto drops and comes back again and again: most often the cable, the phone's port
  or the power ([#473](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/473), [discussion
  #463](https://github.com/Jiraiya43/EntryNav2-Android-Auto/discussions/463)). Tested on PC only
  ([#479](https://github.com/Jiraiya43/EntryNav2-Android-Auto/pull/479)).
- The compatibility page gives the cluster coding with which an F40 without BMW's navigation shows the arrows, reported
  by arthurf40 ([#305](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/305))
  ([#477](https://github.com/Jiraiya43/EntryNav2-Android-Auto/pull/477)).

### Fixed

- Cluster and head-up display arrows on a MINI whose cluster refuses the size reads of its fields (error 0x41): they are
  asked again at once in packets, as the BMW navigation sends its calls, then everything goes that way. Seen on the
  head-up display of a MINI Cooper SE of 2022 by its owner, triplese, who also found the lead
  ([#431](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/431)); a Countryman F60
  ([#316](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/316)) and an F56 JCW
  ([#88](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/88)) refuse the same way and are still to be tried.
  Nothing changes on the other clusters ([#476](https://github.com/Jiraiya43/EntryNav2-Android-Auto/pull/476)).
- A maneuver no longer starts at "0 m" on the cluster: phones send a bare 0 for a second or two before its distance, and
  while they reroute, which could also show an arrow for a turn still far away. On a G series cluster, "1,5" from a
  phone in Spanish or French is written "1.5", as the BMW navigation does. Found by xexu059, co-author
  ([#474](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/474)). Tested on PC only
  ([#478](https://github.com/Jiraiya43/EntryNav2-Android-Auto/pull/478)).
- Over USB, Android Auto no longer gives up for good when the car's own USB service keeps the phone through three
  resets, as it can after a drop: it tries again after 30 seconds, four times at most. Tested on PC only
  ([#480](https://github.com/Jiraiya43/EntryNav2-Android-Auto/pull/480)).

## [1.2.0-rc.7] - 2026-12-23 · PC

Release candidate. For a driver, with *Android Auto sound*: the music no longer stays paused when the car takes it over
from Bluetooth, it follows a pause or a skip sooner, menus answer at once, and the steering wheel's thumbwheel changes
the track; calls and iDrive's own lists no longer take the controller from Android Auto; the menu speaks Turkish. On
cars without BMW's navigation whose cluster refused every arrow, a first try at making it accept them. Tested on PC;
what its contributors tried in a car is said below. In the logs of a G20 whose cluster refuses the road list and the
lanes, with a build its owner made from 1.2.0-rc.5, the arrows stayed for 17 sessions out of 17
([#415](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/415)). 1.2.0-rc.6 was a car test build, not
published. Installs from a USB stick on a car that runs 0.13.0-rc.10 or later.

### Added

- The steering wheel's thumbwheel changes the track, with *Android Auto sound* and the phone's music playing through the
  car: one turn, one track, down for the next one as in iDrive. While a list of the cluster is open (phone, MODE and
  voice buttons, a call), the wheel scrolls that list only. Its press stays iDrive's. Tested on PC only
  ([#464](https://github.com/Jiraiya43/EntryNav2-Android-Auto/pull/464)).
- Turkish in the menu, in the languages' names and for the roundabout exit on the cluster. Contributed by oguzkarcan,
  the menu tried in his F20 ([#444](https://github.com/Jiraiya43/EntryNav2-Android-Auto/pull/444)).

### Changed

- With *Android Auto sound*, the music is heard 0.8 s after the phone sends it over the car's Wi-Fi and 0.2 s over USB,
  instead of a second: a pause, a skip or a new track answers sooner. Late sound still makes the delay grow for a while,
  so that the music is not cut twice. Contributed by oguzkarcan. Tested on PC only
  ([#456](https://github.com/Jiraiya43/EntryNav2-Android-Auto/pull/456)).
- Pictures that come in pairs are spread over USB as over Wi-Fi, so that both are seen. Contributed by oguzkarcan, tried
  in his F20 with a wireless dongle on the USB port, among other changes; a phone on a cable was not tried
  ([#452](https://github.com/Jiraiya43/EntryNav2-Android-Auto/pull/452)).

### Fixed

- With *Android Auto sound*, the music goes on when the car takes it over from Bluetooth audio: the phone paused at that
  switch, and the driver had to press play. Seen on two G20 and a MINI F55. Play is sent once, only when the phone was
  playing and nobody touched anything. Found and measured by xexu059, co-author. Tested on PC only
  ([#466](https://github.com/Jiraiya43/EntryNav2-Android-Auto/pull/466)).
- Cluster arrows on a car without BMW's navigation whose Ethernet cluster refuses every request (an F40): the service
  creates the guidance instance that only BMW's navigation used to create. Its exact bytes are deduced, not captured:
  this version is a first try. Nothing changes on the clusters that already show the arrows. Diagnosed with arthurf40
  ([#305](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/305)). Tested on PC only
  ([#465](https://github.com/Jiraiya43/EntryNav2-Android-Auto/pull/465)).
- Menus and lists gone through while the car stands still, with *Android Auto sound*, answer at once: they were taken
  for a video, whose pictures wait for their sound. Contributed by oguzkarcan, tried in his F20 in a first form
  ([#451](https://github.com/Jiraiya43/EntryNav2-Android-Auto/pull/451)).
- iDrive's call screen, its source list and the list opened by MEDIA no longer take the controller from Android Auto
  while its picture shows: a press of the controller could hang up a call. COM still opens iDrive's call page.
  Contributed by oguzkarcan, tried in his F20 in a first form
  ([#457](https://github.com/Jiraiya43/EntryNav2-Android-Auto/pull/457)).

## [1.2.0-rc.5] - 2026-12-22 · PC

Release candidate. For a driver: the cluster's arrows stay after a junction whose lanes the cluster refuses, the phone's
sound comes back through Android Auto after the ignition was switched off and on, and a picture that fails to start, as
after reversing, no longer ends the connection. Tested on PC. On a G20 with iDrive software 202402191339, 1.2.0-rc.2
showed the arrows for the first time ([#426](https://github.com/Jiraiya43/EntryNav2-Android-Auto/pull/426)) and opened a
busy microphone 3 times out of 3 ([#425](https://github.com/Jiraiya43/EntryNav2-Android-Auto/pull/425)), as
[#415](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/415) reports. Installs from a USB stick on a car that
runs 0.13.0-rc.10 or later.

### Fixed

- Cluster arrows kept when the cluster refuses the lanes of a junction: the maneuver goes again without them, and lanes
  are left out until the next Android Auto session. The arrows used to stop for the rest of the drive at the first
  junction with lanes, on a G20 with iDrive software 202402191339. Reported and diagnosed by xexu059, co-author. Tested
  on PC only ([#446](https://github.com/Jiraiya43/EntryNav2-Android-Auto/pull/446)).
- *Android Auto sound* works again after the ignition was switched off and on with the phone connected. The car refuses
  every sound while its own is off, and that refusal used to count until Android Auto was started again: the sound
  stayed on Bluetooth. Press play once the ignition is on again. Seen twice on a G20. Tested on PC only
  ([#447](https://github.com/Jiraiya43/EntryNav2-Android-Auto/pull/447)).
- A video decoder that gives up as it starts, as when the phone comes back while the reversing camera shows, is replaced
  without ending the Android Auto session, and the music goes on. The session used to end, for 3 to 56 s on a G20. It
  still does when the new decoder does not start or shows nothing in 5 s. Tested on PC only
  ([#448](https://github.com/Jiraiya43/EntryNav2-Android-Auto/pull/448)).

## [1.2.0-rc.4] - 2026-12-20 · PC

Release candidate. For a driver: on the 6.5" screens, round icons are round again. Tested on PC; the change was tried on
an F20 with a 6.5" screen by its author. Installs from a USB stick on a car that runs 0.13.0-rc.10 or later.

### Fixed

- Round icons drawn wider than tall on the 6.5" 800x480 screens, whose pixels are not square: the lit area, measured at
  145 x 80 mm, makes each pixel 1.0875 times wider than tall, and the phone is now told so for those screens. Every
  other screen is unchanged. Contributed by oguzkarcan and tried on his F20 (6.5", no touch)
  ([#409](https://github.com/Jiraiya43/EntryNav2-Android-Auto/pull/409)).

## [1.2.0-rc.3] - 2026-12-20 · PC

Release candidate. For a driver: a box of the menu makes Android Auto's text and icons larger on the small screens, and
turning the volume before the car reports its level no longer veils the screen. Tested on PC. On an F20 with iDrive
software 201811150004, 1.2.0-rc.2's steering wheel voice key opened the phone's Assistant without freezing iDrive
([#418](https://github.com/Jiraiya43/EntryNav2-Android-Auto/pull/418), [discussion
#28](https://github.com/Jiraiya43/EntryNav2-Android-Auto/discussions/28)). Installs from a USB stick on a car that runs
0.13.0-rc.10 or later.

### Added

- *Larger text and icons* box in the menu: the phone is told a density of 160 instead of 140 and draws Android Auto's
  text and icons larger, for the 6.5" 800x480 screens where they look small. Android Auto restarts by itself when the
  box changes; unticked, nothing changes. Proposed by oguzkarcan, co-author. Tested on PC only
  ([#437](https://github.com/Jiraiya43/EntryNav2-Android-Auto/pull/437)).

### Fixed

- No grey veil when the volume is turned before the car reports its level. On iDrive software 201811150004 the car
  reports no media volume until a media source plays: a volume key then dimmed Android Auto for 2.5 s so that iDrive's
  own bar could show through, but iDrive opened none either. The pill now shows the level as soon as the car reports
  one, and the picture dims only where the pill cannot show the car's levels. Reported by berseker. Tested on PC only
  ([#438](https://github.com/Jiraiya43/EntryNav2-Android-Auto/pull/438)).

### Changed

- The README thanks the people who sponsor the project
  ([#433](https://github.com/Jiraiya43/EntryNav2-Android-Auto/pull/433),
  [#436](https://github.com/Jiraiya43/EntryNav2-Android-Auto/pull/436)).

## [1.2.0-rc.2] - 2026-12-20 · PC

Release candidate. For a driver: with the *Android Auto sound* box, the music plays on the phone's clock as BMW's
CarPlay plays an iPhone's, so that a stall of the wireless link shorter than a second is not heard and a longer one cuts
the music once instead of again and again; standing still, a video's picture comes out with its sound. iDrive no longer
goes on acting on its own screen under Android Auto when the phone comes after a drive that ended on Android Auto, and
the steering wheel's voice key opens the phone's Assistant on iDrive software of 2018 too. Tested on PC. 1.2.0-rc.1, all
of it but one fix ([#428](https://github.com/Jiraiya43/EntryNav2-Android-Auto/pull/428)), ran 53 minutes in the
reference G20 (iDrive software 202111011321, wireless), mostly driving, with no session lost; test builds with most of
it (1.1.1-alpha.2 to alpha.6) ran there on three evenings before: each entry says what they showed. 1.2.0-rc.1 and
1.1.1-alpha.1 to alpha.6 were car test builds, not published, and 1.1.1 will not be released. Known limit: with the box,
a video watched on the phone's own screen hears its sound a second late, as Android Auto tells the phone nothing of the
car's delay (CarPlay tells the iPhone); with the box off, the sound goes through the car's Bluetooth
([roadmap](ROADMAP.md#known-limits)). Installs from a USB stick on a car that runs 0.13.0-rc.10 or later.

### Added

- *Android Auto sound*: the phone's music is played on its own clock, as BMW's CarPlay plays an iPhone's. The phone
  stamps each music message; each one is now heard a second after the quickest way it could have come through the link,
  silence fills the sound the phone lost, and the playing rate follows the phone's clock within 0.5 %, which is not
  heard. A stall of the wireless link shorter than a second is not heard. Sound that comes later than that is kept and
  heard late, and the second grows by it, up to 2 s, as CarPlay's buffer does: the same stall does not cut the music
  twice; 30 s later it comes back to a second, a millisecond each second. A pause, a skip or a new track is heard a
  second later (half a second in 1.1.0). Standing still (in P, the parking brake on, or the wheels at 0 at a red light
  in a car with BMW's GPS), while the phone's picture weighs what a video does there, each picture waits until its
  sound is heard, so that lips and voice come out together; touches on the picture then act a second later. A map in
  motion weighs as much and is never held, and what the picture weighs is counted again at each stop, so that a map
  that scrolled does not wait once the car stops. The service log's
  `[Session]` line gives the clock's figures ([maintenance](docs/MAINTENANCE.md#android-auto-sound-experimental)). A
  test build (1.1.1-alpha.6) ran in a G20 for an evening: the phone stamped its sound and its picture on one clock (22
  to 24 ms apart), the music kept to its time with the phone's clock drifting 50 to 90 ppm, and it cut 8 times in 27
  minutes (16 times in 21 minutes with 1.1.0); that build dropped the late sound instead of keeping it, and held the
  picture in drive too. 1.2.0-rc.1 then ran 53 minutes in the G20, mostly driving: the music cut at 5 moments, when the
  phone's sound came 1.2 to 1.7 s late, or once when its writing came late; the second grew to 1.24, 1.73 and 1.44 s
  and came back to a second each time, and the map in drive was never held. The picture waiting at a red light and the
  count at each stop are tested on PC only ([#421](https://github.com/Jiraiya43/EntryNav2-Android-Auto/pull/421),
  [#428](https://github.com/Jiraiya43/EntryNav2-Android-Auto/pull/428)).
- [docs/COMPATIBILITY.md](docs/COMPATIBILITY.md): ten cars reported since 1.0.0, and an X1 F48 LCI of 2020 with a
  1440x540 screen over the cable, Google Maps' arrows on its head-up display
  ([#407](https://github.com/Jiraiya43/EntryNav2-Android-Auto/pull/407),
  [#417](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/417),
  [#424](https://github.com/Jiraiya43/EntryNav2-Android-Auto/pull/424)).

### Changed

- *Android Auto sound*: the thread that writes the music to the car runs at a real-time priority (SCHED_RR 50, below
  the car's own sound threads). The car's output holds only 46 ms: at a normal priority that thread came 30 ms late or
  more 47 times in two evenings in a G20, each a possible cut, and never at that priority. If the system refuses it, the
  music is written as before. Tried in a G20 with test builds (1.1.1-alpha.3 to alpha.6) and 1.2.0-rc.1, where the
  writing still came late once in 53 minutes ([#420](https://github.com/Jiraiya43/EntryNav2-Android-Auto/pull/420)).
- Wireless: the phone may send 3 pictures ahead of the car's acks instead of 10, so that fewer of them wait in front of
  its music when its radio slows; in a G20 the music had come 0.3 to 1.8 s late behind them 25 times in 16 minutes of
  video. Ran in a G20 with test builds (1.1.1-alpha.5 and alpha.6) and 1.2.0-rc.1, not measured on its own
  ([#422](https://github.com/Jiraiya43/EntryNav2-Android-Auto/pull/422)).
- Service log, with *Keep logs*: one picture line in 3000 and one music line in 900, and past the first 40, one line in
  40 of the phone's serial links that close and open again every 12 s; the kept log is 2 MB a file where the data
  partition has 32 MB free (512 KB otherwise). An evening's drive now fits. Tried in a G20 with test builds and
  1.2.0-rc.1 ([#423](https://github.com/Jiraiya43/EntryNav2-Android-Auto/pull/423)).

### Fixed

- At the phone's arrival after a drive that ended with Android Auto on screen, iDrive sometimes performed none of the
  app's requests: Android Auto came up without its hold, and the controller also acted on iDrive's screen underneath (a
  track changed in Waze, a list moved under the map). The cause, measured in a G20: at the end of its start-up iDrive
  restores its record of the last app used and of the pages the driver left, and while that record holds pages of the
  last drive, every page the app asks for is hung under them and never opens. The app now asks, at the third refused
  request, then one in five, then one in thirty past the first minute, for iDrive's main menu (its Media/Radio list
  when the main menu already shows), and for its own menu again at the next request. In the G20, with test builds
  (1.1.1-alpha.3 to alpha.6), the app's menu opened at the next request 3 times out of 3. The cause given in 1.1.0
  (iDrive's "source not available" window) was wrong: the logs never showed that window. While iDrive shows its Check
  Control message page, it performs nothing of an app's
  ([roadmap](ROADMAP.md#known-limits), [#393](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/393),
  [#419](https://github.com/Jiraiya43/EntryNav2-Android-Auto/pull/419)).
- The steering wheel's voice key froze iDrive on software 201811150004 in 1.0.0 (an F22), and 1.1.0 left it to iDrive
  on that software and older ones. The cause is found, from that software's own libraries: the app took iDrive's voice
  command listener at the place in memory where software 202111011321 keeps it, and 201811150004 keeps it elsewhere.
  The app now asks iDrive where it is and checks what it gets: the key opens the phone's Assistant on that software
  too, and stays iDrive's if anything does not match. Thanks to berseker for the libraries and to Bastjen for the
  reports. Tested on PC only: not tried on a car of 2018 yet; on the G20 (202111011321), 1.2.0-rc.1 found the listener
  where earlier versions took it
  ([maintenance](docs/MAINTENANCE.md#the-steering-wheels-voice-key-the-phones-assistant),
  [#418](https://github.com/Jiraiya43/EntryNav2-Android-Auto/pull/418)).
- *Android Auto sound*: at the start, the music could play and stop a second later: iDrive brought back its last
  source (Bluetooth audio) by itself, and the service took it for the driver's choice. A source that comes in the
  music's place within 30 s of the session's start, without the driver touching anything iDrive takes, now counts as
  iDrive's own doing, once a session, and the music asks for its route again. Diagnosis by xexu059. Tested on PC only
  ([#393](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/393),
  [#411](https://github.com/Jiraiya43/EntryNav2-Android-Auto/pull/411)).
- The Assistant could miss the driver's reply to a message: the phone asked for the microphone while the car still
  played the question, the car's capture answered busy, and the microphone was left alone until the phone's next
  request (18 s on a G20). A busy capture is now opened again every 100 ms while the phone wants the microphone, 10 s
  at most. Idea from xexu059. Tested on PC only
  ([#415](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/415),
  [#425](https://github.com/Jiraiya43/EntryNav2-Android-Auto/pull/425)).
- Arrows on an Ethernet cluster: a cluster that takes the first part of a route start and refuses the rest (an X3 G01,
  and perhaps a G20 on iDrive software 202402191339) turned the arrows off until the next session. When the refusal
  comes after the next maneuver's part, the service now sends that part alone for the rest of the session, as the
  setting file removed in 1.0.0 did; a cluster that takes the whole route gets the same requests as before. Ideas from
  xexu059 and wowDaiver. Tested on PC only
  ([#415](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/415),
  [#426](https://github.com/Jiraiya43/EntryNav2-Android-Auto/pull/426)).
- USB: a phone that answered the accessory version request late or short was left alone until it was plugged in
  again; that request is now tried again, three times at most. By mbalous. Tested on PC only
  ([#351](https://github.com/Jiraiya43/EntryNav2-Android-Auto/pull/351)).

## [1.1.0] - 2026-12-17 · PC

Stable version, published without a release candidate. For a driver: Android Auto comes back sooner after park assist
and gets ready sooner at the car's start, the music of the *Android Auto sound* box rides out short stalls of the
wireless link, the car's volume level is known from the start, the car's heading goes to the phone as its compass, and
the steering wheel's voice key no longer freezes iDrive on software of 2018 and before. Tested on PC. A test build with
all of it but the voice key's change and the requests after park assist (1.0.1-alpha.7) ran in the reference G20 (iDrive
software 202111011321, wireless) for five minutes at a standstill: each entry says what that showed. Installs from a USB
stick on a car that runs 0.13.0-rc.10 or later; after it, the phone meets the car as a new car, once. 1.0.1 is not
released: 1.0.1-alpha.1 to alpha.7 were car test builds, not published.

### Added

- The car's heading goes to the phone as its compass, for Android Auto's map at a stop, which turned with the way the
  phone lay in the car. It is the course of the car's positions while the gear says drive, kept while the car stands
  still, and never made up: the phone is told there is none in reverse, neutral or park, and until the car has driven
  forward with a position ([maintenance](docs/MAINTENANCE.md#the-cars-speed-engine-type-and-navigation-coding)). Tested
  on PC only ([#403](https://github.com/Jiraiya43/EntryNav2-Android-Auto/pull/403)).
- Service log: when the phone's music jumps to another track or back within 3 s of a key sent to the phone, a line says
  which key and how long after ([maintenance](docs/MAINTENANCE.md#the-phones-music-jumping-after-a-key)), for the jumps
  to the previous track of [#298](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/298). Nothing else changes.
  Tried in a G20 with a test build (1.0.1-alpha.7)
  ([#398](https://github.com/Jiraiya43/EntryNav2-Android-Auto/pull/398)).
- [docs/VERSIONING.md](docs/VERSIONING.md): how versions are numbered, tested and released, on a single `main` branch
  with tags; a `release/X.Y` branch only to fix a stable version.

### Changed

- At the car's start, when the car's access point is not up yet, the supervisor no longer waits a fixed 5 s before its
  next check: it looks every 500 ms and goes on as soon as the access point is up, up to 4.5 s sooner. Tried in a G20
  with a test build (1.0.1-alpha.7): ready 4.3 s after the access point was asked for, against 6.6 to 10.1 s at the
  three starts before; at that start Android Auto did not come sooner, the phone's Bluetooth being ready later still.
  Idea from xexu059 ([#393](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/393),
  [#395](https://github.com/Jiraiya43/EntryNav2-Android-Auto/pull/395)).
- The documentation is in English only: the French README, installation guide and changelog are removed, with the pages
  that only pointed to them (`CHANGELOG.en.md`, `docs/COMPATIBILITE.md`, `docs/INSTALLATION.en.md`). They stay in the
  1.0.0 sources.

### Fixed

- The steering wheel's voice key froze iDrive on an F22 with iDrive software 201811150004, at each press with Android
  Auto on screen, and iDrive had to be restarted by hand (1.0.0). On that software and older ones, and when the version
  cannot be read, the app now only hears the key: it stays iDrive's, as before 1.0.0, and nothing of iDrive's is called.
  Later software keeps the Assistant on a short press
  ([maintenance](docs/MAINTENANCE.md#the-steering-wheels-voice-key-the-phones-assistant)). Why it froze is not known.
  Tested on PC only ([#405](https://github.com/Jiraiya43/EntryNav2-Android-Auto/pull/405)).
- After reverse, Android Auto's picture stayed hidden up to 15 s after park assist's view had closed, when iDrive came
  back on one of its own screens (11 s on a G20). It now comes back when park assist ends. Diagnosis and idea from
  xexu059. Tested on PC only ([#393](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/393),
  [#394](https://github.com/Jiraiya43/EntryNav2-Android-Auto/pull/394)).
- Shown over an iDrive screen that refuses the app's pages, Android Auto no longer goes through seven seconds of
  requests again each time the camera or park assist gives the screen back: it goes on asking for its menu once a
  second, and takes the hold at the first request iDrive performs. This does not make iDrive accept the page: started on
  its Media/Radio list with the last audio source not there yet, iDrive opens its own "source not available" window and
  performs nothing of an app until the driver moves it (read in iDrive's code; in the reference car's logs, 31 arrivals
  of the phone refused out of 36 on that list, 1 out of 24 on the main menu). Until then Android Auto is shown and the
  controller also acts on iDrive's screen underneath. Tested on PC only
  ([#393](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/393),
  [#397](https://github.com/Jiraiya43/EntryNav2-Android-Auto/pull/397)).
- *Android Auto sound*: stalls of the wireless link of 150 to 400 ms cut the music, the car's output holding only 100 ms
  of it when it started playing. It now gathers 500 ms first, so a pause, a skip or a new track is heard half a second
  later; prompts keep their 100 ms. The cuts are counted at the end of the service log's `[Session]` line (`music: N
  acked by force, N cut(s)`). Tried in a G20 with a test build (1.0.1-alpha.7): five minutes of music without a cut, on
  a link that never stalled, so the gain is not shown there. Idea from xexu059
  ([#384](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/384),
  [#393](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/393),
  [#396](https://github.com/Jiraiya43/EntryNav2-Android-Auto/pull/396)).
- The first turn of the volume knob dimmed Android Auto's picture instead of showing the volume overlay: the car refused
  to have its level read, and the service learned it at that first turn. The level is now asked for at the start the way
  iDrive asks for it ([maintenance](docs/MAINTENANCE.md#the-volume-level)). Tried in a G20 with a test build
  (1.0.1-alpha.7): the level was known before the first notch; it came as the sound route was asked for, so that one
  start does not prove which request brought it ([#288](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/288),
  [#401](https://github.com/Jiraiya43/EntryNav2-Android-Auto/pull/401)).
- The roundabout exit on the cluster was fixed text, "Sortie N" on the G series and "Exit N" on the F series. It is now
  written in iDrive's language, read by the app: German, English, Spanish, French, Italian, Portuguese and Polish,
  English otherwise ([maintenance](docs/MAINTENANCE.md#the-roundabout-exit-on-the-cluster)). Tested on PC only
  ([#399](https://github.com/Jiraiya43/EntryNav2-Android-Auto/pull/399)).
- Every installation gave the phone the same vehicle id, so a phone used in two equipped cars filed both under one car
  and mixed up the settings it keeps for each. Each installation now draws its own at its first start and keeps it in
  `/var/local/data/AA/vehicle-id`; it is not made from the chassis number. After this update the phone meets the car as
  a new car, once. Tried in a G20 with a test build (1.0.1-alpha.7)
  ([#400](https://github.com/Jiraiya43/EntryNav2-Android-Auto/pull/400)).
- Position at a stop: on a car that sends its wheel speed only when it changes (an M2 F87 went 70 s without one), the
  position was let go a second after each stop and the receiver's drift came back on the map. The last speed received is
  now kept, as BMW's CarPlay keeps it. Tested on PC only
  ([#265](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/265),
  [#402](https://github.com/Jiraiya43/EntryNav2-Android-Auto/pull/402)).
- At the start, the controller's first answer, a record that says nothing, was read as a press and a position: the first
  real turn could reach the phone as a jump of 32768 notches, and a centre press could stay held until the knob was next
  used. That record is now dropped, as iDrive drops it. Tested on PC only
  ([#404](https://github.com/Jiraiya43/EntryNav2-Android-Auto/pull/404)).
- Arrows on the F-series cluster over MOST: when the cluster does not give the sizes of its six guidance fields, the
  service log no longer says that a BMW route will teach the service its fields. That cannot work, and was never seen
  to: the BMW navigation's calls to the cluster never reach the service. The log now says plainly that no Android Auto
  picture goes to the cluster and why (sizes refused or not answered), and, on a car whose coding has no BMW navigation,
  that without it the cluster offers no guidance fields. The service stops watching the cluster after that, and no
  longer watches it from each start. The [compatibility page](docs/COMPATIBILITY.md#arrows-on-the-f-series-cluster) says
  what the cars showed: no car without the navigation coded in the head unit has given usable answers
  ([#316](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/316),
  [#370](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/370)). Tested on PC.
- Touchscreen, software 202402191339: with Android Auto on screen, iDrive's own pop-ups (the reversing camera, park
  assist's view, warnings) could not be touched, only the controller worked (seen on an F45). They open over Android
  Auto's blank page without hiding it, and iDrive's touch stayed off for as long as that page showed. iDrive now gets
  its touch back about a second after one of them covers Android Auto, and loses it again before Android Auto's picture
  comes back, so a tap on Android Auto still never presses iDrive's page underneath
  ([#266](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/266)). app.log says when (`iDrive touchscreen:
  given back to iDrive`, `iDrive touchscreen: off again`). Tested on PC, then tried in an F45 with a test build
  (1.0.1-alpha.1).

## [1.0.0] - 2026-12-08 · car

First stable version, tried in the reference G20 with a test build of 1.0.0; the files set by hand were taken out
after that test, tested on PC. Since 0.12.0, the last stable version: installation and updates from a USB stick, sound
through Android Auto (the menu's box), the car's speed, position and data for the phone, and the arrows on the
F-series cluster (see the release candidates below). Since 0.13.0-rc.23: with *Android Auto sound*, the music
converted to the car's 44.1 kHz, the Assistant's voice on the car's speech route, the track buttons through iDrive's
own skip and the phone's track title on the cluster and the head-up display; the steering wheel's voice key opening
the phone's Assistant as it opens Siri on CarPlay; the BMW guidance stopped when the phone starts guiding; more of the
car's data for the phone. Nothing is set over SSH any more but `kombi-off`; the car-processed microphone of
0.13.0-rc.23 is taken out until it works. Installs from a USB stick on a car that runs 0.13.0-rc.10 or later.

### Added

- One guidance at a time, the phone's way too: when the phone starts guiding while the BMW navigation guides, the BMW guidance is stopped, as iDrive stops it when the iPhone starts guiding on CarPlay, and the phone keeps the navigation focus; iDrive's map key then opens Android Auto's navigation again. The stop is the D-Bus call `stopGuiding` the BMW navigation itself makes of iDrive's MOST `StopGuidance`: nothing is sent on the car's MOST network. Once per start of the phone's guidance, one more if the BMW navigation still guides 5 s later, then it is left guiding and the phone is told so ([maintenance](docs/MAINTENANCE.md#one-guidance-at-a-time)). Tested on PC only: no BMW guidance ran during the car's tests.
- The phone gets more of the car's own data, read on the car's network as iDrive reads it (read only: a copy of each block and one read of each function): the gear (GEAR: park, reverse, neutral, drive), the parking brake (PARKING_BRAKE), the odometer (ODOMETER), the outside temperature (ENVIRONMENT, from the Climate block `0x71`) and, from the instrument cluster (block `0xE0`), the fuel range and the low-fuel warning (FUEL). Each is declared to the phone only once the car gave a value for it, goes again only when it changes, and is told unavailable rather than left stale while the car gives none. The tank's level is not sent: nothing in the car's files gives its unit or the tank's size, so it is only logged. The driving status stays unrestricted. What is read and the lines to check are in [maintenance](docs/MAINTENANCE.md#the-cars-speed-engine-type-and-navigation-coding). Tried in a G20: the gear, the odometer and the outside temperature read; the parking brake said nothing there and the cluster did not answer for the fuel.
- With *Android Auto sound*, the track buttons through iDrive's own skip decision: the iDrive app hears it (steering wheel, centre console, the cluster's list) and the phone gets next and previous track from it. Before, iDrive sent its skips to its CarPlay source, which has no phone, so the track buttons changed nothing on some cars ([#88](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/88), MINI) ([maintenance](docs/MAINTENANCE.md#idrives-own-skip-decision)). Tried in a G20.
- With *Android Auto sound*, the phone's title, artist and album on the cluster's list and the head-up display, where iDrive shows CarPlay's, while the phone's music plays on the car's route; CarPlay's own come back when it stops. The source's name stays iDrive's own, *Apple CarPlay* ([maintenance](docs/MAINTENANCE.md#the-tracks-title-on-the-cluster)). Tried in a G20.
- The steering wheel's voice key opens the phone's Assistant while Android Auto is on screen, as it opens Siri on BMW's CarPlay. A short press: iDrive's voice command is set aside, its listener taken off iDrive's event dispatcher with iDrive's own call at the key's press, and given back at the first press with Android Auto off screen, where the key starts iDrive's voice command again. Held down, the key stays iDrive's. The iDrive app hears the key the way it hears iDrive's skip decision, and the phone gets its Assistant key, not during a call ([maintenance](docs/MAINTENANCE.md#the-steering-wheels-voice-key-the-phones-assistant)). Tried in a G20.

### Changed

- Android Auto sound (experimental): the phone's music, which it sends at 48 kHz only, is converted to the car's 44.1 kHz by the service, with a polyphase filter, instead of the car's own linear interpolation, and written at 44.1 kHz as BMW's CarPlay writes its music. Flat to 20 kHz, and what would fold back into the music 85 dB down: a 10 kHz tone comes out 90 dB clean instead of 22 dB ([maintenance](docs/MAINTENANCE.md#android-auto-sound-experimental)). Tried in a G20.
- Android Auto sound (experimental): the Assistant's voice, during a microphone session and its answer, plays on the car's speech output (`tts`, route `0x319`) as BMW's CarPlay plays Siri, instead of as a navigation prompt; never during a call, given back after the answer, and on the prompts' route as before when the car refuses it. Tried in a G20.
- Android Auto sound (experimental): with the box ticked, the service log says what the steering wheel's track buttons send, a few lines each per start: their statuses, an error the car gives to the read, the wheel's other functions, and why a press was not sent to the phone. A car where they skip nothing then tells why ([maintenance](docs/MAINTENANCE.md#android-auto-sound-experimental)). Tried in a G20.

### Removed

- The files set by hand over SSH, but `kombi-off`: every setting is now a box of the menu. `vehicle`: the car told to the phone comes from the car, its series coded in iDrive as the model, its driver's side and its engine type's fuel, and 2019. `entry-direct`: iDrive's *Android Auto* row opens the app's menu, whose first row opens Android Auto. `kombi-single-maneuver`: the cluster always gets the whole route, which the X3 G01 of software 146 refuses ([compatibility](docs/COMPATIBILITY.md#arrows-on-the-g01-cluster--software-146)). `bmw-guidance-keep`: the BMW guidance always stops when the phone starts guiding. The files left on a car are ignored.
- The Assistant's microphone processed by the car (experimental, the `assistant-car-mic` file of 0.13.0-rc.23). Tried in a G20: the car's speech service started its scenario but gave only silence, and the service went back to the raw microphone after a second. The file is ignored until this works; the Assistant hears the car's raw microphone, as always.

## [0.13.0-rc.23] - 2026-12-07 · PC

Release candidate: what BMW's CarPlay reads from the car, now for Android Auto too. The car's wheel speed
goes with its position and holds it still at a standstill, the fuel comes from the car's engine type, the
logs say whether the car has factory navigation, and one guidance at a time with the BMW navigation. An
experimental microphone processed by the car for the Assistant, off by default. Installs from a USB stick
since 0.13.0-rc.10. Tested on PC and under QEMU.

### Added

- The car's own speed goes with its position, as BMW's CarPlay gives it to the iPhone: the wheel speed, read on the car's network (MOST block `0x05`, function `0x621`, read only), is the speed sent with the car's GPS fix, and while it says 0 the position stays where the car stopped, without a heading, so that a receiver drifting at a standstill no longer moves the car on the phone ([#265](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/265)). A speed older than a second, or none, changes nothing. What is read and the lines to check are in [maintenance](docs/MAINTENANCE.md#the-cars-speed-engine-type-and-navigation-coding). Tested on PC only.
- Without a `fuel=` line in the `vehicle` file, the fuel told to the phone is the car's own: its engine type, read as BMW's CarPlay reads it (block `0x05`, function `0x701`), as petrol, diesel or electric; petrol when the car says none. Tested on PC only.
- The service log (`[GPS] car GNSS source` line) and the compatibility check (`@info|navigation|`, once the app has run) say whether the car has BMW factory navigation, read in its coding as BMW's CarPlay reads it. Without it, the car may have no GPS antenna: if the position drifts, tick *Use the phone's GPS*. Tested on PC only.
- One guidance at a time, as iDrive keeps it with CarPlay: while the BMW navigation guides, the phone is told the car's navigation holds the navigation focus, and iDrive's map key (MAP, or NAV on an F-style controller) opens the BMW map instead of Android Auto's navigation; once the BMW guidance ends, the phone's next request gets the focus back. Without a BMW guidance nothing changes. Tested on PC only: what Google Maps or Waze then does is to be seen in a car ([maintenance](docs/MAINTENANCE.md#one-guidance-at-a-time)).
- Assistant microphone processed by the car (experimental, off by default, set by hand: no menu box yet): with the `assistant-car-mic` file, each request of the phone's microphone asks the car's `micin` service for its VoIP handsfree scenario (echo cancellation and noise reduction; `F9.09.200`, type 2) and reads its sound on `proxy_voip_in`, the way BMW's CarPlay gives Siri its microphone; never during a call or with CarPlay's routes in use, the raw `mic1` whenever the car refuses, does not answer, or gives no sound, and the scenario always given back. One `[Mic] request:` line per request says which microphone the phone got and why ([maintenance](docs/MAINTENANCE.md#assistant-microphone-processed-by-the-car-experimental)). Tested on PC only, never tried in a car.

## [0.13.0-rc.22] - 2026-12-07 · PC

Release candidate replacing 0.13.0-rc.21, withdrawn: the experimental *Android Auto sound* box can be
ticked at last (a press on it did nothing in 0.13.0-rc.20 and rc.21), and with it the steering wheel's
track buttons change the phone's tracks. Installs from a USB stick since 0.13.0-rc.10. Tested on PC and
under QEMU; the box and the music through the car were tried in a car with a test build.

### Fixed

- The *Android Auto sound (experimental)* box could not be ticked: a press on it did nothing, as its action had the id of the start row's text in the menu's description, and iDrive kept only the text. It has an id of its own, and a PC test checks that no id of the menu is given twice.
- *Android Auto sound (experimental)*: the steering wheel's track buttons change tracks again. While the car plays the phone's music, iDrive takes it for CarPlay's and sends the track buttons there, where no phone is. They now go to the phone as next and previous track, the way iDrive does it: when the button is released, and nothing for a press held a second or more (iDrive seeks then; seeking is not done). With Bluetooth audio, iDrive skips as before.

## [0.13.0-rc.21] - 2026-12-07 · PC [YANKED]

Withdrawn the same day: its *Android Auto sound* box could not be ticked. Its changes are in
0.13.0-rc.22.

Release candidate: the experimental *Android Auto sound* now follows the car's clock, so a slow Wi-Fi link no
longer cuts the music, and a music route the car drops is asked for again, never over the driver's choice.
Installs from a USB stick since 0.13.0-rc.10. Tested on PC and under QEMU.

### Added

- For contributors: an ARM SDK of open-source libraries and link-only stubs builds the three programs without a copy of the car's system (#165), and `make package-local` packs them into an unsigned archive for an SSH install (#336). Releases are still built and checked against the car's own libraries.

### Fixed

- *Android Auto sound (experimental)*: the music is acknowledged as the car plays it, not as it arrives, so the phone stays about 400 ms ahead of the car and follows its clock. Wi-Fi round trips up to 300 ms, or a 400 ms stall, no longer cut the music, and a phone whose clock runs fast no longer fills the car's queue until some music is dropped. Music the car cannot play yet is acknowledged after 1 s, so the phone never stops; with *Keep logs*, the `[Session]` line counts it. Prompts are acknowledged as they arrive, as before.
- *Android Auto sound (experimental)*: when the car drops the music's route with nothing new in its place, the route is asked for again 2 s later, three times per session at most, instead of the music staying silent until the phone reconnects. Never over the driver: any other source picked in iDrive, or the audio knob pressed within the 5 s before, pauses the phone instead, and nothing is connected in its place.
- Small robustness fixes found by static analysis: the knob's callback, iDrive's usage handle, the plugin's memory at exit (#329).

## [0.13.0-rc.20] - 2026-12-06 · PC

Release candidate: the black screen after the phone came back while reversing is fixed, and an
experimental *Android Auto sound* box (off by default) plays the phone's sound through the car's
CarPlay outputs instead of Bluetooth. The project is now in English. Installs from a USB stick since
0.13.0-rc.10. Tested on PC and under QEMU.

### Added

- Android Auto menu: an *Android Auto sound (experimental)* box, off by default. Ticked, the phone sends its music and guidance prompts over the Android Auto link, and the car plays them the way BMW's CarPlay plays its own: the service asks the car's ConnectionMaster (MOST) for CarPlay's routes, `0x315` for the music and `0x31A` for each prompt, and writes the sound to CarPlay's ALSA outputs. Bluetooth stays the fallback: without Wi-Fi and BMW's CarPlay program, the car's sound library, or a ConnectionMaster that answers with CarPlay's routes free, the session keeps the sound on Bluetooth and one log line says why. The sound never ends a session: a route the car refuses or takes back for another source mutes it and pauses the phone. At the end, the entertainment source the music replaced is connected again, and the table is read to check each route is gone. Calls stay on Bluetooth. The sound travels uncompressed over the same Wi-Fi as the picture (about 1.5 Mbit/s): best left unticked where the wireless picture already lags. What is sent on the car's network is listed in [maintenance](docs/MAINTENANCE.md#android-auto-sound-experimental); with *Keep logs* ticked, the service log follows that exchange step by step (`[CarAudio]` lines). Tested on PC only, never tried in a car.

### Changed

- The project is now in English: documentation, contribution guide, templates and commit titles. This changelog and the installation guide are the references; [README.fr.md](README.fr.md) and [docs/INSTALLATION.fr.md](docs/INSTALLATION.fr.md) are French translations, and [CHANGELOG.fr.md](CHANGELOG.fr.md) keeps the French changelog up to 0.13.0-rc.19. Pull requests no longer edit the changelog: the maintainer writes the entry.

### Fixed

- Black screen after the phone came back while reversing: the unit's video decoder, which the reversing camera also uses, may refuse to start while the camera is on. It then gives its stream up (`[Video] stream aborted`), every picture from the phone fails, and Android Auto stayed connected on a black screen until it was stopped and started again (reference G20, 0.13.0-rc.19). Such a decoder now gets nothing more, and once the Android Auto picture is back on screen the session ends, as for a stalled decoder: the phone comes back within seconds to a new decoder. Tested on PC.

## [0.13.0-rc.19] - 2026-12-06 · PC

Release candidate: the Ethernet cluster's arrows go to the port the cluster announces, for the cars
where it isn't the G20's 30502 (F44). Installs from a USB stick since 0.13.0-rc.10. Tested on PC
and under QEMU.

### Fixed

- Arrows on the cluster in cars whose Ethernet cluster doesn't listen on port 30502 ([#305](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/305)): the service always aimed at the G20's 30502, but on an F44 the cluster's guidance service is on 32502 (MGD4096). iDrive has this port written nowhere: its programs learn it from the announcement the cluster sends out (SOME/IP service discovery, port 30490). The service now reads these announcements without sending anything and without taking port 30490 from iDrive (a read-only copy, as for the touchscreen), waits up to 10 s for the first one when it starts, then follows the announced port. Without an announcement it keeps 30502, as before. The `[KombiNav] cluster/HUD arrows` line says which port it took and where it came from. Nothing new is sent on the car's network. Tested on PC.

## [0.13.0-rc.18] - 2026-12-05 · PC

Release candidate: MENU no longer brings Android Auto back, iDrive's touch is also switched off when
iDrive refuses the blank page (software 202402191339), and the automatic start comes 10 s after
iDrive. Installs from a USB stick since 0.13.0-rc.10. Tested on PC and under QEMU.

### Changed

- Automatic start: Android Auto starts 10 s after the iDrive app starts, instead of 30 s; it took close to a minute to see it ([#203](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/203)). The supervisor's start check still waits up to 2 minutes for Bluetooth and the hotspot to be ready; on an F52 started at 22 s, they were at 24 s. Tested on PC.

### Fixed

- MENU brought Android Auto back 2 s later, and a second press was needed ([#203](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/203)). When a phone connects, Android Auto waits aside until the iDrive app has put iDrive on its blank page; but the phone asks for the screen as soon as its video starts, and the service gave it without ending the wait. Android Auto then came up over whatever iDrive showed, which may refuse the blank page (on an F45, the Bluetooth source screen: iDrive's touch stayed on under it, [#266](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/266)), and the next key left it "waiting", which the app took for a connection. The phone's request now waits for the app's "show", as intended since 0.12.0-rc.5. Tested on PC, with the logs of two cars.
- Touchscreen, software 202402191339: when iDrive refuses Android Auto's blank page over one of its screens, Android Auto shows without it, and iDrive's touch stayed on: the screen hidden underneath reacted to touches ([#266](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/266), skha-max). The app now switches it off in that case too, at the second reading of the service's state in a row (one second), and back on when the picture goes. Tested on PC.

## [0.13.0-rc.17] - 2026-12-03 · PC

Release candidate: a *Use the phone's GPS* box in the Android Auto menu, for a car whose position drifts
at a stop. Installs from a USB stick since 0.13.0-rc.10. Tested on PC and under QEMU.

### Added

- Android Auto menu: a *Use the phone's GPS* box, next to *Keep logs*. Ticked, the service no longer offers the car's position to the phone, which keeps its own GPS; the `gps-telephone` file already did this, but it had to be created over SSH. On an M2 F87 the car's position drifted at every stop in Android Auto, and the phone's GPS removed the drift ([#265](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/265)). The service reads the choice when it starts: changed while Android Auto runs, it stops Android Auto and starts it again, as the USB cable box does. Tested on PC.

## [0.13.0-rc.16] - 2026-12-02 · PC

Release candidate: on software 202402191339, the iDrive hidden under Android Auto no longer reacts to
touches; its touchscreen is switched off for it while Android Auto is on screen, then given back. Installs
from a USB stick since 0.13.0-rc.10. Tested on PC and under QEMU; not yet tried on a 2024 unit.

### Fixed

- Touchscreen, software 202402191339: the iDrive hidden under Android Auto also reacted to every touch. A tap on Android Auto could press what lay under it in iDrive and bring iDrive's screen back ([#266](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/266), [#203](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/203)). These units keep the touchscreen's port (UDP 30567) to themselves, so the service can only copy it. The iDrive app now switches the touchscreen off for iDrive while Android Auto's page is on screen, with the switch iDrive itself uses for its speed lock (`CHmiInputManager::enableTouchDevice`): iDrive then drops the screen's touches, and the service's copy is not concerned. The screen is switched back on as soon as the page goes (MENU, reverse gear, stop) or the app ends. Nothing changes on units that share the port (the reference G20), nor on a car coded with the screen's speed lock (variant 0x5389), where only that lock may turn the switch. A line in app.log says what the app found (`iDrive touchscreen switch`, `iDrive touchscreen port`). Tested on PC; not yet tried on a 2024 unit.

## [0.13.0-rc.15] - 2026-12-02 · PC

Release candidate: swipes and pinches on F45 with software 202402191339, which reached the phone as taps,
from the raw frames logged with 0.13.0-rc.14. Installs from a USB stick since 0.13.0-rc.10. Tested on PC
and under QEMU, with the car's frames.

### Fixed

- Touchscreen: on some F45 (software 202402191339), swipes reached the phone as taps, and pinching barely worked ([#266](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/266)). Their screen sends, between its touch frames, messages that carry none: iDrive ignores them (HmiMain3D's `CTouchDataClient::decodeTouchScreenPduData` reads nothing when byte 2 of record 1's data, or byte 0 of record 2's, is not zero), while we read them as "no finger left" and lifted the finger 1 to 5 ms after the press; the rest of the gesture was lost. They are now ignored as iDrive does, and no longer hold off the lift of a finger whose last frame was lost. The touch summary at the end of the service log counts them (`without_touch_data=`). Found thanks to the raw frames 0.13.0-rc.14 keeps; no such frame in the logs of the G20, a MINI F56 or an F52. Tested on PC with the car's frames.

## [0.13.0-rc.14] - 2026-12-02 · PC

Release candidate: Start is no longer refused when the phone keeps Android Auto's Bluetooth slot after a
stop, the phone's calls and audio come back after its Bluetooth was turned off and on, the iDrive menu has
its accents, and the service log keeps the touchscreen frames that carry a finger, to understand swipes that
reach the phone as taps. Installs from a USB stick since 0.13.0-rc.10. Tested on PC and under QEMU.

Thanks to [Bastjen](https://github.com/Bastjen) for supporting the project.

### Changed

- Service log: the 12 raw touchscreen frames written each session are now the first ones that press, move or lift a finger, instead of the very first received. On an F45 those were all empty, and the log could not show why a swipe reached the phone as a tap ([#266](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/266)). Same number of lines. Tested on PC.
- The iDrive's Android Auto menu with its accents: "Démarrer Android Auto", "Mettre à jour par clé USB", "Échec : rien n'a été modifié", in French, German, Italian and Polish, and the language names ("Français", "Español", "Português"). The texts stayed ASCII out of caution since 0.10.0; they are now UTF-8, as BMW's own apps store theirs in the same format ("Démarrage du navigateur Internet échoué"). Only the accented Latin letters of the iDrive's languages are let through (Latin-1 and Latin Extended-A): a character its fonts might lack stops the build. Tested on PC.

### Fixed

- Wireless: Start was refused every 5 seconds, until it gave up after 2 minutes, when a device stayed connected to Bluetooth slot 5 after a stop. On an F45 the phone connected to it within 4 seconds of Stop, and every start was refused ([#203](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/203)). BMW does not use slot 5: when a device is connected to it on the generic UUID, the start now asks the Bluetooth stack to drop that link, as the stop does for ours, then takes the slot as soon as it is free. A link on another UUID, or a slot still carrying Android Auto, waits as before. The compatibility check reports it (`@warn|alps|SPP 5 held by a device on its generic pair`). Tested on PC.
- Wireless: Bluetooth turned off then on again on the phone during Android Auto, the calls and audio did not always come back (G20: the audio back by itself 79 s later, the calls never; the car's tries failed). When the phone closes calls and audio together (its Bluetooth off), nothing is asked while it is away; as soon as it is back on Bluetooth (the audio, or its Android Auto link), what is still missing is asked of the Bluetooth stack 15 s later, then as after a drop. When one of them is closed by the phone and the other drops on its own within 2 s, the phone's link went: both are asked for again as after a drop. It matters most for the audio: until it is back, the car refuses the phone's Android Auto link and iDrive shows the phone as not connected (114 s on the G20). Only one of them closed by the phone (a phone setting for the car) is left as it is. Tested on PC.

## [0.13.0-rc.13] - 2026-12-01 · PC

Release candidate: the car's access point no longer offers 802.11n, against the wireless stutter, and the
restart after an update from a USB stick writes everything to the flash before the unit's reset, which takes
about a second. Installs from a USB stick since 0.13.0-rc.10; the fast restart comes from the installed
version, so since 0.13.0-rc.11. Tested on PC and under QEMU; 802.11n off tried on an X1 F48 and on the
reference G20, the reset by `aa-supervisor --reboot` and after an update on the G20.

### Fixed

- Wireless: the car's access point no longer offers 802.11n (`ieee80211n=0`, set in hostapd's memory with U-APSD, before the same beacon rebuild). On an X1 F48, a decrypted capture taken during stalls showed phone frames acknowledged by the car and then lost inside it (26 % of the data segments), against 0.09 % without 802.11n ([#203](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/203)). The setting holds for everything on the car's Wi-Fi and caps it at 54 Mbit/s. Tried in a car (X1 F48) in a personal build that contains this change: clear improvement in the first tests, no extended testing.
- Wireless: `ieee80211n=0` was not enough. The car's `hostapd` still grants 802.11n to a phone that asks for it, most likely one with the old beacon (associated about a second after the `RELOAD`): 2 starts of 7 on an X1 F48. The beacon is now also rebuilt when the wireless loop starts, and at the phone's connection, if a device is on 802.11n, it is rebuilt again and the connection refused so that the phone comes back (twice in a row at most). Any device on 802.11n counts, not only the phone: a laptop on 802.11n on the car's Wi-Fi causes two rebuilds, then the session starts anyway. Tried in a car (X1 F48) in a personal build that contains this change: 3 starts of 3 without 802.11n; the refusal of a connection never triggered in the car ([#203](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/203)).
- Restart after an update from a USB stick: the request to the unit's processor resets the unit about a second later, without stopping the services (seen on a G20 with `aa-supervisor --reboot`), not a clean shutdown as assumed. Everything is now written to the flash just before the request, and the restart's lines are added to the update's report (`update-report.txt`), written to the flash one by one: until now they went only to the service log, maintenance profile, and were lost in the reset. An update made from 0.13.0-rc.10 still restarts the old way (about 2 minutes 30): the installed version restarts the unit. Tested on PC.

## [0.13.0-rc.12] - 2026-11-30 · PC

Release candidate: Android Auto no longer gone from the menu after a night with the car parked, the phone's
calls and audio asked for again when its Bluetooth drops during wireless Android Auto, U-APSD power saving also
taken away from a phone that joined the car's Wi-Fi by itself, the thread that reads the phone no longer waiting
for the spacing of the pictures, and a `[WifiLink]` line without a misleading figure, which says when the Wi-Fi
chip restarts. Installs from a USB stick since 0.13.0-rc.10. Tested on PC and under QEMU, **not tried in a car
yet**.

### Fixed

- iDrive app: Android Auto disappeared from the menu after a night with the car parked, and SSH was needed to get it back ([#261](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/261), X2 F39; [#137](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/137), MINI F54). The car wakes the unit several times a night, about a minute each time: each wake-up loaded the app and ended before the 2 minutes that reset the crash guard, and the unit's date, standing still early in each start, put them all within the same 15 minutes. At the third, the guard took it for iDrive crashing in a loop and turned the app off. A load followed by 30 seconds of running no longer counts; an iDrive going down right after loading the app, or restarting three times within one start of the unit, still turns it off. Same rule for the automatic start (15 seconds). Tested on PC.
- Wireless: when the phone's Bluetooth dropped on its own during Android Auto (the driver out of the car for a moment, or a radio fault), Android Auto stayed on the screen over the Wi-Fi but with no sound at all, neither music nor calls: the car did not always connect the phone again. Seen for 145 s on a MINI F56 ([#88](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/88)) and 129 s on an X1 F48 ([#203](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/203)), the phone in the car, until a stop of the car made the BMW Bluetooth service try again; and for good when the phone comes back after the 70 s during which the Bluetooth stack tries by itself. During a wireless session, the service now asks the Bluetooth stack to connect again the phone's calls and audio that dropped on their own (the request the BMW Bluetooth service and CarPlay also make): 15 s after the drop if the car or the phone have not done it, then every 30 s, every 2 minutes after 5 minutes, and 3 s after the phone shows up on Bluetooth again. A drop that was chosen (Bluetooth turned off on the phone, another phone picked in the iDrive) is left as it is, and nothing changes outside a wireless session. `[PhoneAudio]` lines in the service log. Tested on PC.
- Wireless: a phone already on the car's Wi-Fi when Android Auto started (a known network it joined by itself, a phone back after a lost session) kept U-APSD power saving for the whole session: the access point only rebuilt its beacon without U-APSD when nobody was connected. On an F52, that was the case of four sessions out of four ([#203](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/203)). The beacon is now rebuilt once per start of the access point, even with a device connected: it is disconnected once and joins the Wi-Fi again at once without U-APSD, just before the phone gets its start request. Another device on that Wi-Fi (a laptop, an iPhone on CarPlay) is disconnected once too. Removing U-APSD made the stutter go on an X1 F48 ([#138](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/138)); it is not the only cause of wireless lag. Tested on PC.
- Logs: the `[WifiLink]` line wrote `0 retried` on every car, which suggested the Wi-Fi chip never had to send a frame again. Its driver does not give that number (one try per frame, "no data about retries" in its source): it is no longer written. Instead the line says when the driver restarted the chip's firmware (`chip firmware restarted`), read from the driver's state without asking the chip anything, on a thread of its own: the main loop never waits for the driver longer than 200 ms. The chip's own statistics (frames sent again, the phone's power saving) are not read: the driver asks the chip for them, and on an X1 F48 two reads 5 s apart were followed by two restarts of its firmware ([#256](https://github.com/Jiraiya43/EntryNav2-Android-Auto/pull/256), [#203](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/203)). Tested on PC.
- Wireless: pictures that arrive in pairs are still spread before going to the decoder, but the thread that reads the
  phone no longer waits for that spacing. Its acknowledgements and its answers to the phone's pings therefore no
  longer get up to 25 ms late per held picture during bursts of pictures. Over wireless, pictures now reach the
  decoder from a single thread of their own, in their order and each at its time; the held picture waits in its video
  buffer. The thread that reads the phone now waits only when the decoder's video buffers are all taken (a burst
  longer than they are), until one is free again, as before. USB mode is unchanged. Tested on PC.

## [0.13.0-rc.11] - 2026-11-26 · PC

Release candidate before 1.0. It brings the complete code review (audit of 25/11), the F-series head-up display
learned from the BMW navigation, the clean restart after an update from a USB stick, and the reports of 25-26/11:
no more crash of the service when the car shuts down, Android Auto back after OPTION then BACK, no more street
names or Wi-Fi address in the logs. Installs from a USB stick since 0.13.0-rc.10. Tested on PC and under QEMU,
**not tried in a car yet**.

### Added

- Polish translation of the Android Auto menu in iDrive, shown when iDrive is set to Polish (instead of English). As
  in the other languages, the texts stay ASCII, without diacritics ("laczenie" for "łączenie")
  ([#176](https://github.com/Jiraiya43/EntryNav2-Android-Auto/pull/176), tried on an F44; texts of the USB stick
  update: [#185](https://github.com/Jiraiya43/EntryNav2-Android-Auto/pull/185)). Tested on PC.
- Italian translation of the Android Auto menu in iDrive ([#77](https://github.com/Jiraiya43/EntryNav2-Android-Auto/pull/77)). Tested on PC.
- After an update from a USB stick, the unit now asks the unit's processor for a clean restart, as a BMW diagnostic
  tool does, instead of the restart that left the screen black for about 3 minutes. If it refuses, does not answer
  or cannot be reached, the restart is the one from before. The same by hand, with the car stopped:
  `aa-supervisor --reboot` ([maintenance](docs/MAINTENANCE.md#restarting-the-unit)). Tested on PC, not yet in a
  car.

### Fixed

- Wireless on screens wider than 1280 pixels (10.25 inches, 1440x540): the service asked the phone for a 1920x1080
  picture, and the phone closed the session as soon as the video was set up, over the car's 2.4 GHz Wi-Fi. Over
  wireless it now asks for 1280x720 at most: on a wider screen, the top of the picture (1280x480) is stretched to the
  whole screen, keeping its proportions, and touches are brought back to the picture's pixels. Nothing changes over
  the cable (1920x1080), nor on screens 1280 pixels wide or less
  ([#190](https://github.com/Jiraiya43/EntryNav2-Android-Auto/pull/190), tried wireless on an F52: picture on the whole
  screen, touch right). Tested on PC.
- Sound: the phone's audio focus requests are decoded as protobuf messages, even when their fields come in another
  order or their value takes several bytes ([#121](https://github.com/Jiraiya43/EntryNav2-Android-Auto/pull/121)). Tested on PC.
- Picture: a focus request from the car that came before the video was set up is now sent as soon as the video is
  ready, instead of waiting for another event and risking overwriting a newer state
  ([#123](https://github.com/Jiraiya43/EntryNav2-Android-Auto/pull/123)). Tested on PC.
- Wireless: at start, when the car's Bluetooth stack answered "busy" (status 4) to the renewal of Android Auto's
  advertisement, the service stopped and gave Bluetooth back. It now waits for the next renewal
  ([#97](https://github.com/Jiraiya43/EntryNav2-Android-Auto/pull/97), X1 F48, where the stack stays busy for about a minute at start). Tested on PC.
- Compatibility check: a 1440x540 screen is no longer flagged with `@warn|screen|` as never tried in a car. It has
  worked on an F52, by cable and wireless ([#190](https://github.com/Jiraiya43/EntryNav2-Android-Auto/pull/190)); the warning stays for other sizes. Tested on PC.
- FM radio: while driving, iDrive raises its radio page by itself when the tuner follows the station to another
  frequency, and Android Auto stepped aside as after a key (X1 F48, up to about twenty times a drive). With no key
  left to iDrive in the 6 seconds before, iDrive is now put back at once on Android Auto's blank page, at most 4
  times in 10 s. Only for that page (screen 523, seen in the car's log): another screen iDrive opens without a key
  still makes Android Auto step aside ([#138](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/138), after the idea of [#139](https://github.com/Jiraiya43/EntryNav2-Android-Auto/pull/139)).
  Tested on PC.
- iDrive app: when copying the logs or checking an update went past its time limit (USB stick pulled out or
  faulty), the app waited for the stopped program on iDrive's own thread, which could freeze for as long as the
  kernel held that program. The programs the app starts are now collected at each status poll, never waited for;
  the thread that waited for the supervisor is gone too. Tested on PC.
- iDrive app: before replacing functions of its object inside iDrive (start, error, end), or calling those that read
  the car's coding, the app checks that they are where it expects them. On another iDrive software where they moved,
  it is not created (iDrive starts without it, its log says why), or does not read the coding (G-series keys, BMW),
  rather than risk bringing iDrive down. Tested on PC.
- Wireless: during an Android Auto session, a Bluetooth link that opened and turned out to be the My BMW app's (BMW
  Apps) could be sent Android Auto's wireless start request, above all on cars where Android Auto shares the BMW
  Apps' Bluetooth slot. That link is now left to My BMW with nothing written into it, as outside a session. Tested on
  PC.
- Stopping wireless Android Auto: when the car's Wi-Fi access point no longer answered, the stop could wait up to
  15 s for its settings, and the supervisor then killed the service after 10 s, without its clean stop. No setting is
  asked of the access point any more once the stop is asked: the stop only waits for the one under way, 5 s at most.
  Tested on PC.
- Wireless: a phone that opened its Bluetooth link again very fast (0.1 s after closing it, as after a lost session)
  while the service was still closing the old one was no longer heard: its messages were dropped, and Android Auto
  only came back at its next connection, or after a Stop/Start. The new link now opens as soon as the old one is
  closed, with what the phone already sent. Tested on PC.
- Compatibility check: Bluetooth was read on the BMW Apps' slot (0) only, while Android Auto takes slot 5 first. With
  My BMW connected, the check called Bluetooth busy (`@warn|alps|`), and another app's UUID on slot 0 could block it
  (`@block|uuid|`) with nothing to do with Android Auto. It now reads the slot a start would take, chosen the same way,
  and names it (`@ok|alps|SPP 5`). Tested on PC.
- iDrive app: the empty popup the app opens for a moment to bring iDrive back to Android Auto's page could stay open
  when iDrive went back there by itself just before, and the app then took it for one of iDrive's popups: Android
  Auto stepped aside behind an empty popup that nothing closed. It is now closed as soon as the blank page or the
  app's menu comes back, Android Auto is brought to the screen, or a call or the camera comes up, and it is never
  taken for an iDrive popup again. Tested on PC.
- iDrive app: when the car's date moved back (set from the GPS) after a key, the app took that key for a very recent
  one for as long as the date lagged behind: Android Auto stayed on screen after a key meant to make it step aside,
  or stepped aside for the radio page iDrive raises by itself. A key dated after the current time no longer counts as
  recent. After 24.8 days of the unit running without a restart, its millisecond clock also overflowed: BACK to the
  app's menu no longer brought Android Auto's page back at once. Tested on PC.
- iDrive app: the crash guard counted every iDrive start that ended within 2 minutes, however old. Three very short
  trips, even days apart, turned the app (and its menu) off until someone stepped in over SSH. Only the starts of the
  last 15 minutes count now, as for the automatic start, and the app comes back by itself afterwards; the files of
  both guards can no longer be left half written by a power cut
  ([#4](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/4)). Tested on PC.
- USB stick update: when it ended without installing anything while Android Auto was stopping for it (a call or
  reverse gear meanwhile, or a stop that took too long), Android Auto was to start again, but the start was asked for
  too early, refused, and Android Auto stayed stopped without a word. It now starts again once fully stopped; Start
  or Stop in the menu meanwhile cancels that restart, and if it has still not stopped 45 s later, the log says so.
  Tested on PC.
- Touch: the service recognised the touchscreen by the first packet that reached its port, whatever it was. A packet
  from elsewhere, for example from a phone on the car's Wi-Fi, could make it ignore the touchscreen for the whole
  session. The touchscreen is now recognised by its first touch frame, from the unit's wired network, never from the
  Wi-Fi. Tested on PC.
- Picture: the thread that reads the messages of the car's video decoder did not check that their queue was still
  open. Had the decoder closed it, every read would have come back at once with nothing, and that thread would have
  kept a processor core at 100 % until the end of the session. It now stops; without those messages no buffer comes
  back, and the session ends as for a stalled decoder. Tested on PC.
- Picture: a video configuration from the phone far bigger than a real one (which fits in a few tens of bytes) was
  kept and put in front of each key frame; when both no longer fitted in the decoder's buffer, every key frame was
  lost while it stayed. A configuration over 4 KiB is now refused, and the previous one stays. Tested on PC.
- Cluster arrows: with no cluster on the Ethernet network (F-series, where the cluster is on MOST), every try to send
  an arrow ended in a cancel retried for a minute, although nothing could have gone out: up to several minutes of
  useless connection tries per session. A cancel is now tried only when something was really sent to the cluster.
  Tested on PC.
- Cluster and head-up arrows: a distance from the phone that was no number ("inf", "nan"), negative or absurdly
  large went through as it was, or gave the cluster a position computed at random. Such a distance now counts as
  missing: the cluster shows the distance worked out from the metres, else "-". A short text is shown as sent only
  when it is made of digits ("0.3", "1,5"), and a street name that is not valid UTF-8 no longer reaches the cluster
  as invalid characters. Tested on PC.
- Cluster arrows: the phone's navigation messages were kept whole (up to 8 MiB each), then copied and read again
  four times a second, by the Ethernet arrows' thread and by the MOST cluster's alike. Only their first 32 KiB are
  now kept (a step takes a few hundred bytes), at most 16 lanes and 16 directions per lane are read, and the
  messages are copied and read again only when a new one has come. Tested on PC.
- USB cable: a phone that accepted the request to switch to accessory mode but never did was asked again every 5 to
  6 seconds, for ever. After 5 requests with no result, it is now left alone until it is unplugged and plugged in
  again, and the log says so. Tested on PC.
- Android Auto session: messages being put together from pieces keep at most 12 MiB for all channels together (8 MiB
  per message, as before), and a message announced larger than 8 MiB is dropped at its first piece. A device that
  opened a message on each of the 256 channels could make the service hold more than 2 GiB and bring it down. Tested
  on PC.
- Android Auto session: a message too short to carry its number is dropped, instead of being taken for a picture or
  sound and acknowledged, even on the control channel. Pictures and sound are only expected on the video and audio
  channels the car announces to the phone; another channel can no longer change the stream number Android Auto
  expects in the picture's acknowledgements. Tested on PC.
- Android Auto session: the pieces of one message must be all encrypted or all in clear, otherwise the message is
  dropped; a second version answer from the phone no longer starts the secure handshake (TLS) again in the middle of
  a session. Once the session is secured, a message that comes in clear, other than a ping, is still handled as
  before, but the service log notes it (once per kind of message), to learn whether real phones send any before
  refusing them. Tested on PC.
- Android Auto session: when the secure handshake (TLS) with the phone fails, the session ends at once, instead of
  after 5 seconds of silence from the phone. A handshake message that comes once the session is secured is ignored,
  instead of breaking the session at the next message; a handshake message over 64 KiB is refused. Tested on PC.
- Android Auto session: when the phone closes the secure link (TLS), or a damaged record follows a readable message
  in the same frame, the session ends at that frame, instead of going on until the next encrypted frame or until 5
  seconds of silence. Tested on PC.
- Android Auto session: a connection that has not finished the secure handshake (TLS) 10 seconds after it opened is
  closed. A device on the car's Wi-Fi that sent an empty frame now and then without ever negotiating kept the only
  session place, and the phone could no longer connect. The previous phone's handshake no longer counts for the next
  connection. Tested on PC.
- Android Auto session: the secure link (TLS) never offers compression, and a frame that would give more than 8 MiB
  once decrypted ends the session. No phone uses the one or does the other: nothing changes for them. Tested on PC.
- Android Auto session: before the secure negotiation (TLS) is over, only the handshake's messages may come in clear
  (version, TLS, ping, goodbye), 64 KiB at most; any other message is refused and noted once. The TLS link no longer
  accepts a renegotiation asked by the phone, no longer offers old ciphers, and frees its memory at the end of each
  session. Tested on PC.
- Android Auto session: the phone's connection is read in blocks (fewer system calls per picture), touch and the
  controller keeping priority. Tested on PC.
- Wireless: the phone listener no longer opens on every interface when the access point's address is unreadable,
  and its connections no longer pass to the programs the service starts. Tested on PC.
- Wireless: the Bluetooth exchange with the phone keeps its time limits even when the phone sends a trickle or stops
  reading; the service's crash handler is safer. Tested on PC.
- iDrive app: stopping Android Auto checks that a process number is really the supervisor's or the service's before
  stopping it; the app's and the service's files no longer follow symbolic links. Tested on PC.
- iDrive app: a service restarted between two polls gets the car's state again (reverse gear, call, parking aid), a
  restart asked right after a launch is no longer lost, and an error in an iDrive callback no longer reaches iDrive.
  Tested on PC.
- Touch: a pinch cut short by an iDrive window, the reverse gear or Android Auto stopping ends properly on the phone
  (no finger left down). Microphone, volume pill, controller and GPS made sturdier. Tested on PC.
- Wireless: a small program started by the service (the access point setting before each connection) got a copy of
  the phone's connection and of Android Auto's port. Had the service opened its port again meanwhile, it could not take
  it and the phone was no longer accepted until a restart, as another project saw in a car. These connections no longer
  pass to the programs the service starts. Tested on PC.
- iDrive app: another project saw iDrive freeze and the head unit restart when its app read an iDrive service from a
  posted task. Ours reads them (coding, driving mode popup setting) only as the app starts and when the driving mode
  changes; they are now refused inside a posted task, so that a later addition cannot make that mistake. Nothing
  changes in the car. Tested on PC.
- Arrows on the F-series cluster over MOST: when the cluster did not answer on the known fields (the 6WA cluster's),
  nothing was drawn ([#88](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/88), MINI F56: none of the six
  sizes read). The service now learns the cluster's fields by listening to the BMW navigation during a route, and keeps
  them in the `kombi-most-layout` file: one BMW route is enough, Android Auto uses them afterwards. Nothing is sent to
  the cluster during that route, and a street name is never kept nor written to the log. The log sums up what the
  navigation does with each field, and says once each answer from the cluster that belongs to nothing (a refused size
  read, for instance). Tested on PC, not yet in a car.
- Logs: the service's log no longer writes the street names of Android Auto's guidance (neither in the cluster arrow
  lines nor in the bytes of the phone's navigation messages), only their length. This log is often posted in issues,
  and a street tells where the driver is. Tested on PC.
- iDrive app: after OPTION then BACK (or tilt left), Android Auto comes back by itself instead of a blank page
  ([#137](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/137), MINI F54; the same software as the
  BMWs). iDrive ignored the request for the app's menu while its option panel was open, and nothing brought the
  picture back once the panel closed: it took a second BACK then *Open Android Auto*. A choice in the panel leaves
  Android Auto aside as before; phone gone meanwhile: the app's menu. Tested on PC.
- Arrows on the F-series cluster (MOST): once the cluster's fields are found, the service no longer tries the G-series
  Ethernet cluster, each try of which made it wait a few seconds; and the log line of the first picture no longer
  suggests a fault when the arrow shows ([#79](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/79)). Tested
  on PC.
- Logs: the Bluetooth exchange with the phone no longer writes the car's Wi-Fi name or address (BSSID) in the service's
  log, only whether they are there: these logs get posted in issues. Tested on PC.
- Car switch-off: the service no longer crashes when the car's vMOST service stops first (`free(): invalid pointer`,
  seen in 0.13.0-rc.10 logs). The car's vMOST library closes its connection itself after a failed read or send, and a
  second close crashed it: the controller, the F-series cluster arrows, the Wi-Fi hotspot request and the clean
  restart no longer close it a second time. Tested on PC.

## [0.13.0-rc.10] - 2026-11-24 · PC

Release candidate: updates from a USB stick, without a PC (archive signed by the project, everything checked before
anything is written, an interrupted update finished by the next one), and Android Auto's arrows on the cluster of
F-series cars over MOST. This version itself still installs over SSH (installation steps 1 to 3); later ones can be
installed from a USB stick. Tested on PC and under QEMU, **not yet tried in a car**.

### Added

- **Update from a USB stick**, with neither a PC nor SSH: the archive of a published version, copied as is to the root
  of a stick, then *Mettre à jour par clé USB* (*Update from USB stick*) in the Android Auto menu. A first press checks
  everything without installing anything (the project's signature, the hash of every file, programs built for this
  unit, the libraries and functions they need present on the car) and says what a second press installs: a newer
  version, an older one, or the same one again. The second press, never during a call or in reverse gear, stops
  Android Auto, takes exactly the archive that was checked, writes the new files beside the old ones, reads them back,
  then puts them in place one by one by renaming; the unit restarts by itself. Refused without any change, the
  install starts Android Auto again. A power cut during the swap is finished by the next update, from the list kept on
  the data partition. Report in `EntryAA-update.txt` on the stick and in the copied logs
  ([installation](docs/INSTALLATION.md#from-a-usb-stick-without-a-pc)). Published archives now hold an `UPDATE` list signed by
  the project's key; an archive built by oneself (`tools/package_release.py --unsigned`) installs by SSH only. This
  version itself still installs over SSH, once; later ones from a USB stick. Tested on PC and under QEMU with the
  car's glibc and libcrypto, not yet in a car.
- Version number in the title of the *Help* page of the Android Auto menu in iDrive (for example "Help -
  0.13.0-rc.10"): a photo of the page is enough to know which version runs in the car. Its six lines stay the
  same. Tested on PC.
- The phone sees the car's series ("BMW G20", "MINI F56") instead of "iDrive" when the `vehicle` file gives no model.
  The iDrive app reads it in the coding, where CarPlay reads it to introduce the car to an iPhone, never reading the
  rest of that block, which holds the car's VIN ([#15](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/15)).
  The file's `model=` line always wins. Tested on PC.
- Android Auto's arrows on the cluster of F-series cars, over MOST: arrow, distance, unit and street, in the guidance
  fields the BMW navigation fills (`HUD_Terminal` block). Only without an Ethernet cluster (G-series cars do not
  change), never during BMW guidance, nothing created on the cluster. A cluster that answers seconds late after a cold
  iDrive start is waited for (10 s per call, eight calls ahead), and the arrow follows the guidance when it moves to
  the head-up display
  ([compatibility](docs/COMPATIBILITY.md#arrows-on-the-f-series-cluster),
  [#79](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/79)). Tested on PC only, from the description of a
  6WA cluster (F52).

### Fixed

- Android Auto reception: the size limit of a message is checked with no risk of overflow on ARM, separately for each
  message. A message that is too large is dropped and its remaining fragments are ignored up to its end; a whole message
  does not disturb the fragments in progress ([#122](https://github.com/Jiraiya43/EntryNav2-Android-Auto/pull/122)).
  Tested on PC.

## [0.13.0-rc.9] - 2026-11-22 · PC

Release candidate: logs without a PC (kept after the car sleeps, copied to a USB stick from the iDrive menu) and
wireless that comes back quickly after a drop (Bluetooth link dropped by the car's stack, access point beacon
rebuilt only once). Tested on PC and under QEMU, **not yet tried in a car**.

### Added

- Logs without a PC or SSH. The Android Auto menu in iDrive has two more rows: *Keep logs*, which turns the logs on
  (the `maintenance` file), and *Copy logs to USB stick*, which copies them onto a USB stick plugged into the car, in
  an `EntryAA-logs/<date>` folder, with the head unit's software version. The row then says whether the copy worked,
  or that there is no stick or no log. Nothing is deleted or changed on the head unit
  ([maintenance](docs/MAINTENANCE.md#logs)). Tested on PC.

### Fixed

- Service log lost when the car went to sleep: it lived in RAM (`/tmp`), and the log of a drive was gone before it
  could be fetched ([#101](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/101),
  [#88](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/88)). With logs on, it now lives on the data
  partition like the app's: 512 KB at most, plus the previous 512 KB in `service.old.log`, checked every 5 s so that
  it never fills the partition. `/tmp/entry-aa-service.log` stays as a link to it. If the partition refuses to open
  it, it goes back to RAM as before. Tested on PC.
- Wireless: after a drop, the phone took 3 to 7 s to come back instead of 2 s with 0.13.0-rc.8
  ([discussion #30](https://github.com/Jiraiya43/EntryNav2-Android-Auto/discussions/30), F45). While it joins the
  Wi-Fi, the phone reopens its Bluetooth link about every 400 ms, and the service had the access point rebuild its
  beacon each time (up to 6 times in 4 s), which can disconnect it mid-join. The beacon is now rebuilt once per
  start of the access point; the setting itself is still made each time. Tested on PC.
- Wireless: restarting the phone after a drop (0.13.0-rc.7) closed the Bluetooth link on our side only. The phone
  saw nothing and kept waiting: back after 70 s, or not at all, on the MINI F56 of
  [#88](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/88). The service now asks the car's Bluetooth
  stack to drop that link, as Stop does: the phone sees it close, opens it again and gets a new request, as after
  Stop then Start, where it came back within 2 s. Tested on PC.

## [0.13.0-rc.8] - 2026-11-22 · PC

Release candidate: sturdier wireless (no U-APSD offered to the phone, session restarted after a failed send or a
broken encryption, Bluetooth given back on stop), a picture that no longer freezes after lost messages or a stalled
decoder, the driver's side read from the car's coding, no more blank screen after reversing. Tested on PC and under
QEMU, **not yet tried in a car**.

### Added

- Driver's side read from the car's coding: the iDrive app asks iDrive whether the car is coded left-hand or
  right-hand drive, as it already does for the brand and the keys, and the service tells the phone. A right-hand
  drive car no longer needs a `side=right` line in the `vehicle` file; that line is still accepted and wins over the
  coding. When the coding says nothing certain, left-hand drive as before. The app's log writes `driver side: left` or
  `right`, the service's log the side it received. Tested on PC.

### Changed

- Wireless: a picture that arrives less than 25 ms after the previous one waits for the rest of that delay before
  going to the decoder. Over Wi-Fi, pictures can arrive in pairs, a few milliseconds apart: the screen only draws the
  last one received at each refresh, the first of the pair is never shown, and the picture stutters although nothing is
  lost on the network. The picture that follows a held one never waits: the added delay stays at 25 ms at most and does
  not build up, and well-spaced pictures go through at once. USB mode is unchanged. The maintenance log line written
  every 10 s counts the pictures that arrived too close to the previous one, those held and the longest wait, to see
  whether our cars have this defect. Tested on PC.

### Fixed

- Wireless: on stop, Bluetooth could fail to be given back while the phone was still looking for the car, and the
  following Starts were then refused in less than a second. While the Android Auto record stays on its Bluetooth slot,
  the phone can reconnect to it before the supervisor, which looked at the slot every 100 ms, has seen it free, and the
  car's Bluetooth stack refuses to change the record of a connected slot. This is the most likely explanation of
  [#88](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/88) (MINI F56, Galaxy Z Fold: two Starts refused
  after Stop). The supervisor now looks at the slot every 10 ms, puts the original record back as soon as it is free,
  and asks for the disconnection again when the phone came back first (4 times at most, 8 s at most). The earlier
  checks remain, and an unconfirmed restore always keeps its log. Tested on PC.
- Wireless: when Wi-Fi stalled for several seconds during a send from the car, the session went on over a broken
  connection. The send given up after 5 s could leave a message cut in two, and everything the car sent afterwards was
  unreadable for the phone, without the session ending. A failed send now ends the session like a drop: nothing more
  goes out, and the phone is restarted as after a lost session. Tested on PC.
- Wireless: an encrypted message damaged on the way left the session running on dead encryption. In TLS, a record that
  fails its check is fatal: nothing decrypts afterwards, not even the good ones, and the session waited for 15 more
  unreadable frames before ending. The first message the car sent next (often the ack of that picture) also went out
  with OpenSSL's alert in its place. The session now ends at that frame without sending anything more, and the phone is
  restarted as after a lost session. A record cut over two frames is still read normally, and 16 frames in a row that
  bring no complete record still end the session. Tested on PC.
- Picture (or guidance prompts) frozen for the rest of the session after a few lost messages. The phone only sends 10
  messages ahead without an ack from the car; a message the car dropped (picture too short, fragments that arrived
  incomplete, unreadable fragment) was never acked and kept one of those places for good, and at the tenth the stream
  stopped. Each dropped message is now acked once, and the rest of a message lost on the way is ignored quietly up to
  its last fragment. Tested on PC.
- Picture: if the car's video decoder stopped giving back its buffers (after a decoding error, its watchdog or an
  abort), the Android Auto picture stayed frozen until the end of the session, while the phone kept sending pictures
  that found no room. When no buffer has come back for 3 s while the picture is on screen, the service notes it once
  and ends the session like a drop: the phone comes back on a fresh decoder (wireless: its Bluetooth link is closed to
  start again; USB: it is asked again). The following pictures no longer wait 20 ms each for a buffer that will not
  come. Tested on PC.
- Assistant microphone: a microphone that gave no more sound blocked reading, and with it stopping Android Auto (Stop
  or end of the service). A microphone that failed again right after being repaired was also closed and reopened
  without a pause, in a loop, as long as the Assistant listened. The microphone is now read without blocking, in
  100 ms slices; 2 s without sound count as a failure, it is reopened after 1 s, and after 3 failures in a row without
  any sound it waits for the phone's next request. Stopping stays immediate. Tested on PC.
- Car GPS: a single speed of 70 m/s (252 km/h) or more is enough for Android Auto to ignore the speed of every
  following position until the end of the session. The service accepted up to 150 m/s, and the speed computed between
  two positions could exceed 70 m/s when a position arrived late. Every speed sent now stays below 70 m/s: a faster
  position goes without its speed, and a computed speed that is too high is not sent, nor the bearing that goes with
  it. Tested on PC.
- Car description: the phone always received Google's model (the Desktop Head Unit), that is left-hand drive, petrol
  plus electric and a Tesla Supercharger connector. A right-hand drive car was thus announced as left-hand drive, and
  Android Auto laid its screen out for the wrong side. The `vehicle` file now accepts `side=left` or `side=right` and
  `fuel=petrol` or `fuel=diesel` (without them: the side coded in the car, see "Added", and petrol); the phone receives
  the driver's side, a single fuel and no charging connector ([installation](docs/INSTALLATION.md)). Tested on PC.
- Touch: when the Android Auto picture went away (volume, iDrive window, reverse gear, MENU) as the finger lifted, the
  phone could keep that finger down until the next touch. The release that arrived just after the picture left was not
  sent, and the service forgot that finger with nothing left to release. The release of a finger the phone saw touch
  down is now always sent to it; nothing else goes out once the picture is gone. Tested on PC.
- Keys: COM pressed just before a call started stayed held on the phone until the picture went away. During a call,
  COM is left to iDrive's call screen, and that rule also held back the release of a press already sent to Android
  Auto. The release now always follows its press; a COM pressed during the call stays with iDrive, as before. Tested
  on PC.
- iDrive app: Android Auto could step aside without any key being pressed. When iDrive left the blank page for one
  poll, came back to it, then left it again for one poll less than 3 s later, the app took those two departures for a
  confirmed iDrive key (MENU, MEDIA…). The first departure is now forgotten as soon as the blank page comes back; a
  real key is still confirmed at the next poll. Tested on PC.
- iDrive app: blank screen after reversing
  ([#88](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/88), MINI F56). Park assist stays on for a while
  after reversing, and Android Auto stayed hidden as long as it was. When BACK closed its view (or it closed by
  itself), iDrive went back to Android Auto's blank page without its picture, until park assist ended or the driver
  went through the menu. That return to the blank page, out of reverse, now counts as choosing Android Auto, which
  stays on screen until park assist next changes. The service's log no longer says "picture back" when leaving
  reverse while park assist still hides the picture. Tested on PC.
- Wireless: picture and sound stuttering with some phones
  ([#138](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/138), X1 F48). The car's Wi-Fi offers U-APSD, a
  phone power-saving mode, and the Wi-Fi chip then held the phone's frames back for several seconds: on peppearci's
  X1 F48, its counter of expired U-APSD waits reached 1700 in 12 minutes, and the stuttering was gone without U-APSD.
  Before each Wi-Fi exchange with the phone, the service now sets hostapd to stop offering it, then has it rebuild its
  beacon, from which the phone asks for U-APSD when it connects. That rebuild disconnects the devices present: it is
  only done when none is on the car's Wi-Fi, so an iPhone on CarPlay is never cut off. The setting stays in memory, no
  file of the car changes. The service's log says what was done (`car access point:` line,
  [maintenance](docs/MAINTENANCE.md)). Tested on PC.

## [0.13.0-rc.7] - 2026-11-20 · PC

Release candidate: after a wireless drop, Android Auto comes back by itself when the phone keeps its Bluetooth link,
instead of waiting for Stop then Start. Tested on PC and under QEMU, **not yet tried in a car**.

### Fixed

- Wireless: after a drop, Android Auto did not come back by itself when the phone kept its Bluetooth link open. The
  service answered that link without ever asking the phone to come back, and Stop then Start was needed
  ([#88](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/88): MINI F56, Galaxy Z Fold, back within 2 s
  after the manual restart). A lost session (phone silent for 5 s, broken connection) now closes that link: the phone
  opens it again and receives a new request, as after a restart. Leaving Android Auto on the phone is not a drop, and
  USB mode is unchanged. Tested on PC.

## [0.13.0-rc.6] - 2026-11-20 · PC

Release candidate for the wireless slowness: the Android Auto connection gets the Wi-Fi "video" priority, like the
car's CarPlay. Also: the camera after reversing, incomplete Android Auto messages. Tested on PC and under QEMU,
**not yet tried in a car**.

### Changed

- Wireless: the Android Auto connection gets the Wi-Fi "video" priority, as the car's CarPlay does for its picture
  (Apple's code in BMW's CarPlay: `IP_TOS` 0x80, Wi-Fi video category). What the car sends to the phone (picture acks,
  touch, keys, TCP acks) then goes before ordinary traffic; until now, nothing was marked. A trial against the wireless
  slowness ([discussion #30](https://github.com/Jiraiya43/EntryNav2-Android-Auto/discussions/30),
  [#101](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/101),
  [#129](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/129)): the effect remains to be measured in a car.
  USB mode is unchanged. Tested on PC.
- Android Auto reception: reuse buffers throughout each connection without changing protocol limits. Reassembled
  message buffers larger than 1 MiB are released after use. Tested on PC.

### Fixed

- Reverse gear: leaving reverse sometimes arrives before the camera closes, and Android Auto could come back too
  early. The app now waits until iDrive comes back to one of the app's pages, or until the driver chooses Android Auto
  (Open, entry), 15 s at most ([#114](https://github.com/Jiraiya43/EntryNav2-Android-Auto/pull/114), adapted from
  AramayisAntonyan's work). Tested on PC, not yet tried in a car.
- Android Auto reception: a message fragment (MIDDLE or LAST) that arrives without its start is rejected, instead of
  giving an extra picture or ack ([#115](https://github.com/Jiraiya43/EntryNav2-Android-Auto/pull/115)). Tested on
  PC.

## [0.13.0-rc.5] - 2026-11-19 · PC

Release candidate: no black screen when changing driving mode if iDrive is not set to show the mode window,
USB-specific compatibility check, BMW Apps link in the wireless log. Tested on PC and under QEMU,
**not yet tried in a car**.

### Added

- Wireless log: each `[WifiLink]` line says whether a phone holds the Bluetooth link for BMW Apps (My BMW,
  AAIdrive, the phone's *Apps* option in the car), which shares a chip with Wi-Fi. With *Apps* enabled, wireless
  Android Auto started poorly on an F40 ([#71](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/71)):
  the logs will show whether this link is active during slowdowns. Read-only, only when logging is enabled.
  Tested on PC.

### Fixed

- Compatibility check: a failed Bluetooth check (`alps`, `uuid`, `spp`) reported `@block` as if it prevented all
  installation, although only wireless uses it. Its detail now says so (`wireless only`), and with the
  `/var/local/data/AA/usb` file it reports `@info`. An `@info|usb|` line shows that USB mode is selected
  ([#106](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/106): 2017 F20 using USB, Bluetooth library
  from a different build). Tested on PC.
- Driving mode changes: Android Auto disappeared for 3.5 s to show the mode window even when the mode display was
  disabled in iDrive, causing a black screen at every change
  ([discussion #28](https://github.com/Jiraiya43/EntryNav2-Android-Auto/discussions/28)). The app now reads this
  iDrive setting, and Android Auto stays on screen when it is off. If the setting cannot be read, behavior is
  unchanged. Read from the reference car's system and tested on PC, not yet tried in a car.

## [0.13.0-rc.4] - 2026-11-18 · PC

Release candidate: volume overlay during a call, updated compatibility check for 800x480 screens. Tested on PC and
under QEMU, **not yet tried in a car**; outside calls, nothing changes on screen.

### Fixed

- Service log: `[SDR] main VideoConfig` always showed 0 for the left margin; it now shows the value sent to the
  phone (40 on a MINI). The phone already received the correct value.
- Compatibility check: an 800x480 screen is no longer flagged with `@warn|screen|` as never tried in a car. It has
  worked on an i3, an F20, an X1 F48 and a MINI F57; the warning remains for other sizes.
- Volume overlay during a call: it did not appear. During a call, the controller and steering wheel buttons adjust
  call volume, which iDrive reports on a different scale (25 to 100 on a MINI F56), and the service ignored it.
  It now shows the overlay after a button press or on a change, never merely when a call arrives
  ([#88](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/88)). Tested on PC using that car's log,
  not yet tried in a car.

## [0.13.0-rc.3] - 2026-11-16 · PC

Release candidate: Android Auto moves to the background while parking assistance is opened with its button. Tested
on PC and under QEMU, **not yet tried in a car**; nothing changes while parking assistance is off.

### Added

- Parking assistance opened with its button without selecting reverse: Android Auto stayed over the camera. The
  iDrive app monitors `sensors.PDCStatus`: when parking assistance turns on, Android Auto moves to the background as
  it does in reverse and returns when it ends. As parking assistance stays on for a while after reversing, choosing
  Android Auto during that time (Open, the entry button, double MEDIA) keeps it on screen until the next status
  change ([#26](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/26)).
- App log: the screen displayed by iDrive (`hmi.graphicalContext`) at each change, to identify camera and panorama
  screen numbers for each car.

## [0.13.0-rc.2] - 2026-11-16 · PC

Release candidate: two fixes for 0.13.0-rc.1, MINI touch input and Start being rejected after the clock moves
backwards. Tested on PC and under QEMU, **not yet tried in a car**; a BMW receives the same car description and
touch input as before.

### Fixed

- MINI: touch input landed 40 pixels to the right of the finger since 0.13.0-rc.1. The edges hidden by the circle are
  margins for the phone, whose display starts 40 columns further in; it reads touch in its own pixels, so each point
  is now given in that coordinate system ([#78](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/78),
  [#88](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/88)). Nothing changes on a BMW.
- Start rejected ("pressed again within 3 s") after stopping, until the unit's clock, set back by a few hours after
  startup, caught up with the previous start time. The iDrive app's delays (Start debounce, service shutdown,
  automatic start 30 s after iDrive, guard reset) now use the unit's monotonic clock, unaffected by clock changes;
  previously automatic start could also wait that long
  ([#86](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/86)).

## [0.13.0-rc.1] - 2026-11-15 · PC

Release candidate: MAP opens Android Auto navigation, MINIs are recognized (brand and round screen), volume and
mute behave like iDrive, plus the fixes from 0.12.1-rc.1 through rc.4. Tested on PC and under QEMU,
**not yet tried in a car**; a BMW receives the same car description as before.

### Added

- MAP opens Android Auto navigation when it is on screen, like NAV, instead of returning the screen to the BMW map;
  this is how iDrive handles CarPlay. Only MENU and OPTION leave Android Auto
  ([#1](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/1)).
- MINI: the brand coded in iDrive is read at startup; a MINI identifies itself to the phone as "MINI" rather than
  "BMW". Its screen is framed by a circle that hides the edges: the phone keeps its buttons out of 40 columns on
  each side of a 1280-wide screen, 25 on an 800-wide screen
  ([#56](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/56),
  [#64](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/64),
  [#78](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/78)).
- Mute on the volume overlay: pressing the volume button toggles mute in iDrive; one volume step clears it. The
  overlay shows a crossed-out speaker.
- Corrupted picture after a lost video frame: the session asks the phone for a full frame, not during the first
  5 seconds of video and at most once every 10 s.

### Fixed

- Volume overlay opening by itself on connection with an empty bar: the car also sends another source's level
  (with a minimum above 0), and sends the same level repeatedly. Only controller volume opens the overlay, on a
  change or just after a volume button press, like the iDrive bar
  ([#56](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/56)).
- Broken encrypted stream: after 16 consecutive frames fail to decrypt, the session ends rather than keeping a
  frozen picture until the silence timeout.
- `[WifiLink]` log: no more false "signal 0 dBm" (the chip did not measure the level) or transmit rate to the
  phone, which the driver does not know (it reported 1 Mbit/s everywhere).

## [0.12.1-rc.4] - 2026-11-14 · PC

Release candidate to try double-pressing MEDIA after another button on the older controller (the F20 in #55), on
top of 0.12.1-rc.3. Tested on PC and under QEMU.

### Fixed

- Double-pressing MEDIA had no effect on the older controller after another button (MENU, for example): another
  button made the service forget MEDIA's state, and the older controller, which sends only one message per press,
  restored it only on the next press, losing that press for the gesture. Another button now cancels the gesture
  without forgetting the state, and each press on the older controller is treated as preceded by a release. Found
  and analyzed on an F20 ([#55](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/55)). Tested on PC
  and under QEMU.

## [0.12.1-rc.3] - 2026-11-14 · PC

Release candidate to try the MEDIA button on the F20 in #55 (controller coded 0x5141), on top of 0.12.1-rc.2.
Tested on PC and under QEMU; nothing changes on a G-type controller.

### Fixed

- MEDIA on an F20 with the small ZBE3 controller still had no effect in 0.12.1-rc.1: this car is coded with the
  0x5141 variant, and iDrive translates its media button to code 15, which had no Android Auto key. Code 15 comes
  only from this button: it is now MEDIA, like code 5 on other small F controllers (opens Android Auto music,
  used for the double press). Reported with the coding read from the car
  ([#55](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/55)). Tested on PC and under QEMU.

## [0.12.1-rc.2] - 2026-11-14 · PC

Release candidate to try finger swipes on an F45 (reading finger state like iDrive), on top of 0.12.1-rc.1. Tested
on PC and under QEMU; nothing changes on the reference G20. When installed over a version older than 0.12.1-rc.1,
it requires a head unit restart.

### Fixed

- Swipes received as taps on an F45: scrolling a list or moving the map was impossible; Android Auto opened the
  touched item ([discussion #30](https://github.com/Jiraiya43/EntryNav2-Android-Auto/discussions/30)). The service
  read finger state from 4 bits; iDrive reads it from 2 bits (press, move, release) and stores the adjacent 2 bits
  separately. On a screen that sets those adjacent bits, movements were discarded and the finger appeared to lift
  after about 100 ms. The service now splits the byte like iDrive. Nothing changes on the reference G20, whose screen
  leaves those bits at 0. Tested on PC and under QEMU; not yet tried in a car.

## [0.12.1-rc.1] - 2026-11-14 · PC

Release candidate to try buttons interpreted according to car coding on F-series controllers (F20, F45), especially
small 5-button controllers. The 6-line *Help* page was seen in the reference G20; the buttons interpreted according
to coding have only been tested on PC and under QEMU. It changes the iDrive app: when installed over a previous
version, it requires a head unit restart.

### Fixed

- Older controller buttons interpreted incorrectly on small F-series controllers: on an F20 (5-button ZBE3), MEDIA
  was read as COM and COM as MAP, and double-pressing MEDIA did not work
  ([#55](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/55)). iDrive chooses each button's key based on
  the car's coding (G- or F-type controller): the iDrive app now reads the same coding at startup and writes it for
  the service (`/tmp/entry-aad-controller`), which translates buttons like iDrive. The media button on a small F
  controller opens Android Auto music and is used for the double press; NAV on an F controller opens its navigation.
  Without this file (older app), the previous table remains. Nothing changes on a G-type controller. Tested on PC
  and under QEMU; not yet tried in a car.
- *Help* page: in the car it displays only 6 lines of about 36 characters and does not scroll (its lines cannot be
  selected). The credit, in positions 8 to 10, remained invisible, and several lines were cut off. The page now fits
  in 6 short lines: the credit first ("Free: github.com/Jiraiya43", the profile leading to the repository), then NAV,
  MEDIA, COM, MENU and BACK, and the phone paired for audio.

## [0.12.0] - 2026-11-13 · car

First stable release of the 0.12 series: 0.12.0-rc.12, tried in the reference G20, plus two lines on the iDrive
*Help* page. The code of the three programs is that of rc.12; only the version number announced to the phone changes.
The modified *Help* page has only been seen on PC. It changes the iDrive app: when installed over a previous version,
it requires a head unit restart.

### Added

- *Help* page in the iDrive Android Auto menu: two lines at the bottom say that the software is free and not for sale,
  with the repository address (`github.com/Jiraiya43/EntryNav2-Android-Auto`). They remain visible in any redistributed
  copy of the archive. Text in English, French and German.

## [0.12.0-rc.12] - 2026-11-13 · car

Release candidate, **tried in the reference G20** (software 202111011321), wirelessly, with an identical test kit:
automatic start on every startup, Android Auto on Bluetooth slot 5, double MEDIA press, BACK, MAP and MENU.
Versions 0.12.0-rc.7 through rc.11 were used only for test kits and were not published. The archive is now named
`entrynav2-android-auto-<version>-armhf.tar`. It changes the iDrive app: when installed over a previous version,
it requires a head unit restart.

### Added

- Return to an Android Auto session connected in the background with two short MEDIA presses, at most 500 ms between
  releases. The controller reader already in the service detects the gesture; the iDrive app checks the session,
  shutdown, calls and reverse again before opening the picture through the *Open* button's path. A single press
  keeps its usual effect; on screen, MEDIA keeps its Android Auto controls. No new process, MOST provider or modified
  BMW file. Proposed by [@wowDaiver](https://github.com/wowDaiver)
  ([#40](https://github.com/Jiraiya43/EntryNav2-Android-Auto/pull/40)). Tried in the reference G20 (CCS35up,
  wireless) and an X3 G01 (USB cable); not yet on the older controller.

### Changed

- The project is now called **EntryNav2 (EntryEvo) Android Auto**, and its repository
  `Jiraiya43/EntryNav2-Android-Auto`. The old address `Jiraiya43/entry-aad` redirects to the new one, including
  published release downloads. Names on the car do not change: programs, directories, iDrive app and settings stay
  the same, and an existing installation updates as before.
- Bluetooth: Android Auto now takes the free serial slot 5 in the car's Bluetooth stack instead of slot 0 for BMW
  Apps, where My BMW connects. While Android Auto was running, My BMW could no longer find the car, and the BMW
  service for that slot treated each link as its own; one user saw wireless slowdowns disappear after blocking My BMW
  ([#44](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/44)). If slot 5 is not free, Android Auto stays
  on slot 0 as before; the slot is returned on shutdown. Tried in the reference G20: Android Auto starts and stays
  connected on slot 5, while slot 0 remains available to My BMW. The effect on slowdowns remains to be confirmed by
  those who experienced them.

### Fixed

- Android Auto moving to the background about 1.5 seconds after pressing BACK when it had been opened with NAV,
  MEDIA or COM (for example BACK in its map). iDrive also opens its own screen underneath, and BACK returns it there;
  the iDrive app mistook this change for a key leaving Android Auto. BACK and a left tilt are now handled like NAV,
  MEDIA and COM: Android Auto keeps the screen and iDrive is returned to the blank page. MENU, MAP and OPTION still
  leave Android Auto, even immediately after BACK. Seen in an F30's logs
  ([#43](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/43)). Tried in the reference G20 (BACK and left
  tilt in Android Auto, MAP and MENU leaving it); the exact F30 case, BACK after NAV, remains to be confirmed on an F30.
- Android Auto session disconnected 5 seconds after MENU or MAP when no music is playing: some phones send nothing
  while iDrive has the screen, and the service thought they had gone away. After 2 seconds without a message, the
  head unit now sends the phone a ping itself, then one per second. A phone that responds keeps its session; one
  that does not still loses it after 5 seconds, as before. Found by [@wowDaiver](https://github.com/wowDaiver) on an
  X3 G01 over USB ([#40](https://github.com/Jiraiya43/EntryNav2-Android-Auto/pull/40)). Tried in the reference G20
  without visible change; its phone sends its own pings, so the silent-phone case was verified only on PC and under
  QEMU.
- Missing arrows on the G01 / EntryNav2 002.146.002 cluster: the cluster rejected the second route model in the
  captured journey with `0x26`, then the service cleared guidance. Creating
  `/var/local/data/AA/kombi-single-maneuver` and restarting Android Auto selects a graph limited to the next
  maneuver; without this file, the original graph remains unchanged. No new network calls: a subset of the existing
  guidance methods is sent. Tried in a car on November 12, 2026, based on 0.12.0-rc.2: arrows confirmed with Google
  Maps and Yandex Maps, startup and cleanup acknowledged. The current port is verified on PC; long journeys,
  successive maneuvers and lanes remain to be validated while driving.
- Controller still operating iDrive under Android Auto when the latter returned over an iDrive screen (double MEDIA
  press, automatic start): iDrive then rejected the blank page and Android Auto stayed on screen without it. After
  the first rejection, the app opens its own blank window and requests the blank page underneath, as when iDrive
  rejects its menu at startup. Tried in the reference G20: double MEDIA on the Media screen and automatic start;
  the blank page is obtained and the controller operates only Android Auto.

## [0.12.0-rc.6] - 2026-11-12 · car

Release candidate, **tried in a BMW G20** wirelessly: iDrive accepts the new app, and Android Auto comes on screen
by itself and stays there. At that startup, iDrive accepted the first request: going through the app window when it
refuses has only run in PC tests, like the screen adaptation and older controller, which were separately confirmed
on a BMW i3. It changes the iDrive app: when installed over a previous version, it requires a head unit restart.

### Added

- Screens other than 1280x480: the service reads the screen size from the car and asks the phone for a suitable
  picture (800x480, 1280x720 or 1920x1080), without configuration. The compatibility check no longer blocks on
  size: it reports it (`@ok|video|800x480`) and warns if it has not been tried (`@warn|screen|`). On a 1280x480
  screen, what is sent to the phone is identical byte for byte.
  [Details](docs/COMPATIBILITY.md#other-screen-sizes) ([#19](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/19)).
  Tried in an i3 with an 800x480 screen, by cable; other sizes are tested on PC.
- Logs: every Bluetooth connection the car opens, accepts or loses now says whether the device is the Android Auto
  phone or another device (no address is logged), and every disconnection gives the reason from the car's Bluetooth
  stack (`reason=`). The head unit's Bluetooth and Wi-Fi share a chip: these lines show what Bluetooth is doing while
  Android Auto uses Wi-Fi.
- Service: the Android Auto Bluetooth link returning during a session is now listened to. On this unit the phone
  reopens it about every 12 seconds; the service still never writes to it first, so as not to restart the current
  session, but it answers a ping and logs what the phone sends.
- Logs: every 10 seconds of a wireless or wired session, the phone's longest silence
  (`[Session] in 10 s: the phone's longest silence ... ms`). A projecting phone sends something every second:
  several seconds of silence indicate a stalled connection, which nearby `[WifiLink]` and Bluetooth lines help explain.

### Fixed

- Android Auto appearing by itself when the car was unlocked, then disappearing after 4 seconds: it had to be
  reopened manually. iDrive does not execute an app's screen requests while one of its own windows is on top, and
  with the car unlocked but not started, that can last until a button is pressed. Since 0.9.4 the app then removed
  Android Auto. Now the service keeps it in the background on connection while the app puts iDrive on its page. If
  iDrive refuses, the app opens its own blank window, which iDrive allows an app to do to come to the front, requests
  its page underneath, closes the window, and Android Auto appears: 2 seconds in all. If even that is refused, Android
  Auto still appears and stays on screen, and the app requests its page again every second; until then the controller
  also operates the hidden iDrive screen underneath. Changes the iDrive app: restart the unit after installation.
- Android Auto refusing to start for an entire journey, with `UDP 127.0.0.1:52790 already taken` in the service log.
  The iDrive app and service communicated over a local network port in the range the unit randomly assigns to its
  own programs: on some startups another program received that port, and the service wrongly believed another service
  was already running. They now communicate over an abstract Unix socket, without a port that another program could
  receive by chance. Present since 0.10.0, seen once on the reference car. Changes the iDrive app: restart the unit
  after installation. Tried in a car.
- Unresponsive controller on a car with the older controller (BMW i3): the service could decode its messages (C10,
  C20) but never requested them, so the car did not send them. It now requests them when the controller does not
  respond using the G20 protocol within 2 seconds. A responding car, like the G20, receives nothing extra, and only
  one protocol is kept per car. Reported by kedzior12
  ([#19](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/19)), who tried it on an i3: rotation, press and
  tilt reach Android Auto.

## [0.12.0-rc.2] - 2026-11-11 · PC

Release candidate, **tested on PC only**: to be tried in a car. It changes the iDrive app: when installed over
0.12.0-rc.1, it requires a head unit restart.

### Added

- iDrive menu: the **USB cable instead of wireless** checkbox selects the mode without a PC or SSH. It creates or
  removes the `usb` file; if Android Auto is running, it stops and restarts in the new mode. The mode is never
  inferred from what is plugged in: a passenger charging a phone changes nothing. A help line reminds users that audio
  remains on Bluetooth. [Details](docs/USB.md). Tested on PC.
- Logs: Wi-Fi quality with the phone, a `[WifiLink]` line at connection and every 10 seconds thereafter (frequency,
  signal, rates, retransmitted and lost frames, round-trip time). Read-only, only when logging is enabled, nothing
  in USB mode. [Reading these lines](docs/MAINTENANCE.md#wi-fi-quality). Tested on PC.

### Changed

- Installation: the version number is now written only twice (the `scp` command and the `V=` line), instead of
  repeated in every command ([#19](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/19)).
- Roadmap: USB cable is no longer "out of scope"; its remaining tests are listed, and the first compatibility report
  from another car is recorded ([#17](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/17)).

## [0.12.0-rc.1] - 2026-11-11 · car

Release candidate, **tried in a BMW G20**: Android Auto starts wirelessly and by USB cable. Still to confirm by cable:
reliability on a long journey, unplugging while on the road, and other phones and cars. The 0.11.0-rc.1 changes are
included; 0.11.0 will not be released separately.

### Added

- Experimental, optional Android Auto over USB: with `/var/local/data/AA/usb`, the service waits for an Android
  phone on the car's USB ports instead of preparing Bluetooth and Wi-Fi. Without this file, nothing changes: Android
  Auto remains wireless. Audio stays on the car's Bluetooth. [Enabling and limitations](docs/USB.md). Idea, first car
  tests and observations on BMW's USB service: [@wowDaiver](https://github.com/wowDaiver)
  ([#18](https://github.com/Jiraiya43/EntryNav2-Android-Auto/pull/18)). Tried in a car.
- New writes to a device in the car: accessory mode requests (AOA 51, 52, 53) and a USB reset, sent only to a
  connected Android phone and only in USB mode. No USB interface is taken from a BMW driver or program.

## [0.11.0-rc.1] - 2026-11-10 · PC

Release candidate, **tested on PC only**: to be tried in a car before 0.11.0. When installed over 0.10.0, it requires
a head unit restart.

### Fixed

- iDrive blank page: its delays (1, 3, 10 and 15 s) no longer depend on the car's clock, which GPS can reset while
  driving ([#2](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/2)). Tested on PC.
- Reverse: the blank page is no longer requested over the reversing camera when the camera takes over before Android
  Auto moves aside ([#3](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/3)). Tested on PC.

### Changed

- Without a `vehicle` file, the phone sees a BMW "iDrive" instead of an "M340i", the test car's model
  ([#8](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/8)). The `vehicle` file supplies the actual model.
  Tested on PC.
- The `evo-trial` supervisor is now called `aa-supervisor`
  ([#7](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/7)): its program is `/opt/aa/aa-supervisor`,
  and the service's `--trial-seconds` option becomes `--limit-seconds`. Installation step 3 removes the old program.
  Tested on PC.
- The service announces the project version (`VERSION` file) to the phone as the head unit's software version,
  instead of the fixed value `1.3.33` ([#9](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/9)).
  Tested on PC.
- Origins of external data (Android Auto certificate, Google's DHU description, waiting images, car captures) recorded
  in the files and licence. The programs are unchanged.

## [0.10.0] - 2026-11-10 · car

First public release. Tried in a 2019 BMW G20, iDrive software `202111011321`.

### Added

- **Wireless Android Auto** in iDrive: the phone pairs over Bluetooth, then joins the car's Wi-Fi.
- **iDrive app**: an *Android Auto* entry in the Media menu, with Start, Stop, automatic start and help.
  Automatically started Android Auto stays on screen, with the controller having no effect on iDrive.
- **Original controls**: controller, buttons (NAV and MEDIA open Android Auto apps), touch, steering wheel buttons,
  voice button for the Assistant, car microphone.
- **Car GPS** sent to the phone, day and night, driving modes, reversing camera, volume overlay.
- **Guidance on the cluster and head-up display**: arrow, distance, street, roundabout exit.
- **Compatibility check** without modifying anything (`evo-trial --compat`) and **installation procedure** over SSH
  ([docs/INSTALLATION.md](docs/INSTALLATION.md)), with `entry-aad-X.Y.Z-armhf.tar` archive and checksums.
- **Safeguards**: the app moves aside if iDrive crashes several times after loading it; Bluetooth is returned to
  iDrive on shutdown.
- **Tests**: every byte sent to the phone and cluster is compared with a fixed capture, on PC and under QEMU.

### Limitations

- Tried in only one car. The installation procedure was rehearsed with the car's BusyBox under QEMU, but has not yet
  been followed in a car.
- See the [known limitations](ROADMAP.md#known-limits).

[Unreleased]: https://github.com/Jiraiya43/EntryNav2-Android-Auto/compare/v1.2.0...HEAD
[1.2.0]: https://github.com/Jiraiya43/EntryNav2-Android-Auto/releases/tag/v1.2.0
[1.2.0-rc.16]: https://github.com/Jiraiya43/EntryNav2-Android-Auto/releases/tag/v1.2.0-rc.16
[1.2.0-rc.15]: https://github.com/Jiraiya43/EntryNav2-Android-Auto/releases/tag/v1.2.0-rc.15
[1.2.0-rc.14]: https://github.com/Jiraiya43/EntryNav2-Android-Auto/releases/tag/v1.2.0-rc.14
[1.2.0-rc.12]: https://github.com/Jiraiya43/EntryNav2-Android-Auto/releases/tag/v1.2.0-rc.12
[1.2.0-rc.11]: https://github.com/Jiraiya43/EntryNav2-Android-Auto/releases/tag/v1.2.0-rc.11
[1.2.0-rc.10]: https://github.com/Jiraiya43/EntryNav2-Android-Auto/releases/tag/v1.2.0-rc.10
[1.2.0-rc.9]: https://github.com/Jiraiya43/EntryNav2-Android-Auto/releases/tag/v1.2.0-rc.9
[1.2.0-rc.8]: https://github.com/Jiraiya43/EntryNav2-Android-Auto/releases/tag/v1.2.0-rc.8
[1.2.0-rc.7]: https://github.com/Jiraiya43/EntryNav2-Android-Auto/releases/tag/v1.2.0-rc.7
[1.2.0-rc.5]: https://github.com/Jiraiya43/EntryNav2-Android-Auto/releases/tag/v1.2.0-rc.5
[1.2.0-rc.4]: https://github.com/Jiraiya43/EntryNav2-Android-Auto/releases/tag/v1.2.0-rc.4
[1.2.0-rc.3]: https://github.com/Jiraiya43/EntryNav2-Android-Auto/releases/tag/v1.2.0-rc.3
[1.2.0-rc.2]: https://github.com/Jiraiya43/EntryNav2-Android-Auto/releases/tag/v1.2.0-rc.2
[1.1.0]: https://github.com/Jiraiya43/EntryNav2-Android-Auto/releases/tag/v1.1.0
[1.0.0]: https://github.com/Jiraiya43/EntryNav2-Android-Auto/releases/tag/v1.0.0
[0.13.0-rc.23]: https://github.com/Jiraiya43/EntryNav2-Android-Auto/releases/tag/v0.13.0-rc.23
[0.13.0-rc.22]: https://github.com/Jiraiya43/EntryNav2-Android-Auto/releases/tag/v0.13.0-rc.22
[0.13.0-rc.20]: https://github.com/Jiraiya43/EntryNav2-Android-Auto/releases/tag/v0.13.0-rc.20
[0.13.0-rc.19]: https://github.com/Jiraiya43/EntryNav2-Android-Auto/releases/tag/v0.13.0-rc.19
[0.13.0-rc.18]: https://github.com/Jiraiya43/EntryNav2-Android-Auto/releases/tag/v0.13.0-rc.18
[0.13.0-rc.17]: https://github.com/Jiraiya43/EntryNav2-Android-Auto/releases/tag/v0.13.0-rc.17
[0.13.0-rc.16]: https://github.com/Jiraiya43/EntryNav2-Android-Auto/releases/tag/v0.13.0-rc.16
[0.13.0-rc.15]: https://github.com/Jiraiya43/EntryNav2-Android-Auto/releases/tag/v0.13.0-rc.15
[0.13.0-rc.14]: https://github.com/Jiraiya43/EntryNav2-Android-Auto/releases/tag/v0.13.0-rc.14
[0.13.0-rc.13]: https://github.com/Jiraiya43/EntryNav2-Android-Auto/releases/tag/v0.13.0-rc.13
[0.13.0-rc.12]: https://github.com/Jiraiya43/EntryNav2-Android-Auto/releases/tag/v0.13.0-rc.12
[0.13.0-rc.11]: https://github.com/Jiraiya43/EntryNav2-Android-Auto/releases/tag/v0.13.0-rc.11
[0.13.0-rc.10]: https://github.com/Jiraiya43/EntryNav2-Android-Auto/releases/tag/v0.13.0-rc.10
[0.13.0-rc.9]: https://github.com/Jiraiya43/EntryNav2-Android-Auto/releases/tag/v0.13.0-rc.9
[0.13.0-rc.8]: https://github.com/Jiraiya43/EntryNav2-Android-Auto/releases/tag/v0.13.0-rc.8
[0.13.0-rc.7]: https://github.com/Jiraiya43/EntryNav2-Android-Auto/releases/tag/v0.13.0-rc.7
[0.13.0-rc.6]: https://github.com/Jiraiya43/EntryNav2-Android-Auto/releases/tag/v0.13.0-rc.6
[0.13.0-rc.5]: https://github.com/Jiraiya43/EntryNav2-Android-Auto/releases/tag/v0.13.0-rc.5
[0.13.0-rc.4]: https://github.com/Jiraiya43/EntryNav2-Android-Auto/releases/tag/v0.13.0-rc.4
[0.13.0-rc.3]: https://github.com/Jiraiya43/EntryNav2-Android-Auto/releases/tag/v0.13.0-rc.3
[0.13.0-rc.2]: https://github.com/Jiraiya43/EntryNav2-Android-Auto/releases/tag/v0.13.0-rc.2
[0.13.0-rc.1]: https://github.com/Jiraiya43/EntryNav2-Android-Auto/releases/tag/v0.13.0-rc.1
[0.12.1-rc.4]: https://github.com/Jiraiya43/EntryNav2-Android-Auto/releases/tag/v0.12.1-rc.4
[0.12.1-rc.3]: https://github.com/Jiraiya43/EntryNav2-Android-Auto/releases/tag/v0.12.1-rc.3
[0.12.1-rc.2]: https://github.com/Jiraiya43/EntryNav2-Android-Auto/releases/tag/v0.12.1-rc.2
[0.12.1-rc.1]: https://github.com/Jiraiya43/EntryNav2-Android-Auto/releases/tag/v0.12.1-rc.1
[0.12.0]: https://github.com/Jiraiya43/EntryNav2-Android-Auto/releases/tag/v0.12.0
[0.12.0-rc.12]: https://github.com/Jiraiya43/EntryNav2-Android-Auto/releases/tag/v0.12.0-rc.12
[0.12.0-rc.6]: https://github.com/Jiraiya43/EntryNav2-Android-Auto/releases/tag/v0.12.0-rc.6
[0.12.0-rc.2]: https://github.com/Jiraiya43/EntryNav2-Android-Auto/releases/tag/v0.12.0-rc.2
[0.12.0-rc.1]: https://github.com/Jiraiya43/EntryNav2-Android-Auto/releases/tag/v0.12.0-rc.1
[0.11.0-rc.1]: https://github.com/Jiraiya43/EntryNav2-Android-Auto/releases/tag/v0.11.0-rc.1
[0.10.0]: https://github.com/Jiraiya43/EntryNav2-Android-Auto/releases/tag/v0.10.0
