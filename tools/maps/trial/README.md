# Tokyo SD trial converter

Private, local PC experiment. Keep XML, meshes, trial seeds and generated
files under ignored build directories. No networking runs on the device.
Street data © [OpenStreetMap contributors](https://www.openstreetmap.org/copyright)
(ODbL). Building geometry adapted from [Project PLATEAU](https://docs.plateauview.mlit.go.jp/datasets/3d-tiles/),
MLIT, Chiyoda City 2025 LOD2. No data is included here.

## Inputs and reproduction

Python 3.9+ standard library. From this repository root, set BASE to the
local OSM cache directory, SEED to the first SD experiment's private directory
and DEST to a separate scratch directory. One example with the matching local
CardputerOS worktree follows.

```sh
ROOT=../cardputerOS/build
LAB=$ROOT/webgl-main/build/g6
python3 -B tools/maps/trial/pack_tokyo.py --base "$ROOT/maps" \
  --seed "$LAB/testsd/sd" --out "$LAB/tokyo/sd"
python3 -B tools/maps/trial/audit.py "$LAB/tokyo/sd"
```

* BASE must contain the pinned local tokyo.osm and trip.bin from
  [the preview converter](../fetch.py). The extra XML files are
  tokyo-east/139.773.osm and tokyo-east/139.786.osm. The optional
  `--fetch` downloads only missing eastern extracts, normalizes the
  server-specific generator header, checks SHA-256 and caches them.
  The live service changes. For a new snapshot inspect the data and
  deliberately update the pinned hashes. Do not use this trial fetcher
  to mirror a region or repeatedly request changed inputs.
* SEED must contain map.idx and d0000.bin with the four indexed B3D2
  meshes from the first Tokyo trial. This is a private fixture, **not**
  the box data from plateau.py. The fixture hashes pin the exact input.
  This experiment does not implement general CityGML/Draco ingestion.
* DEST will contain map.idx, bounds.bin, d0000.bin, trip.bin. The flat
  index only holds the 32-byte leaf entries in [pack layout](../../../docs/modules/maps-pack.md)
  order. It does not have a MIX2 header. bounds.bin holds one signed
  little-endian (east, north, radius) metre triple per entry, relative
  to Tokyo Station. Only mesh records use bounds. Rebuild the trial
  firmware manifest after any byte changes.

## Coverage and trade-offs

Requested rectangle relative to 139.764 E, 35.6812 N is E −700..3100 m,
N −530..530 m. Tiles include the outer 256 m cells, which may only have
partial source data near the edge. Zone IX uses integer eighths of a metre,
east before north. The origin is (−50206, −282936). Overlaps use the last
copy of each node or way ID. The independent extracts are not a single
timestamp. This trial represents simple eligible surface ways and omits
multipolygon relations, complete road continuity flags, arbitrary text,
search and graph layers. One open or oversized area is excluded. Three
station-area labels are shared at LOD 255.

| LOD | m/px | OSM details | PLATEAU details |
|---|---:|---|---|
| 0 | 1 | 0.25 m tolerance, all eligible styles | Four simplified seed meshes |
| 1 | 2 | 0.5 m tolerance, omit footprints below 20 m² | Largest connected body |
| 2 | 4 | 1 m tolerance, omit footprints below 160 m² | Extruded convex hull |
| 3 | 8 | 2 m tolerance, omit minor roads and footprints below 1600 m² | Extruded convex hull |

Simplification is a preview, with no shared-edge topology guarantee. The
hull can cover a courtyard or adjacent road. Retain the detailed source.
The prototype duplicates the coarse meshes at LOD 2 and 3 to keep the
same lookup logic. No generated artifact is meant for redistribution.

Pinned conversion yields 338 chunks in 1,114,112 payload bytes including
final padding. OSM alone is 417,512 bytes at LOD 0 and 55,472 at LOD 3.
audit.py verifies CRC, directory order, lengths, record bounds, vertex
references and presence of all LODs before trial use. This is a PC data
check, not a replacement for defensive parsing on the device.

