# OSM geometry and map labels (draft)

This PC conversion proposal complements [storage](maps-storage.md) and
[pack layout](maps-pack.md). It does not change the current CZT1 reader.
The 320 × 106 map viewport has one detail level per frame. National and
regional overviews retain their own generalization. No extreme zoom is
required.

## Identity and coordinates

Use these unsigned 64-bit source IDs across layers. The high two bits are
00 for OSM nodes, 01 for ways, 10 for relations and 11 for synthetic objects.
The low 62 bits are the positive source number. Reject overflow. Zero is
reserved for a missing reference. For generated IDs keep a persistent,
catalogue-wide allocation manifest keyed by dataset, source key and role.
Assign new numbers in sorted order after existing numbers, retain tombstones
and never reissue a number. Generate the manifest before subdividing Japan.
A source can have several styles and fragments. A feature ID alone is
insufficient as a draw deduplication key.

For plane zone 1–19 use JGD2011 projected metres, **east then north**
(Japanese Y then X). Convert OSM, GNSS and PLATEAU to the same horizontal
frame. Round both axes to nearest 1/8 m, ties to even. For each signed
coordinate Q in eighths use mathematical floor division.

```
block = floor(Q / 32768)
leaf  = floor(Q / 2048) - 16 * block
local = Q - 32768 * block - 2048 * leaf
```

At Q = -1 this yields (-1, 15, 2047). Own points in half-open cells.
A clipped edge may end at 2048. Promote to signed 64-bit before reconstructing
global positions. Subtract the camera origin before float conversion. Keep
fractional coordinates through the shared viewport transform to prevent
independent rounding at cell boundaries.

Choose one plane zone for the whole view. Generate the same source features
in both projections within a 2048 m halo along zone boundaries. At 8 m/px
even the rotated half-diagonal is under 1350 m. Bound extra label, stroke
and artwork reach to 640 m per side. If coverage is incomplete at the edge
of an installed pack, show a gap or an overview and retain navigation
state. Do not draw overlapping zones together. A change of zone invalidates
projected camera, cached vertices and label locations. Keep the GNSS fix
and saved places in geographic coordinates. Test east/west and north/south
orientations with known control points, including Tokyo and Sapporo.

## Payload encoding

A decoded chunk contains exactly one leaf, layer and LOD, plus its ordinal
in the [directory](maps-pack.md). All numbers are little-endian. Each
chunk begins with 8 bytes, ASCII `GEO2` (layer 1) or `LBL2` (layer 2),
u16 record count, u16 zero. Then follow exactly that many complete,
four-byte-aligned records, no trailing data. Never split a record across
32 KiB chunks. Zero all reserved fields and padding. Use checked lengths,
unaligned little-endian reads and bounds checks before submitting anything.

### GEO2 records

| Offset | Type | Meaning |
|---:|---|---|
| 0 | u64 | Source ID |
| 8 | u16 | Fragment ordinal, zero-based within (leaf, LOD, source, style), across chunks |
| 10 | u8 | Style |
| 11 | i8 | OSM layer, -128 through 127 |
| 12 | u8 | Primitive, 1 line strip, 2 indexed triangle fill |
| 13 | u8 | Flags, bit 0 bridge, 1 tunnel, 2 preceding segment, 3 following segment |
| 14 | u8 | Vertex count V, 2–128 for lines, 3–128 for fills |
| 15 | u8 | Triangle count T, 0 for lines, 1–255 for fills |
| 16 | V × 4 | u16 east, u16 north, both in 0–2048 |

For lines append one (i16 east, i16 north) direction per set continuity
bit, preceding then following. Both point in traversal order and are
normalized by dividing by their largest absolute component, multiplying
by 32767 and rounding to nearest. Reject zero vectors. For fills append
3T local u8 indices below V, each triple counterclockwise before screen
projection. No continuity bits on fills. Pad to four bytes. A six-vertex,
four-triangle fill consumes 52 bytes. The maximum fill is 1296 bytes.
A size check using the existing Tokyo input gives 351 closed fills
and 359 lines. Assuming a simple ring with V distinct positions per
fill, drop the repeated closing point and budget V-2 triangles. These
records alone would take 42,244 bytes including padding against 26,368
bytes for the corresponding preview records. This estimate excludes
clipping, labels, index, extra LODs and compression. The proposed format
trades capacity for stable identity and PC tessellation. Measure actual
reads before adopting it. In particular, benchmark an implicit fan for
verified convex pieces and a chunk-local ID table for split features.

Initial styles are 1 park/vegetation, 2 water, 3 building footprint,
4 rail, 5 street, 6 major road, 7 walking path and 8 pedestrian area.
Styles 1–3 and 8 are fills. Others are lines. Exclude indoor-only objects
from this surface map. Preserve signed `layer`, defaulting to 0, +1 on
bridges or -1 in tunnels if missing. Report conflicting flags or out-of-range
layers to the converter. Road access, routing levels and connectivity come
from routing data. A projected crossing does not imply an intersection.

### LBL2 records

| Offset | Type | Meaning |
|---:|---|---|
| 0 | u64 | Source ID |
| 8 | u16 × 2 | Anchor east and north, both below 2048 |
| 12 | u8 | Priority, larger first |
| 13 | u8 | Class, 1 place, 2 station, 3 road, 4 attraction, 5 other |
| 14 | u8 | UTF-8 byte length L, 1–96 |
| 15 | u8 | Zero |
| 16 | L bytes | Display text, no NUL or control characters, padded to four bytes |

Store the chosen short display name directly to avoid opening search files
while panning. Reject invalid UTF-8. Choose an interior anchor outside holes
or a point on the source line before clipping. Emit once per source per LOD.
Query an expanded viewport for anchors, cap the rendered width to 144 px,
and place text horizontally after geometry. Reserve HUD and current-fix
rectangles first. Resolve collisions by descending priority then ascending
source ID. Resolve font fallback and truncation by glyph, never byte.

## Conversion order and rendering

1. Resolve complete ways and multipolygon relations across input shards
   by node ID. Reverse members as needed, classify nested rings by
   containment, subtract holes and retain islands. Suppress duplicate
   member fills only for the same represented semantic style. Report open
   rings, ambiguous branches and missing members. Never close a gap with a
   guessed edge.
2. Generalize shared boundaries once per scale before clipping. Lock
   junctions, bridge ends, label anchors on lines and shared vertices.
   Bound point-to-replacement-segment distance along each original chain,
   check winding, crossings and hole containment, and roll back unsafe
   edits. Recheck after quantization. Split self-intersecting or collapsed
   cases on the PC or report failure with the source ID.
3. Clip using a shared integer grid. Compute each boundary intersection
   from its original segment and reuse it in both cells. Use rational
   intermediate arithmetic and round once. Preserve all matching border
   splits. Tessellate areas including holes on the PC and verify total
   signed triangle area against the clipped solid. Partition triangle
   lists at V/T limits with local vertex remapping. Store no synthetic
   outlines along split edges.
4. Split long lines at cells and record limits. The next piece repeats
   the endpoint. Continue joins using direction fields. Only the outgoing
   piece draws a join, and only real endpoints get caps. Bound mitres and
   include stroke reach in the leaf query. Assign lines lying exactly on
   a boundary to the positive side. A stroke can extend into an adjacent
   leaf. Clip it to the viewport only.
5. Read required ordinals once per physical key. Stage draw references
   across visible leaves by signed layer, structure order (tunnel, normal,
   bridge), style, source ID, leaf and fragment. Render tunnels with
   subdued styling, and bridge decks before their road surfaces. Use
   consistent triangle edge ownership. Never alpha-blend the same fragment
   twice. Merge adjacent compatible batches across leaves. Pin pages only
   until the data is copied or the final direct GPU reader's fence signals.
6. For optional PLATEAU coverage, build an explicit many-to-many match
   table offline between OSM building IDs and catalogue-assigned building
   IDs. Require reliable footprint overlap in both directions on the group,
   including courtyard checks. Keep ambiguous groups in 2D. Suppress a
   matched style 3 fill only when all corresponding visible 3D chunks
   are validated and ready at the same generation. Exclude unmatched
   overlapping 3D substitutes. Restore all affected footprints on failure
   by replaying the scene before display. Distinguish height above local
   ground from absolute elevation.

## Initial tuning candidates

| LOD | m/px | View in metres | Simplification limit | Content |
|---:|---:|---|---:|---|
| 0 | 1 | 320 × 106 | 0.25 m | All eligible surface features |
| 1 | 2 | 640 × 212 | 0.5 m | Filter tiny isolated fills |
| 2 | 4 | 1280 × 424 | 1 m | Keep connecting streets and major buildings |
| 3 | 8 | 2560 × 848 | 2 m | Arterials, rail, water, large parks and landmarks |

These are proposed limits before grid rounding. Emit exactly one selected
geometry level and label level per frame. Duplicating every LOD can cost
more SD space than it saves in reads. Benchmark against resident CZT1 and
one-level geometry before fixing the thresholds. Never generalize the
route graph from a display LOD.

## Acceptance plan

Use synthetic corner crossings, negative coordinates, a rotated viewport,
a lake with a nested island, a bridge above two paths, a split road join,
a label centred on a border and a PLATEAU group with a missing chunk.
Assert no cracks, double caps, doubled fills or lost labels. Fuzz counts,
indices and lengths, including a truncated last ordinal. Fall back to the
next complete coarser coverage or overview on a bad geometry set.
Validate the same data at 1, 2, 4 and 8 m/px and across projection changes.
Record SD bytes, cold and warm page misses, submitted triangles, peak
memory and LCD frame intervals on hardware. No converter, reader or
hardware results are implied by this draft.
