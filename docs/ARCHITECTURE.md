# Architecture

## Overview

Three programs run on the head unit, a single ARMv7 machine running Linux (kernel 3.12, glibc 2.15):

| Program | Location | Role |
|---|---|---|
| `libEntryAad.so` | `/opt/hmi/data/ro/Plugins/EntryAad` | App loaded by `HmiMain3D`: row of the Media menu, menu, focus, crash guard |
| `aa-supervisor` | `/opt/aa` | Supervisor: prepares Bluetooth and Wi-Fi, starts the service, gives Bluetooth back at the end. `--compat` rehearses the start as a dry run for the compatibility check |
| `entry-aad` | `/opt/aa` | Android Auto service |

The `/var/local` folder forbids execution: the programs must go on the system, read-only the rest of the
time. The settings stay in `/var/local/data/AA`.

## One connection

1. The iDrive app starts the supervisor, on request or automatically.
2. The service announces Android Auto's Bluetooth profile and sends the car's Wi-Fi credentials to the phone.
3. The phone joins that Wi-Fi and opens the TCP connection. The Android Auto session is encrypted with TLS.
4. The service describes the car to the phone, receives the H.264 video and shows it in a LayerManager layer.
5. Input, GPS, day and night, microphone and guidance then each travel on their own channel.
6. If the phone is silent for 5 seconds, the session closes and the service waits for a new connection.

## `core/`: Android Auto

The car side of the Android Auto protocol, with nothing specific to BMW.

| File | Role |
|---|---|
| `aa_session` | Android Auto session: life cycle, threads, timeouts; routes each message to its channel; asks the car to stop its own guidance once per start of the phone's (one guidance at a time) |
| `aa_channels.cpp` | One handler per channel: video, audio, input, sensors, microphone, navigation, media status |
| `aa_protocol.hpp` | The protocol's channels, message types and flags, named |
| `aa_frame` | Splitting and reassembly of frames, bounded against hostile lengths |
| `aa_messages` | Building the messages sent to the phone |
| `aa_tls` | TLS encryption of the session (OpenSSL), objects owned through RAII |
| `aa_input.hpp`, `car_inbox` | The car's touch events and keys, queue towards the session; whether the car's own navigation guides, for the phone's navigation focus (`NATIVE` meanwhile, unless stopped for the phone's guidance), and whether it kept guiding through those stops |
| `pb.hpp` | Writing protobuf messages, bounded reading of what the phone sends |
| `media_metadata.hpp` | The phone's track details on the media status channel (title, artist, album), read and cut before a character, handed over when they change; never logged (pure, tested on PC) |
| `track_jump.hpp` | The phone's music going back to the track before, back in its track or to another track within 3 s of a key's press sent to the phone: one log line with that key and its timing, a diagnostic for [#298](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/298) (pure, tested on PC) |
| `tcp_server` | Waiting for the phone's connection on the car's Wi-Fi |
| `wireless_setup` | Bluetooth exchange that gives the Wi-Fi to the phone |
| `sdr_builder` | Description of the car sent to the phone (driver's side, fuel and vehicle id included); the platform gives it the car's coding and fuel and the installation's own vehicle id, and removes the missing sensors from it, declaring those of the car's readings it gave a value for; with Android Auto sound, the music keeps the template's one 48 kHz configuration |
| `car_location.hpp` | The car's position to the Android Auto sensor |
| `car_sensors.hpp` | The car's gear, parking brake, outside temperature, odometer, fuel range and reserve, and heading to the Android Auto sensors GEAR, PARKING_BRAKE, ENVIRONMENT, ODOMETER, FUEL and COMPASS: their messages, each sent on a change only once the phone started it (the compass also with each new fix), a transient error while the car gives none (pure, tested on PC) |
| `car_heading.hpp` | The way the car faces, for COMPASS: the course of the car's fixes while its gear says drive, kept while the wheel speed holds the position at a standstill, forgotten when the fix goes or the car moves without a course, in reverse or in another gear; declared with the car's GNSS ring, as the position, and unavailable until the first heading (pure, tested on PC) |
| `crash_handler` | Trace of a crash, then the cleanup registered by the platform |
| `display_plan.hpp` | Picture asked of the phone according to the screen size, and area shown |
| `keyframe_request.hpp` | Lost video picture: when to ask the phone again for a full picture (not in the first 5 seconds, at most once per 10 s) |
| `played_acks.hpp` | Android Auto sound: the phone's music acked once within its base latency less 100 ms of what the car took (700 ms over the unit's Wi-Fi, 100 ms over USB), or a second after it came, with a window of 32 messages, so that the phone stays that far ahead of the car's clock (pure, tested on PC) |
| `rate_converter.hpp` | Android Auto sound: the phone's 48 kHz music converted to the car's 44.1 kHz, a polyphase Kaiser-windowed sinc of 64 input frames per output frame, flat to 20 kHz and 85 dB down below it for what would fold; any piece size, a constant kept, peaks beyond 16 bits clipped and counted |
| `include/` | Template of the car's description, the unit's certificate |

## `platform/`: the EntryNav2

| File | Role |
|---|---|
| `main.cpp` | The service's command line and assembly of the modules |
| `service_app` | The running service: reactions to the session, the video, the input and the app's commands |
| `peek_timing` | When to clear Android Auto's picture: volume, iDrive's popups, driving mode, keys (tested on PC) |
| `wireless_loop` | Loop waiting for the phone over Bluetooth, then for its Wi-Fi connection; has the Bluetooth stack cut the link the phone keeps after a lost session, so that it comes back |
| `usb_loop`, `usb_accessory` | USB mode: spots an Android phone on the sockets, switches it to accessory mode |
| `usb_bridge`, `usb_devfs` | USB mode: bridge between the phone (the kernel's usbfs) and the session, through a local socket |
| `kernel_usb_log.hpp` | What the kernel said of the phone's USB port, read from `/dev/kmsg` for the lines that say how a connection began and ended; never the phone's name or serial number |
| `service_contract.hpp` | Paths and name of the command channel shared by the iDrive app, the supervisor and the service |
| `evo_video`, `evo_ilm`, `omap_dmabuf` | Decoding and display of the video, management of its layer |
| `evo_pill`, `volume_pill.hpp` | Volume overlay above Android Auto: Wayland client, drawing |
| `volume_state.hpp` | What the overlay shows, like iDrive's bar: level of the front screen, change or volume key, mute by the audio button; the first level, the car's answer at the start, kept without showing |
| `evo_knob`, `evo_touch`, `input_mode.hpp` | Input: controller, keys, touchscreen; the steering wheel's track buttons for the phone's music the car plays, and iDrive's own skip decision the app hears (its thumbwheel is iDrive's, which opens its own track selection, except where BMW's CarPlay is not activated); iDrive's map key left to iDrive while the BMW navigation guides; the volume level asked of the car's AudioMaster at the start as iDrive asks for it (`Notification.Set` with the unit's own address, sent again after 16 then 32 s without an answer), the car refusing to have it read |
| `track_key_gate.hpp` | One gate for the phone's next and previous track from the wheel's rocker, its thumbwheel and iDrive's own skip decision: the same press never sent twice, the rocker silent once iDrive's decision has sent a key (pure, tested on PC) |
| `thumbwheel.hpp` | The steering wheel's thumbwheel, or a MINI's track buttons, in a car whose BMW CarPlay is not activated, where iDrive has no track selection for the phone's music: one track per turn, pause or play when pressed, left to iDrive while the cluster may show a list or during a call (pure, tested on PC) |
| `ipv4_udp.hpp` | Datagrams of the read-only copies (touch, cluster announcements) and Wi-Fi interfaces to leave out |
| `media_recall.hpp` | Double press on MEDIA: gesture, conditions, single-use request read by the iDrive app |
| `vmost_client` | Access to the car's vMOST bus (controller, keys, volume level, Wi-Fi, restart), loaded at run time; the unit's own address on the bus when the library gives it |
| `evo_ccs.hpp`, `evo_touch_frame.hpp` | Messages of the BMW controller (two controller generations) and touchscreen frames |
| `controller_layout.hpp` | Which key each button is, according to the car's coding, as iDrive does (G- or F-type controller) |
| `car_brand.hpp` | Brand coded in iDrive (BMW or MINI): brand announced to the phone, edges of the screen hidden by the MINIs' round frame |
| `carplay_coding.hpp` | Whether BMW's CarPlay is activated in the car, from iDrive's variants, and when the service may then serve its source (pure, tested on PC) |
| `driver_side.hpp` | Driver's side coded in the car (left- or right-hand drive), announced to the phone |
| `car_series.hpp` | Series coded in the car (G20, F56…), announced to the phone as the model |
| `vehicle_id` | The id the phone files the car under, each installation its own: drawn at random at the first start, kept in `vehicle-id` (flushed to the flash before use) and sent at every connection; none kept, the one every installation shared before. Not taken from the car's chassis number (Vehicle block `0x05`, `0xC75`, the VIN's last seven characters): an id computed from it alone gives it back to whoever tries them all (tested on PC) |
| `evo_gps` | Passive reading of the car's GPS; the car's wheel speed on each fix, as CarPlay sends it: its last value kept however old, as CarPlay keeps it, until the controller reader's connection goes; the speed sent, the position held where the car stopped while it says 0 (tested on PC) |
| `car_vehicle`, `wheel_speed.hpp` | The car's wheel speed (CarSpeed2, 1/64 km/h) and engine type (VehiclePartType) read from the Vehicle block `0x05` through the controller reader's vMOST connection, as CarPlay reads them; its gear, parking brake and odometer (same block), outside temperature (Climate `0x71`) and fuel range and reserve (cluster, KombiInterface `0xE0`), as iDrive reads them, for the phone's sensors: a copy of each block and one read of each function, nothing else sent; the last wheel speed forgotten when the connection goes or the reader stops; the engine type as the fuel told to the phone (tested on PC) |
| `evo_sdr_sensors` | The sensors declared to the phone: day/night and driving status, the position with the car's GNSS ring, and each of the car's readings once it gave a value (ENVIRONMENT added to the template) (tested on PC) |
| `nav_coding.hpp` | Whether the car has BMW factory navigation, from its `coding/NAVIGATION` variant as CarPlay reads it; logged by the service and shown by `--compat` (pure, tested on PC) |
| `evo_mic` | The car's microphone for the Assistant, read without blocking; reopened at most once per second after a failure; a capture another client holds opened again every 100 ms while the phone wants it, for 10 s at most (tested on PC) |
| `mic_level.hpp` | How loud a capture was, for its line in the log: the voice, the cabin, the peak (pure, tested on PC) |
| `car_audio` | Android Auto sound (experimental, `android-auto-sound`): the phone's music and prompts played by the car as CarPlay's are, the music from the phone's 48 kHz converted to the car's 44.1 kHz, the Assistant's voice on `tts` as Siri's; its routes asked through the controller reader's vMOST connection, given back once the outputs are closed, or by the next service when this one is killed (a small file in `/tmp`); checked at the start and at each session, Bluetooth otherwise or once the link is lost (tested on PC) |
| `aux_source` | CarPlay's source `0x24/0x70` served by the service in a car without BMW's CarPlay, so that the car connects CarPlay's sound routes: registered with vmostd, the car's requests answered (the connection, the source's channels asked of the audio stream manager `0xF3/0x08` and given back to it, its activity), the channels then the block given back at the stop (tested on PC) |
| `carplay_source` | With Android Auto sound, CarPlay's source `0x24/0x70` as iDrive sees it, on the controller reader's vMOST connection, and who serves it: `CARPLAY` once anything came from it, and from the start with CarPlay activated in a unit with Wi-Fi; the service itself (`aux_source`) where nobody answers, within 3 s in a car whose CarPlay is not activated, after the unit's first minute when that is not known. Where `CARPLAY` serves it, only read: a copy and one read each of its DeviceInfo2 (which way iDrive sends its skips to `CARPLAY`) and its TrackInformation (`CARPLAY`'s answers to those skips, logged with the time since the wheel's last release while the music plays); the phone's title, artist and album sent as `CARPLAY`'s own while the music is on the route, `CARPLAY`'s asked back after (tested on PC) |
| `audio_file_info.hpp` | CurrentAudioFileInfo `0xC9D` as `CARPLAY` writes it for iDrive: position, ResultData, then title, artist and album in UTF-16 big-endian, each cut at 60 code units (pure, tested on PC) |
| `audio_routes.hpp` | The car's routes for that sound (ConnectionMaster `0x03`: `0x315` music, `0x31A` prompts, `0x319` the Assistant's voice while the microphone is open and for its answer, never during a call, given back at once when it keeps the microphone busy, `0x31A` instead once refused), each following what is wanted of it: table read at the start, at each session and every 3 s while held, asked, held, lost to another source once listed, asked again when the car drops the music's with no source in its place or iDrive brings its last source back just after the phone came, given back to the entertainment source they replaced, then checked in the table; those a killed service left in the table given back at the start (pure, tested on PC) |
| `music_resume.hpp` | Android Auto sound: the music a phone paused because the switch from the car's Bluetooth audio (`0x0C7`) to `0x315` took its sound away, told once to play on when the car lists the route; never after the driver's input, during a call or the Assistant, for another source, a phone that did not play, or a route refused, taken or lost (pure, tested on PC with the cars' timelines) |
| `mute_pause.hpp` | Android Auto sound: the phone's music paused while iDrive's mute (`0x008`) is in the car's table, played on once it has left; only what the mute did is undone (pure) |
| `evo_audio_out` | One of the car's ALSA outputs (`entertainment`, `carplay_alt` or `tts`, the prompts' following their route), opened only while the car's route is ours, closed at once without it and after 1.5 s without sound; a short tail started below ALSA's threshold; the music placed at its time on the phone's clock (`pushAt`: silence before it, late sound kept or dropped as told), or gathered a second before it plays when it is not stamped, and its cuts counted; counts of what it was given and took, for the music's acks, and room for the phone's whole window |
| `music_clock.hpp` | Android Auto sound: the phone's stamped music placed on its clock, heard 0.8 s after the quickest way over the unit's Wi-Fi and 0.2 s over USB, late sound kept and the latency grown by it up to 2 s (CarPlay's re-buffer), then back; silence for sound lost, the playing rate following the phone's clock; a video's pictures on the same clock (pure, tested on PC) |
| `picture_delay.hpp` | A video's pictures handed to the decoder at their time, on a thread of their own, in their order; any other picture at once on the caller's thread |
| `picture_load.hpp` | Whether the phone's picture is a video, from what it weighs a second (pure, tested on PC) |
| `evo_wlan`, `evo_ap` | The car's Wi-Fi, switched on as CarPlay does |
| `preflight_wait.hpp` | The supervisor's 5 s between two start checks, ended early by a stop, or by the hotspot coming up while wland was just asked for it (pure, tested on PC) |
| `kept_log.hpp` | Service log kept on the data partition in the maintenance profile, bounded to 2 MB (512 KB on a partition with less than 32 MB free) plus the old one |
| `log_copy` | Logs copied to a USB stick from iDrive's menu (`aa-supervisor --copy-logs`); USB sticks mounted by the car |
| `update_package`, `update_key.hpp` | Update archive read from the USB stick: bounded tar reader, signed `UPDATE` list, versions, checksums and signature (the car's libcrypto), the project's public keys |
| `update_install` | Update from a USB stick (`aa-supervisor --update-check`, `--update-install`): check without writing anything, `.new` files read back then renamed one by one, journal that finishes a cut update, report; on a fake car in the tests |
| `update_car.cpp` | The same on the car: `/proc/mounts`, remounting the system as at installation, the unit's loader, restart, locks; `aa-supervisor --reboot`. Only file that runs `/sbin/reboot`, never in a test |
| `evo_reboot` | Restart of the unit: asked cleanly of the unit's processor (Cortex-M4) over vMOST, as a BMW diagnostic tool does, else the restart from before (`/sbin/reboot`); decisions on a fake car in the tests |
| `ap_uapsd.hpp` | The car's hotspot without U-APSD or 802.11n for the phone that joins it (setting in hostapd's memory, beacon rebuilt once per start of the hotspot, devices already connected included, and again if a device is on 802.11n when the phone connects) |
| `wifi_link` | Quality of the Wi-Fi link with the phone, read from the kernel for the logs: the phone's entry (nl80211), restarts of the WL18xx chip counted by its driver (debugfs, read on a thread of their own, never `fw_stats`), TCP, and the state of the BMW Apps' Bluetooth link (tested on PC) |
| `alps_spp`, `evo_spp_snapshot` | The car's Bluetooth stack: commands, and reading of its state in memory |
| `phone_audio_recall.hpp` | The phone's Bluetooth calls and audio asked again of the stack during a wireless session when they dropped on their own (15 s after, every 30 s, every 2 minutes after 5 minutes), or when the phone whose Bluetooth was turned off comes back; nothing outside a session, nor for only one of the two closed by the phone or a drop the car wanted (tested on PC) |
| `phone_audio_start.hpp` | The phone's Bluetooth audio asked of the stack before a wireless session, when the car refused the phone's Android Auto link because that audio is not connected yet: 1 s after the refusal, again after a failure, three times for one refusal; nothing while a phone plays, nor once the car closed that audio (pure, tested on PC) |
| `evo_elf.hpp` | Symbols exported by a library of the car, read from its file |
| `evo_control`, `control_address.hpp` | Commands from the app to the service, through a Unix socket with an abstract name (neither a file nor a network port); `skip next` and `skip prev` from the skip hook, `voice` from the voice key, `language` from iDrive's language |
| `kombi_nav` | Guidance service towards the cluster and the head-up display: threads, `kombi-off` setting, emergency cancel; the BMW navigation's watch, which also stops its guidance for the phone's; a whole route refused past its next maneuver's part gets that part alone until the session ends (a G20 of `202402191339` showed the arrows with it), and a graph refused at its lane row goes again without lanes (tested on PC); on a car coded without BMW navigation, a cluster that knows no guidance instance is asked for one, kept for the next run ([compatibility](COMPATIBILITY.md#arrows-on-an-ethernet-cluster-without-bmw-navigation), tested on PC) |
| `bmw_guidance_stop.hpp` | When the BMW guidance is stopped for the phone's, as iDrive stops it for CarPlay: on a reading just before that it guides, once per start of the phone's guidance, one more 5 s later if it still guides, then left guiding until it ends (pure, tested on PC) |
| `kombi_phone` | Reading Android Auto's navigation messages |
| `kombi_guide` | Guidance machine: maneuver, distance, lanes, street, approach; graphs of the whole route or of the next maneuver's part, the route start's first 14 requests (15 with lanes) |
| `kombi_display`, `kombi_graph` | The cluster's codes and tables, drawing of maneuvers and lanes; the roundabout exit's label in iDrive's language, English when it is not known or the app has no texts in it, and the language the service last heard (tested on PC) |
| `idrive_language.hpp` | iDrive's language as iDrive publishes it (the car data property `vehicle.language`, the head unit's `CurrentLanguage`), numbered as iDrive numbers it; the line the app writes and sends it in (pure, tested on PC) |
| `kombi_client`, `kombi_someip` | SOME/IP link with the cluster (service `0xB006`): the graphs, the cancel, and the request for a guidance instance (`ric_create`), whose bytes are deduced, never captured |
| `kombi_most` | Next maneuver on the F-series cluster, over MOST (`HUD_Terminal` block, `0x82`), through the controller reader's vMOST connection, in single calls or, on a cluster that refuses those (MINI), in packets; only without an Ethernet cluster; on a car without BMW navigation and with the menu's *Arrows without navigation* box ticked, the cluster's guidance fields created as the navigation does (`0x52/00` registered, packet connection, `0x200`), released at the session's end, at stop or when the box is unticked (tested on PC, tried on an F20) |
| `kombi_most_layout` | The `kombi-most-layout` file of that cluster (its address, and a field layout an older version may have kept, still tried first), and the fields deduced from another program's calls (pictures, frame, texts sorted without being kept), which in a car never reach the service: the BMW navigation's go out in `0x300` batches (tested on PC) |
| `kombi_offer` | Port of the guidance service as the cluster announces it (SOME/IP discovery, port 30490), read through a read-only copy as for touch; without an announcement, the G20's 30502 (tested on PC) |
| `evo_bmw_guidance` | Detection of BMW navigation under way, which keeps priority: the cluster arrows give way, the phone's navigation focus is the car's and iDrive's map key stays with iDrive (one guidance at a time, as iDrive keeps it with CarPlay); its stop when the phone starts guiding, the D-Bus call `stopGuiding` the navigation itself makes of iDrive's MOST `StopGuidance` |

## `hmiapp/`: the iDrive app

`libEntryAad.so`, loaded by `HmiMain3D`: the *Android Auto* row of the Media menu and its menu.

| File | Role |
|---|---|
| `entry_aa_app.cpp` | The app itself: creation, menu, entry button, status poll every second |
| `bmw_framework` | Declarations of BMW's app interface, virtual table hooks |
| `hold_machine` | When to ask iDrive for the blank page under Android Auto, and whether Android Auto's picture is on top or aside for one of iDrive's screens (pure class, tested on PC) |
| `pending_restart.hpp` | Restart of Android Auto when the USB cable, phone's GPS, Android Auto sound, larger text or arrows without navigation box changes while running (tested on PC) |
| `service_link` | Starting the supervisor, commands to the service, stop, copying the logs and update from a USB stick |
| `update_flow.hpp` | *Update from USB stick* row: check at the first press, installation at the second, Android Auto stopped before (and started again, once stopped, if nothing was installed), texts shown (pure class, tested on PC) |
| `car_signals` | Reverse gear, calls, day and night, iDrive's language, driving mode, read from iDrive |
| `idrive_coding` | The car's coding read from iDrive when the app starts and written for the service: controller keys, brand (BMW or MINI), driver's side, series, whether BMW's CarPlay is activated, and the navigation variant (read from the car's persistence library, as CarPlay reads it); the driving mode popup setting, read for the app; iDrive's touchscreen switch (`CHmiInputManager`) and the coding of its speed lock; the skip hook's and the voice key's registration on iDrive's proc unit and its removal; for the voice key, iDrive's voice dialog listener and the proc unit's dispatcher, as iDrive's `CHmiProcUnit::getDispatcher` gives it and only with `CHmiDispatcher`'s vtable |
| `skip_hook.hpp` | iDrive's own skip decision heard by the app: a listener of `CHmiSkipEvent` registered and given back as iDrive's own listeners are, its reason read (next, previous) and told to the service (tested on PC, `tests/test_skip_hook.cpp`) |
| `voice_key.hpp` | The steering wheel's voice key: `CHmiMFLControllerEvent` heard by the same kind of listener as the skip hook, taken only with that class's own vtable and key `0x3a`; with Android Auto on screen, iDrive's voice dialog listener taken off iDrive's dispatcher at the key's press (only once found listed there, read under the dispatcher's lock from inside the app's listener) and given back at a press off screen; the release of a short press then tells the service `voice`, which sends the phone its key SEARCH; a long press stays iDrive's (pure, tested on PC) |
| `idrive_touch` | Touchscreen switched off for iDrive while Android Auto's picture is on top, with its blank page or without it (iDrive refused it over one of its screens), on units that keep the touch port to themselves (software 202402191339): the hidden iDrive no longer reacts to touches; never with the speed lock coded; given back to iDrive while its camera, park assist's view or one of its popups covers the page (the picture stepped aside, as the service gives its port back on the G20), off again before the picture comes back; switched back on when the picture goes or the app closes (tested on PC with the hold machine, `tests/test_idrive_touch.cpp`) |
| `posted_task.hpp` | The app's deferred tasks marked while they run: iDrive lookups (HmiMain3D's per-thread cache) are refused in them, they would stop its thread (tested on PC, `tests/test_idrive_lookups.py` keeps these lookups in `idrive_coding`) |
| `app_guards` | On/off switch, crash guard, automatic start, menu boxes |
| `guard_file.hpp` | Files of the two guards: only the events of the last 15 minutes not followed by running (or of the same start of the unit) count, file replaced at once (tested on PC) |
| `app_log`, `log_profile.hpp` | The app's log, maintenance profile |
| `popup_peek.hpp`, `cds_parse.hpp` | iDrive's popups over Android Auto, reading iDrive's data |
| `mono_clock.hpp` | Time elapsed since the unit started, for timeouts |
| `EntryAad.xml`, `EntryAad.manifest`, `res/`, `make_db.py` | The app's screens, texts and images |

## `tools/`: supervision and tools

| File | Role |
|---|---|
| `aa_supervisor.cpp` | The `aa-supervisor` supervisor; `--compat` rehearses the start as a dry run for the compatibility check; `--copy-logs` copies the logs to a USB stick; `--update-check` and `--update-install` update from a USB stick |
| `package_release.py` | A version's archive, to copy to the car ([installation](INSTALLATION.md)), with its `UPDATE` list signed by the project's key (`.secrets/`, never in git) for the update from a USB stick |
| `verify_*.py`, `format_sources.py` | Checks of the repository, the ARM programs and the style |

## Tests

| Test | Checks |
|---|---|
| `make test-host` | Logic, on the PC |
| `tests/run_qemu.py` | ARM programs with the car's libraries, under QEMU |
| `tests/test_sdr_g20.cpp` | Bytes of the car's description sent to the phone, fixed |
| `tests/test_session_phone.cpp` | Full session against a fake phone: every message sent, compared with a fixed capture; the session's time limits (silence and pings, TLS, keyframe) on a clock the test moves (`tests/session_clock.hpp`) |
| `tests/test_wireless_phone.cpp` | Bluetooth exchange of the Wi-Fi, byte by byte, compared with a fixed capture |
| `tests/test_kombi_golden.cpp` | Every frame sent to the cluster, byte by byte, compared with a fixed capture |
| `tests/test_kombi_client.cpp`, `tests/test_kombi_nav.cpp` | Against a fake Ethernet cluster: connection, refusals, cancel, sessions, BMW navigation; the guidance instance asked for only without BMW navigation, its request byte by byte, its answers (refused, missing, cut short, oversized), its handle kept for the next run and replaced after a cluster restart |
| `tests/test_kombi_display.cpp`, `tests/test_languages.py` | The roundabout exit's label in each language of the app's texts, English otherwise; short words in the letters of the app's texts, never cut on either cluster; the language line read and written; every language of the app with iDrive's number and a word decided |
| `tests/test_kombi_most.cpp` | F-series cluster over MOST against a fake vmostd: registry, sizes, drawing, a roundabout's exit where the phone says it is, late answers, silent cluster, refusals, packets after a refusal, other client, exit; on a car without navigation, the fields created, adopted, released and undone, only with the menu's box, and the cluster's `0xCFF` offer read by its display selection |
| `tests/test_kombi_offer.cpp` | Cluster announcements: the G20's offer and an F44's ports, end of offer, cut or damaged messages; a real copy on the loopback when the test runs as root |
| `tests/test_peek_timing.cpp`, `tests/test_wireless_lifecycle.cpp` | Clearing of the picture, the service's Bluetooth then Wi-Fi life cycle |
| `tests/test_volume_state.cpp` | Volume overlay: another source's level ignored, the first level and repeats held back, keys, mute |
| `tests/test_evo_input.cpp` | Input: touch, controller and keys decoded; the controller reader on a fake vMOST library (`tests/fake_vmostclient.c`) when vmostd leaves, and the volume level at the start, the fake answering as the car's AudioMaster (a read refused with error `0x03` three times, the level at once to a `Notification.Set` with the unit's address) |
| `tests/test_evo_mic.cpp` | The car's microphone on a fake libasound (`tests/fake_libasound.c`): sound passed on, immediate stop with a silent, failed or busy microphone, spaced reopening; a busy one opened again until it is free, the phone closes it or the bound is reached |
| `tests/test_aux_source.cpp` | CarPlay's source served by the service, on a fake vMOST port and a fake stream manager: registered and given back, the car's requests answered as an F20 makes them, the MOST protocol's errors for the rest, one exchange with the stream manager at a time, its refusal, its silence and its late answers, a send vmostd refuses, every channel back before the block at the stop, a second at most, nothing on a lost link |
| `tests/test_carplay_source.cpp` | CarPlay's source on a fake vMOST port: one copy and two reads at the start, nothing more; who serves it, by what answers, CarPlay's activation and the unit's first minute, tried once and given back at the stop; DeviceInfo2's record 0 read as iDrive reads it (iAP2 only for a valid class and type 8) and logged once; TrackInformation's statuses and errors only while the music is on the route, with the wheel's last release, capped; the copy given back, not once the link is lost; the track's details off by default, sent once per track and a second apart at most while the music is on the route, again after `CARPLAY`'s own replaced them, `CARPLAY`'s asked back when the music leaves, the session ends or the service stops, no text logged |
| `tests/test_media_metadata.cpp` | The phone's track details read (the other fields skipped, a wrong type or a cut message refused, cut before a character) and their CurrentAudioFileInfo status byte by byte: UTF-16 big-endian, surrogate pairs kept whole, 60 code units, what is not UTF-8 replaced; the music's jumps told with the key just pressed, each sign once per press, nothing past 3 s or at a session's start, and in `tests/test_session_phone.cpp` the same through a whole session (#298: the centre push, then the track before) |
| `tests/test_preflight_wait.cpp` | Wait between two start checks: 5 s on the clock, ended by a stop or by the hotspot, looked at only for 20 s after wland was asked, slow looks, clock wrap |
| `tests/test_played_acks.cpp` | Android Auto sound, the music's acks: within the lead of what was taken, oldest first; a second after it came; all at a stream's stop; counts that wrap; a laggy link simulated with each link's lead (Wi-Fi: 100 to 300 ms round trips, a 400 ms stall; USB: up to 100 ms, a 150 ms stall): never dry, nothing dropped |
| `tests/test_rate_converter.cpp` | The music's conversion to 44.1 kHz: a second for a second, the same bytes in any pieces, a constant kept, tones from 100 Hz to 19.5 kHz within 0.05 dB and 80 dB clean, the folded image 85 dB down, the channels apart, clipped not wrapped, reset as new; the car's linear interpolation measured alongside; its speed |
| `tests/test_music_clock.cpp` | The music clock with a simulated phone and link, at the base latency of the Wi-Fi and of USB: each message heard the latency after its capture through link delays, stamps read together or in pairs, sound lost made silence, pauses, a clock that starts over, a link that stays slow, clocks that drift, stamps of another unit; the speed and exact corrections; pictures on one clock or on their own; late sound kept and the latency grown, its cap, its way back, never for a stream's starting burst |
| `tests/test_picture_delay.cpp` | A video's pictures in their order, on the caller's thread or the delay's, never two at once, held or not |
| `tests/test_picture_load.cpp` | A map, a map scrolled by hand, a video after 3 s, its calm scenes, the phone's screens after 10 s, a session's first 15 s, the driver's inputs |
| `tests/test_audio_routes.cpp` | Android Auto sound, the car's routes byte by byte: start and session checks, music asked and given back to the entertainment source it replaced, taken only once listed, dropped by the car and asked again, the last source iDrive brings back as the phone comes, but never over the driver's choice, refused, silent or slow car, a late answer of an ended session, prompts and their tail, giving back checked and repeated, a request vmostd refused, stop while asked, output that never opens; what a killed service left given back at the next start, unless it is gone or an iPhone's; CarPlay's source served by the service, its routes asked for though iDrive built them, what the car refused before forgotten; the Assistant's voice on `0x319` only while the microphone is open and for its answer, given back after it, never during a call, `0x31A` once refused, unanswered or its output closed; nothing due once what was due is taken |
| `tests/test_music_resume.cpp` | The music paused by the switch from Bluetooth audio: the starts of three cars' logs in ms, each case that must send nothing (not playing or not known, a later pause, the driver, a call, the Assistant, the route refused, taken or lost, past 30 s, a third time), then with the real `audio_routes.hpp`: the radio, no source, Bluetooth audio brought back by iDrive |
| `tests/test_mute_pause.cpp` | The music paused while the car is muted: once each way, quick presses, what is the driver's own, calls, the Assistant, another source, the session's end; the mute read in the car's table |
| `tests/test_car_audio.cpp` | Android Auto sound on a fake libasound and a fake ConnectionMaster: nothing opened before the car's yes, music at 48 kHz (none for a configuration not offered), a short tail and a prompt played, the Assistant's voice on `tts` (`carplay_alt` during a call, or once `0x319` or `tts` failed), output closed and the phone told when another source takes over, routes given back only with the outputs closed, link lost, vmostd refusing, the refusal lines; a service killed with its routes held, the file it leaves, the next one's music; Bluetooth while nobody serves CarPlay's source, then the music without `CARPLAY`; a phone held to its window on an output that plays on the clock, the lead and the room at 48 kHz; the music of a phone that sends it as it plays it, played through Wi-Fi stalls shorter than the second gathered, a longer one cut once and counted; a stamped phone in real time, at the latency of the Wi-Fi and of USB, through stalls, losses and a stall heard late with the latency grown |
| `tests/test_wifi_link.cpp` | Wi-Fi quality: kernel messages, chip restarts and their reading thread, log line, connection given back at the end of the session |
| `tests/test_pending_restart.cpp` | Restart of Android Auto when the USB cable, phone's GPS, Android Auto sound, larger text or arrows without navigation box changes while running |
| `tests/test_skip_hook.cpp` | The skip hook on a stand-in dispatcher: registered once and given back once with the arguments iDrive's own listeners use, the event read where iDrive writes it, next and previous only; the track key gate: one key per press from the rocker and iDrive's decision, the window's edges, the rocker muted after iDrive's; the thumbwheel: one track per turn, from the reference car's statuses, none in a list or a call |
| `tests/test_voice_key.cpp` | The voice key on a stand-in dispatcher: the event read where iDrive writes it, with its class's vtable and any id of its group; the Assistant at a short press with Android Auto on screen only, never at a long one; iDrive's voice dialog listener found in a dispatcher built as iDrive's (a `std::map` of `std::list`), set aside and given back, never registered twice, untouched when not listed; the dispatcher taken only with its class's vtable |
| `tests/test_guard_file.cpp` | Guards: starts of other days ignored, crash loop, night wake-ups of a parked car, iDrive restarted within one start, old lines, date moving back, cut line, file replaced at once |
| `tests/test_phone_audio_recall.cpp` | The phone's calls and audio asked again, on the timelines of real logs: phone in the car, driver out for 3 minutes, car that connects them again by itself, phone's Bluetooth turned off then on, chosen drop, outside a session, phone back in range, clock that wraps around |
| `tests/test_phone_audio_start.cpp` | The phone's audio asked for at the start: a real start of the G20, the limits of the requests, one at a time, a second phone, a session, an audio the car closed, clock that wraps around |
| `tests/test_hold_machine.cpp` | iDrive's blank page: opening, automatic start, popups, modes, calls, keys |
| `tests/test_media_recall.cpp` | Double press on MEDIA: gesture read by the real decoder, conditions, single-use request |
| `tests/test_aa_frame.cpp`, `tests/test_aa_messages.cpp`, `tests/test_tcp_server.cpp` | Hostile frames, built messages, TCP listening |
| `tests/test_no_inherit.cpp` | The service's connections and pipes closed for the programs it starts: a program started while listening does not keep the port |
| `tests/test_update_package.cpp`, `tests/test_update_release.py` | Update archive: versions, hostile tar archives, list, signatures, the project's key; archive written by `package_release.py` read back by the car's code |
| `tests/test_update_install.cpp`, `tests/test_update_flow.cpp` | Update from a USB stick on a fake car: check that changes nothing, installation, refusal without change, power cut after each rename finished by the journal; menu row |
| `tests/test_car_vehicle.cpp`, `tests/test_evo_gps.cpp` | The Vehicle, Climate and cluster blocks on a fake vMOST connection: wheel speed and engine type decoded as CarPlay decodes them, gear, parking brake, odometer, outside temperature and tank as iDrive decodes them, values that say nothing, none once the connection is lost, a copy per block and one read per function only, scale, the fuel; the position held while the last speed says 0, however old (a 70 s stop of a car that sends its speed only when it changes), released at the first speed that is not 0, never on an invalid or missing one, ended when the reader's connection goes or the reader stops |
| `tests/test_car_sensors.cpp`, `tests/test_evo_sdr.cpp` | The car's readings for the phone byte for byte (units, limits), sent on a change only once started, a transient error while none, OK once back; declared only once given, ENVIRONMENT added in order; in `tests/test_session_phone.cpp`, out of the golden, the same through a whole session and to the next phone |
| `tests/test_car_sensors.cpp` (compass), `tests/test_evo_sdr.cpp`, `tests/test_session_phone.cpp` | The car's heading: its COMPASS message byte for byte, sent again with each new fix and never twice for one; taken only from a course while the gear says drive, kept while the car stands still, forgotten when the fix goes or the car moves without a course, in reverse, neutral, park or an unknown gear; declared with the car's GNSS ring, heading or not, and unavailable until the first one; the golden G20 description with the car's GPS declares it |
| `tests/test_evo_reboot.cpp` | Restart on a fake car and a fake clock: each answer of the unit's processor (accepted, pending, refused, vMOST error, none, from another tester) and the delay before the restart from before; vMOST session on a fake library; log in the maintenance profile only |
| `make verify_binary verify_wireless` | ARM programs: libraries resolved on the car, checksums of the validated programs |
| `tools/verify_repo.py`, `tools/verify_core.py` | Content of git: no password, no signing key, no compiled program, no BMW file; licence |
