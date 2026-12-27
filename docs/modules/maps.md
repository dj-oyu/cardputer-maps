# Maps

Launch with `app maps`. See [controls](../USAGE.md#maps). The receiver is always
simulated. The CPU draws the base map. On hardware the PLATEAU layer tries TinyGL
with orthographic quads, byte colours and a black transparency key. This
path uses opaque roofs and painter order. CPU mode uses translucent roofs
and outlines. Submission failure redraws the whole layer on the CPU.
The hardware path still needs visual and timing checks. There is no UART, radio, internet access or
real location logging in the app.

## Regional preview

Run `python3 -B tools/maps/fetch.py --japan` locally to include the
[Japan atlas](maps-regions.md), eight regions and the Sapporo station
street view. Add `--offline` for cached inputs. In CardputerOS, add
`--image` to generate the QEMU card. The independent source tree only
builds the module and data. Image assembly requires the OS build tree.
Copy generated `build/maps/jp/*.bin` to `/sd/maps/jp/` alongside the Tokyo
files listed below. Never put the source XML or downloads on the card.
Use `CZ_MAPS_JAPAN=1` with the local image test to check regional navigation.

## Private Tokyo test image

The repository and standard release contain only code and the original
[Port Azure map](maps-basemap.md). The following commands use Python 3.9+
and the usual build tools from the repository root. Run the first two on
a development machine. The image step replaces the disposable local.img.

```sh
python3 tools/build.py -B build/maps -j4 --strict
python3 tools/maps/fetch.py --image
```

Without `--image` the script only prepares local data. `--offline` reuses
cached inputs. `--osm-only` omits buildings from PLATEAU. A missing PLATEAU
file leaves the OSM map usable. For a private SD, copy the following files
from `build/maps/` into the card's `maps/` directory as a matching set.

| Files | Purpose |
|---|---|
| `tiles.bin`, `trip.bin` | [Indexed streets](maps-tiles.md) and the simulated track |
| `tokyo.bin` | Full street layer and track for fallback |
| `places.bin` | [Offline facility search](maps-places.md) |
| `vectors.bin` | [Concept vectors](maps-vectors.md) matched to the exact places file |
| `graph.bin` | [On-device shortest walking paths](maps-routing.md) |
| `plateau.bin` | Optional building boxes |

No map import happens in a normal build. Keep source
extracts, converted files, screenshots and local images under ignored
`build/`. Do not bundle them in releases or commit them.

* Map data © [OpenStreetMap contributors](https://www.openstreetmap.org/copyright),
  ODbL. One small XML extract from the map API is cached on first use.
  Server metadata can vary. The script checks the snapshot or the converted
  geometry against pinned SHA-256 values. If both changed, inspect the local
  XML and use `--osm-sha256` with the reviewed hash. A changed street graph
  or missing landmarks may require updating the converter.
* Building bounds and heights adapted from [Project PLATEAU](https://docs.plateauview.mlit.go.jp/datasets/3d-tiles/),
  Chiyoda 2025 LOD1, local authority data via MLIT
  ([terms](https://www.mlit.go.jp/plateau/faq/)). The converter checks each
  downloaded tile against its SHA-256. It reads batch metadata, approximating
  buildings with axis-aligned boxes. Roof shapes and the compressed triangle
  mesh are omitted. Boxes can overlap roads. The layer covers part of the map.

## Data flow

The local map spans 1,400 by 1,060 metres. The converter selects connected
surface footways from Marunouchi Central Exit towards Kokyo Gaien, simplifies
the path and exports it with the street geometry. This is a test route.
The [replay](maps-replay.md) emits one pair of [NMEA sentences](maps-nmea.md)
per simulated second. The controller advances every intermediate sample
even at 32x. Pausing, opening help or reaching the end stops periodic ticks.
The pin and trail last for the session. No fixes are interpolated over gaps.

Each unindexed street, trip or building record in little-endian order has a byte kind, a byte parameter and a 16-bit
point count followed by signed 16-bit east/north metre pairs. Kinds 1–3 are
parks, water and buildings, 4–6 rails and two road widths, 7 the walk, 8 a
label ID and 10 a building box with height in metres. Files are limited to
192 KiB each and records to 128 points. A missing or rejected street layer
selects the fictional fallback when neither Tokyo format loads at launch.
All map buffers are released on exit.

The camera applies one fixed-point rotation to street geometry, label
anchors, building bases, the trail, pins and paths. Text stays horizontal.
Course up holds the last moving course while stopped or stale. Pan uses
the inverse rotation. The initial place overview fits the destination and
walk when possible within the four available scales. Routes are recomputed
at each playback update with a fresh fix. These routes are experimental.
The simulated walk does not reroute to a selected destination.

## Vector search and benchmark

The PC generates the place vectors from the same POI records it writes to
the SD card. Regenerate the pair together with `python3 tools/maps/fetch.py
--offline` when upgrading a cached map. The checksum and row count must
match. Default NEON mode falls back to text if the pair is missing or
invalid. Explicit QPU mode reports errors. Unrecognized queries and empty
input bypass scoring. The default town uses its text index.

Each recognized query combines known words in a 64-dimensional concept
space. [CPU search](maps-neon.md) accepts kana transcripts as UTF-8 text.
The app does not capture speech or supply an input method. Literal hits
rank first. Additional hits require cosine similarity of at least 0.30.
Scores are rounded to percent bands, with straight-line distance breaking
ties. The screen uses the latest fix and the console uses the map origin.

Run on a private Tokyo SD card after stopping other V3D jobs. First check
`qpulab vpmcopy` on the target. The [QPU runner](maps-qpu.md) needs the
firmware to support standalone QPU dispatch.

```sh
mapvec neon こーひーでひとやすみ
mapvec qpu coffee
mapvec bench coffee
mapvec bench snack
```

The benchmark loads both files once, constructs one query and computes a
scalar reference. It runs five NEON scans then five QPU scans. Each scan
must agree with every scalar score to within 0.0001 absolute error.
`score_us` includes backend setup and all scoring work, including QPU
packing, launch, DMA, copies and yields. `launch_us` is the subset spent
in firmware dispatch. Compare the `median_us` values for complete scans.
`load_us`, `query_us` and the final five-result `rank_us` are separate.
If a chip or firmware feature is unavailable, the command stops and
reports the failure. Never compare device timings with QEMU I/O times.

## Verification

```sh
python3 -B tools/maps/test_tiles.py
python3 -B tools/maps/test_vectors.py
sh tests/host/maps/run.sh build/maps/tokyo.bin build/maps/graph.bin build/maps/places.bin build/maps/vectors.bin
CZ_MAPS_TEST_IMAGE=build/maps/local.img python3 tests/integration/run_all.py \
  -B build/maps --artifacts build/maps/results -k ui.maps
```

The local image test is opt-in. It exercises rotation, the overlay,
place selection and route toggling. The ordinary UI test uses synthetic data for signal loss,
recovery, zoom, pan and pin placement. Hardware, GNSS input and GPU timings
remain untested.
