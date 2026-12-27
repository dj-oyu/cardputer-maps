# Maps GNSS input

Zero-initialize one `cz_map_gnss_t` per source. Feed each byte to
`cz_map_feed(&gps, byte, now_ms)` with monotonic reception time in milliseconds.
The replay uses the same entry point intended for a future serial receiver.
It requires no UART, timers, heap allocation or floating point.

The parser accepts two uppercase talker letters followed by RMC or GGA.
Each sentence begins with `$`, ends with `*HH` (XOR of the intervening bytes)
and completes at CR or LF. CRLF delivers one report. A new `$` restarts framing.
The limit is 127 printable bytes including framing, excluding CR/LF, and 20
comma-separated fields. A malformed or unsupported sentence leaves the last
report untouched. UTC, date, dilution of precision and trailing extensions
are ignored.

| Report | Updated fields |
|---|---|
| RMC A or GGA quality 1–8 | Signed latitude and longitude in ten-millionths of a degree, positive north and east, plus `last_ms` and `valid` |
| RMC A | Speed in tenths of km/h converted from knots and course in whole degrees clockwise from north, rounded modulo 360 |
| GGA quality 1–8 | Satellite count and signed altitude in whole metres |
| RMC V or GGA quality 0 | Clear validity, speed, course, satellites and altitude. Keep the last position and its timestamp |

`cz_map_feed` returns true for each accepted report, including loss of fix.
Use `cz_map_fresh(&gps, now_ms)` to decide whether to show a current position.
It requires a valid fix received less than 3000 ms ago. Freshness applies to
position only. Speed/course and altitude/satellites retain their respective
most recent report values, with blank optional fields represented as zero.

`tests/host/maps/test_nmea.c` covers coordinate bounds and signs, conversions,
corrupt frames, resynchronization, loss of fix, expiry and reacquisition.
Physical GNSS input has not been tested.
