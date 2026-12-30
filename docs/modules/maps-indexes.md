# POI, search and pedestrian indexes (draft)

Design for [the SD pack](maps-pack.md), using [geometry IDs and axes](maps-geometry.md).
This is a proposal. Existing POI1, VEC1 and WRK1 readers still require the preview
files. Keep conversions local and preserve attribution in the pack catalogue.

## Addressing and validation

All fields are packed little-endian. Each chunk is independently decoded, at most
32,768 bytes including its header. No record spans chunks. All layers below use
LOD 255. A leaf address is (zone, block east, block north, Morton leaf). Coordinates
are u16 east then north, in eighths of a metre from its southwest corner, 0..2047.
Use signed floor division after quantization, including west and south of the zone
origin. A point belongs to one half-open leaf. A reference always resolves within
one catalogue snapshot. Pin it while a query or path uses any references.

Except VEC2, start with 16 bytes: magic[4], u16 count, u16 stride, u32 aux,
u32 end. The fixed array starts at 16, aux is the chunk-relative start of the
variable area immediately after it, end equals decoded length. For fixed-only
chunks require aux == end. Reject unknown magic, noncanonical stride, count
zero, overflow in any span calculation, invalid UTF-8, invalid IDs, invalid
references, nonzero reserved bits or trailing garbage. Validate outer integrity
before parsing and cross-check referenced records when loaded. Use byte loads
or memcpy, never cast packed bytes to C structs. All local indexes are zero-based.

## Places (layer 3, POI2)

A chunk holds up to 1,023 rows sorted by ascending source ID within each leaf,
including across chunks. Shard further to fit the string pool. Select one anchor
per object, preferring a tagged public entrance, then a point on the surface.
Never create a new search entry from each clipped map fragment. Keep the
original 64-bit source ID and use separate IDs for distinct named facilities.

| Byte | Type | Field |
|---:|---|---|
| 0 | u64 | source ID |
| 8 | u16 × 2 | east, north |
| 12 | u16 | vector dictionary row, 65535 for unavailable |
| 14 | u16 | category, 0 unknown, 1..10 in the order below |
| 16 | u16 × 2 | display string offset and byte count |
| 20 | u16 × 2 | normalized literal fields offset and byte count |

Stride 24. Pool offsets are chunk-relative and begin at or after aux.
Strings have no terminators. Identical spans can be shared. Display text is
1..255 UTF-8 bytes. Literal fields are 1..4096 bytes separated by single NULs
with no empty fields. Include display, Japanese and English names, official
readings, alternative names, brand, category keys and values. Report overlong
records at build time instead of silently cutting a name. Category precedence
is amenity, shop, tourism, leisure, railway, public_transport, office, historic,
building, place. Exclude private/no access per the preview policy.

Apply the same deterministic conversion to fields and queries. Map full-width
ASCII to ASCII, fold A..Z to lower case, map U+30A1..30F6 to hiragana by
subtracting 0x60, map U+3000 and ASCII whitespace to spaces, then trim and
collapse spaces. Preserve prolonged vowels, small kana and voiced marks.
Use name:ja-Hira and alt_name:ja-Hira where present. A kanji name alone has
no inferred reading. Keep curated phonetic variants as distinct fields.
All nonempty space-separated terms must match as substrings of individual
fields. Do not match across NULs.

## Literal search accelerator (layer 4, TXT2)

One block-wide stream at leaf 0, sorted by (leaf, POI2 ordinal). Stride 264,
fixed-only. Each row contains u8 leaf, u8 reserved, u16 POI2 ordinal, u16 POI
count, u16 reserved, then a 256-byte Bloom filter. Exactly one entry per POI2
chunk. Insert all overlapping two-Unicode-scalar pairs within each normalized
field. For each pair's UTF-8 bytes use FNV-1a32 (offset 2166136261, multiplier
16777619, wrapping), setting bits h & 2047 and (h >> 16) & 2047, low bit first.
A term with fewer than two scalars cannot reject a chunk. Always verify actual
substrings. An absent or damaged accelerator forces a scan. Benchmark filter
saturation before adopting this size.

Search the selected area around the cursor by default, independently of the
receiver. For explicit wider searches enumerate blocks in the selected catalogue
range, return progress and allow cancellation. This first design still scans
block indexes for a nationwide search. Never label a capped scan complete.
An empty query skips text and vectors. A negative filter only skips literal work;
a semantic query may still match POIs there. Stream rows into a 32-entry heap
and copy names before page eviction. Rank literal matches at 101, then cosine
>= 0.30 rounded to integer percent, descending. Break ties by distance then
source ID. Use checked 64-bit squared distances locally. Across zones compare
in a common geodetic frame. Never subtract coordinates from different origins.

## Shared semantic rows (layer 6)

Use the pack's lowest catalogue block and leaf 0. One dictionary per logical
pack. Only combine shards with the same vocabulary revision. The 64 concepts,
normalization and query blending follow [preview vectors](maps-vectors.md).
Deduplicate exact little-endian FP32 rows across facilities and aliases.
Reject nonfinite components and non-unit vectors except the all-zero POI row.
Assign IDs 0..65534 by lexicographic row bytes, split the pack before overflow.
Do not assume matching row numbers across packs.

* Ordinals 0..D-1 are VEC2 chunks. Header magic[4], u16 rows, u16 dimension=64,
  u32 first ID, u32 total unique rows, then 48 zero bytes. D = ceil(total/127),
  first ID = ordinal × 127. Pack 127 rows in every nonfinal chunk. Each row is
  256 bytes. Use a 64-byte-aligned destination. Check total and first ID
  consistency, exact byte count and each referenced ID before dispatch.
* Subsequent ordinals are ALI2 chunks, stride 4. Each row stores u16 row ID,
  u16 byte count. Concatenate corresponding normalized UTF-8 aliases in aux in
  row order, 1..255 bytes each, no NUL. Sort by alias bytes; reject duplicates
  and zero vectors. Process the longest match first as in the current scorer.
  A missing layer means literal-only search. A corrupt dictionary invalidates
  scores for the entire query; restart in literal mode with a warning or fail
  explicit QPU mode. Never mix ranked and unranked partial lists.

Score unique rows directly on NEON/QPU, gather by POI row ID in the ranker.
Keep each input pinned until completion. Cache scores with pack ID, generation,
dictionary revision and query. Bound the cache, recomputing evicted pages on
demand. A separate 32 KiB score cache holds 8,192 FP32 scores.

Sizing exercise from local preview VEC1 bytes (before new alias normalization,
outer alignment, directory and checksums). One ALI2 and two VEC2 chunks plus
the two-byte references already in POI2 cost 55,361 bytes for Tokyo (1,238
places, 188 unique rows, 367 aliases) and 45,713 for Sapporo (1,150, 151,
367). Original VEC1 sizes were 428,512 and 405,984. Remeasure after conversion.

## Walking topology (layers 5 and 8)

Build the graph before clipping geometry. Retain disconnected components.
Connect intersections using shared traversable OSM nodes, never projected
proximity or an apparent crossing. Preserve the current pedestrian access
filters and steps flag. Encode each allowed direction explicitly. A node
keeps one owner leaf. For cross-zone arcs project its actual geographic
endpoints separately and compute cost before quantization. Graph segments
may cross empty leaves without introducing new junctions.

GRF2 chunks (layer 5) hold complete outbound adjacency lists. Vertex stride
16: u64 node ID, u16 east, u16 north, u16 first arc, u16 degree. Sort vertices
by ID within a leaf across chunks. Aux contains packed 8-byte directed arcs
in vertex order: u16 target, u16 flags, u32 distance in decimetres. Bit 0
selects a remote target, bit 1 indicates steps. Local target is a vertex
index in this chunk. Remote target indexes the corresponding LNK2 chunk.
Require positive distances rounded once, minimum one decimetre, contiguous
arc ranges and exact end. A sink may have degree zero.

LNK2 (layer 8) shares the source leaf and GRF2 ordinal. Omit it only if
that GRF2 has no remote arcs. Layer 8 uses the sparse ordinal exception
in the pack directory. A referenced but missing chunk is an error.
Stride 24, fixed-only: u64 destination node ID, i32 destination
block east, i32 block north, u8 zone, u8 leaf, u16 GRF2 ordinal, u16 vertex
index, u16 reserved. Deduplicate targets within each source chunk. The
destination node ID must agree with the resolved row. This covers another
chunk of the same leaf and another zone or pack identically. To avoid
circular sizing, budget every arc as remote when partitioning vertices,
then resolve references in a second pass. Require both chunks to fit,
report single-vertex overflow explicitly.

Snap within 125 m across all intersecting leaves, including neighbours, and
break distance ties by ID. Keep search state separate from evictable pages.
Reuse the indexed Dijkstra heap with checked u64 path costs and dense handles
for visited vertices. Cap at 8,192 discovered nodes in the initial version;
report limit exceeded separately from unreachable. An absent required
neighbour, invalid link, cancelled query or short result buffer returns no
partial path. Distinguish incomplete coverage from a disconnected graph.
Keep the simulated Tokyo fix and route unchanged during remote previews.
This supports local walks in nationwide coverage. Long-distance routing
needs a later portal-distance index validated against full-graph shortest paths.

## Integration gates

* Target a shared eight-page decoded cache (256 KiB), pin at most three pages
  at a time. Search and routing are sequential foreground operations. Budget
  a separate 512 KiB workspace: for routing 8,192 × 32 bytes of handles and
  distances, 16,384 × 8 bytes for hash slots and 8,192 × 2 for heap entries
  leave 112 KiB for path output and scratch. For search, stream alias pages,
  copy bounded result names and release them when the dialog closes.
* Cross-check filter vs exhaustive search, one-character kana, mixed case,
  missing readings, malformed UTF-8, empty and multi-term queries. Compare
  exact IDs, rank bands and scores to scalar VEC1, including ties and zero rows.
* Compare partitioned and full graphs across negative coordinates, exact leaf
  edges, corners, zones, same-leaf spill, bridges, one-way edges, isolated
  islands, missing packs, stale references and interrupted updates.
* Measure cold and warm SD bytes, seeks, p95 latency, evictions and peak RAM
  for Tokyo to Sapporo and back. Use QEMU for correctness. Do not estimate
  device latency from emulated DMA.
