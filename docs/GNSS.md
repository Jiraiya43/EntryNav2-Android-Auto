# Car GNSS without BMW navigation

The LOCATION sensor first uses the existing internal or external GNSS shared-memory reader. When it has no fresh
fix, it can read the existing SatellitePositioning SOME/IP stream on `vbr0.73` when *Car GPS via telematics
(experimental)* is enabled. This switch is off by default. This supports a receiver whose fixes
reach the head unit through telematics while BMW navigation and the shared-memory producer are inactive.

See [GNSS tests on the car](GNSS-TESTS.md) for results on one EntryEvo and details of an unexpected restart
during early research.

## Reading the existing stream

When enabled, `platform/someip_gps.hpp` opens a nonblocking, close-on-exec `AF_PACKET/SOCK_DGRAM` socket, bound only to `vbr0.73`.
It requires the existing process to have `CAP_NET_RAW` (normally root). It does not acquire privileges. Discovery
keeps LOCATION when a supported shared-memory file exists or this socket can actually be opened, filtered and
bound. That is source availability, not evidence of a valid position; the existing transient sensor status reports
a missing or stale fix to the phone. The service does not automatically switch the phone to its own GPS if the socket
opens but no usable stream arrives: select *Use the phone's GPS* in the menu in that case.

Linux can return an 18-byte Ethernet `sockaddr_ll`, shorter than the 20-byte C structure. The reader validates the
fixed metadata it uses rather than requiring the full structure; a regression test covers this observed failure.

The mandatory kernel filter accepts unfragmented IPv4 TCP from source port 30503. Outgoing packets are discarded.
The decoder requires service `0xB003`, event `0x8002`, protocol/interface version 1, notification type 2 and return
code 0. The destination port is ephemeral and is not hardcoded. Four connection tuples and their incomplete
notifications are bounded in memory. TCP retransmissions and overlaps are trimmed; a forward gap drops partial
data. Out-of-order delivery can lose a fix; the next complete notification resynchronizes the stream. This is a
passive observer, not a TCP endpoint, and cannot request retransmission.

The event payload contains an ignored 32-bit word, a network-order string length, UTF-8 BOM, NMEA text and NUL.
The observed 65535 word is not used as a clock. Strings are limited to 4099 bytes including BOM and NUL.
The reader checks lengths, framing, each used sentence's XOR checksum, coordinate ranges, UTC time and calendar
date. RMC provides position, date, validity, speed and course. A matching, recently received GGA additionally
provides altitude; contradictory validity or coordinates reject the fix. GGA MSL height plus its signed geoid
separation gives height above the ellipsoid; both metre fields must be present. Android's altitude uses the
[WGS84 ellipsoid](https://developer.android.com/reference/android/location/Location#getAltitude()); GGA's two height
fields are documented in the [receiver reference](https://receiverhelp.trimble.com/oem-gnss/nmea0183-messages-gga.html).
Other sentences are ignored.

## Freshness and values sent to Android Auto

- The first source epoch establishes a baseline. A strictly newer GNSS UTC epoch is required before publishing.
  Identical coordinates with advancing UTC are valid stationary measurements. Duplicate or backward epochs never
  refresh the fix. Invalid RMC at the current epoch invalidates it and cannot be undone by replaying that epoch.
- The sample uses the local monotonic receive time, expires after five seconds, and retains its GNSS UTC date for
  the existing Android Auto encoder. GNSS UTC is never compared against the head unit's wall clock.
- Kernel packet timestamps are compared with the same local wall clock only to reject a receive backlog over one
  second. Missing timestamps, truncation and out-of-window clock discontinuities fail closed. Reading is bounded to 64 packets
  per main-loop call; exhausting that budget closes the socket and retries later. Interface changes and open/read
  failures are retried without restarting BMW services.
- RMC knots become metres per second using `1852/3600`. Speeds that would encode as 70 m/s or more are omitted.
  Course is sent only with valid speed of at least 0.5 m/s. No accuracy radius is invented from HDOP or GST.
  The existing wheel-speed/standstill handling still applies after source selection.
- Upstream's COMPASS sensor uses the same selected fix: a valid RMC course while driving forward becomes the car's
  heading and is kept while wheel speed holds the position at a stop. A lost fix, or movement without a usable
  forward course or known drive gear, makes the heading unavailable. This combination has synthetic test coverage;
  its behaviour in Google Maps on this car has not yet been verified.
- The observed receiver produces one new epoch per second. Polling observes new data promptly; it does not invent
  extra fixes or change the existing phone-requested sensor period, whose minimum remains one second.

*Use the phone's GPS* suppresses the car source and closes this packet socket. Supported fresh shared-memory fixes
keep priority. The telematics switch is stored as `/var/local/data/AA/gps-telematics`, an empty project-owned file;
turning the menu option off removes it. Changing the option while Android Auto runs restarts its session through the
same menu mechanism as the phone GPS option. With the switch off, no telematics capture socket is opened. Existing
installations have it off until chosen. Test fixtures explicitly disable network capture.

## Limits and next validation

No SOME/IP Offer/Find/Subscribe, TCP/UDP connection, packet transmission, multicast membership, promiscuous mode,
`libgnsssv` initialization, coding change, BMW service restart or raw capture file is added. An existing BMW
consumer must already maintain the subscription; this backend cannot create a GNSS stream when none exists.
The upstream sound feature for cars without BMW CarPlay does not start a GNSS subscription. Sound and this GPS
option can be enabled separately; neither option requires the other.
Only the observed IPv4/TCP NMEA layout is supported; PPS and PearlChain are not used. If the receiver's UTC moves
backward, fixes remain unavailable until it exceeds the retained high-water mark or the application restarts.

For diagnosis, use the existing *Keep logs* and *Copy logs to USB stick* menu entries described in
[Logs](MAINTENANCE.md#logs). Start a new Android Auto session after enabling logs. The existing `[GPS]` lines report
fix availability, the selected `someip` or shared-memory layout, speed, course and altitude; `[SDR]` reports whether
car position and compass were declared, and `[AASession]` reports their subscriptions and compass availability. These
lines do not contain coordinates or raw NMEA. They cannot distinguish every cause of a missing stream or prove on their
own that a map used the car's position. Review all copied logs for personal information before sharing them.

Use the project's GCC 4.7 toolchain and HU libraries. Before testing on a car, review the
[open questions from earlier tests](GNSS-TESTS.md#limits). Keep each test short and run one operation at a time.
Keep packet captures and real coordinates out of the repository.

`make test-gps-host` covers synthetic framing, every TCP split point, wraparound, duplication, gaps, resynchronizing,
NMEA validity, calendar rollover, stationary freshness and the existing Android Auto wire oracle. The same decoder
tests are included in `make test-gps-arm-build`, the QEMU runner and the host sanitizer suite.
