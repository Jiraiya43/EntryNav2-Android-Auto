# Compatibility

## Cars concerned

A BMW or a MINI with an **EntryNav2 head unit** (called EntryEVO inside its system). Wireless goes through the unit's
**CarPlay Wi-Fi**; without it, the [USB cable](USB.md) works too. Screens tried in a car: **1280x480**,
**800x480**, **1440x540** and **1920x720** (see [below](#other-screen-sizes)).

NBT Evo, ID7 and MGU units run other systems: this program cannot run on them. Installation also needs an SSH
connection to the unit, with its root password.

### EntryNav or EntryNav2

The **first-generation EntryNav** (from 2014, still fitted until about 2017) is another head unit: this program relies
on the EntryNav2's own software and won't run on it as it is, and no version is planned for it.

On a car with the factory navigation, the name of the installed map tells the two apart, without SSH and before buying
anything. iDrive shows it with the map's version, in its navigation or software information:

| Map name | Head unit | This project |
|---|---|---|
| *Road Map … **Route*** | EntryNav, first generation | not supported |
| *Road Map … **Way*** | **EntryNav2** (EntryEVO) | supported |
| *Road Map … **Next***, ***Evo*** or ***Live*** | NBT, NBT Evo, MGU | not supported |

The car's year and its screen don't settle it: a 6.5-inch 800x480 screen exists with both. Reported on an F10 of 2015
([discussion #469](https://github.com/Jiraiya43/EntryNav2-Android-Auto/discussions/469)).

## Cars tried

The **reference car** is the one the project is developed and tried on. The other rows come from their owners'
reports: they say what the owners saw, with the version they had then.

| Car | Software (`/etc/version`) | Screen | Link | Last version tried | What was seen |
|---|---|---|---|---|---|
| G20, 2019 (reference) | `202111011321` | 1280x480 | wireless, USB | 1.0.0 | the features of the [README](../README.md#features), limits in the [roadmap](../ROADMAP.md#known-limits) |
| G20, 2019 | `202207190806` | 1280x480 | wireless | 0.12.0-rc.6 | works; lag after a minute with a Galaxy Z Fold7, gone by blocking My BMW ([#44](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/44)) |
| G20 320d, 2019 | `202012141616` | 1280x480 | USB | 0.12.1-rc.4 | works, stable, once BMW's app system was switched on in the unit's coding: iDrive loaded no added app before ([#392](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/392), [troubleshooting](INSTALLATION.md#troubleshooting)) |
| G20 320i, 2019 | `202402191339` | 1280x480 | wireless | 1.2.0-rc.2, then its own builds of 1.2.0-rc.5 | works with a Galaxy S26 Ultra, *Android Auto sound* and the steering wheel's voice key included; after park assist or a pedestrian warning, Android Auto does not always come back by itself: iDrive's own window over its Media list ([#393](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/393)); arrows on the cluster for whole drives, without the road list and the lanes it refuses ([#415](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/415)); short music cuts with *Android Auto sound* on a long drive, more music held ahead since 1.1.0 ([#384](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/384)) |
| G21 320d, 2020 | `202402191339` | 1280x480 | wireless | 0.12.0 | works, guidance on the cluster with Waze; wireless lag with a Galaxy S26 Ultra, gone with an Android Auto update then back; camera and panorama view opened by their button stayed under Android Auto, being studied ([#26](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/26)) |
| G30 | not given (HMI `ID5_2403`, software name `W2408C1R`) | not recorded | USB | 1.0.0 | works; no sound over the USB cable: the sound goes through the car's Bluetooth, as always with this project |
| G31, 2017 | `202111011321` | 1280x480 | USB (unit without Wi-Fi) | 0.12.0 | works with a Galaxy S23, in daily use ([discussion #235](https://github.com/Jiraiya43/EntryNav2-Android-Auto/discussions/235)) |
| G31, 2019 | not given | not recorded | not given | 1.2.0 pre-releases | works, sound through Android Auto over Wi-Fi included ([discussion #461](https://github.com/Jiraiya43/EntryNav2-Android-Auto/discussions/461)) |
| X3 G01 20i, 2019 | `201811150004` | 800x480 (6.5-inch, no touch) | USB (unit without Wi-Fi) | 1.2.0-rc.2 | works ([#435](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/435)) |
| X3 G01, 2020 | `202003311616` | 1280x480 | wireless, USB | 0.13.0-rc.1 | works, double MEDIA; arrows on the cluster with the next-maneuver graph of 0.13.0, removed in 1.0.0, sent again since 1.2.0-rc.2 once the whole route is refused past it, tested on PC ([below](#arrows-on-the-g01-cluster--software-146)); wireless lag with a Galaxy S24+ ([#17](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/17)); the Bluetooth audio favorite button leaves Android Auto ([#87](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/87)) |
| X4 G02 xDrive20d, 2021 | `202306092158` | 1280x480 | wireless, USB (factory CarPlay) | 0.12.0 | works with a Galaxy Z Flip7, after a new pairing started from the car; reverse camera and park assist take the screen, then Android Auto comes back; guidance on the cluster; wireless lag and slow starts at times, smooth over the cable ([#368](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/368)) |
| F20, 2017 | `201708081739` | 800x480 | USB | 1.2.0-rc.15 | works with a Redmi Note 13 Pro, factory navigation, with *Android Auto sound*: arrows on the 6WA cluster, a roundabout's exit by its number only (this phone never gives its angle), the music paused by a press of the volume knob ([#545](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/545)) |
| F20 118i LCI, 2017 | `201708081739` | not recorded (8.8-inch screen fitted afterwards) | USB (unit without Wi-Fi) | 0.13.0-rc.4 | works: touch, controller, Bluetooth audio; check blocked on `alps` (Bluetooth library of another build), no effect over USB; iDrive froze then restarted once at the first start with the app ([#106](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/106)) |
| F20 120d LCI, 2017 | `202111011321` | 1280x480 (8.8-inch touchscreen fitted afterwards) | wireless | 1.2.0-rc.15 | works with a Nothing Phone 3a: touch, controller, steering wheel, guidance on the cluster, with the number of a roundabout's exit from Waze (a first exit is not written), the car's GPS and microphone, the Assistant, camera and park assist, automatic start; Waze's voice over music from a USB stick, which goes down while the Assistant listens ([#502](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/502)) |
| F20 116d LCI, 2017 | not given | 800x480 (6.5 inches, no touch) | USB | 1.2.0-rc.14 | works, with *Android Auto sound* and YouTube Music: the steering wheel's track buttons and voice key, a press of the volume knob pauses the music and a second one plays it on; the music stuttered once in 1.2.0-rc.12, after about 20 minutes, not in a drive of over an hour with 1.2.0-rc.14 ([#393](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/393)) |
| F20 120d LCI, 01/2018 | `202207190806` | 800x480 | USB | 1.2.0-rc.12 | works with a Pixel 9, factory navigation, older controller: arrows on the 6WA cluster, a roundabout's exit on the way in, the Assistant, BMW's own voice control; in 1.2.0-rc.8 the phone left the USB bus again and again until the cable was plugged in again, not seen since; a Galaxy S23 worked at the first attempt ([#508](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/508)) |
| F20 120i LCI, 2018 | `201808301636` | 800x480 (6.5 inches, no touch) | wireless (factory CarPlay) | 1.1.0 | works with a OnePlus 13: music, switching between apps, the car's GPS; once, after the car was switched off for a moment, no sound until another source was picked ([discussion #507](https://github.com/Jiraiya43/EntryNav2-Android-Auto/discussions/507)) |
| F20 118i LCI, 2018 | `202402191339` | 800x480 | USB; also wireless, without CarPlay enabled or a Wi-Fi antenna, phone near the console | 0.12.1-rc.4 | works, older controller; volume overlay seen after a restart; MEDIA, COM and double MEDIA ([#45](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/45), [#55](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/55)); Google Maps arrow on the 6WA cluster over MOST without BMW navigation ([#370](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/370), [#381](https://github.com/Jiraiya43/EntryNav2-Android-Auto/pull/381)) |
| F20 125i LCI, 2018 | `201806271558` | 1280x480 (8.8-inch touchscreen fitted afterwards) | USB (unit without Wi-Fi) | 1.1.0 | works with a Galaxy S24, *Apps* off for the phone in the car: touch, controller, Waze, calls, voice messages, sound over Bluetooth; *Android Auto sound* refused without Wi-Fi ([#472](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/472)) |
| F20 120i LCI, 2019 | `201811150004` | 1280x480 (8.8-inch screen fitted afterwards) | USB (unit without Wi-Fi) | 1.2.0-rc.2 | works; the steering wheel's voice key opens the Assistant since 1.2.0-rc.2; its track buttons change the track once *Bluetooth AVRCP version* is set to 1.4 in the phone's developer options ([discussion #28](https://github.com/Jiraiya43/EntryNav2-Android-Auto/discussions/28)) |
| F20, 07/2018 | `201907031456` | 800x480 | USB; slow wireless | 0.13.0-rc.10 | works; Google Maps guidance on the 6WA cluster over MOST, which came after turning the navigation setting in iDrive off and back on, gone for a few minutes at each route change ([#101](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/101)) |
| M140i (F20 or F21), 2017 | `202106151602` | not recorded | wireless, USB | 0.13.0-rc.23 | works with a Galaxy S25 Ultra; fine over the cable; wireless slow or dropping on some drives; the driving mode window no longer blanks the screen since 0.13.0-rc.5 ([#101](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/101), [#203](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/203), [discussion #28](https://github.com/Jiraiya43/EntryNav2-Android-Auto/discussions/28)) |
| F21, 2018 | not given | not recorded | USB | 0.12.1-rc.3 | works; slow voice commands, with AAIdrive installed too ([#68](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/68)) |
| F22 218d LCI, 2019 | `201811150004` | 800x480 (6.5 inches, no touch) | USB (unit without Wi-Fi), also through a wireless Android Auto adapter on the USB | a 1.2.0 pre-release | works with a Pixel 10: reverse gear and camera, keys, MEDIA and double MEDIA, MAP and NAV to the map, COM; Google Maps and Waze arrow and distance on the cluster over MOST, in place of the middle display (photo); in 1.0.0, with factory navigation, the steering wheel's voice key froze iDrive at each press with Android Auto on screen: the app read iDrive's event dispatcher where later software has it; 1.1.0 left that key to iDrive on this software, and since 1.2.0-rc.2 the app asks iDrive for the dispatcher: the key opens the Assistant ([discussion #268](https://github.com/Jiraiya43/EntryNav2-Android-Auto/discussions/268)) |
| F30, 2017 | `202402191339` | 800x480, non-touch | USB (unit without Wi-Fi) | 0.13.0-rc.17, 1.2.0-alpha.2 | works through the armrest USB socket, without factory navigation, Bluetooth pairing kept ([#300](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/300)); *Android Auto sound* without BMW's CarPlay: music, prompts over the FM radio, calls ([#454](https://github.com/Jiraiya43/EntryNav2-Android-Auto/pull/454)) |
| F30 320i, 2018 | `202106151602` | 800x480 | USB (unit without Wi-Fi) | 0.12.0-rc.6 | works ([#202](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/202)) |
| F30 330d LCI, 2018 | `202402191339` | 1280x480 | wireless | 0.12.0-rc.6 | works, older controller, volume overlay; MAP gave the screen back to iDrive, it opens Android Auto navigation since 0.13.0-rc.1, not tried yet ([#43](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/43)) |
| F31 320d Touring LCI, 2018 | `202111011321` | 800x480 | wireless | 0.13.0-rc.13 | works with a Galaxy Z Fold8 (factory navigation, older controller): picture, sound, controller, park assist; the first session of a trip is often lost after about 50 s, being studied ([#318](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/318)); no arrows on the 6WA cluster: it refused the 6WA field size reads over MOST ([#319](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/319)) |
| F31 318d Touring LCI, 2019 | `201808301636` | 800x480 | wireless (factory CarPlay) | 1.2.0-rc.15 | works with a Motorola Edge 50 Ultra; arrows on the cluster since 1.2.0-rc.15; double MEDIA back to Android Auto; with *Android Auto sound*, the steering wheel opens iDrive's track selection and a press confirms, coming from the FM radio too since 1.2.0-rc.14; the MODE button offers Android Auto, as "Apple CarPlay", only while it plays ([#391](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/391)) |
| F33 430i Convertible, 2018 | `201708081739` | not recorded (larger screen fitted afterwards) | USB; wireless refused, though the car has factory wireless CarPlay | 1.0.0 | works over USB, steady over about 250 km; the check blocks on `alps` (Bluetooth library of another build, sizes 15024/480/36, as on the F20 of 2017), so wireless does not start ([discussion #385](https://github.com/Jiraiya43/EntryNav2-Android-Auto/discussions/385)) |
| F34 325d GT, 2014 (unit fitted afterwards) | `202207190806` | not recorded | not given | 0.13.0-rc.13 | works with a Galaxy Note 20 Ultra; pressing the controller on Android Auto's notification icon also sends the music back a track ([#298](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/298)) |
| F36 430i, 2018 | `202207190806` | 1280x480 (8.8-inch touchscreen fitted afterwards) | wireless (unit replaced by a version with Wi-Fi) | 0.13.0-rc.17 | works with a Galaxy S22 Ultra, factory navigation, Bluetooth pairing kept; steering wheel voice button left to iDrive ([#307](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/307)) |
| F40 118i, 2019 | `202207190806` | not recorded | USB, wireless | 0.12.1-rc.4 | works over the cable; very slow wireless with a Galaxy S25 Ultra ([#71](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/71)) |
| F40 118i, 2020 | `202402191339` | 1280x480 (8.8-inch touchscreen) | wireless | 1.2.0-rc.12 | works with a Galaxy S21 and an Oppo Find X9 Pro: touch, controller, steering wheel keys, calls, Google Maps, music; starts right after getting into the car ([#473](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/473)) |
| F40, 2020 | `202003311616` | 1280x480 | USB (unit without Wi-Fi) | 1.2.0-alpha.5 | works with a Pixel 8 Pro, *Android Auto sound* included: touch, steering wheel keys, fast start; in 1.1.0 the phone left the USB bus several times per drive, no longer since 1.2.0-rc.10, same phone and cable, cause not known ([#473](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/473)); without factory navigation: its cluster takes the arrows and shows none ([below](#arrows-on-an-ethernet-cluster-without-bmw-navigation), [#534](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/534)) |
| F40 116i, 2021 | `202111011321` | 1280x480 | wireless, USB | 0.13.0-rc.23 | works, without factory navigation; no arrows on the two-dial cluster: it is on the Ethernet and announces its guidance service on port 32502, but refuses the first call of a route (code `0x21`): it has no guidance instance without BMW navigation; the versions after 1.2.0-rc.5 create one, not tried in the car yet; its owner created one with a script and coded the cluster, and 1.2.0-rc.5 then showed its arrows ([below](#arrows-on-an-ethernet-cluster-without-bmw-navigation), [#305](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/305)) |
| F44 228xi, 2020 | `202402191339` | 1920x720 (screen of an MGU unit fitted afterwards) | USB and wireless | 1.2.0-rc.12 | works, the picture right and smooth both ways ([#520](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/520)); menu in Polish tried ([#176](https://github.com/Jiraiya43/EntryNav2-Android-Auto/pull/176)); arrows on the two-dial cluster, with factory navigation, since 0.13.0-rc.19, which uses the port the cluster announces (32502 on this car) ([#305](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/305)) |
| F45 218i, 2017 | `201907031456` | 1280x480 | USB | 0.12.0 | works; no guidance on the cluster or the head-up display: on the F series, the cluster is not on the Ethernet ([#69](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/69), [#79](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/79)) |
| F45 225xe | `202402191339` | 1280x480 | wireless, USB | 1.2.0-rc.15 | works; wireless slow after a few minutes on the 0.13.0 candidates, smooth over the cable; touch swipes fixed in 0.13.0-rc.15; wireless drops gone once *Apps* was unticked for the phone in iDrive's list of mobile devices ([discussion #30](https://github.com/Jiraiya43/EntryNav2-Android-Auto/discussions/30)); Google Maps' arrows and street names on the head-up display since 1.2.0-alpha.5, kept when the car switches to night mode since 1.2.0-rc.15 ([#79](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/79)) |
| F45 218d, 2018 | `201910211433` | 1280x480 | wireless | not given | works after a second pairing (a phone paired while Android Auto was not running does not see it, [#72](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/72)); over the cable, nothing with a Motorola edge 40, works with a Galaxy S26 ([#134](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/134)) |
| F46 2 Series Gran Tourer, 2018 | not given | not recorded | not given | 1.0.0 | works with a Galaxy S26; the *Android Auto* row is in the full *Media/Radio* list (the Media tile of the main menu), not in the short list the MEDIA key opens over the radio ([#389](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/389)) |
| M2 F87, 2017 | `202207190806` | 1280x480 | wireless | 1.0.0 | works with a Pixel 11 Pro, smooth picture, after several pairings; sound through Android Auto without a drop (0.13.0-rc.22); no BMW factory navigation (coding variant 0): the car calls its position valid, but it drifts, stopped or moving, so the car probably has no GPS antenna; the phone's GPS (*Use the phone's GPS* box since 0.13.0-rc.17) removes the drift ([#265](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/265)) |
| X1 F48, 2018 | `202207190806` | 800x480 | wireless, USB | 0.13.0-rc.3 | works; no more volume overlay on touch in 0.13.0-rc.3; wireless start sometimes stuck ([#72](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/72)) |
| X1 F48 | `201802230007` | 1280x480 | wireless, USB | 0.12.1-rc.4 | works; wireless drops now and then; no guidance on the head-up display: the BMW navigation of these cars goes through D-Bus ([#79](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/79)) |
| X1 F48, 2018 | not given | not recorded | wireless, without an added Wi-Fi antenna | not given | works, tried once with the map and music ([#175](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/175)) |
| X1 F48 LCI, 2020 | `202306092158` | 1280x480 | wireless | 0.13.0-rc.3 | works with a OnePlus 13, touch and controller; iDrive restarted once too many just after the installation ([#103](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/103)) |
| X1 F48, 2020 | not given | 1280x480 | wireless | 1.0.0 | reported for the owner, with a Galaxy S26: the reverse camera's picture not shown while park assist beeps, and a nearly black screen at times; logs awaited ([#386](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/386)) |
| X1 F48 LCI, 2020 | `202005181837` | 1440x540 | USB (no Wi-Fi antenna) | 1.1.0 | works with a Pixel 9: touch, controller, Google Maps' arrows on the head-up display; the first connection hung until the phone was paired again while Android Auto ran ([#417](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/417)) |
| X1 F48 LCI, 2020 | `201910211433` | not recorded (8.8-inch) | wireless (factory CarPlay) and USB | 1.1.0 | works both ways with a Galaxy S26 FE, paired again while Android Auto ran for wireless; guidance on the head-up display ([discussion #483](https://github.com/Jiraiya43/EntryNav2-Android-Auto/discussions/483)) |
| X1 F48 LCI, 2020 (US market) | `202207190806` | 1280x480 (8.8-inch) | not given (factory CarPlay) | 1.2.0-rc.10 | works ([discussion #544](https://github.com/Jiraiya43/EntryNav2-Android-Auto/discussions/544)) |
| X1 F48 LCI, 2021 | `202005181837` | not recorded | wireless | 1.0.0 | works with a realme 12 Pro+; with *Android Auto sound*, the music cut now and then; without it, the music plays once Bluetooth audio is picked in iDrive's media menu, whose screen then covers Android Auto ([discussion #276](https://github.com/Jiraiya43/EntryNav2-Android-Auto/discussions/276), [discussion #416](https://github.com/Jiraiya43/EntryNav2-Android-Auto/discussions/416)) |
| X2 F39 xDrive25e, 2021 | `202106151602` | 1280x480 | USB and wireless (factory CarPlay) | 1.0.0 | works with a Pixel 8a, installed from a Mac over an ENET cable; a few small wireless slowdowns ([discussion #28](https://github.com/Jiraiya43/EntryNav2-Android-Auto/discussions/28)); in 1.0.0, automatic start, sound through Android Auto, track buttons and titles, the Assistant on a short press of the voice key, calls; Android Auto no longer turned off by the car's wake-ups at night since 0.13.0-rc.12 ([#261](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/261)) |
| X2 F39 20i, 2019 | `202402191339` | 1280x480 | wireless (factory CarPlay) | 0.13.0-rc.11 | works with an Honor Magic V3, arrows on the head-up display; lag at times, at the start and when a BMW screen comes back in front ([discussion #28](https://github.com/Jiraiya43/EntryNav2-Android-Auto/discussions/28)) |
| X2 F39, 2019 | `201910211433` | 800x480 | USB (unit without Wi-Fi) | 1.2.0-alpha.2 | starts with a Xiaomi 17T Pro, with *Android Auto sound*, but the phone leaves the USB bus again and again, whatever the cable ([#487](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/487)) |
| X2 F39 28i, 2018 | `202402191339` | not recorded | USB | 1.2.0-rc.10 | works with a Galaxy S23 FE, smooth on a 20-minute drive; with *Android Auto sound*, the steering wheel opens iDrive's track selection on the head-up display and a press confirms, in 1.1.0 already ([discussion #353](https://github.com/Jiraiya43/EntryNav2-Android-Auto/discussions/353), [#391](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/391)) |
| X2 F39 sDrive28i, 2020 | `202005181837` | 1280x480 | wireless | 1.2.0-rc.15 | works with a Pixel 10 Pro, factory navigation: touch, volume overlay, iDrive's track selection from the steering wheel's thumbwheel since 1.2.0-rc.14; the radio silent until the Assistant's answer is over since 1.2.0-rc.15 ([#530](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/530)) |
| X2 F39 sDrive18d, 2018 | `202306092158` | 1280x480 | USB (unit without Wi-Fi) | 1.2.0-alpha.2 | works with a Galaxy S24: Google Maps and Spotify side by side, the steering wheel's track buttons, arrows on the 6WA cluster; the phone leaves the USB bus again and again on some drives, in 1.2.0-rc.5 already ([what to try](USB.md#troubleshooting)); *Android Auto sound* since 1.2.0-alpha.2, with Waze heard over the FM radio ([discussion #463](https://github.com/Jiraiya43/EntryNav2-Android-Auto/discussions/463)) |
| X1 F49 | not given | not recorded | not given | `main` after 0.13.0-rc.10 | distance and street on the 6WA cluster over MOST (photo, [#79](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/79)) |
| F52, 2022 | `202012141616` | 1440x540 | USB and wireless | 0.13.0-rc.10 with [#190](https://github.com/Jiraiya43/EntryNav2-Android-Auto/pull/190) | picture over the cable (1920x1080 asked of the phone); wireless, the phone closed the session when asked for 1920x1080: at 1280x720 stretched to the screen since #190, picture on the whole screen and touch correct; no guidance on the head-up display, being studied ([#180](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/180)); arrows on the 6WA cluster over MOST once the navigation was coded in the unit (`main` after 0.13.0-rc.10, [#79](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/79)) |
| i3 | `202012141616` | 800x480 | USB; wireless, and through an Android Auto adapter on the USB | 0.13.0-rc.6 | works, older controller ([#19](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/19)); wireless with a OnePlus 15 after a new pairing ([#133](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/133)) |
| MINI Clubman F54, 2019 | `202111011321` | 1280x480 | wireless | 0.13.0-rc.2 | works; round screen: margins and touch correct in 0.13.0-rc.2 ([#78](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/78)) |
| MINI Clubman F54, 2022 | `202111011321` | 1280x480 | wireless, USB | 0.13.0-rc.18 | works over USB and wireless with a Nothing Phone 3, an hour without lag in 0.13.0-rc.18; with a OnePlus 13 once AdGuard was turned off on the phone; black screen once in 0.13.0-rc.7, at the restart that finishes the installation, no longer in 0.13.0-rc.10 ([#137](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/137)) |
| MINI Clubman F54, 2023 | `202402191339` | not recorded (8.8 inches) | USB | not given | works; the round screen hides the left column ([#64](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/64)) |
| MINI Cooper S F56, 2019 (right-hand drive) | `202111011321` | 1280x480 | wireless | 1.0.0 | works: touch, controller, steering wheel keys, Bluetooth audio; no arrows in the head-up display; on some days, back to the Media menu as soon as the car left P, with *Android Auto sound (experimental)* or without: probably iDrive's own driving lock for apps ([troubleshooting](INSTALLATION.md#troubleshooting)) ([#387](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/387)) |
| MINI Cooper F56, 2019 | `201903261659` | not recorded | wireless (factory CarPlay) | 1.1.0 | works with a Galaxy S24 ([discussion #459](https://github.com/Jiraiya43/EntryNav2-Android-Auto/discussions/459)) |
| MINI Cooper F56, 2019 | `201905282007` | 1280x480 | wireless | 1.2.0-rc.14 | works with a Pixel 8a ([#532](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/532)) |
| MINI F56, 2019 | `201905282007` | 800x480 | USB (unit without Wi-Fi) | 1.2.0-rc.12 | works with a Pixel 6a; with *Android Auto sound*, the steering wheel's track buttons did nothing in that version: the app takes them again since 1.2.0-rc.14, not tried in this car yet ([#516](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/516)) |
| MINI F56 JCW, 2022 | `202111011321` | not recorded | wireless | 1.2.0-alpha.4 | works, touch and picture correct; no volume overlay during a call, fixed in 0.13.0-rc.4; without BMW navigation: arrow and distance on the head-up display with *Arrows without navigation (exp.)*, as with its owner's own build before; iDrive's track selection confirmed with OK, 1 to 3 s after the button ([#88](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/88)) |
| MINI Cooper SE F56, 2022 | `202402191339` | 1280x480 | wireless | 1.2.0-alpha.1 | works: picture, touch, controller, once the phone was paired again and the unit restarted; arrow, street and distance on the head-up display since that test build, none before ([below](#arrows-on-the-f-series-cluster), [#431](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/431)) |
| MINI Cooper S, 2023 | `202306092158` | 1280x480 | wireless | 1.0.0 | works: music, steering wheel volume; with *Android Auto sound (experimental)*, the steering wheel's track buttons do not change the track, as on a Clubman F54 ([#391](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/391)) |
| MINI F57, 2018 | `201910092124` | 800x480 | wireless | 0.12.1-rc.4 | works; no more volume overlay on touch in 0.12.1-rc.4; the round screen hides the sides ([#56](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/56)) |
| MINI Countryman F60 SE, 2022 | `202306092158` | 1280x480 | wireless | 0.13.0-rc.23 | works with a Galaxy S25, factory navigation and head-up display; no arrows on the cluster or the head-up display yet: the cluster refused the 6WA field size reads over MOST; since 1.2.0-rc.8 they are asked another way, which worked on a Cooper SE, not tried in this car yet ([below](#arrows-on-the-f-series-cluster), [#316](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/316)) |

A wireless Android Auto adapter plugged into the USB socket, in [USB mode](USB.md), also gives wireless: tried
on the i3 and on another car with a Galaxy S24 ([discussion #28](https://github.com/Jiraiya43/EntryNav2-Android-Auto/discussions/28)).

Each new car is added here, with its compatibility report (["Compatibility report" issue](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/new/choose)).

## What the check verifies

The check is step 2 of the [installation](INSTALLATION.md#2-check-the-car). It changes nothing: the
programs stay in `/tmp`, in memory.

| Command | Point | If the point fails |
|---|---|---|
| `md5sum -c MD5SUMS` | Archive arrived intact | Copy the archive again |
| `df -k /` | 16 MB free on the system | Blocking |
| The unit's loader, in list mode | **Every library and function called exists on this car** | Blocking |
| `aa-supervisor --compat`: `abi` | iDrive's interface for its apps, of the same size | Blocking |
| `vmost` | Functions of the controller and keys, loaded at run time | Blocking |
| `mic` | Microphone functions | Doubtful |
| `video`, `order` | **Dry run:** screen size, position of the picture, stacking of the layers; `order` only shows when the stacking check fails | Blocking |
| `screen` | Screen of a size other than 1280x480, 800x480, 1440x540 and 1920x720: accepted, but never tried in a car | Doubtful |
| `alps`, `uuid`, `spp` | **Dry run:** Bluetooth library of the same structure, profile recognised, state readable, on the slot Android Auto would take (detail of `alps`: `SPP 5`, or `SPP 0` where 5 is not available) | Blocking for wireless only; Bluetooth busy: doubtful. In USB mode: information |
| `usb` | USB mode chosen: file `/var/local/data/AA/usb` present ([USB](USB.md)) | Information; file that holds anything other than a socket name: blocking |
| `running` | Android Auto already running: the screen and Bluetooth are not checked | Information |
| `hotspot`, `gps` | The car's Wi-Fi available, the car's GPS recognised. Recognised does not mean an antenna is connected: a car without BMW factory navigation may have none ([#265](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/265)); if the position drifts, tick *Use the phone's GPS* | Information |
| `navigation` | Only once the iDrive app has run: whether the car has BMW factory navigation, read in its coding as BMW's CarPlay reads it (`BMW factory navigation (coding variant 4)`, or `no BMW factory navigation (coding variant 0): if the position drifts, tick Use the phone's GPS`) | Information |

Two mechanisms do this work:

- **The loader of the car's system, in list mode,** resolves every function without running anything. It gives no
  false alarm on the reference car's system, and it detects a function or a library removed on purpose.
- **`aa-supervisor --compat`** does the same reads as the real start, without registering anything. It changes nothing
  in Bluetooth, does not switch the Wi-Fi on and shows nothing. Bluetooth is read in the memory of the BMW process,
  without interrupting it.

## Reading the result

| Result | Meaning | Installation |
|---|---|---|
| No `@block` line, software `202111011321` | Same software as the reference car | Possible |
| No `@block` line, other software or `@warn` lines | Same type of unit, but nothing proves that everything behaves the same | Possible, and reversible |
| `@block` only on `alps`, `uuid` or `spp` | This car's Bluetooth is not supported: wireless cannot work | Possible in USB mode only |
| At least one other `@block` line, or a missing function | Something is missing on this car | Do not install |

"Possible, and reversible" will be the most frequent case on another car: every function called exists and
the dry run passes, but the check cannot prove that Android Auto will work all the way.

Bluetooth is only used for wireless: in USB mode, the service does not touch it. The detail of a `@block` on `alps`,
`uuid` or `spp` says so (`wireless only`). With the file `/var/local/data/AA/usb` created before the check, these points
come out as `@info`: the check then follows the USB mode.

## Other screen sizes

The service reads the screen size on the car and fits Android Auto's picture to it, with nothing to set.
Android Auto can only draw three sizes: the service asks for the smallest one that contains the screen, tells the
phone to keep its display within the visible area, and only shows that area.

Over wireless, it never asks for more than 1280x720: on the car's 2.4 GHz Wi-Fi, a phone asked for
1920x1080 closed the session as soon as the video was set up
([#180](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/180)). On a screen wider than 1280 pixels, the top
of this picture is then stretched to the whole screen, keeping the same proportions, and touch is brought back to the
picture's pixels.

| Screen | Picture asked of the phone | Area shown | Status |
|---|---|---|---|
| 1280x480 | 1280x720 | the top 480 lines | tried in a car (reference): nothing changes |
| 800x480 | 800x480 | all of it | tried in a car over the cable on an i3 ([#19](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/19)) and an F20 ([#45](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/45)), also wireless on an X1 F48 ([#72](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/72)) and a MINI F57 ([#56](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/56)) |
| wider than 1280, up to 1920x1080, over the cable | 1920x1080 | the screen's area, at the top left | tried at 1440x540 on an F52 ([#180](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/180)) and at 1920x720 on an F44 ([#520](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/520)) |
| wider than 1280, up to 1920x1080, wireless | 1280x720 | the top of the picture, stretched to the whole screen (1280x480 stretched to 1440x540 or 1920x720) | tried at 1440x540 on an F52 ([#190](https://github.com/Jiraiya43/EntryNav2-Android-Auto/pull/190)) and at 1920x720 on an F44 ([#520](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/520)) |

The check's `@ok|video|` line gives the size read. A screen larger than 1920x1080 is refused. At 800x480,
the picture, the iDrive app's menu and the volume overlay were seen in a car.

### The MINIs' round screen

On a MINI, the brand is read from iDrive's coding and announced to the phone. The round frame of the screen hides
its sides: the service asks the phone to keep its buttons 40 columns from the edges on a screen 1280 wide,
25 on 800. Its display and its touch start after the left margin. Margins and touch seen correct in a car on an
F54 ([#78](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/78)) and an F56
([#88](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/88)); 800 wide, not confirmed yet.

## Another version of the Bluetooth library

Android Auto borrows a slot of the BMW Bluetooth stack, then gives it back. The stack creates six, from 0 to 5, and BMW
only sets up two: 0, the BMW Apps' one, where the My BMW app connects, and 1, CarPlay's. Android Auto takes
5, and leaves 0 to My BMW. On a car where 5 is not started or carries another identifier, it takes 0, as
before: My BMW then no longer finds the car while Android Auto runs. The supervisor's log says which one it took
(`Android Auto takes SPP 5` or `takes SPP 0`). The check looks at the same slot, chosen the same way
(`@ok|alps|SPP 5` or `SPP 0`): My BMW connected on 0 no longer makes it doubtful when Android Auto takes 5. A
slot 5 that still carries Android Auto, or connected on another identifier, comes out as `@warn|alps|`: a
start waits for it to be free. A device connected to 5 on its generic identifier (a phone that
reconnected to it just after a stop, [#203](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/203)) comes out as
`@warn|alps|SPP 5 held by a device on its generic pair`: a start asks the Bluetooth stack to cut that link,
then takes the slot.

To check this slot, Android Auto reads the stack's tables in memory. On another car:

1. The tables are found in that car's library, by their exported names.
2. Their three sizes must be those of the reference car. Otherwise, wireless is refused and the report gives
   these sizes; USB mode, which does not touch Bluetooth, remains possible.
3. Each read cross-checks two copies of each identifier. At the slightest disagreement, nothing is changed.
4. After borrowing the slot, Android Auto reads the table again to find its own identifier there. Otherwise, it stops
   and gives the slot back.

This acceptance by structure was only tried on a modified copy of the reference library. In the worst
case, a restart of iDrive restores Bluetooth.

## What protects when the check cannot know

| If it differs | What happens |
|---|---|
| Unexpected screen or video layer | The video checks its target and refuses to start |
| Format of the car's GPS | Back to the phone's GPS |
| Cluster unreachable | No arrows, the rest works |
| The app crashes iDrive | The app turns itself off at the third try |
| Wi-Fi unavailable | The service stops with a message |

These protections are tested on PC, never on a car other than the reference one.

## Arrows on the G01 cluster / software 146

Trial of 12 November 2026: the cluster accepts the first route template of the captured graph,
but refuses the second (method `0x000E`, template `0x27000001`, answer `0x26`). The seventeen
previous requests succeed; it is not a systematic refusal of the client or of the language.

Up to 0.13.0-rc.23, a file set by hand selected a closed graph for the next change of direction (one text, one
route, the templates of maneuver 0, its list and the guidance state, 14 requests without lanes), which this cluster
accepted: the user confirmed the arrows with Google Maps and Yandex Maps on their EntryNav2 G01 002.146.002, on the
0.12.0-rc.2 base. Since 1.0.0 the service reads no setting file but `kombi-off`, and that graph went with its file:
with 1.0.0 and 1.1.0 this cluster gets the whole route, and refuses it.

Since 1.2.0-rc.2, the service sends that graph by itself when a cluster refuses the whole route after its
fourteenth request (fifteenth with lanes): the closed graph is those first requests, byte for byte, all acknowledged
by then. It is sent alone, after the cancel, for the rest of the Android Auto session; the next session tries the
whole route again. A refusal within those requests, or of the closed graph itself, still turns the arrows off until
the next session, and a cluster that takes the whole route sees no change. The log's
`graph: … request(s) FAILED at request N` line gives the number of the refused request. The
exact OEM meaning of `0x26` remains unknown. If its refusals bother, `kombi-off` sends nothing to the cluster
([maintenance](MAINTENANCE.md)).

A G20 of software `202402191339` refuses the same request 18 with the same answer
([#415](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/415)), and showed the arrows and the distance with
the closed graph (1.2.0-rc.2, in the car). It also refused the lane model (method `0x0010`, answer `0x09`, in SOME/IP
a malformed message) of the first maneuver with lanes, which turned the arrows off for the session. In the versions
after 1.2.0-rc.4, a graph refused at its lane model costs the lanes only: it goes again without them, and none is
sent until the next session. Tested on PC only.

## Arrows on an Ethernet cluster without BMW navigation

The cluster draws a route for a guidance instance. BMW's navigation creates it when the cluster's service appears, and
the cluster answers with the instance's handle, `0xC8` on every car seen, which the service's requests carry. Without
that navigation nobody creates one: the cluster of an F40 refuses every request with the code `0x21`, invalid handle
([#305](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/305)).

In the versions after 1.2.0-rc.5, when the first request of a route is refused with that code, the service asks the
cluster for an instance (`ric_create`, method `0x0001`, with the names and the version BMW's navigation gives) and
sends the route again with the handle it gets. Its bytes are deduced from the interface's description, from BMW's
navigation and from the texts of the captured route. The cluster of a second F40, of 2020, took them (1.2.0-rc.10 and
later, [#534](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/534)): handle `0xC8`, 25 entries, then
every request of the route. The owner of the first one had a request of their own accepted, with the same names but
another vendor and version (`BMW` and 3, 2, 16, where the service gives `EB NavCore` and 3, 3, 1). If a cluster refuses
the service's vendor or version, the arrows stay off as before.

- Only on a car whose coding says it has no BMW navigation (`app.log`: `navigation coding: variant 0, no BMW factory
  navigation`). With the navigation, or when the coding was not read, nothing is created: the navigation may only be
  late, and a second instance could cost BMW's own guidance.
- Never once the cluster took `0xC8`: such a car sees no change, byte for byte.
- One request per connection, three at most until the service stops. Refused or unanswered: the arrows are off until
  the next Android Auto session.
- The instance is not removed when the service stops, as BMW's navigation leaves its own. Its handle is kept
  (`kombi-nav.shown`, [maintenance](MAINTENANCE.md#settings)) and used again at the next start; when the cluster
  restarted meanwhile, it refuses it and another one is asked for.
- **Accepted doesn't mean shown.** With their factory coding, both F40s' clusters accepted whole arrows and showed
  nothing. The first one's owner made the arrows visible by setting, in the cluster (`DKOMBI5`, CAFD `00004508`),
  `NAVI_ENABLE`, `CB_NAVI`, `WIDGET_NAVI_ENABLE` and `CB_WIDGET_NAVI` (3000), and `PIA_KI_NAVI`,
  `PIA_KI_NAVI_PORTIERUNG`, `PIA_WIDGET_NAVI` and `PIA_WIDGET_NAVI_PORTIERUNG` (3007) to `aktiv`; whether all eight are
  needed isn't known. Coding the whole `6U2` option there instead cost the turn signal's sound and the speed limit
  signs. This is one car's report, done with coding software, outside this project: keep a copy of the cluster's
  coding, and check its warnings and sounds after.
- An instance is gone once the ignition was switched off and on (same report).
- The cluster's answer also lists what the instance may hold, per kind of element. The service only counts these
  entries: were its own numbers outside them, the cluster would refuse the route, and the log would say at which
  request.

The lines to send are in the [maintenance guide](MAINTENANCE.md#a-guidance-instance-on-the-cluster).

## Arrows on the F-series cluster

On the F series (and the MINIs of the same period), the cluster is not on the Ethernet like the G series' one: it is
a MOST device, whose guidance fields (`HUD_Terminal` block, `0x82`) are filled by the BMW navigation. Since
0.13.0-rc.10, the service shows Android Auto's next maneuver there: a drawn arrow, the
distance, its unit and the street. Tried by a tester on an F52 and an X1 F49 with the 6WA cluster ([#79](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/79)), with
a version of `main` after 0.13.0-rc.10: MOST registry read, `HUD_Terminal` at 0x0101, the six sizes read (frame
396x68, street 272x33, distance 80x28, unit 44x28, pictures 176x126), distance and street shown. The picture the
tester saw was its own drawing (a view of the road). On an F20 with the 6WA cluster, another tester sees Google Maps
guidance with 0.13.0-rc.10 ([#101](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/101)), and an X1 F48 LCI of
2020 shows Google Maps' turn arrows on its head-up display with 1.1.0 over the cable
([#417](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/417), no log).

- Only where no Ethernet cluster answers: a G series is not concerned.
- On a car with the BMW navigation, nothing is created on the cluster. If its fields do not exist or do not have the
  6WA cluster's sizes, nothing is drawn and the log gives the sizes read. Without the navigation, see below.
- Not every car answers the six size reads: a MINI F56
  ([#88](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/88)), a MINI F60
  ([#316](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/316)) and a MINI Cooper SE
  ([#431](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/431)) refused them (error `0x41`), an F45 and an
  F34 ([#79](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/79)) and an F31
  ([#319](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/319)) refused them too, and an F20 without
  navigation left them unanswered ([#370](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/370)). Then no
  picture goes to the cluster, and the log says why. Versions 0.13.0-rc.11 to 1.0.0 said a BMW route would teach the
  service the fields such a cluster uses: **that cannot work**, and was never seen to. The BMW navigation sends its
  calls to the cluster in batches (function `0x300`) through the head unit's MOST service, and the service only ever
  sees the cluster's answers to its own requests, never another program's calls (#316, #370). A field layout an older
  version may have written into the `kombi-most-layout` file ([maintenance](MAINTENANCE.md)) is still tried first.
- **MINI clusters** (error `0x41`), since 1.2.0-rc.8: when the six reads are refused with that error, the service asks
  them again at once the way the BMW navigation talks to the cluster, in packets (channel 2 of the head unit's MOST
  service, then a flush), and sends everything that way if the cluster answers. Seen in the Cooper SE (#431): all six
  sizes read (frame 408x116, street 250x27, distance 69x24, unit 33x21, pictures 120x72), and the arrow, the street
  and the distance on the head-up display. Its first answers took 3 s. Not on a car whose coding has no BMW
  navigation, which is what opens the packet connection. A cluster that answers single calls sees no change.
- **Clusters that answer error `05`**, invalid length (the F45 and the F34 of
  [#79](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/79), the F31 of
  [#391](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/391)), since 1.2.0-rc.15: the service's size read
  has one byte more than the BMW navigation's. When all of them are refused with that error, it asks again at once with
  the field's handle alone, and draws with that navigation's exact calls from then on. Seen in the F45: all six sizes
  read (frame 250x94, street 250x27, distance 68x25, unit 33x24, pictures 126x77), no call refused, arrows and street
  names on the head-up display; and in the F31, on its cluster. The F34's cluster then refuses nothing more, but never
  answers, even while the BMW navigation guides: still nothing there.
- An arrow shows only within 1 mile (1.6 km) of its turn, as on the G series: on a long stretch without a turn, none
  is shown, and that is not a fault.
- The BMW navigation keeps priority: when it guides, or another program draws on these fields, Android Auto
  leaves them to it without clearing them.
- When something else hides them while Android Auto guides, everything is drawn again a second later, since
  1.2.0-rc.15. On the F45, the arrows went away as the car switched to night mode, very likely the BMW navigation
  tidying up, and used to come back several minutes later only; they now stay there.
- For a few minutes after a cold start of iDrive, the cluster answers every call, but 1 to 7.5 s
  later. Each call therefore waits 10 s for its answer, and up to eight calls go out without waiting for the previous ones:
  the first arrow takes a few seconds to come instead of several minutes. A field size is taken when
  it arrives, and what is missing is asked again 30 s later (three times in all).
- On a car with a head-up display, iDrive's setting moves the guidance from the cluster to the head-up display, whose
  picture is smaller (126x77 instead of 176x126 on an F30): the cluster reports it, the size is read again and the arrow
  drawn again at the new size. These two points come from another project's measurements on F20 and F30 cars.
- The navigation must be coded in the head unit: no car without it has given usable answers so far. On the F52,
  delivered without navigation, the cluster had no guidance field before its owner coded the navigation in the head
  unit; then the six sizes answered ([#79](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/79)). The MINI
  F56 above has no navigation, and the F20 left them unanswered even with the navigation coded in its cluster
  ([#370](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/370)). In the head unit's software, the BMW
  navigation sets the cluster's guidance fields up itself, after an exchange with the cluster.
- With the menu's *Arrows without navigation (exp.)* box ticked (experimental, off by default), on a car coded without
  the BMW navigation (an unknown coding counts as a car with it), whose MOST registry has no navigation (`0x52`, any
  instance) and whose six size reads fail when Android Auto guides, the service sets the fields up as the navigation
  does: it re-reads the MOST registry right before registering `0x52/00` (with one retry on a
  timeout, giving up if any `0x52` appeared), registers `0x52/00`, answers the cluster's offer (`0xCFF`, `[00]` or
  `[01]` when the offer's display byte is 4 or more), opens the packet connection (function block `0xF1` instance 5 of
  the head unit), creates `TopFrame`, `ComingStreet`, `Distance`, `Unit`, `1.GuidingIcon` and `2.GuidingIcon` (`0x200`),
  adds them to the frame (`0x22B`), keeps their handles in `kombi-most-layout` and draws on them, keeping `0x52/00`
  registered meanwhile: given back right after the creation, the cluster kept the objects but showed nothing on them.
  Tried on a MINI F56 JCW, on its head-up display ([#88](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/88)),
  and on an F20 with the 6WA cluster, including a drive with turns: arrows and distances worked and the clock did not
  drift. The F20's head unit rebooted by itself four times over two days of tests, three times with the arrows on and once
  about 5 min after `kombi-off` had turned them off (`0x52/00` had been registered earlier in that run); the cause is
  unknown, and these arrows are neither shown to cause it nor ruled out
  ([#370](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/370),
  [#381](https://github.com/Jiraiya43/EntryNav2-Android-Auto/pull/381)). It did not on a 15-minute drive with
  `kombi-off` from the start (December 17), on a drive with the arrows on (December 20), nor parked with a route showing
  (December 30: service killed, box unticked then ticked, phone unplugged). A step that fails, objects whose sizes do
  not fit, or a drawing call refused later undo it all; the next Android Auto session tries again. When the Android Auto
  session ends (after a 45 s grace period without a new guiding session: 46 s after the phone was unplugged on the F20)
  or the service stops (three stop and start rounds there), the objects are released, the connection closed and
  `0x52/00` given back. Its cluster takes the releases but keeps the objects, so the next session finds them and, when
  their handles match `kombi-most-layout`, uses them again (`0x52/00` registered, nothing created). A killed service's
  arrow goes away by itself, and comes back about 15 s after Android Auto is started again. With the box unticked,
  nothing is sent to objects left there.
- The `kombi-off` file also turns these arrows off.

The service log's `[KombiMost]` lines say what happened: MOST registry, field sizes (read, late, refused), first
picture sent without a refused call, refusals, and why no picture goes to the cluster when the six sizes are not given;
on a car without the navigation, one line when the fields are created and one when they are removed, with why.
The service cannot know whether the picture shows: if the cluster accepts everything without showing anything, it is
its navigation coding that must be looked at (see above). An answer from the cluster that matches nothing (a refused
size read, for example) is written once, with its first bytes.

## Double press on MEDIA

Going back to a connected session uses the vMOST reader already active in the service, with the MEDIA states of
CCS35up (E5.03/C47/C4F) and CCS (E5.01/C20). It does not change the MOST subscriptions or requests, adds no
process and replaces no BMW resource. The iDrive app opens the picture through its *Open Android Auto* path, after
checking the session, calls, reverse gear and the stop. A single press keeps its native effect.

Detection, duplicates, holds, protection changes and single-use requests are tested
on PC and under QEMU with the car's libraries. The gesture was tried in a car on the reference G20, an X3 G01,
an F20 with the older controller and an F22. Usage: [maintenance](MAINTENANCE.md#back-to-android-auto-with-media).
