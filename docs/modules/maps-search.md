# Nationwide offline search

The optional search.idx lets Maps find destinations outside the visible area. Nearby search works without it.

## Build and install

Use Python 3.9+ and a local directory containing walk3.idx and its uNNN.bin shards, or walk2.idx and its vNNN.bin shards. The builder uses SQLite temporary disk space to sort records.

    python3 tools/maps/search_index.py --walk build/walk --out build/search
    python3 tools/maps/search_index.py --walk build/walk --stations --out build/stations

Choose one output. Close Maps, copy search.idx and search-license.txt to /sd/maps/japan/ alongside the matching walk index, then reopen Maps. Regenerate the search file after updating walking data. Keep licences for any extra input alongside it.

One nationwide JWA3 sample (60,812 cells) produced 2,453,601 index entries in 112,394,240 bytes. Restricting walking POIs to the station category produced 28,784 entries in 983,040 bytes. Entries include aliases.

## Addresses and aliases

Walking POIs supply labels and non-ASCII alternate tokens. Address coverage and readings depend on source data. Add public address points or alternate names with repeatable --extra arguments. An extras-only index works without walking data.

    python3 tools/maps/search_index.py --walk build/walk --extra local.csv --extra points.osm --out build/search

CSV files use UTF-8, a header row with name,lat,lon,address,aliases, decimal degrees and | between aliases. Use a blank name to display the address. Supply explicit readings and English names as needed. OSM XML input uses nodes, including name, Japanese and English variants, alternate names and addr:full or address components. It does not estimate building entrances from polygons. Imported point coverage is not equivalent to a national address registry.

## Query behaviour

Enter a prefix. Spaces and middle dots are ignored. Fullwidth ASCII, ASCII case, ō and ū, hiragana and ordinary katakana are folded. For example, １丁目９番１号 matches 1-9-1. Station suffixes 駅, えき and Station prioritize station-category entries matching the base name exactly. The remaining matches follow key order, independent of the map centre. The menu shows approximate coordinates for up to 24 distinct positions. Refine ambiguous names using more characters or a station suffix. Kanji readings are not inferred. Labels and keys are limited to 95 UTF-8 bytes.

## Format and checks

JSI1 uses 4096-byte little-endian pages. The final four bytes of each page hold CRC32 of the preceding bytes including zero padding. The header contains magic, page size, body page count, entry count, eight-byte walking dataset tag and walking version (zero for extras-only). Each body page holds its zero-based ordinal and entry count followed by records. Each record contains latitude and longitude in signed E7, one byte each for key length, label length and kind, then UTF-8 key and label bytes. Records sort by key bytes. The reader verifies the walking tag and binary-searches the last key per page, then scans forward using a single page buffer. Only accessed pages are verified.

Run the host tests with optional nationwide index arguments.

    sh tests/host/maps/search_run.sh
    sh tests/host/maps/search_run.sh build/search/search.idx build/walk/walk3.idx
