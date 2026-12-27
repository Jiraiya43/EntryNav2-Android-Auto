# GNSS tests on one EntryEvo

These tests used earlier builds of the [telematics GPS reader](GNSS.md) on one car without BMW factory navigation.

## Restart and loss of settings

On 11 December 2026, the head unit restarted unexpectedly during early research. The phone was disconnected.
The modified Android Auto app had not yet been installed. Five short tests ran from `/tmp` over SSH, one at a time.
Some file transfers overlapped the earlier tests. The last test built Android Auto location messages in memory.
It ended about 73 seconds before the recorded boot, based on host timestamps and head unit uptime.

After the restart, Bluetooth pairings and driver profile settings were missing. The boot log shows that BMW's
startup script read `erase` from `/var/local/.version_inf` on the user data partition. The script then formatted
that partition and copied the default data. On this unit the script runs before the BMW services that manage
recovery. The marker was already present when the script checked it.

The available logs do not show what caused the restart or which process set the marker. A review of the test
programs found no code that writes the marker or requests a reset. An indirect link to the tests remains possible.
See [issue #489](https://github.com/Jiraiya43/EntryNav2-Android-Auto/issues/489) for the discussion.

## GPS results

- In a standalone test, the reader received 29 new fixes in 30 seconds. It detected stale data and recovered
  when updates resumed. The test also checked the phone GPS setting within the test process.
- With an earlier build of the app installed, the phone subscribed to LOCATION. During a short drive the map
  tracked the car, and the log showed wheel speed and changes in heading.
- In a separate test while parked, a temporary build shifted the reported position. The map marker moved and
  returned when the real position was restored. This shows that the map used the car's position in that session.
  The normal build was restored and its file hash checked.
- In a later drive with the menu option and compass support, the phone subscribed to LOCATION and COMPASS.
  The log showed fresh SOME/IP fixes, wheel speed and changes in course. The compass became available when
  the car moved forward. At the final stop the car reported neutral before zero wheel speed, so the compass
  became unavailable before the test could confirm whether it kept the last heading at a stop.

## Limits

No further loss of settings was observed during later tests on this car. The cause of the earlier restart
remains open. The tests do not establish long-term stability, support for other cars and phones, or whether
the stream is available at every cold start. A phone subscription alone cannot show which position the map
used or whether it displayed the car's speed.
