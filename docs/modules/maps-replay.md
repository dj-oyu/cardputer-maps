# Maps virtual GNSS

`apps/maps/replay.c` samples the active route at one-second intervals.
`cz_map_duration()` gives the final sample index. Each leg takes its length
divided by 8 m/s in Port Azure or 1.5 m/s in Tokyo, rounded to whole seconds so the receiver sees every turn.
`cz_map_replay(second, out, 200)` returns the number of bytes to feed to
`cz_map_feed`. Seeking is deterministic. At and after arrival the same
stationary fix is returned.

Pressing P copies the current walking path into a separate buffer of up to
512 points so rerouting cannot change an ongoing trip. Only paths fitting
the 1,536-sample trail are accepted. The simulated receiver starts on the
first mapped vertex and stops on the last. For that destination, remaining
distance starts at the current fix on the replay segment. A new destination
uses graph routing from the fix until a new walk starts. R and app exit discard the copy.

Each sample contains checksummed GNRMC and GNGGA sentences with CRLF endings.
Time starts at noon UTC on 1 January 2026. Course and speed follow the
outgoing leg. Altitude, dilution and satellite count are synthetic constants.
`cz_map_project` uses a small flat map. Port Azure is centred on latitude and longitude
zero with 111,320 metres per degree on both axes. Tokyo uses 35.6812 N, 139.764 E and 110,940 / 90,400 metres per degree of latitude / longitude. Real receiver use requires
a georeferenced map and matching projection. No UART or radio is accessed.

Run `sh tests/host/maps/run.sh` to check buffer boundaries, decode every
sample, verify waypoint order and detect discontinuities and endpoint drift.
