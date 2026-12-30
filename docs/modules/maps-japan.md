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
of last use. Each remount builds its own translated indices and bounds.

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
