# GNSS tests on one EntryEvo

These tests used earlier builds of the [telematics GPS reader](GNSS.md) on one car without BMW factory navigation.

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

## Longer drives

On the same EntryEvo, build `f79feaa` ran with USB, HERE WeGo and the telematics option enabled.
The phone subscribed to LOCATION in all four sessions. The two longest lasted 72 and 75 minutes.
The driver saw no navigation problems or head unit restarts. The log showed five gaps in the car position,
from about 1 to 57 seconds. In each case the position came back in the same session.

The log showed a fresh SOME/IP fix within 2.4 seconds of each of five service starts across four boots.
Two other boots had no recorded service start, so GPS availability on those boots is unknown.

## Limits

These tests cover one car and phone. They do not show whether the stream is available at every cold start.
A phone subscription alone cannot show which position the map used or whether it displayed the car's speed.
