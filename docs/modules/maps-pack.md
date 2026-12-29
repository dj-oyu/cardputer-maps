# Offline SD pack proposal (revision 2, experimental)

See the [accepted storage contract](maps-format.md) for versioning and migration.

The installed streaming reader uses [CMP1 version 1](maps-cmp1.md).
The v2 catalogue design below is a separate proposal.

Design for the PC converter and a future Maps reader. The current [CZT1 reader](maps-tiles.md)
and [region preview](maps-regions.md) remain the working formats. This proposal does not
change the app, trigger downloads, or require network access on the device. Keep source
snapshots, output packs, benchmarks containing geometry and SD images local.

## Read patterns and ownership

Prepare the national dataset once on the PC. A region is an install list of logical packs
from that snapshot. Japan is the union of their IDs. Use the same files when installing
Kanto alone, adding Hokkaido or selecting all regions. Keep the small overview atlas
independent. In particular, never scan detailed Tokyo streets to draw Japan. Tokyo's
simulated fix, the active camera and the search origin are separate state. Opening a
Sapporo view issues a fresh lookup and leaves GNSS, favourites and saved tracks alone.

* Coordinates provisionally use JGD2011 Japan Plane Rectangular CS zones 1–19. Store
  east before north. The PC manifest must pin axis mapping, datum transformation, zone
  coverage and control points. Verify forward and inverse conversion against known
  points before freezing this draft. Quantize once to 1/8 m on a shared lattice.
  Use mathematical floor for signed division. For either quantized axis q, compute
  leaf L = floor(q/2048), block B = floor(L/16), local index i = L - 16B and
  coordinate q - 2048L. Thus q = -1 gives B = -1, i = 15, coordinate 2047.
* A 4096 m block contains 16 by 16 leaves of 256 m. The u8 leaf number interleaves
  the low four bits of east and north, east bit 0 first, north bit 0 second.
  A zone boundary has 2048 m of duplicated geometry coverage in each projection.
  Render one projection per frame. Use the canonical zone for search and routing
  ownership. Join cross-zone routes by ID. Never subtract coordinates across zones.
* Within a zone, partition occupied blocks by inclusive lexicographic ranges of signed
  (block east, block north). Use the first and last occupied block as endpoints.
  Gaps inside a range are legal. Ranges cannot overlap. The same pack can be referenced
  by multiple regions. The PC must include every pack intersecting a requested region
  plus its display halo. A pack owns all layers for its range, including optional
  building data when installed. A large logical pack spans several physical files.
  The lowest occupied block, leaf 0, anchors pack-wide dictionaries.
* Identify OSM objects by u64. Bits 63..62 encode node, way, relation or synthetic
  (0, 1, 2, 3). The remaining 62 bits are positive. Reserve zero for null. Persist
  synthetic assignments in one national PC manifest, with deterministic ordering,
  collision checks and no reuse on deletion. Region-local ordinals are never IDs.
* Layers 1 GEO2 and 2 LBL2 follow [geometry](maps-geometry.md). Layers 3 POI, 4 text,
  5 graph, 6 vectors and aliases, 8 graph links follow [indexes](maps-indexes.md).
  Layer 7 is reserved for buildings. LOD 0..3 selects 1, 2, 4 or 8 m/px. Value 255
  means scale-independent. For each layer choose the declared LOD or shared data,
  never draw both. Keep source provenance, attribution and conversion settings in
  the PC manifest referenced by the snapshot ID.

## Wire layout

All multibyte numbers are little-endian, unaligned reads use byte decoding, all
offsets below are decimal bytes, all unused bytes are zero. Use CRC-32/ISO-HDLC
(reflected polynomial 0xedb88320, initial and final xor 0xffffffff, check value
0xcbf43926 for ASCII 123456789). CRC detects accidental corruption only. IDs for
snapshots and packs are nonzero u64 assigned by the PC manifest. All filenames use
lowercase hexadecimal digits with leading zeroes.

### Catalogue

Read two fixed 512-byte selectors `/sd/maps/v2/a.sel` and `b.sel`. A selector is
magic MSL2 at 0, u16 version 2 at 4, u64 sequence at 8, u64 snapshot at 16,
u32 catalogue bytes at 24, u32 catalogue CRC over the complete file at 28,
and u32 CRC over bytes [0,508) at 508. Sequence increases on each installation,
including a change of region selection within one snapshot. Never wrap it.

`/sd/maps/v2/c<sequence:16>.bin` starts with 512 bytes. Store magic MCT2 at 0,
u16 version 2 at 4, u16 entry size 64 at 6, u64 sequence at 8, u64 snapshot at 16,
u32 count at 24 (1..8192), u32 source notice byte length at 28 (1..65536)
and u32 source notice CRC at 32. The catalogue includes a required UTF-8
sidecar `/sd/maps/v2/c<sequence:16>.txt` for offline source attribution, licence
links, snapshot date, converter revision, projection identifier and compatible
overlay versions. Validate it before enabling the selection. Exactly count
binary entries follow the catalogue header. Pad the last sector with
zeroes. Validate file size as round_up(512 + count * 64, 512). Stream the CRC and
validate entries in order once on mount. Binary search on disk using cached sectors.

| Entry offset | Field |
|---|---|
| 0 | u64 logical pack ID |
| 8 | u8 zone, u8 region membership mask (bit 0..7 in regional overview order) |
| 10 | u16 available layer mask, bit i for layer i |
| 12 | i32 first east block, i32 first north block |
| 20 | i32 last east block, i32 last north block |
| 28 | u32 index page count including header, u32 root page number |
| 36 | u16 data part count, u16 reserved |
| 40 | u32 index header CRC, u32 last data part byte length |
| 48 | 16 reserved bytes |

Sort by zone then first block. Find the greatest start ≤ target in that zone,
then check the end. A missing pack means unavailable coverage. An absent chunk
inside validated, installed coverage means empty content for that key. Validate
layer availability separately. Selecting optional layers changes the physical
pack ID and index, while preserving the snapshot and block boundaries. Reuse
unchanged packs. Do not install two variants over the same range.

### Index and payload

Under `/sd/maps/v2/s<snapshot:16>/p<pack:16>/` use `map.idx` and
`d<part:4>.bin`, numbered from zero. Each file is at most 64 MiB in this trial.
Data parts are multiples of 4096 bytes. Fill unused tails with zeroes. Except
for the last, each part is exactly 64 MiB. If the next chunk cannot fit, start
the next part. For small packs, the last part only rounds up to 4096. Split an
oversized index or part count by cutting the logical pack at a block boundary
before publication, and abort conversion if a single block exceeds the limit.

Index page size is 4096 bytes. Page 0 contains magic MIX2 at 0, u16 version 2 at
4, u8 zone at 6, u8 root level at 7, u64 snapshot at 8, u64 pack at 16, u32 page
count at 24, u32 root page at 28, u16 part count at 32 and u16 layer mask at 34.
The catalogue CRC field for this page covers all 4096 bytes. Cross-check all
repeated fields. Page count must be 2..16384, root in [1,count), and total file
length exactly page count times 4096.

A key is 16 bytes. Compare decoded values in field order, never via memcmp.

| Offset | Field |
|---|---|
| 0, 4 | i32 east and north block |
| 8, 9, 10 | u8 layer, u8 LOD, u8 Morton leaf |
| 11 | reserved |
| 12 | u16 ordinal starting at zero within one leaf/layer/LOD |
| 14 | reserved u16 |

Zone and pack are implicit. For block-wide layers use leaf 0. A sorted, immutable
B+ tree indexes only populated keys. Each page after page 0 has magic MIP2 at 0,
u32 own page number at 4, u8 level at 8 (leaves 0, maximum root level 4), u16
entry count at 10, u32 next leaf page at 12 (zero for internal or last), entries
starting at 32 and CRC of [0,4092) at 4092. Entries are strictly increasing.
Pack leaves first, contiguous in key order, followed by each internal level.

* Internal entries are 20 bytes (1..203 per page). A key is the inclusive high
  key of a child, followed by u32 child page. Descend into the first high key ≥
  target, requiring the child level to decrease by one. Require child ranges to
  agree with parent fences. Invalid pointers, cycles and non-advancing leaf
  links are corruption. Bound a range walk by index page count.
* Leaf entries are 32 bytes (1..126 per page). After the key, store u16 part at 16,
  u16 number of chunks for this prefix at 18, u32 byte offset within part at 20,
  u32 payload length at 24, u32 CRC of exactly those payload bytes at 28.
  Ordinals must cover [0,number) with consistent count, even across pages.
  Exception for layer 8 only. Its count equals layer 5's count and each ordinal
  matches a GRF2 chunk. Omit an LNK2 ordinal only when that graph chunk has
  no external links. Check this condition before using the graph.
  Payload is raw and 1..32768 bytes. A chunk contains whole records of one
  layer, one leaf and one LOD. Split long features in the converter. A later
  compression codec needs an explicit version and bounded decoded length.
* Pack chunks tightly at 8-byte boundaries in Morton order within block, layer,
  LOD. Do not spend a sector per sparse leaf. Align runs for a new part to 4096.
  Offsets address payload bytes directly without an extra envelope. Page-aligned
  physical reads cover the requested byte ranges. Multiple chunks can share a
  page. A 32 KiB chunk may touch nine pages. Validate lengths with checked u64
  arithmetic, bounds, CRC and layer invariants before exposing any payload.
  PC validation also checks for overlapping extents and unreachable pages.

A full leaf page addresses 126 chunks. For 100,000 chunks, a densely packed
index needs 794 leaf pages, 4 internal pages, 1 root and 1 header, or 3,276,800
bytes on disk. A single lookup can use just one page per level plus the header.

## I/O and memory contract

CardputerOS uses 512-byte FatFs sectors. In `drivers/storage/sdhost.c` the DMA
threshold is 2048 bytes. `sd_util.c` requires both buffer and length aligned to
64 bytes for the direct path, uses 32 KiB control blocks and falls back to a
bounce buffer otherwise. `sd_priv.h` caps a transaction at 256 sectors (128 KiB).
FatFs can split requests at cluster boundaries and FF_USE_FASTSEEK is off.
Neither page alignment nor adjacent file offsets guarantee one physical DMA.
The 64 MiB trial cap limits backward FAT walks. Measure smaller shards too.

1. Transform all four viewport corners including strokes, skyline displacement
   and label halo. Query Morton runs for intersecting leaves, then separate draw
   order from read order. Sort misses by part and offset. Round outward to 4096,
   merge adjacent requested pages up to 32 KiB, split longer reads. Avoid
   rereading intersecting pages. Keep RAM destinations 64-byte aligned.
2. One worker owns each seek/read pair. Use synchronous `cz_seek` and `cz_read`
   on the worker, verifying exact returned position and byte count. VFS has a
   global mutex. Never hold a GL lease or application cache lock during I/O.
   Keep at most one read in progress. Yield between runs. File handles belong
   to the worker and close on unmount, idle release, shutdown and app exit.
3. Cache keys include snapshot, pack, file kind, part and page number. Read
   into contiguous free slots directly. For scattered slots issue shorter runs.
   Expose spans for cross-page chunks or copy one chunk to bounded scratch only
   when the consumer needs contiguous bytes. Pin through CPU consumption or
   GPU fence retirement. Evict only unpinned pages. If full, release speculative
   work, wait for retirement and resume on completion.
4. Give visible work priority. Optionally prefetch one adjacent run in the
   direction of movement after visible misses. Cancel queued work by camera
   epoch on jumps. Discard stale completions. Stop once idle. A region change
   must never start a periodic polling loop.

| Reader allocation | Cap |
|---|---:|
| Catalogue and index pages, including headers (16 × 4096) | 64 KiB |
| Payload slots (64 × 4096), including in-flight runs | 256 KiB |
| One contiguous assembly buffer | 32 KiB |
| Cache descriptors, request queue and range cursors | 32 KiB |
| Total reader-owned buffers | 384 KiB |

This is a proposed ceiling, exclusive of worker stack, VFS allocations, GL
resources and decoded per-layer working sets. Limit pending requests to 128
descriptors of at most 64 bytes. Resume longer scans by key. Do not allocate
based on national coverage or declared feature count. On allocation failure
disable prefetch first and return a recoverable layer error if the required
working set cannot fit. No separate copy of the national index in RAM.

## Installation, recovery and validation

PC only. Build immutable files in a new namespace, close and flush them, read
back and verify every range, ID reference, CRC and layer pairing. Publish the
new catalogue, flush, then write only the older selector slot and flush again.
On launch choose the highest valid sequence whose catalogue, required files,
sizes and index headers agree. Reject conflicting equal sequences. Fall back to
the other complete selection on failure. Keep both generations until a later
verified install. Garbage-collect files unreachable from both selectors only
with the app closed. FAT is not transactional. A torn update can still damage
shared filesystem metadata. Never update the active data files in place.

Check page and chunk integrity lazily at runtime. On error discard the entire
dependent draw pass or query, annotate the unavailable layer and allow a full
reopen of the previous selection. Never use a graph, POI, vector or building
chunk from another snapshot to patch a failed query. On both selectors absent,
allow legacy preview discovery. Preserve user data independently.

Before implementation approval, test a synthetic negative-origin seam, split
prefix at page 126, 32 KiB unaligned chunk, truncated last part, mismatched
generation, invalid links, projection change, removal during read, all pages
pinned and interruption after each installation step. Compare local Tokyo and
Sapporo replay with the existing renderer including rotation and failed reads.
Measure cold launch, warm pan, reversal, zoom, Tokyo–Sapporo–Tokyo switching,
fragmented media and audio concurrency on device. Report read calls, actual
sector bytes, useful bytes, FAT walk latency, cache hits, wasted prefetch, peak
heap, P50/P95 frame and first-visible delay, including LCD drain separately.
Sweep 4/8/16/32 KiB reads and 16/32/64 MiB parts. QEMU checks correctness only.
