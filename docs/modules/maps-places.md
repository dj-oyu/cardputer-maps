# Offline place search

Run `python tools/maps/places.py build/maps/tokyo.osm build/maps/places.bin`
on the PC and transfer the resulting file to `/sd/maps/places.bin`.
Keep the source and index local. The index contains data from
[OpenStreetMap contributors](https://www.openstreetmap.org/copyright).

`cz_map_choose(origin, &point, backend)` returns true when the user chooses a place.
Enter a name, a category such as **cafe** or **shop**, or several terms.
Matching ignores ASCII case. All space-separated terms must appear in the
display name or keywords. An empty search lists nearby places. In text mode the nearest
32 results are sorted by straight-line distance from the supplied origin.
For an empty query in a city, NEON and QPU compute squared distances
in batches. The dialog caches them until it closes. Text mode computes
the same distances on the CPU. Select with arrows and Enter. Esc returns to the query. Esc again cancels.

[Vector mode](maps.md#vector-search-and-benchmark) adds semantic results.
The PC prioritizes category and available OSM hiragana readings in keywords.
It also folds katakana in names when the reading tag is missing. Names
containing kanji may have no corresponding reading. Keyword space is limited.

The PC indexes named nodes and ways in the Tokyo window. Way positions
approximate centres using bounding boxes. Display names prefer English.
The file starts with POI1 followed by 128-byte records containing signed
little-endian metre coordinates (two 16-bit values), a 60-byte UTF-8 name
and 64 bytes of keywords. Both fields are NUL terminated and may be shortened.
The app reads at most 256 KiB per search session. Port Azure uses its own
landmarks without a file. Tokyo requires a valid local index.

The host Maps tests cover sorting, result limits, multiple terms, empty
results and malformed records. For QEMU, try **cafe** and select the first
result. Physical SD latency and input remain untested.
