# CMP1 city map packs

See the [accepted storage contract](maps-format.md) for versioning and migration.

The streaming city reader accepts CMP1 v1 and v2 detail packs.
The examples below default to v1 for older devices. Add `--format 2` to
`region.py` or `pack.py build` to bind search and routing files by size
and CRC. Use a new revision when changing format under an existing ID.
V2 does not borrow sidecars from the Tokyo preview directory.
Keep the existing [regional atlas](maps-regions.md) separate. A city directory
contains no executable code or firmware-specific manifest. The PC prepares
all data locally. Replacing a pack does not require a firmware build.

## Generate an area from local sources

Use Python 3.10+ from the Maps checkout. Start with a neighbourhood-sized
OSM XML extract (`.osm`, not a PBF file). Keep the OpenStreetMap contributor
credit and ODbL information. Add local [PLATEAU inputs](maps-plateau.md)
when available. Keep both source and generated map data in ignored local
directories. The pack generator never downloads data.

```sh
python3 -B tools/maps/region.py build/maps/tokyo.osm build/tokyo-local \
    --id tokyo-local --origin 35.6812 139.764 --plateau build/maps/plateau
python3 -B tools/maps/region.py build/maps/jp/sapporo.osm build/sapporo \
    --id sapporo --origin 43.0686 141.3509 --plateau build/maps/plateau-sapporo
python3 -B tools/maps/pack.py check build/sapporo
python3 -B tools/maps/pack.py install build/sapporo "$SD"
```

For another area, supply its latitude and longitude in decimal degrees.
`--bounds WEST SOUTH EAST NORTH` sets the coverage in metres relative to
that origin (default −700 −530 700 530). Choose coverage inside the source
extract. `--plateau` accepts multiple occurrences and can be omitted for
2D packs. The output must be a new directory. For an update, use the same
pack ID and a higher `--revision`. The examples use zone 0 and do not
include a simulated trip. The earlier Tokyo snapshot uses zone 9.

The converter selects supported OSM ways and cuts them into 256 m cells.
It omits incomplete ways, open area boundaries and fill rings above 300
vertices. It reports these omissions. Complex relations and polygon holes
are outside this profile. At least one drawable feature must remain at
each of four zoom levels. The graph uses the largest connected component
of supported pedestrian ways. A graph or places sidecar is omitted when
the extract has no matching records. Current limits are 2048 places,
8192 graph vertices, 65535 arcs and 65535 chunks per pack. Split dense
areas into smaller packs. Input extraction is the caller's responsibility.

The 0.25 and 0.5 m/px views reuse the 1 m/px data. The converter budgets
for a 320 × 158 viewport, including rotation and an eight-pixel margin.
The 1 and 2 m/px levels share original quantized B3D2 meshes and the two far
zooms share footprint proxies. Identical records share storage. The PC
counts a conservative upper bound on 4 KiB pages needed at each zoom,
using the display diagonal and grouping possible centres into 256 m cells.
The device normally has 64 slots and can grow to 256. Above 256, generation
stops before publishing files. Reduce coverage or set `--max-buildings N`
to retain only the N buildings closest to the origin. This estimate
assumes camera centres inside the pack's coverage and can overestimate
the visible set.

## Wrap an existing Tokyo trial and manage packs

Run from the Maps checkout with Python 3.10+ and a local
[Tokyo snapshot](../../tools/maps/trial/README.md) in `$INPUT`.
Either the original or the spatially repacked set works. Keep source
snapshots and generated files under ignored build directories.
`$SD` is a mounted card root or an empty staging directory that already
exists. Close Maps before changing files and reopen it after installation.
Only access a physical Cardputer through the OS project's czterm.py.
The commands below operate on local directories and do not connect to it.

```sh
python3 -B tools/maps/pack.py build "$INPUT" build/tokyo-1 --id tokyo
python3 -B tools/maps/pack.py check build/tokyo-1
python3 -B tools/maps/pack.py install build/tokyo-1 "$SD"
python3 -B tools/maps/pack.py list "$SD"
```

For an update, build into a new directory with the same ID and a larger
revision. The optional extras directory is the Tokyo preview output from
[local preparation](maps.md). Each installation replaces the complete pack,
so include desired extras on every update.

```sh
python3 -B tools/maps/pack.py build "$INPUT" build/tokyo-2 --id tokyo --revision 2 --extras build/maps
python3 -B tools/maps/pack.py install build/tokyo-2 "$SD"
```

To remove only this pack, run
`python3 -B tools/maps/pack.py remove "$SD" tokyo`. Saves, the regional atlas
and other packs stay outside its directory. Install verifies a staged copy,
then renames the old directory to `.prev-<id>` before publishing the new
one. A failed final rename restores the previous directory. FAT renames
are not a power-loss transaction. With a previous directory present, run
`python3 -B tools/maps/pack.py recover "$SD" tokyo`. This verifies both copies,
keeps a compatible newer revision, or restores the verified previous copy.
A corrupt replacement is retained as `.bad-tokyo`. Inspect leftover
`.cmp-*` directories separately. Damaged packs and directories with
unmanaged files require manual inspection before replacement or removal.

## Directory and metadata

An installation holds up to 32 directories in `/sd/maps/packs/`. The
directory name is the pack ID, one to fifteen lowercase ASCII letters,
digits, underscores or hyphens, excluding reserved DOS names. FAT may
return uppercase names. Do not reuse an ID for a different region.
Every directory contains `pack.bin`, `map.idx`, `bounds.bin` and
`d0000.bin`. The zone 9 Tokyo tooling also includes `trip.bin`. Filenames and
record sizes are fixed in this version.

All integers are little endian. CRC denotes CRC-32/ISO-HDLC, as in
Python zlib.crc32, covering the entire named file including padding.
Checksums detect corruption and are not proof of origin. Use trusted inputs.
The PC checks the whole payload. The device verifies index and bounds on
mount and individual chunks on demand, avoiding a sequential boot-time read.

`pack.bin` has exactly 96 bytes.

| Byte | Type | Value |
|---:|---|---|
| 0 | char[4] | CMP1 |
| 4, 6 | u16 each | version 1, header size 96 |
| 8 | u32 | index records, 1 to 65535 |
| 12 | u32 | d0000.bin bytes, nonzero multiple of 4096 up to 512 MiB |
| 16, 20, 24 | u32 each | map.idx, bounds.bin and d0000.bin CRCs |
| 28, 32 | u32 each | trip.bin CRC and length, both zero if absent |
| 36, 40 | i32 each | projected east and north origin in eighths of a metre, absolute value at most 100000000 |
| 44, 48 | i32 each | latitude and longitude of origin in 1e-7 degrees, within ±85 and ±180 degrees |
| 52, 56, 60, 64 | i32 each | west, south, east, north inclusive metres relative to origin, within ±20000, positive width and height |
| 68 | u32 | nonzero revision |
| 72 | char[16] | lowercase pack ID padded with NULs |
| 88 | u32 | projection, 0 or 9 |
| 92 | u32 | CRC over bytes 0 through 91 |

Use `--origin LAT_E7 LON_E7 --bounds W S E N --zone 0 --grid SDX SDY`
to wrap compatible non-Tokyo data. These fields describe existing
coordinates. Changing metadata cannot reproject a dataset.

* Zone 0 uses local equirectangular coordinates. East is the shortest signed
  longitude difference in degrees times 111320 times the cosine of the origin
  latitude. North is the latitude difference in degrees times 110940. The
  grid defaults to (0,0).
* Zone 9 uses the Japan Plane Rectangular Zone IX series in
  `trial/pack_tokyo.py`, storing east first. The grid is the rounded
  projection of the geographic origin. Tokyo defaults to (356812000,
  1397640000), grid (−50206, −282936), bounds (−700, −530, 3100, 530).
  Map geometry and GNSS share this grid.

## Payload

`map.idx` is a flat array of 32-byte entries. Each entry uses Python
struct layout `<iiBBBBHHHHIII`. In order these are east and north
4096 m block numbers, layer, LOD, Morton leaf, zero, ordinal, zero, part
(zero), number of chunks at this key, byte offset, byte length and CRC
of this exact span in d0000.bin. Entries sort by the first seven fields.
Leaf bits alternate east then north, low bit first, selecting a 256 m
cell from the block. LOD 0, 1, 2, 3 correspond to 1, 2, 4, 8 m/px.
Labels use LOD 255 at all scales. Include geometry for each of the four
levels. Buildings are optional and have the same ID set at each level.

`bounds.bin` has one signed 16-bit east, north and radius triple per
index entry. Non-building entries use zeroes. For a building use its
centre relative to the grid in metres, rounded down, and a positive
conservative radius including projected height.

The renderer orders visible buildings by descending signed view depth.
Four stable radix passes retain index order for ties. Two u16 lists fit
in the existing four bytes of scratch space per entry. The histogram
uses 512 bytes on the stack.

For each mounted index entry the reader may retain the last successful
CRC and record validation as a 64-bit revision, alongside its draw mask.
Each completed page load receives a monotonically increasing revision.
The maximum across a fixed chunk changes on any reload, even if only the
oldest page was replaced. All pages must be pinned for the current frame.
The same rule protects copies assembled from noncontiguous pages.
Failed reads and speculative pages cannot satisfy a lookup. Closing the
pack drops its validation table. If the optional eight bytes per entry
cannot be allocated, the reader validates every selected chunk each frame.
These are RAM-only changes and require no pack conversion.

Payload offsets are multiples of eight. Chunks are at most 32768 bytes
and do not overlap, except identical B3D2 chunks can share an entire span
and identical bounds across LODs. Each starts with a four-byte magic,
a nonzero u16 record count and a zero u16. Pad records to four bytes.

| Layer | Magic | Record, in Python struct notation |
|---|---|---|
| 1 | GEO2 | `<QHBbBBBB` way ID, segment, style 1–6, level, primitive (1 line or 2 fill), bridge flag, vertex count up to 128, triangle count. Then cell-local `<HH` east/north pairs in eighths of a metre and three u8 indices per triangle. |
| 2 | LBL2 | `<QHHBBBB` ID, local east and north, priority, class, byte length, zero. Then 1–96 bytes of UTF-8. |
| 7 | B3D2 | One building per chunk. `<QiiHH` ID, absolute centre east and north in eighths of a metre, vertex count up to 2048 and triangle count. Vertices are relative `<hhh` east, north and height in eighths of a metre. Each face is `<HHHBB` containing three indices, a shade and zero. |

Way IDs have top two bits 01 and building IDs 11. Each vertex index is
zero based. Use the [host tests](../../tools/maps/test_pack.py) for a
synthetic example and `python3 -B tools/maps/test_pack.py` to run them.

## Optional sidecars

For POI1, a tab in the 64-byte keyword field introduces an optional
UTF-8 address (up to 31 bytes, no embedded whitespace controls).
Older records with normalized whitespace have no address. The field
remains NUL-terminated. Rebuild VEC1 when the POI bytes change.

The simulation uses the existing single kind-7 route in `trip.bin`, a
`<BBH` header with zero parameter and 2–128 points followed by `<hh`
east/north metre pairs within ±2048. Total Manhattan length must be
1–2000 m. The Tokyo packer copies it unchanged. Other origins omit it.

`--extras DIR` accepts existing pack-local `places.bin` (POI1), matching
`vectors.bin` (VEC1) and `graph.bin` (WRK1). Each file is optional,
but vectors require matching places. These have their own format checks
and are outside the header CRCs. Use only files projected onto this pack's grid and inside its bounds. See [Maps](maps.md) for the separate search,
routing and map source requirements. Keep attribution and licence
information with local source snapshots. No third-party data is bundled.

### Local pack validation (2026-12-29)

The two station-area samples cover 1,400 × 1,060 m each. Sizes count the
installed files, excluding filesystem allocation overhead and source data.

| Pack | PLATEAU buildings | POIs | Walk nodes | Chunks | Bytes |
|---|---:|---:|---:|---:|---:|
| tokyo-local (rev 2) | 626 | 1,238 | 1,595 | 2,663 | 1,284,470 |
| sapporo (rev 1) | 1,199 | 1,152 | 2,032 | 4,967 | 1,916,134 |

These are local extracts of © OpenStreetMap contributors and MLIT PLATEAU
(Chiyoda and Chuo for Tokyo, Chuo, Kita and Higashi for Sapporo).
Both packs were read back from the device and checked byte for byte.
On the device, A switches between the packs and 3 toggles the building
overlay. Labels that do not fit remain available in search.
