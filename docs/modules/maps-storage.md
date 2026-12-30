# SD storage for offline Maps (design study, not a shipped ABI)

Start here for a PC-built regional or national set. The existing app still
reads [the preview](maps-regions.md) and [CZT1](maps-tiles.md). No change to
installed cards is required. Keep conversions local and preserve the old files
as independent reference inputs during development.

| Contract | Responsibility |
|---|---|
| [Physical storage](maps-pack.md) | Catalogue, random access, alignment, lifetime and recovery |
| [Geometry](maps-geometry.md) | Features, rings, clipping, labels, identity and draw order |
| [Search and routing](maps-indexes.md) | POI text, shared vectors, graph and neighbour resolution |

## Coordinate and identity contract

The build uses one source snapshot and a pinned converter configuration for
all regions. Record source timestamps, checksums, attribution, licence, schema,
normalizer, projection parameters and the version of the walk profile. Never
fetch or convert on the device. An optional PLATEAU overlay has its own source
manifest and must name the compatible base generation. Do not derive OSM IDs
from a label, a spatial match or a row number.

Use a documented Japan Plane Rectangular zone per chart. The provisional
JGD2011 horizontal coordinates carry forward to JGD2024 according to
[GSI](https://www.gsi.go.jp/sokuchikijun/datum-main). Explicitly store east
then north (Y then X in Japanese survey notation). Keep the height datum
separate. Derive ground-relative heights from the same source and epoch.
Round projected coordinates once to nearest 1/8 m, ties to even. That is a
storage resolution, not a GNSS accuracy claim. Use signed floor division.

| East in eighths of a metre | 4096 m block | Leaf within block | Local coordinate |
|---:|---:|---:|---:|
| -32769 | -2 | 15 | 2047 |
| -1 | -1 | 15 | 2047 |
| 0 | 0 | 0 | 0 |
| 2048 | 0 | 1 | 0 |
| 32768 | 1 | 0 | 0 |

Point ownership is half open. A clipped edge may end at 2048. For a zone
crossing, freeze seam intersection points in geographic coordinates before
projecting into each adjacent chart. Both sides use the same portal identities.
Maintain an explicit coverage polygon and a deterministic boundary owner.
Draw in one active zone using the PC-generated 2048 m geometry and label
halo. The halo does not duplicate the ownership of POIs or graph vertices.
Only transform external controls, such as route points and saved places,
into the active frame on the device. Reject an unresolvable join. Do not
directly subtract eastings from different zones.
An overview cursor never changes the live GNSS origin.

## Workload and budgets

The 320 by 106 map view uses **1, 2, 4 and 8 m/px**. Use the camera's
168 by 61 half extent for ordinary stroke queries. At 8 m/px an unrotated
query spans 2688 by 976 m including margins, at most 12 by 5 leaves. A
rotated AABB can be larger. Compute its extent first and reject leaves
outside the rotated footprint. Tall overlays need their projected overhang
or a separate conservative visibility bound. At broader scales keep the
existing small regional overviews separate from detailed street queries.

Do not pin all visible payloads. Batch adjacent SD runs into a bounded
staging pool. Give demand reads priority over speculative work. When the
camera changes, discard obsolete requests, not buffers already borrowed
by DMA or a draw. Keep the GL context lease out of file I/O and yields.
Only recycle the final consumer's storage after completion. Track UI,
worker stacks and GPU allocations outside the map cache accounting and
respect the kernel's existing limits. Stop speculative reads when idle.

### Local reference numbers

These are logical bytes for existing files, not v2 sizes or SD timings.

* Tokyo streets have 717 entries and 26,452 payload bytes. The 5,744-byte
  header and index leave a 112-byte offset into a 512-byte sector. A cold
  north-up 1 m/px view centred at the origin selects 4,812 bytes across six
  pages (22,356 bytes). The existing eight-page cache holds this entire
  payload. Test both the resident shortcut and maps larger than the cache.
* A 21 by 17 grid of cold views spaced 50 m apart, centred at the origin,
  averaged 23,431 payload bytes. Stable sorting by first occupied cell before
  kind reduced this to 16,937 in a layout-only simulation. It does not model
  index reads, alignment or draw-order restoration.
* Tokyo's 1,238 facilities have 158 distinct FP32 vectors. Including aliases
  there are 188. Keeping fixed 48-byte aliases, the estimate is 68,970 versus 428,512
  bytes, before v2 framing. Sapporo has 151 distinct vectors including aliases,
  59,322 versus 405,984 bytes by the same estimate. Preserve bitwise input
  vectors and compare ranked IDs and ties, including kana-only queries.

The [variable alias proposal](maps-indexes.md) reduces these estimates to
55,361 and 45,713 bytes, counting row references inside POI2 exactly once.
In contrast, local triangulation and source IDs increase the Tokyo geometry
estimate from 26,368 to 42,244 bytes even before clipping and LODs. Report
bytes by layer and avoid claiming a net reduction until a full pack is built.

## Acceptance sequence

1. Emit independent old and new files from the same local snapshot. Produce
   a manifest with per-layer byte counts (including alignment and duplicated
   fragments), unique source and synthetic IDs, outliers and rejected features.
   No release pipeline or automatic conversion.
2. Run host fixtures covering negative indices, four-way corners, rings with
   holes, a bridge crossing a path, exact shared nodes, duplicate POIs, broken
   neighbour references, missing optional layers, stale pairings, truncated
   chunks and interrupted catalogue switches. Decode both sides of every seam.
3. Replay Tokyo stationary, a walking trace across leaves, fast pan, rotation,
   zoom oscillation, then Kanto to Hokkaido and back with Tokyo GNSS running.
   Validate labels, route continuity and lookup results in QEMU. For changed
   LOD compare geometry within a declared pixel tolerance. Exact match is
   required where the inputs and rasterization have not changed.
4. On SD hardware repeat cold and warm runs on contiguous and fragmented
   cards. Collect requested vs transferred sectors, seek count, read size
   histogram, cache hits, stale reads, peak pinned bytes, CPU decode,
   projection, GL submission, GPU wait, LCD drain and input-to-display p50,
   p95 and worst case. Compare 4/8/16/32 KiB reads and prefetch off/on.
   The resident GL benchmark bypasses this I/O path. Do not extrapolate QEMU
   timing or a city-centre bytes/km² estimate to Japan.

## Tokyo SD trial (2026-12-29)

This is a measurement of a private prototype, not a release reader. A local
OSM XML extract around Tokyo Station and four simplified PLATEAU Chiyoda
2025 LOD2 models were converted on the PC. Attribution: © OpenStreetMap
contributors, ODbL, and Project PLATEAU, MLIT. No map bytes are tracked.

The trial at `/sd/mt29` uses six files. One selector and catalogue reference
a two-page index with 42 chunks and a 124 KiB data part. A legacy trip and
a 252-byte auxiliary bounds array complete the set (137,008 logical bytes
including all headers). All files were verified by reading them back. A
single scale-independent GEO2 stream uses Zone IX and 1/8 m coordinates.
The converter handles simple ways, clips triangles and lines, skips one
unsupported outline and omits multipolygon processing, stroke continuity
flags and the full label database. Three test labels exercise LBL2.
Neither routing nor search is part of this trial.

Layer 7 uses one experimental B3D2 record per building chunk. Its 8-byte
header has the magic, u16 count 1 and u16 zero. The record contains u64 ID,
i32 east and north anchor in eighths of a metre, u16 vertex and triangle
counts, then i16 local xyz triples and (3 × u16 index, u8 shade, u8 zero)
faces. Round records to 4 bytes. Height is relative to the local ground.
The app uses CPU projection and GL triangles in approximate painter order.
No depth accuracy or final mesh format is implied. Source GLB transforms
were reduced to a local east/north approximation for this small area.

The reader is pinned to the test index and payload CRCs. It has one
directory leaf and fixed, directly addressed storage for all 31 data pages.
It uses 4 KiB reads or merges adjacent misses up to 32 KiB. A second lookup
uses a conservative projected radius per building (6 bytes per directory
entry for this **local** array). This avoids loading distant buildings.
Do not encode trial-relative i16 metre centres as national coordinates.
Store local bounds only for affected entries in the next draft. When one
cell owns several large buildings, keep them independently addressable.
The conservative query without bounds included an extra 350 m margin.

### Board measurements

OS trial df7cbeca5efd890b. Each row averages four app-cache resets after
a separate warm-up. SD means file seek plus payload read time, not physical
bus time. Total includes opening, the map and UI draw and the final LCD
drain. The firmware cache and the SD controller were not cold-reset.

| First view | Read calls | KiB requested | SD ms | Total ms |
|---|---:|---:|---:|---:|
| 4 KiB | 18 | 72 | 7.194 | 28.407 |
| Merged | 6 | 72 | 4.953 | 26.205 |
| Merged with bounds | 6 | 60 | 4.023 | 24.596 |

The three modes agreed on viewport hashes. The very first post-boot view
with bounds took 83.286 ms, including GL startup, one sample. After a full
pass all data fit, so no SD reads occurred on repeat passes. The benefit
cannot be extrapolated to an eviction-heavy workload.

Trial 9cd1b9aace211bdf with bounds, 12 views, 3 warm laps and 4 runs
per mode. Omit fully offscreen or zero projected area mesh triangles.
Move central labels away from the marker. These changes together cut
submitted building triangles from 2747 to 618 on average. Draw time
fell from 5.557 to 4.845 ms and total time from 14.982 to 14.265 ms.
Five views changed hashes where labels were moved. Check geometry with
labels disabled before assuming pixel equivalence. Serial totals include
LCD completion and exclude input scheduling. They are not pipelined FPS.

| Optimized warm views | Draw ms | Total ms |
|---|---:|---:|
| Station, 1 m/px | 3.229 | 12.673 |
| Station, 2 m/px | 6.043 | 15.424 |
| Station, 4 m/px | 9.510 | 18.901 |
| Station, 8 m/px | 10.226 | 19.621 |

Physical screen captures after navigation showed that the map is usable
locally but the empty margins at 8 m/px look like unmapped land. Add
explicit coverage indicators and a coarser overview. Generalize wide views
on the PC. Do not spend more RAM caching fine geometry already resident.
Test beyond cache capacity, including fragmented storage, before fixing
page or shard sizes.

### Tokyo SD and Cap trial (2026-12-29)

This is a local, opt-in kernel app. See tools/maps/trial/README.md for snapshot inputs.
Run `python -B tools/maps/trial/manifest.py SD_DIRECTORY > tokyo_manifest.h` in a
build directory with the script path adjusted. Add that directory to the include
path, compile apps/maps into CardputerOS with CZ_MAP_SD_TRIAL (including
kernel/core/console.c), and transfer map.idx, bounds.bin, d0000.bin and trip.bin
to /sd/toklod/ via czterm. Regenerate the header when the index changes.
No national pack, destination search index or routing graph is provided by this trial.

The trial reserves mini UART RX for Cap GNSS throughout boot. Use USB for console.
G switches between paused simulation and receive-only GPS. With no fix or a fix
outside the local extent, hide the location marker. Enter follows, arrows pan,
I/O zoom, 3 toggles buildings, Esc exits. capstat reports counters only.
Tested with the mounted Cap for about 60 s (984 valid sentences, 61 RMC and 61
GGA, no fix). Live position following still needs an in-coverage field test.

For the benchmark also define CZ_MAP_BENCH, CZ_V3D_STALL_BENCH, CZ_CLOCK_BENCH
and CZ_MAP_DMA_PROBE (including drivers/storage/sd_util.c). With Maps closed
and the LCD on, run benchclock 250, then toktrace 0 (demand), 1 (sync)
or 2 (async), then benchclock dynamic. Mode 3 forces highest detail to
stress capacity. The original benchmark stopped at 64 pages. The current
stream adds 64-page banks on demand up to 256 pages. Use the numeric
argument after toktrace for each command. Save each console result separately
and pass the nine traces from 012/120/201 to tools/maps/trial/compare.py.
Exclude a separate cold shader warmup. Each run reopens an empty page cache.

Hardware 9bd12aa64d8b7319, 62.5 MHz LCD, 96 views/run, 3 runs/mode. Four
20-view traversals at 1/2/4/8 m per pixel with 170 m steps, then 16 station
views with zoom and rotation. Mean and nearest-rank p95 include a drained LCD
transfer per view. Hashing the 320x106 viewport and serial output are untimed.

|mode|prepare ms|draw incl. prepare ms|LCD ms|total ms|p95 ms|misses/run|DMA seen/288|
|---|---:|---:|---:|---:|---:|---:|---:|
|demand|0.943|6.275|9.256|15.531|18.834|215|0|
|sync|0.952|6.285|9.257|15.541|18.352|91|0|
|async|0.460|5.810|9.258|15.067|17.852|91|60|

All map hashes matched. Preparation ends when required pages are ready, before
record validation. Async predicts one frame by repeating the last displacement
when scale and orientation match and neither axis jumps over 256 m. It used 125
prefetched pages and evicted 152 pages per run. Worker wall time includes time
waiting to be scheduled after DMA. The probe samples channel activity during
drawing, not overlap duration. Non-contiguous records copied 4,876,028 bytes
per async run across passes. Reducing this repeated work is a next candidate.
Highest detail failed at frame 60 (72 pages vs 8 with LOD). On the 2 m/px leg
reusing the 1 m/px data was faster than switching levels. Treat this comparison
as exploratory because cache history differs and the forced run was partial.

### SD, drawing and panel pipeline

The interactive trial requests asynchronous reads and uses the ordinary
cz_gfx_present path. The ST7789 driver snapshots dirty bands before returning,
alternating staging buffers on contention. Keep drawing into the existing
framebuffer while the previous snapshot transfers. Do not allocate another
full-frame surface or bypass the UI compositor. toktrace uses the same panel
driver with a private surface and explicit barriers for control measurements.

The cache prefers a natural slot for a cold contiguous read if that costs
neither an eviction nor a split. Non-contiguous chunks can share the existing
32 KiB scratch area using 32 span descriptors. The file is immutable for the
open session. Check all required cache slots before borrowing a span; invalidate
overlapping spans before reusing space. At 2 m/px, when normal pages are missing
but the entire 1 m/px view is resident, use that finer view. Decide separately
for the predicted viewport. Other zoom levels keep their original geometry.

Use the same trial flags as above, including CZ_MAP_DMA_PROBE in drivers/soc/spi.c.
With Maps closed and the panel awake, run each command through czterm at the same
clock. All modes below enable asynchronous SD prefetch.

|toktrace mode|span reuse and placement|overlap LCD|LOD|
|---|---|---|---|
|2|off|off|fixed by scale|
|4|on|off|fixed by scale|
|5|on|on|fixed by scale|
|6|on|on|adaptive|
|7|on|off|adaptive|
|8|on|off|force finer at 2 m/px for validation|

Warm up once. Save output of e.g. `toktrace 2` as 2v.txt for every listed mode,
then `toktrace 2 fast` as 2a.txt etc. for five rounds a to e, rotating
24567 left one position per round. Restore dynamic clocks. Run
`python tools/maps/trial/pipeline.py RESULT_DIRECTORY`. The verifier matches
each adaptive map hash and building triangle count against mode 8 for selected
frames and mode 2 otherwise. Timing runs skip hashes. Compare wall time per
frame including final LCD and SD drains. The p95 issue metric covers drawing
plus the flush call and any backpressure, excluding final drain. It cannot
measure latency to photons. DMA counters sample activity during map rendering
and do not measure overlap duration.

Hardware build 0115d8579f2caa8a, 250 MHz V3D setting and 62.5 MHz panel.
96 views per round. One control pass with 98 panel flushes was repeated.
All accepted runs have 96 flushes, no transfer skips and no reported errors.

|mode|wall ms/frame|draw ms|ready ms|issue p95 ms|scatter bytes/run|SD KiB/run|
|---|---:|---:|---:|---:|---:|---:|
|2|15.078|5.820|0.466|17.842|4876028|864|
|4|15.084|5.826|0.502|17.865|587692|916|
|5|8.828|5.866|0.536|9.478|587692|916|
|6|8.808|5.767|0.411|9.197|304508|700|
|7|15.006|5.748|0.399|17.167|304508|700|

The largest gain is from removing the per-frame LCD barrier in the benchmark.
The prior interactive path already used asynchronous presentation; these
numbers describe saturated throughput, not a measured change in input latency.
Placement plus scratch reuse alone cut copies but increased reads and did not
speed up the run. Mode 6 used cached finer geometry on frames 20–33. During
the 2 m/px leg mean preparation fell from 498 to 128 us vs mode 5. Of 480
mode 6 frames, 475 began drawing with SPI TX DMA active, and 80 sampled both
SD and SPI TX channels active within the draw loop.

Cap LoRa-1262 uses ATGM336H-6N with AT6668 per
[M5Stack](https://docs.m5stack.com/ja/cap/Cap_LoRa-1262).
Module manual sections 1.2 and 2.6 specify 115200 8N1, NMEA 0183 4.1 and
1 Hz default. The receiver stays at its defaults. The part suffix and actual
satellite visibility were not established by the RMC/GGA counters.
