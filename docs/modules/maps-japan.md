# Japan conversion on GitHub Actions

Use the Japan map conversion workflow on the default branch after merge.
The initial branch run uses a push limited to the workflow file and a specific
commit subject. No conversion runs on pull requests. The workflow takes
`all`, one of the eight Geofabrik regions or a hyphen-separated list of
five-digit municipality codes. Up to five jobs run at once. Outputs are
public Actions artifacts with one-day retention per job. No Release is
created. Preserve LICENSE.txt and sources.jsonl alongside each output.
The report identifies upstream URLs, download SHA-256 values and coverage
losses. Upstream latest URLs can change between runs. A job that failed,
timed out or lacks a final complete=true record is incomplete. Inspect
building rejection counts even when all files were processed.

## Data products

* [OpenStreetMap via Geofabrik](https://download.geofabrik.de/asia/japan.html)
  is converted by region to CMP1 v1 geometry packs compatible with the
  current reader. Each 0.025 degree cell has a zone 0 origin at its centre.
  For longitude L and latitude B, x=floor(40L), y=floor(40B).
  Directory IDs are jR-X-Y, with R the zero-based index in national.REGIONS.
  Use the prefix from the artifact. Adjacent region extracts can overlap.
  These packs cover supported surface roads, railways and simple water
  and green polygons. They omit multipolygons, large rings, OSM buildings,
  POI search and pedestrian graphs. This is a geometry conversion, not a
  full national routing database or a v2 catalogue.
* [Project PLATEAU](https://docs.plateauview.mlit.go.jp/datasets/citygml/)
  uses the latest available municipal CityGML building files. Each
  CITY/FILE/X-Y.b3d is a sequence of little-endian u32 lengths followed
  by individual B3D2 chunks on that same grid. The lengths exclude their
  own four bytes. The geometry reader handles inline LOD1 solids only.
  Unsupported features such as interior rings are counted separately.
  It does not extrapolate buildings into cities without data.

## Assemble a local selection

Extract a road artifact and one or more matching building artifacts under
separate directories. Do not overwrite one city's attribution with another.
For example, Tokyo Station lies in x=5590, y=1427. Check the road ID and
the presence of matching .b3d files in the downloaded set. Replace REV with
a positive integer above the road and installed revisions.

```sh
python3 -B tools/maps/assemble.py build/roads/packs/j2-5590-1427 build/buildings build/tokyo-merged --revision REV
python3 -B tools/maps/pack.py check build/tokyo-merged
python3 -B tools/maps/pack.py install build/tokyo-merged "$SD"
```

The assembler validates the input, deduplicates building IDs, generates
the detail and footprint levels and checks the SD page budget. For dense
cells use --max-buildings N to limit the set explicitly. The current app
accepts 32 installed packs at once. A road-only pack can be installed
directly. Keep generated data outside Git.

## National SD index

On the PC run the following commands with the original japan-*.zip
artifacts from one Actions run. The first pass reports incomplete sources.

```sh
python3 -B tools/maps/japan_sd.py ARCHIVES INTERMEDIATE
python3 -B tools/maps/japan_zip.py INTERMEDIATE ZIP_SD
```

Install only ZIP_SD (japan.idx, japan.edg and g000.zip through g063.zip for Japan)
in /sd/maps/japan/. Stage updates with Maps closed. Keep the original
archives, their licenses, reports and the intermediate files on the PC.
Retain attribution and license notices with any distribution. Local search,
routing and overview files are separate. Without local packs Maps opens
Tokyo Station from the national index.

JPZ1 uses the JPN1 row layout below. The offset points to a ZIP local header.
The CRC and compressed length replace the two metadata checksums. Each
member named XXXX-YYYY uses DEFLATE with no extra fields or data descriptor.
It contains the index, bounds and geometry without inter-section padding.
The CardputerOS build uses net/tls/inflate.h. Initially it decodes the
central cell and any neighbours intersecting the padded, rotated viewport.
After presentation the worker warms the remaining neighbours, starting
with the nearest edge. Index rows are translated only for mounted cells.
The draw list retains source order and covers an extra 128 m on each side.
It is rebuilt when its coverage is exceeded, zoom changes or the mounted
set changes. Final clipping and validation still run for the actual view.

The optional japan.edg sidecar has a 16-byte little-endian header (JPE1,
row count, JPZ1 body CRC32, sidecar body CRC32) and two bytes per row in
catalogue order. These are east/west and north/south overhang bounds in 4 m
units. 255 means consider the axis unconditionally. The converter bounds
GEO2 chunk rectangles and B3D2 radii, including projection rounding. An
absent, stale or corrupt sidecar falls back to a 368 m margin based on the
2026 national release. Regenerate the sidecar with any replacement dataset.
 Geometry
is capped at 16 MiB per cell and 80 MiB per active view. The session cache
retains up to 24 cells and 96 MiB including metadata and in-flight output.
The national index, view-local records and temporary compressed input are
separate. Mounted cells stay pinned. Unpinned cells are evicted in order
of last use, preferring to retain the next walking cell when possible. Each remount builds its own translated indices and bounds.

JPZ1 keeps one byte per source row inside the 96 MiB cache budget. A row
starts unchecked. Its first use must pass range, CRC, layer, record and
index checks. Only then does the renderer save the pass mask (bits 0–6)
and mark it valid (bit 7). A view maps back to the immutable cell and
original row using a 16-bit row number, even when a neighbour filter has
skipped earlier records. A hit still requires a readable stream range.
Eviction discards the results with the inflated bytes. If the row-number
table cannot be allocated, drawing validates every selected row directly.
File-backed streams keep their per-mount revision checks. The on-card
format is unchanged.

Within 900 m of an approaching boundary the map uses the world-space
pan or fix delta to queue the next strip of three cells (five diagonally).
A low-priority thread on core 0 sleeps when its queue is empty. It reads
compressed bytes from SD and publishes a cache entry only after validation.
On CardputerOS, cz_away runs the DEFLATE and CRC work for each entry on an
available compute core. The decode owns its input and output until it
returns. At input refills and output blocks, cz_breathe lets it move between
cores or yield on core 0 when other threads need to run. Turning
replaces queued requests. A matching foreground read joins an active
decode. A failed prefetch never publishes partial data. Closing Maps
joins the worker before freeing the cache and the index.
While following a GNSS fix, Maps also checks the next 512 m of the
remaining walk for the first exit from the current grid. Without a walk it
looks up to 180 m along a moving RMC course or the displacement between
recent fixes. The hint identifies a point just over the boundary. The
foreground looks up the immutable catalogue row in RAM. A separate queue
on the existing worker services that cell before edge and corner neighbours
and ordinary camera predictions. Panning, signal loss or poor accuracy
cancels queued navigation work on the next fix update. An in-flight decode
can finish into the cache. The target remains evictable under pressure.
A national ZIP to ZIP switch retains the GL layer and replaces only the
stream and its translated index. National walks use their own graph rather
than the legacy preview graph.

No extracted files are written. A standalone SDK without the OS inflater
can load only the uncompressed format.

For both formats, the building pass skips a mesh only when all projected
vertices lie beyond the same viewport edge, with a two-pixel guard for
rounding. The projection includes elevation and rotation. A batch holds
up to 512 references to pinned meshes. The caller and available workers
share projection and visibility tests in groups of 32 with cz_parallel_for.
The caller submits visible meshes in depth order after the batch completes.
File-backed chunks finish before the scratch span can be reused. The SDK
without the SMP header computes the same decisions on the caller. An edge may
cross the screen even when both endpoints are outside.

JPN1 uses a 16-byte little-endian header (magic, row count, row size, CRC32
of all rows). Each 32-byte row sorted by y then x stores u16 x and y, then
u32 shard, byte offset, entry count, payload bytes, index CRC32, bounds CRC32
and a mask of the contributing road regions. Each 4 KiB aligned cell has
32-byte CMP1 index entries, 6-byte bounds per entry, padding to a page and
page-aligned geometry. Layer 7 uses level 255 for a single shared B3D2 copy.
For uncompressed JPN1 the renderer reads geometry by page.
Buildings beyond the neighbour margin or the per-view cache budget can drop
out at wider zooms. A missing or unreadable neighbour can show No Data.

## Nearby search and walking

For new deployments see [JWA2](#jwa2-split-navigation-files). The following
instructions reproduce the older JWA1 baseline from local OSM extracts.
Supply all regions to one invocation to combine overlapping cells. The original Japan map conversion
workflow produces geometry only. For PBF, use the same pyosmium version as the geometry job.
XML input is intended for small fixtures. Use a new output directory and allow temporary
space for the SQLite feature table and its index.

```sh
python3 -B tools/maps/japan_walk.py --out build/walk build/osm/*.osm.pbf
```

Install walk.idx, every wNNN.bin, walk-license.txt and walk-sources.json as one set in
/sd/maps/japan/. Keep the source hashes and OSM attribution with the data.
The reader loads the directory on demand and caches one decompressed cell in RAM.
The national view searches up to 32 nearby results using names, aliases and categories.
It keeps the existing vector backends for local packs.

All numbers are little endian. JWA1 starts with magic, u32 count (up to 100000),
u32 row size (20) and u32 CRC32 of the directory. Rows sorted by y then x contain
u16 x, u16 y on the geometry grid, u32 byte offset, u32 compressed length with
shard number in the high 10 bits, u32 raw size and u32 raw CRC32. Shards split at
512 MiB. Each raw DEFLATE stream yields at most 4 MiB. WPC1 contains magic and
three u32 counts for places, vertices and undirected edges, followed by signed
16-bit east/north metre offsets from the cell centre, u16 vertex index pairs,
then place records (same signed offsets, u8 category, u8 length, UTF-8 name and
tab-separated aliases). Edges preserve OSM node identity even at coincident coordinates.

The default 200 m overlap reduces boundary loss. The converter assigns edges by
midpoint and counts skipped long edges. Dijkstra runs within one cell only, using
a connected pair of nodes within 125 m of each endpoint. Neither endpoint gap
is routed. Coverage depends on surface access tags. There is no indoor routing,
national name index or long-distance graph. Regional jobs need a merge by cell
before encoding, so concatenating independent directories will not work.

### Storage baseline and early estimates

Keep JPZ1 unchanged. JWA1 is the comparison baseline. To measure alternatives
run `python3 -B tools/maps/walk_size.py tokyo.osm sapporo.osm`. These Tokyo and
Sapporo extracts cover partial cells. Bytes below include the directory in both
totals and exclude attribution, sources, and any future cross-cell links.

| Overlap per side | Cells | JWA1 | Facilities alone | Graph alone | Split total |
|---:|---:|---:|---:|---:|---:|
| 200 m | 8 | 114857 | 60591 | 52749 | 113644 |
| 100 m | 7 | 99334 | 51661 | 46053 | 97982 |
| 0 m | 7 | 90716 | 47051 | 41812 | 89131 |

### JWA2 split navigation files

Use the **Japan walking data** workflow for all eight Geofabrik regions. It runs up to five
concurrent jobs on the dedicated ci/walk-regions-v2 branch. The output includes
the source URL and digest, conversion statistics and a verification pass over
every compressed block. Artifacts expire after one day. The initial regional
run used NET2. The current encoder also tries lossless CHN2 per block.

```sh
python3 -B tools/maps/japan_walk2.py --out build/nav build/osm/*.osm.pbf
python3 -B tools/maps/walk_subset.py --out build/both build/kanto build/hokkaido
python3 -B tools/maps/walk_subset.py --out build/stations --center 5590 1427 --center 5654 1722 build/both
```

The first command builds from source, including overlapping regional extracts.
The second joins compatible outputs with a new dataset ID. An overlapping
cell can be dropped only if all its place records exist in the retained cell
and its graph is absent or identical. Rebuild from source for conflicting data. The third exports a 3 by 3 neighborhood at each station. The latter
two preserve compressed blocks and verify each one before copying it.
Install vNNN.bin, walk2-license.txt and walk2-sources.json under /sd/maps/japan/
with Maps closed. Install walk2.idx last. An installed JWA2 directory supersedes
JWA1 even when a particular cell is missing. Map display still uses JPZ1.

* All values are little endian. The 32-byte JWA2 header contains magic, u32 row
  count (1–100000), stride 36, row CRC32, header size 32, flags 0 and a 64-bit
  dataset identifier. Rows sorted by y then x begin with u16 x, u16 y and have
  two 16-byte JWA1 descriptors in facility, graph order. All zeros means absent.
  Shard offsets include the 16-byte JWS2 header (magic, u32 shard number, u64
  dataset identifier). Blocks use independent raw DEFLATE streams up to 4 MiB
  uncompressed. The ID checks file pairing, not authenticity.
* POI2 holds a u32 count followed by the same variable-length labels as WPC1.
  Each place belongs to its home cell. Named areas use a mapped entrance when
  available. A search reads up to nine cells, centre first, with a 4 MiB label
  budget. Read the centre first, then open the nearest remaining cell only if
  it could contain a closer hit than the 32nd result. Missing neighbors and
  skipped streams produce a partial-results title.
* NET2 holds u32 vertex, edge and border counts, the WPC1 vertices and edges,
  then sorted pairs of u16 local vertex ID and u64 original OSM node ID.
  Only edges straddling a seam are stored in both cells. CHN2 replaces edge
  pairs with runs (u16 edge count followed by count+1 u16 indices). Select it
  only when the DEFLATE result is smaller. Reconstruct every edge on load,
  retaining intermediate snap targets, distances and bends.
* The graph includes eligible indoor, underground and stepped paths. It omits
  paid, restricted and one-way walking links. Floors connect by explicit shared
  nodes. This is a simplified undirected network without turn restrictions or
  real-time access data. Merge the cells intersecting the bounding rectangle
  of the endpoints with a 250 m margin. Retry failed routes with up to eight
  neighboring cells. The UI flags detours above 2.5 times the direct distance
  plus 50 m. The graph uses at most 65535 vertices and
  524288 edges. Dense neighborhoods may be clipped. The route output holds up to 4096 points.
* Nearby endpoint selection starts from the nearest connected pair and permits
  alternatives at most 15 m farther from either end, within 125 m overall.
  Exact anchors stay fixed. A gap metre costs four routed metres. For the
  first 10 m beyond the nearest connected anchor, each additional gap metre
  costs another eight routed metres. This caps the extra preference at 80 m
  per endpoint. Gaps are displayed separately. Both searches project onto
  mapped edges without joining coincident roads. Routes are suggestions only.


### Regional pilot

[Initial conversion](https://github.com/dj-oyu/cardputer-maps/actions/runs/52699525862)
and [chain encoding](https://github.com/dj-oyu/cardputer-maps/actions/runs/52700508784)
used matching input SHA-256 hashes. Below, decimal MB include the per-region
index and shard headers. Conversion excludes download, verification and upload.
The two runners may differ in speed. No monetary cost is inferred from job time.

| Region | Cells | Places | NET2 MB | Mixed MB | Convert s | Peak RSS MiB | Scratch MB |
|---|---:|---:|---:|---:|---:|---:|---:|
| Kanto | 5567 | 516723 | 58.371 | 57.720 | 211.47 | 2116 | 355.26 |
| Hokkaido | 11081 | 85689 | 18.430 | 17.873 | 71.27 | 610 | 111.01 |

An offline check compared all 13944 CHN2 blocks with their NET2 counterparts.
Vertex order, undirected edge multisets and border tables matched exactly.
The merged package includes 16646 cells and 75593339 bytes with attribution and
provenance. Two overlaps contained ferry terminals. No surface geometry had
to be replaced. These figures do not estimate national coverage.

### Nationwide conversion and multi-cell routes

The [national Actions run](https://github.com/dj-oyu/cardputer-maps/actions/runs/52704621473)
generated eight regional packages with OSM attribution and PC-only merge.ids.
Download all artifacts from the same run. Keep each region in a separate folder.
For a local build from PBF, pass --merge-ids to japan_walk2.py for each region.
Run the following in the map repository, replacing build/regions with the parent
of those directories and choosing an unused output directory.

```sh
python3 -B tools/maps/walk_merge.py --out build/japan-walk build/regions/hokkaido build/regions/tohoku build/regions/kanto build/regions/chubu build/regions/kansai build/regions/chugoku build/regions/shikoku build/regions/kyushu
CZ_MAPS_WALK_DIR=build/japan-walk make test
```

The merger streams unique blocks, combines overlapping facility records, and
rebuilds shared graphs using original OSM node IDs. It rejects inconsistent
coordinates. Only install the resulting directory's contents on SD. The extra
merge.ids associates each graph's local indices with u64 OSM IDs and stays on
the PC. Keep raw downloads outside git. The regular JPZ1 geometry is unchanged.

| Region | Cells before merge | Output MB excluding merge.ids | Conversion s |
|---|---:|---:|---:|
| Hokkaido | 11081 | 17.87 | 107.82 |
| Tohoku | 11055 | 40.11 | 219.28 |
| Kanto | 5567 | 57.73 | 286.18 |
| Chubu | 10997 | 60.06 | 235.57 |
| Kansai | 5540 | 43.64 | 256.23 |
| Chugoku | 5662 | 32.86 | 135.72 |
| Shikoku | 3403 | 21.79 | 45.17 |
| Kyushu | 8365 | 54.00 | 244.73 |

840 cells had multiple contributors. The final 60812 cells contain 1708026
facility records, 50551545 vertex records and 51756776 edge records, including
copies of seams. All 1162487 boundary IDs appeared in at least two cells.
Total payload including the license and source list was 327108365 bytes.

When either endpoint is over 2000 m from the grid origin on either axis,
the planner switches to A* with 32-bit vertex indices. It reads cells intersecting
the endpoint segment with 750 m of padding. On disconnected paths it tries
2100 m. Joins require matching OSM IDs and consistent projected coordinates.
The start and end can lie on mapped vertices or inside edges within 125 m.
Each gap metre costs six routed metres during selection. Only the traversed
part of the edge contributes to road length, including when both anchors
lie inside the same edge. Projected endpoints never modify the cached graph. A* uses centimetre edge costs rounded up and a straight-line heuristic
rounded down. Results are limited to the searched corridor. The limits are
32 cells, 300000 vertices, 450000 edges, 4096 output points and coordinates
within 20 km per axis of the active cell centre for the cached corridor. The planner can miss longer
detours. Station corridors and eligible elevator ways are included only when
explicitly mapped. There is no floor selection or live gate information.

### Arterial coverage

The JWA2 converter now considers surface primary, secondary and tertiary
ways even without an explicit foot tag. It rejects implicit access on
motor roads, expressways, toll roads, ramps, trunk roads, tunnels,
conditional or restricted ways and ambiguous or separately mapped
sidewalks. For unmarked surface roads the speed tag must be absent or a
number up to 60. Positive foot or sidewalk evidence can admit additional
roads, including links. The converter records counts by road class and
decision in walk2-sources.json. A missing tag is not proof that walking
is permitted or safe. Respect posted signs. As before, only common OSM
node IDs connect roads. A geometric crossing alone never creates a turn.

### JWA3 on SD

Use the merged national JWA2 directory as input. Keep it on the PC for
reproducibility. This operation never downloads another OSM extract.

```sh
python3 -B tools/maps/walk_layout.py --out build/japan-sd build/japan-walk
CZ_MAPS_WALK_DIR=build/japan-sd make test
```

Add `--compact` to the layout command for readers with DNT2 and DCH2
support. This CPU-only packaging step tries a lossless transform on each
graph and retains it only when the raw DEFLATE stream gets smaller. It
keeps compressed replacements in PC memory until both passes finish.
Older readers should use the original command. Regenerate search.idx
after repacking because the JWA3 dataset tag changes.

DNT2 and DCH2 represent NET2 and CHN2 respectively. Only the four-byte
magic and vertex section change. Subtract the preceding pair of signed
coordinates (initially zero) modulo 65536. In each block of up to 128
pairs, store all interleaved x/y low bytes followed by their high bytes.
The predictor carries across blocks. Check the CRC of this transformed
stream, then reconstruct coordinates in place with a 512-byte buffer.
Normal chain expansion, vertex validation and seam checks still apply.

With Maps closed, copy uNNN.bin, walk3-license.txt and walk3-sources.json
from the output into /sd/maps/japan/. Copy walk3.idx last. Install as a set.
The reader tries JWA3 first, then JWA2 and JWA1 if newer indexes are absent.
The existing geometry ZIPs and bookmarks stay in place.

JWA3 keeps the 32-byte little-endian header and sorted 36-byte cell records.
Header word 3 now checks the sparse directory, word 5 is 128 rows per page,
and words 6 and 7 bind the directory to JWS3 data files. Directory entries
contain the first u32 cell key and the CRC32 of each page. Zero padding
aligns the first page to 512 bytes. A page holds nine sectors, except the
last which has only the remaining records. On the 60812-cell dataset the
header and 476 entries take 3840 B plus 256 B padding. Six rotating slots
plus the directory allocate 31456 B. A page is checked before use. Pending
POI and graph requests copy their descriptors so eviction cannot alias them.

Each file holds at most 4 MiB including its 16-byte JWS3 header. Within each
2 by 2 group, POI blocks come first, then graph blocks. Groups follow Morton
order. A group stays together whenever it fits. The packer verifies every
source stream, then checks the index and compares the compressed bytes of
the entire output. In the original non-compact run all 102819 streams were identical to the national input.
SD files total 327113940 bytes including provenance, before FAT allocation.

The long-distance cache retains one joined graph, keyed by grid origin,
ordered cell keys and graph descriptors. It drops on grid change, close
or replacement. The upper bound is 6000008 B of graph arrays plus 640 B
of descriptors. A* allocates 20 B per vertex for each query, then releases
the workspace. Costs, endpoint snaps and route points are recomputed.

Host measurements count bytes requested by the reader, not physical sectors.
Tokyo west, Sapporo east and Shinjuku used 13056 B of cold index reads
each, Shin-Sapporo 17664 B, compared with 2189264 B each in JWA2.
The coordinate sequence CRC32 values matched the uncached baseline on all
four routes. Repeat and shifted-start queries decoded zero additional graph
streams when the corridor was unchanged.

### Building order and clipping

When north is up, depth is a positive multiple of the signed Y coordinate.
Two stable byte passes on Y preserve the same tie order as the general
four-pass depth sort. Building records carry their own origins. Only the
road and label passes need to decode the tile origin.

Mesh rejection compares projected coordinates before the final scale
division. With truncation toward zero, the first rejected pixel lies
one pixel beyond each inclusive padded limit. The host city test checks
these decisions against pixel projection at six scales, including both
fractional scales. No pack layout or vertex data changes are required.

## Check and install a national set from the PC

Close Maps and mount the card on the PC. Supply the directory generated
by japan_zip.py and the directory generated by walk_layout.py. Keep the
walk3 license and source list together with the index and shards. To
include a JSI1 search index, pass `--search SEARCH_DIR` or place search.idx
and search-license.txt in the walk directory. Keep original source credits on the PC.

~~~sh
python3 -B tools/maps/sd_install.py install ZIP_SD WALK3 "$SD"
python3 -B tools/maps/sd_install.py check "$SD" --quick
python3 -B tools/maps/sd_install.py check "$SD"
~~~

The installer stages a complete copy in maps/.japan-new and validates
each indexed geometry and walking stream on the card before publishing.
Check with --quick skips inflation and JSI1 data pages. Both checks
verify ZIP local headers, index CRCs, referenced lengths and walking
shard identifiers. Missing japan.edg disables only the edge shortcut.
Validation does not assess coverage or the accuracy of routes.

Leave enough space for the entire new set alongside the existing one.
The previous maps/japan directory moves intact to maps/.japan-prev.
Installation never removes either staging name and refuses to overwrite
one. If power is lost between renames and maps/japan is missing, restore
maps/.japan-prev under its original name. Inspect staged copies before
removing them. Save any other files from the previous directory separately.
Bookmarks, local city packs and application settings live outside this directory.

On the device, choose **Map tools → Check map data** to check the loaded
geometry catalogue, referenced file sizes, navigation directory and pages,
walking shard headers and the search header. POI and Paths count cells
with data. Local pack counts refer to headers found on startup. The 3D
indicator describes the current area. Device diagnosis never expands all
national data or rewrites the card. Use the full PC check for stream CRCs.

## Streaming walks beyond the cached corridor

When either endpoint exceeds 20 km on an axis, or the regular 4096-point
planner cannot prepare its corridor within budget, the national reader
uses a bounded bidirectional search. Coordinates are limited to ±600 km
per axis. This is a representation limit, not guaranteed coverage.

Each side can revisit a cell up to twice when a newly reachable exit
may unlock another component. A 64-bit filter can cause extra revisits,
but exact seam matching still applies. The search ranks exits by cost plus four times
the distance to the other endpoint. For direct distances over 200 km it
estimates remaining cost on a coarse grid from the existing index. Small
uncompressed graphs receive a penalty so searches tend to stay near road
networks. Eight sweeps in each direction use at most 630 kB of scratch
space. This is a priority estimate only. Every returned segment must still
be traced through the detailed graph. Inside each cell it explores the
reachable graph, retaining predecessor chains for exits and freeing
the local graph. Both the OSM ID and projected location (within two
metres per axis) must agree at a join. The first meeting cell finishes
the search. This can miss paths that require re-entering a cell through
a different connected component. No additional files are needed.

The selection budget is 50 plus one per 750 m of direct distance, clamped
to 80–600. Exhausted frontiers and 64 selections without sufficient
progress also end the search. Memory limits are 49,152 border IDs per side
or 524,288 retained steps. Output above 4096 points is reduced in runs
of up to 64 segments with tolerances of 1, 2, 4, 8 and 16 m. The length
uses the original chain. Distances use the active tangent plane and are
approximate. The simplified line is not proof of a crossing or access.

Reproduce on the PC with a merged national JWA3 directory. The optional
component check reads all walking graphs, unions their border IDs, and
checks possible endpoint anchors independently of the route search.
It ignores spatial seam checks and budgets, so a match does not guarantee
a successful walk. The sample locations are approximate station points.

~~~sh
cc -O2 -std=gnu11 -Iinclude -Iapps/maps tests/host/maps/jp_long_verify.c -lm -lz -o build/long
build/long WALK3 bench
cc -O2 -std=gnu11 -Iinclude -Iapps/maps tests/host/maps/jp_components.c -lm -lz -o build/components
build/components WALK3
~~~

For the original 60,812-cell extract and first planner, Tokyo reached Yokohama in 14 decoded cells,
Utsunomiya in 150 and Takasaki in 117. The Odawara sample had no exit
from the roads accessible within the 125 m endpoint radius. Shizuoka,
Osaka and Mito had no component in common with Tokyo. These are properties
of the converted extract and test points, not claims about real roads.


### Arterial trial, Kanto, Chubu and Kansai

Regenerate the regional JWA2 sets with merge IDs. Then run the merge,
layout with `--compact`, and search index generation in that order.
Use an empty output directory for each step. Input snapshots differ
from the previous conversion, so total changes include OSM edits.

| Three-region JWA3 | Ordinary | Compact |
|---|---:|---:|
| Original road selection | 160,822,591 B | 139,049,023 B |
| Updated road selection | 183,268,065 B | 158,009,381 B |

Sizes include index and shards, before FAT allocation and notices. All
39,055 updated streams matched after reversing the compact transform.
The host component check found a shared component from Tokyo to all
three target stations. This check uses the actual graph and tests
projected endpoint candidates within 125 m in each endpoint's cell.

| Destination from Tokyo | Path | Unmapped end gap | Device median | Cells decoded |
|---|---:|---:|---:|---:|
| Shizuoka | 209,865 m | 5.0 m | 808 ms | 126 |
| Osaka | 615,986 m | 7.8 m | 1,942 ms | 275 |
| Mito | 129,769 m | 42.4 m | 462 ms | 65 |

Three device runs per destination. The app closes the walking index and
graph before each query. OS caches and CPU clock are not reset. Times
cover the synchronous route call, including SD reads, excluding rendering.
The start gap was 1 m. Mobile access, safe crossings and real-world
travel times were not tested. A long route can include substantial detours.
