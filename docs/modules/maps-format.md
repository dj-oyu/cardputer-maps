# Offline Maps storage contract

The device and PC now accept [CMP1 v1](maps-cmp1.md) and CMP1 v2
detail packs. V2 generation is opt-in. The bounded PC probe recognises
intermediate headers, but the city reader and installer reject that
profile pending a zoom-specific renderer. The intermediate zoom and
MCT1 catalogue sections describe planned extensions. Current national
installs use [JPZ1 and JWA3](maps-japan.md), independent of the 32 local
pack limit.
It supersedes the [experimental catalogue proposal](maps-pack.md).
Deploy a dual reader before enabling v2 output. Never rewrite installed
data at app startup. Keep conversion and installation on the PC.

## Version probe

Read the file size from the directory and read exactly that many bytes of
pack.bin once into a 128-byte buffer if the size is 96 or 128. No heap,
directory recursion, payload reads, text parsing or SD writes are needed
for a pack probe. For other lengths read at most eight bytes to distinguish
an unsupported version from a damaged known header. A filesystem may read more than one sector for metadata.
The first eight bytes identify the format. Trust the revision only after
the exact length, magic, version/length pair, CRC and fields pass.

All integers are little endian. CRC means CRC-32/ISO-HDLC (zlib.crc32).
It detects accidental damage and cannot authenticate the publisher.

| Offset | Field | Rule |
|---:|---|---|
| 0 | char[4] | CMP1, unchanged family magic |
| 4 | u16 | wire version 1 or 2 |
| 6 | u16 | exact file size 96 for v1, 128 for v2 |
| 8–67 | 60 bytes | v1 counts, lengths, CRCs, grid origin and bounds unchanged |
| 68 | u32 | data revision, 1 through 4294967295, scoped to ID |
| 72 | char[16] | v1 canonical ID, zero padded, matches directory ignoring ASCII case |
| 88 | u32 | v1 projection 0 or 9 |
| 92 | v1 only, u32 | CRC over [0,92), end of v1 |
| 92, 100, 108 | v2 only, three pairs of u32 | byte length then CRC of places.bin, vectors.bin, graph.bin respectively |
| 116 | v2 u32 | profile 0 detail, 1 intermediate |
| 120 | v2 u32 | reserved, must be zero |
| 124 | v2 u32 | CRC over [0,124), end of v2 |

The format number changes for incompatible interpretation, including
new mandatory features. The revision increases for any content, metadata
or format change under one ID. Compare unsigned, never wrap, and never
compare revisions across IDs. A revision is neither a date nor a firmware
version. Equal revision and identical header means no update is required,
not that the payload is intact. Equal revision with differing header is
a conflict. Reject lower revisions and unknown versions/profiles. Report
unsupported, corrupt and missing separately. Never guess v1 after failure.

## Integrity and loading

Keep v1 map.idx, bounds.bin, d0000.bin, trip.bin, GEO2, LBL2, B3D2,
256 m cells and 4 KiB page layout. Apply v1 scalar bounds to both headers.
Use v1 sidecar limits (POI1 up to 262148 bytes, VEC1 up to 1 MiB,
WRK1 up to 512 KiB). A zero length requires zero CRC and means absent.
A nonempty file may have CRC zero. Vectors require places.

1. The PC builds all files from one grid and input snapshot, validates
   structure, coverage, POI/vector binding and every CRC, then writes
   pack.bin last. Reject undeclared files. Never bless unknown legacy
   sidecars by computing a new CRC without establishing their provenance.
2. Discovery reads headers only. On mount check index and bounds sizes
   and CRCs, payload size, index ordering and spans before use. Validate
   chunks as loaded. No whole-payload CRC pass on the device.
3. For v2, read only declared pack-local sidecars. Check length, CRC and
   structure during first load. Never borrow Tokyo preview files. Disable
   a bad graph alone, bad vectors leave literal search, bad places disable
   both search paths. A bad trip disables simulation. Show the reason.
   Keep the map usable. V1 sidecars retain their legacy validation only.
   Drop cached results on unmount or replacement.

## Zoom and coverage

| m/px | Source | Rule |
|---|---|---|
| 0.25, 0.5, 1, 2, 4, 8 | detail | LOD 0, 0, 0, 1, 2, 3 |
| 16, 32, 64, 128 | intermediate | LOD 0, 1, 2, 3 |
| 250, 500, 1000, 2000 | JPM1 | regional, then national fallback |

An intermediate pack has its own ID, grid and revision. Use the detail
index with four GEO2 levels, LBL2 at 255, no buildings, trip or sidecars.
Retain major roads, rail, water and shorelines. Clip adjacent packs at
their coverage boundary. Assign a shared edge to its east or north
neighbour. Render the atlas underneath for missing coverage. Until
intermediate packs are deployed, use JPM1 above 8 m/px. Leave the current
JPM1 preview unchanged and separate from CMP1 version negotiation.
Preserve geographic centre, bearing, fix and destination across levels.
Never silently move the camera to a different town to enable detail.

## Identity, replacement and national coverage

A pack ID fixes profile, projection, geographic and projected origin.
Reject changes to those fields even at a higher revision. Extent changes
are allowed. Store new bookmarks and destinations as WGS84 latitude then
longitude (signed i32 decimal degrees times 10^7, nearest integer with
ties away from zero). Convert legacy local metres using the verified old
grid before replacement. Keep an unresolved original if conversion fails.
Mark out-of-coverage locations, never clamp or delete them. Reproject
when switching packs. Recompute routes only with a usable graph.

Stage and fully check a sibling directory on the same volume. Keep the
previous directory outside discovery until the replacement passes readback.
On interruption verify both copies on PC. Restore the last known good
copy if the new one fails. Never merge files across revisions. FAT does
not guarantee transactional renames.

A national install is a union of independently replaceable pack IDs.
Use a rebuildable PC-generated catalogue at /sd/maps/catalog.bin. The
device reads one page at a time. The existing 32 entries become a resident
cache limit only when the paged reader ships. Do not raise the installed
limit on the legacy reader.

* Page zero is 4096 bytes. Bytes 0–15 are little-endian 4sHHII, magic
  MCT1, version 1, page size 4096, record count and data page count
  (ceil(count / 31)). Bytes 16–4091 are zero. End each page with CRC
  over its first 4092 bytes. File length must equal (1 + pages) * 4096
  using checked 64-bit arithmetic.
* Data pages start with u32 zero-based page number and u32 record count
  (31 except the final page). At offset 8 store that many 128-byte
  records, one exact pack.bin each, padding v1 with 32 zeros. Zero all
  unused bytes before the page CRC. Sort globally by ASCII ID, unique.
  Use the embedded header for candidate coverage. On selection compare
  with the actual header before opening. Rebuild the catalogue after
  every install or removal and publish it last. A missing, stale or
  damaged catalogue permits streaming directory discovery.
* Keep search and walking graphs pack-local. Cross-pack routing requires
  explicit future junction links. Do not join nearby nodes by distance
  alone. National installation does not imply nationwide routing.

## Release gates

Run `python3 -B tools/maps/pack_header.py build/sapporo/pack.bin` for
a bounded PC probe. It accepts staging paths. Installation and discovery
must separately match the directory ID. Run `python3 -B tools/maps/test_pack.py`
for valid and damaged fixtures. Before switching
writers, run identical fixtures on the device reader, swap sidecars,
interrupt replacement, shrink coverage, and test adjacent packs, 33+
packs, stale catalogue entries and damaged pages. Measure cold and warm
SD reads and frame times at the four intermediate levels. The Tokyo and
Sapporo samples exercise distant switches only.
