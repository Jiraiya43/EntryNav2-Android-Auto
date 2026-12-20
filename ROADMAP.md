# Roadmap

An item is ticked only with proof in a car: a test on PC is not enough.

## 0.10: first public release

- [x] Compatibility check without changing anything (`aa-supervisor --compat`)
- [x] Manual installation procedure, rehearsed with the car's BusyBox
- [ ] Procedure followed end to end on the reference car
- [x] 0.10.0 tried in the maintenance profile on the reference car (10 November 2026)
  - [ ] The check answers "Compatible", dry run included
  - [x] Android Auto that came up by itself (automatic start, phone reconnected) stays on screen, the controller has no
    effect on iDrive
  - [ ] Media, Android Auto, Open: iDrive stays on its blank page, including after a driving mode then BACK
  - [ ] Volume: overlay with the level, Android Auto opaque
  - [ ] Wi-Fi off: Android Auto closes in about 5 seconds
  - [ ] Stop and Start
  - [ ] Controller (one step per notch), keys, touch, driving modes, camera, Assistant
  - [ ] The car's GPS in Waze, arrows on the head-up display
- [ ] Without logs (no `maintenance` file): everything works the same

## 0.12: USB cable

- [x] Android Auto starts over a USB cable on the reference car, wireless still works (11 November 2026)
- [ ] 20 to 30 minute drive over the cable, music over Bluetooth
- [ ] Cable unplugged then plugged back in during the drive
- [ ] *Stop Android Auto* then *Start Android Auto* without unplugging, then back to wireless
- [x] Cable tried on another car: X3 G01 ([#17](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/17)),
  i3 ([#19](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/19)), G21
  ([#26](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/26))

## 1.0: other cars, update from a USB stick

- [x] Compatibility report from a second car, without installing anything: X3 G01, 2020
  ([#17](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/17))
- [x] Installation on other cars: about twenty models, F series, G series, i3 and MINI, reported by their
  owners ([compatibility](docs/COMPATIBILITY.md#cars-tried))
- [ ] Uninstallation checked on another car
- [x] Table of the software versions tried filled in ([compatibility](docs/COMPATIBILITY.md))
- [ ] Latest pre-release tried on the reference car
- [ ] Update from a USB stick tried on the reference car: newer version, older version, stick
  without an archive, unsigned archive ([installation](docs/INSTALLATION.md#from-a-usb-stick-without-a-pc))
- [x] Older controller (C10/C20 controllers) tried on a real car: i3
  ([#19](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/19), 11 November 2026)
- [x] Arrows on the F-series cluster over MOST (since 0.13.0-rc.10) tried on a car: F52 and X1 F49 with the
  6WA cluster ([#79](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/79)), guidance on the cluster of an F20
  ([#101](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/101)), November 2026

## Known limits

| Limit | Cause | Lead |
|---|---|---|
| Sound goes through the car's Bluetooth: limited quality, beginnings of voice prompts cut | no sound over Wi-Fi | the *Android Auto sound (experimental)* box, tried in cars; since 1.2.0-rc.2 the music is played on the phone's clock, as CarPlay plays an iPhone's |
| Camera opened by its button without park assist: not yet checked that Android Auto leaves it the screen | park assist is followed (`sensors.PDCStatus`, since 0.13.0-rc.3), not the camera alone | number of the camera's screen, noted in `app.log` |
| During a call, the controller also acts on iDrive's call screen | same as above | read the screen iDrive shows |
| G-series head-up display: the arrow does not come back after a speed limit is shown, and stays hidden beyond 1.6 km | the cluster's behavior | to be studied |
| The roundabout exit text on the cluster: following iDrive's language not yet seen in a car | it was fixed text, French on the G series and English on the F series | since 1.1.0 it follows iDrive's language, read by the app; to be confirmed in a car ([maintenance](docs/MAINTENANCE.md#the-roundabout-exit-on-the-cluster)) |
| On iDrive software `201811150004` and older, the steering wheel's voice button with Android Auto on screen: not tried in a car since the freeze was explained | on an F22 with that software, 1.0.0 froze iDrive at the key's press: it read iDrive's event dispatcher where later software has it, and that software has it elsewhere; 1.1.0 left the key to iDrive there | the app asks iDrive for the dispatcher (`CHmiProcUnit::getDispatcher`) and checks its class; to be confirmed in a car with that software ([maintenance](docs/MAINTENANCE.md#the-steering-wheels-voice-key-the-phones-assistant)) |
| At a phone's arrival iDrive sometimes refuses our pages: the controller then also acts on the iDrive screen under Android Auto | iDrive refills its record of the last app used with our pages of the last drive at the end of its start-up, and hangs what we ask for under them | since 1.2.0-rc.2 one of iDrive's own screens is asked for, then our menu; seen working on one car (3 refusals out of 3) |
| With the *Android Auto sound* box, a video watched on the phone's own screen hears its sound a second late (a video on the car's screen waits for its sound when the car stands still) | the music waits a second against the wireless link's stalls, and Android Auto tells the phone nothing of that delay, whereas CarPlay tells the iPhone | none for now: with the box off, the sound goes through the car's Bluetooth, whose delay Android allows for |
| While iDrive shows its Check Control message page, Android Auto cannot take the screen | iDrive performs nothing of an app's while that page shows | none: the page goes with the driver's acknowledgement |
| Twice on the reference G20, the phone left the car's Wi-Fi and Bluetooth by itself during a session, back only after *Stop* / *Start* in the menu | not found: the phone left with a good signal | logs of other cars |
| Slow wireless on some cars; no lag over the cable | the pictures already arrive late from the phone, the car does not hold them back ([#203](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/203)): phone or radio, exact cause not found | the `[WifiLink]` and `[Session]` lines of the service log |
| On some cars, the FM radio takes the screen back while driving (X1 F48) | iDrive raises its radio page by itself when the tuner follows the station | since 0.13.0-rc.11 Android Auto takes the screen back when that page comes up with no key pressed; to be confirmed in a car ([#138](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/138)) |
| The controller pressed on one icon of Android Auto's side bar (notifications, or swapping the two views) also goes to the previous track (F34; seen once on another car) | not found: the service sends that press as the centre key only, never a track key; the phone itself or an iDrive screen under Android Auto skipping over Bluetooth ([#298](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/298)) | the service's `the phone's music went back` line with `app.log` of the same drive ([maintenance](docs/MAINTENANCE.md#the-phones-music-jumping-after-a-key)) |
| The first turn of the volume knob dims Android Auto's picture; the volume overlay only from then on | the car refuses to have its volume level read: the service learned it at that first turn | since 1.1.0 the level is asked for at the start as iDrive asks for it ([maintenance](docs/MAINTENANCE.md#the-volume-level)); to be confirmed in a car ([#288](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/288)) |

## After 1.0

| Topic | Status |
|---|---|
| Sound over Wi-Fi instead of Bluetooth | experimental box, off by default, tried in cars; the music on the phone's clock since 1.2.0-rc.2 ([maintenance](docs/MAINTENANCE.md#android-auto-sound-experimental)) |
| Screen shown by iDrive read directly (alerts, camera, calls) | screen numbers noted in `app.log` since 0.13.0-rc.3 |
| Compass sent to the phone (map oriented when stopped) | the car's course driving forward, kept while it stands still, declared with the car's position from the first connection, tested on PC only ([maintenance](docs/MAINTENANCE.md#the-cars-speed-engine-type-and-navigation-coding)); the BMW navigation's own heading (dead reckoning, cars with it coded) not read |
| Dashboard favorite button that opens Android Auto | idea |
| The phone's Bluetooth audio picked by itself when Android Auto connects | idea (see [#87](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/87)) |
| Album art on iDrive | idea |
| Another structure of the Bluetooth library | refused for now, the report and the library are missing |
| The phone's vehicle id taken from the car's chassis number (Vehicle block `0x05`, function `0xC75`, the VIN's last seven characters) | refused: an id computed from it alone gives it back to whoever tries them all; each installation draws its own instead ([maintenance](docs/MAINTENANCE.md#settings)) |
| On-screen message if Android Auto does not start in production | idea |

## Out of scope

- NBT Evo, ID7 and MGU: other systems, this program cannot run on them.
- Brands other than BMW.
