# Maps

Launch with `app maps`. See [controls](../USAGE.md#maps). Maps reads
[CMP1 packs](maps-cmp1.md) from `/sd/maps/packs/` on startup. It tries
Tokyo-origin packs first, then other local packs, then the legacy preview.
Press A in the local view to select an installed city. A pack change resets
the camera and navigation state. Keep search and routing files with the pack that generated them.
See [regional inputs](maps-plateau.md) for local building conversion. The regional atlas is a separate overview.

## Location

Press G in the local Tokyo or installed city view to enable or disable the
Cap LoRa receiver. Reception uses the CardputerOS hardware UART and I/O
expander. The standalone SDK and emulator do not supply a physical fix.
H shows the configured EXT 5V output and receiver status independently.
G toggles the rail on key press, ignoring repeats. Explicit OFF can turn
an already powered rail off. Automatic cleanup only disables power enabled
by this session. The output state is not a voltage measurement.
The radio transmitter is not used. The app keeps fixes in memory only.

A receiver sending NMEA reports can wait for a fix indefinitely. Eight
seconds without reports normally ends reception. This timeout is distinct
from losing a position while reports continue. The app distinguishes
NO FIX, FIX LOST and OUTSIDE. A fresh fix outside the current area can
switch to another compatible pack while following. Panning suspends
following until Enter. A manual selection is also possible with A.
A large HDOP warns of poor geometry. Heading and speed need fresh RMC
reports. Satellite count and HDOP need fresh GGA reports.

## Rendering

The local camera continues through eight atlas levels from 16 to 2,000 m/px.
The renderer converts JPM1 coordinates through the active pack's origin
and longitude scale. It keeps a single regional file in memory and falls
back to the national file if the regional file is unavailable. The M
browser retains its own camera. Switching zoom does not change the pack,
position, destination or bearing. Outside local bounds, zoom stops at
16 m/px. Panning is bounded to 600 km per axis from the pack origin.
The search dialog copies the selected UTF-8 name before freeing POI data.
The HUD reserves the right 112 pixels for a named pin. Route fitting
accounts for the pane, including while the HUD is hidden.

Roads start on GL and 3 toggles the building overlay. The CPU draws the
base map. On hardware, the road and PLATEAU GPU layers use OpenGL.
The app fills LCD rows 12–169. The centre is (160, 91) and the OS bar
owns the locality and scale. View scale codes 1, 2, 4, 8 retain their
whole metres per pixel. Codes -1 and -2 select 0.5 and 0.25 m/px.
Use `cz_map_mpp4` for arithmetic in quarter metres. Both extra levels
use LOD 0, with no change to the on-card format. CMP1 coordinates are
in eighths of a metre, so the shader divides by twice this scale.
The road shader applies a top-down 320 × 158 orthographic matrix to
screen-space quads. Each quad has four floating-point positions and six
indices. The building shader reads the original B3D2 position triples
as unnormalized GL_SHORT values at a six-byte stride. Maps sets the
camera per pass and the origin per building. The vertex shader rotates
and projects the local coordinates, truncating rotation, height and
zoom separately to match the integer grid. Both programs use the same
opaque colour fragment shader. Face indices and shades stay in B3D2.
The application supplies client arrays with `glVertexAttribPointer`,
`glVertexAttrib4Nub` and `glDrawElements`. Compatible kernel GL layers
can batch different building origins in one V3D submission. Road
widths and square caps are expressed in pixels. The kernel GL API handles
vertex storage, clipping, submission and transparent-black composition
through `cz_gl_create_layer` and `cz_gl_present_layer`. The city reader
composites roads and buildings together, then draws labels. SD page caching
and detail selection depend on map content and remain in Maps.
The regional preview can fall back to CPU drawing if its GL layer fails.
Streaming errors are reported rather than drawing unchecked geometry.

## Planning a walk

Use S to find a place, L to inspect [path bends](maps-routing.md) and P
to simulate that path in Tokyo. Sapporo has a separate local walk planner
with a movable start. It leaves the Tokyo receiver and destination intact.

## Unavailable cells

The city renderer checks CRCs before use. It skips unreadable chunks and
marks up to 64 affected cells per frame with No Data. A short SD transfer
invalidates that run, while healthy pages remain pinned. Three failed runs
in a frame, or a view with no readable requested chunks, produce a full
view error. Other stream callers retain strict all-or-nothing preparation.
Blank areas inside a valid pack do not imply damage.

## Saved places

On the nationwide map B opens the shared list in `/sd/maps/japan.fav`.
JPF1 is four magic bytes followed by zero to 24 records of 40 bytes each.
Each record contains latitude and longitude in signed little-endian E7
and a NUL-terminated 32-byte name. The map projects a saved location into
its destination cell before setting the pin. A failed lookup leaves the
previous pin and name intact. Y opens the old LOC1 list for the current
cell. Neither list is part of a ZIP shard or the Japan index.

On the original city maps B (or Y) lists up to 24 named coordinates per city from `/sd/maps/tokyo.fav`
or `/sd/maps/sapporo.fav`. A file starts with TYO1 or SAP1 and holds
36-byte records (little-endian i16 east and north, 32-byte NUL-terminated
name). The app validates the file before editing, writes a sibling temporary
file and renames it. Only explicit saves and removals write to the card.
Keep these private files separate from generated map packs.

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

The repository and standard release contain only code. The following commands use Python 3.9+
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

The legacy Tokyo preview spans 1,400 by 1,060 metres. The converter selects connected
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
leaves the view on No Data if no other pack is available.
All map buffers are released on exit.

The camera applies one fixed-point rotation to street geometry, label
anchors, building bases, the trail, pins and paths. Text stays horizontal.
Course up holds the last moving course while stopped or stale. Pan uses
the inverse rotation. The initial place overview fits the destination and
walk when possible using the detail and overview scales. Routes are recomputed
at each playback update with a fresh fix. These routes are experimental.
Press P to replace the simulated trip with a selected walk.
The [geometry benchmark](maps-qpu.md)
runs independently of the renderer.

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
scalar reference. It runs five NEON scans and five QPU scans at each worker limit (1, 2, 4 and 8). Each scan
must agree with every scalar score to within 0.0001 absolute error.
`score_us` includes backend setup and all scoring work, including QPU
packing, launch, DMA, copies and yields. `launch_us` is the subset spent
in firmware dispatch. Compare the `median_us` values for complete scans.
`load_us`, `query_us` and the final five-result `rank_us` are separate.
If a chip or firmware feature is unavailable, the command stops and
reports the failure. Never compare device timings with QEMU I/O times.

## Geometry benchmark

Run `mapgeom tokyo`, `mapgeom sapporo` or `mapgeom plateau` on a matching
card. The command reads tokyo.bin, jp/sapporo.bin or plateau.bin. It uses
up to 2,048 vertices from road records or building footprints. It checks
NEON then QPU worker limits 1, 2, 4, 8 and 12, five times each. The same
rotated camera is used throughout. Each pass checks both components against
a double-precision reference and verifies every clipping bit. The median
includes preparation, transfers and output validation by the backend.
Loading, reference comparisons, drawing and display transfers are excluded.
The peak worker count is the largest submitted group, not a measurement of
physical occupancy. A smaller reservation may reduce several limits to the
same effective count. QEMU runs the NEON check and reports QPU unavailable.

## Verification

```sh
python3 -B tools/maps/test_pack.py
python3 -B tools/maps/test_tiles.py
python3 -B tools/maps/test_vectors.py
sh tests/host/maps/run.sh build/maps/tokyo.bin build/maps/graph.bin build/maps/places.bin build/maps/vectors.bin
CZ_MAPS_TEST_IMAGE=build/maps/local.img python3 tests/integration/run_all.py \
  -B build/maps --artifacts build/maps/results -k ui.maps
```

The local image test is opt-in. It exercises rotation, the overlay,
place selection, saved places and route simulation. Set CZ_MAPS_JAPAN=1
with a freshly prepared Japan image to include Sapporo route planning. The ordinary UI test uses synthetic data for signal loss,
recovery, zoom, pan and pin placement. An outdoor GNSS fix and Sapporo GPU timings require hardware checks.

## Rendering benchmark

Use the CardputerOS kernel headers, including cz/gl.h with the layer API.
The standalone subset here is for compilation.
Build the kernel with -D CZ_MAP_BENCH -D CZ_V3D_STALL_BENCH -D CZ_CLOCK_BENCH.
Leave Maps closed. Use czterm.py put to copy local tokyo.bin to
/tmp/m-road.bin and plateau.bin to /tmp/m-city.bin. Run benchclock 250,
qclocklog start, then mapbench gl. Inspect qclocklog
dump and restore benchclock dynamic. Each run writes six RGB565 images
to /tmp/map0.565 through /tmp/map5.565. The render counters are summed
in VC4 event order 14–29. No map files are distributed here.

At 250 MHz the original direct build averaged 39.631 ms. These historical offscreen measurements include per-pass mailbox clock reads. See the LCD measurements below for their cost. The dual-backend
build ran GL, direct, direct, GL. Each run draws six sweeps of three
Tokyo route positions (first, quarter, halfway by point index), paired
with and without PLATEAU at 4, 3 and 2 metres per pixel and headings
0, 27 and 54 degrees. Excluding sweep zero gives 60 views per renderer.
The time covers the city layer including CPU features, labels, GPU draws
and keyed composition. It excludes file loading, navigation widgets, LCD
transfer and image checks.

|Mean per view|Direct V3D|OpenGL|
|---|---:|---:|
|Streets without PLATEAU|31.344 ms|31.830 ms|
|Streets with PLATEAU|47.959 ms|48.624 ms|
|Combined|39.651 ms|40.227 ms|
|Fragment QPU cycles|455,261|567,474|
|Valid instruction cycles|148,920|313,117|
|Scoreboard wait cycles|140,149|125,896|
|Instruction cache misses|28.0|120.9|
|L2 misses|14.0|51.3|

All six 320 × 106 GL outputs matched the original direct renderer byte
for byte. This is a comparison of two GPU layers in the Tokyo preview,
not an end-to-end frame rate. Search, projection and routing are unchanged.

## LCD stage timings (2026-12-29)

With the diagnostic flags and RAM files above, run `mapbench gl stages` while Maps is closed and the LCD is on. This runs
the app draw function on a private RGB565 surface, flushes the application
rectangle through the ST7789 driver, waits for DMA completion and restores
the screen. It does not include the system status bar, window manager,
input processing, frame pacing or the panel's physical scanout. A sample
of the private surface is written to /tmp/stage.565. Use czterm.py for
all interaction.

Use `benchclock 250` before each run, check `benchclock status` afterwards
and return to `benchclock dynamic`. Leave qclocklog off for primary timings.
The modes below replace the last argument.

|Mode|Measurement|
|---|---|
|stages|Map, navigation overlay and LCD with stage timers|
|city|Only the 320 × 158 city and its LCD rectangle|
|plain|App draw and LCD totals without internal timing|
|sample|Stage timers plus V3D performance counter sampling|
|still|Repeat one unchanged view with buildings to check LCD suppression|
|copy (historical builds only)|Diagnostic only. Copy each GPU result into a reusable 67,840-byte heap buffer before keyed composition|

For the logging control, bracket sample with qclocklog start and qclocklog
dump. Save unprefixed stage lines as MODE-API-RUN.txt (e.g. stages-gl-1.txt,
logging-gl-1.txt). Run `python3 -B tools/maps/stages.py DIRECTORY` to
create samples.csv and summary.csv. The output unit is microseconds.
Each condition ran native, GL, GL, native on a 62.5 MHz pixel link, using
the six views above, 60 steady views per backend. The main runs checked
clock rates outside the timer. No LCD samples had to be excluded.

|Mean ms per view|Direct|GL|
|---|---:|---:|
|CPU map traversal, projection, culling and base drawing (residual)|1.734|1.735|
|Road batches and vertex preparation|0.429|0.502|
|Building processing and vertex preparation|0.111|0.124|
|Labels and explicit yields|0.116|0.116|
|V3D bin pass to completion|0.198|0.205|
|V3D render pass to completion|0.367|0.408|
|Remaining submission work|0.047|0.522|
|Black-key layer composition|26.032|26.035|
|Navigation and app UI|0.705|0.704|
|LCD difference scan, staging and enqueue|0.774|0.774|
|LCD wait after enqueue|8.799|8.798|
|Total through LCD idle|39.312|39.923|

Driver link busy time (8.82 ms) overlaps the last two rows. The average
transfer was about 34,200 pixels in 2.5 bands. The unchanged view sent zero
pixels and took 0.100 ms for the LCD check. The RAM file read and validation
averaged 0.228 ms once per run, outside the table. The benchmark changes
viewpoints and layer visibility, so a slow walk can transfer fewer pixels.

Plain totals were 39.301/39.924 ms. Counter sampling took 39.365/39.988 ms.
Adding per-pass measured clock queries raised totals to 49.938/50.523 ms.
Do not attribute the roughly 10.5 ms mailbox cost to the GPU.

Each view composites an average of 4.67 full 320 × 106 surfaces from
non-cacheable DMA memory. In copy mode, staging in cached memory took
3.16 ms and the same keyed blit took 2.02 ms. Combined totals including
LCD were 18.464/19.071 ms. The six map-area hashes matched the normal
app draw. This control changes source access locality, not rendering or
transfer size. It does not change production rendering.

### Shared blit and GL update (2026-12-29)

The earlier map GL path converted four distinct corners per quad and reuses the
diagonal. A 1 KiB lookup table preserves the exact byte-to-float division
used for native colors. No new API is required. The companion OS changes
stage a single uncached row for NEON keyed blits, defer eligible clears to
V3D and validate linked attribute locations in one pass.

Using the same six views and LCD protocol on build 33e7902cc3973460,
steady totals were 16.828 ms direct and 16.995 ms GL (60 views each).
Composition took 3.555 ms for both and the LCD took 9.571/9.568 ms.
The GL gap fell from 0.612 to 0.166 ms. All map hashes matched the prior
captures. The former diagnostic copy mode staged an entire frame, whereas
the kernel uses a 640-byte row for normal rendering.

### Continuous LCD benchmark

Use the same hardware setup as the LCD stage test. Run the following
with Maps closed.

- `mapbench gl serial` waits for the LCD after each frame.
- `mapbench gl stream` starts drawing again as soon as flush returns.
  ST7789 snapshots changed pixels and can prepare the next transfer in
  its spare slot. The last transfer is drained before stopping the timer.

Both modes print six warm-up stage records with map hashes, then one
burst record for 30 timed frames. Divide total by frames for microseconds
per frame. Draw, flush (including any backpressure), explicit wait and
final drain are in microseconds. Busy overlaps these intervals. Keep
runs with 30 flushes, no errors or skips, and equal transfer counts
between modes. No hashing or console I/O occurs in the timed interval.

At 250 MHz V3D and 62.5 MHz SPI, four bursts per condition averaged
10.303/10.311 ms per frame (native/GL) on the original asynchronous
driver and 9.808/9.876 ms on the two-slot driver. Serial controls were
16.773/16.941 and 16.769/16.938 ms respectively. These are throughput
figures. Normal navigation remains event-driven.

### GL-only rendering

In the earlier GL renderer the 512-segment road queue added 6 KiB of static storage on AArch64.
Its limit matched the interleaved VBO. Painter-order boundaries, tile I/O
and the CPU fallback are preserved. In the Tokyo six-view test, increasing
the queue from 256 to 512 reduced mean layer submissions from 4.67 to 3
and keyed composition from 3.555 to 2.284 ms. With the accompanying GL
replay change, the steady draw averaged 5.970 ms and the streamed interval
9.704 ms. The latter includes the drain after 30 frames. The stage summary
tool ignores serial and stream files because their six stage rows are
warm-up only.
