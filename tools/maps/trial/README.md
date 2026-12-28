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

## Dense station trial

The initial north-up 2 m/px SIM map covers 640 by 212 m at E163 N48.
Pack every PLATEAU LOD1 model whose ENU bounding box intersects E[-260,550],
N[-270,235] metres around the station origin. This adds a margin for the
oblique projection. The 2025 leaf tiles are Chiyoda data10 and data11
(see ../plateau.py for the base URL) and Chuo
[data25](https://assets.cms.plateau.reearth.io/assets/cf/ccca91-acfc-4e01-b114-a56f63c2cd6b/13102_chuo-ku_pref_2025_citygml_1_op_bldg_3dtiles_13102_chuo-ku_lod1/data/data25.b3dm).
Do not count parent proxies twice. The full-coverage claim is limited to
the initial viewport and the published models. Wide views and pans can
extend outside the packed window.

STATION holds data{10,11,25}.b3dm and their predecoded .b3dm.json files.
Use a trusted local Draco decoder separately for each tile's single glTF
primitive. JSON fields are center (CESIUM_RTC.center), xyz (flat POSITION),
id (flat _BATCHID) and faces (triplets of indices). Keep all data local.
The converter verifies b3dm digests, batch coverage and override identities.

```sh
STATION="$LAB/full/src"
DEST="$LAB/full/sd"
python3 -B tools/maps/trial/pack_tokyo.py --base "$ROOT/maps" --seed "$LAB/testsd/sd" --station "$STATION" --out "$DEST"
python3 -B tools/maps/trial/audit.py "$DEST"
python3 -B tools/maps/trial/check_view.py "$DEST"
python3 -B tools/maps/trial/manifest.py "$DEST" --station > "$LAB/full/tokyo_manifest.h"
```

Use /sd/tokfull/ for this manifest. Keep the original /sd/toklod/ intact.
The four LOD2 overrides replace corresponding GML IDs; the other 176 models
use ground-relative LOD1 triangles at near scales and footprint proxies at
far scales. Depth ordering uses building centres, so intersecting structures
can still occlude incorrectly. tokkey s reports selected buildings and
those with at least one submitted triangle before rasterization/occlusion.

Hardware 4026b8b2900141bd: 105 candidates, 83 intersecting, 83 submitted,
1,988 triangles at startup. The 96-view mode 6 fast trial averaged 9.786 ms
per view over three passes with no transfer errors. The previous 4-model pack
took 8.808 ms. The final 16 station zoom/rotation views averaged 6.148 ms
of preparation vs 0.997 ms previously. The page cache is still 256 KiB.
