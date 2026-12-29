# Type-aware PLATEAU experiment

Source: Project PLATEAU, MLIT Japan, 2025 LOD2 building tiles for Chiyoda,
Minato, Sumida, Shinjuku and Taito. See landmarks.json for the five exact
asset URLs, GML IDs and checksums. Keep all inputs, generated geometry and
captures local under ignored build directories. No building names or IDs
participate in the classification.

From tools/maps/trial, with a scratch directory in LAB, Python 3.10+,
Pillow 10.1+, Node and an approved local Three.js glTF Draco decoder:

```sh
python -B fetch_landmarks.py "$LAB/src" --fetch
node decode_landmarks.cjs "$DECODER" "$LAB/src" "$LAB/ecef"
python -B landmark_pack.py "$LAB/ecef" "$LAB/out"
python -B test_landmark_lod.py
```

Omit --fetch to verify an existing download. The decoder adapter only
handles the pinned tiles. The untouched source remains in src, decoded
triangles in ecef. Reference mN_0.bin is the same 1/8 m grid as the other
variants. Weld coincident points, drop collapsed triangles and deduplicate
same-winding faces on both sides. The Senso-ji hall contains two copies
of the same 40 faces. B3D2 byte counts include the 8-byte chunk header
and alignment, excluding the SD index, page padding and textures. These
standalone chunks are centred at zero for measurements.

Each zoom derives directly from the reference. Classify by height, upper
width, slope fraction and elongation. Weight the quadric error by projected
outlines, relative and absolute height, then protect sloped roofs, high-rise
crowns, spire platforms or long walls as appropriate. The budget is soft.
The heuristic does not guarantee manifold output or preserve texture seams.
Run pack_tokyo.py with the extra --typed-lod flag to apply the same reducer
to the station trial's existing seeds and LOD1 records. The four seeds are
already simplified. Keep the ordinary trial as a baseline and regenerate
its manifest separately. The five-site samples are independent of that pack.

### Optional screen-space experiment

Pass --screen-lod to landmark_pack.py or pack_tokyo.py to try extra
edge collapses after typed simplification. This implies --typed-lod for
pack_tokyo.py and requires Pillow. Keep the default for bulk conversion.
Use a separate output directory. Neither the B3D2 format nor the source
model changes.

The pass tests 8 bearings and 4 pan offsets. It only considers edges
whose projected endpoints coincide in at least a quarter of those views
and differ by at most one pixel per axis in every view. It retries with
smaller reductions (20%, 5%, 1% targets), keeping the existing topology
checks and extrema. Against the typed mesh, 8 held-out bearings at 3
offsets must each retain at least 0.995 full silhouette IoU, with pooled
shade MAE at most 1 per offset. Empty pairs reject a candidate. This
samples camera positions and does not guarantee identical LCD pixels.
metrics.json includes typed_triangles for attempted passes and
screen_worst_iou and screen_shade_mae for accepted changes.

In the five-site experiment across 1, 2, 4 and 8 m/px, standalone B3D2
LOD payloads totalled 151052 bytes before and 149980 after. The extra
pass cost about 4.6 times the original simplification time including
the typed pass, excluding decoding, packing and report generation.

compare*.png and metrics.json use an approximate painter rasterizer. Evaluate
at 15 + 45k degrees between the eight outline sampling bearings. Report both
whole-building and 320 by 106 viewport intersection over union. Centre the
view using the original height and XY bounds. A wide base can belong to the
same GML object as a tower. No background, labels or textures are drawn.

## Hardware

Build from CardputerOS with MAPS pointing at this checkout:

```sh
python tools/mkelfapp.py -I "$MAPS/apps/maps" -o "$LAB/lmtrial.elf" "$MAPS/tools/maps/trial/landmark_elf.c"
```

Use czterm to put the ELF in /sd/apps and m{0..4}_{0,2,4}.bin in
/sd/apps/data/lmtrial. Use a fresh test directory. Run elf scan, grant
only GPU to lmtrial, then elf run lmtrial. On a clock-bench build set
benchclock 250 before launch and benchclock dynamic afterwards. Wait for
the launcher. Retrieve v3d.txt and the 20 v*.raw files to LAB/run.
Run from tools/maps/trial:

```sh
python landmark_results.py "$LAB/run" "$LAB/run/v3d.txt" --prefix v
```

Additional trace paths pool repeated runs. One warm-up sweep per variant
captures the first view. Six timed sweeps alternate which variant goes first.
The median is computed over 8-view averages. Time includes projection, GL
submission, completion and keyed blit. It excludes opening/reading the SD
chunk, writing captures, roads, UI and LCD transfer. SD rows are single
open/read/close samples per variant and scale, sensitive to cache state.
This reference ELF uses classic GL. Keep its timings separate from
the layer renderer and from earlier firmware with CPU-only extended GL.

For a kernel build with CZ_MAP_SD_TRIAL, CZ_MAP_BENCH and CZ_V3D_STALL_BENCH,
add CZ_MAP_LANDMARK_BENCH for lmtrace [capture] using map_gl.c. Put chunks
in /sd/lmtrace and close Maps first. Save the serial output through end 0
and retrieve p*.raw. Omit --prefix v in that case. Extra draw columns are
submission time, blit time, batch count, binning and rendering microseconds.
The ordinary firmware does not enable this optional harness.

## Results on Cardputer Zero, build 4d91b26ee4f6b060

Classic V3D, 250 MHz target, two launches. All 20 captured buffers matched
between launches. Time is ms/view. IoU below is the PC full silhouette at
2 m/px across eight bearings. Source order matches file numbers.

| Site | Vertices at 2 | Bytes at 2 | IoU | Time at 2 | Time at 4 |
|---|---:|---:|---:|---:|---:|
| Tokyo Station | 1623 → 883 | 31800 → 15680 | 99.32% | 3.050 → 2.499 | 2.568 → 2.208 |
| Tokyo Tower | 232 → 172 | 5100 → 3780 | 98.96% | 1.983 → 1.874 | 1.888 → 1.749 |
| Tokyo Skytree | 1083 → 755 | 23824 → 16608 | 99.78% | 2.999 → 2.671 | 3.311 → 2.613 |
| Tokyo Metropolitan Government | 946 → 433 | 19912 → 8628 | 99.82% | 2.793 → 2.361 | 2.412 → 2.058 |
| Senso-ji main hall | 27 → 22 | 512 → 480 | 100% | 1.492 → 1.490 | 1.491 → 1.487 |

The repacked 180-building trial grew from 1220608 to 1232896 bytes.
At 2 m/px the predicted submission count fell from 1988 to 1751 faces.
At 8 m/px it rose from 1389 to 2113 relative to the coarse convex hull.
Keep the new policy opt-in while evaluating a distant-view fallback.

## Extended ELF GL comparison

Use the same mkelfapp command with `-D LM_EXTENDED` for the current
Maps layer renderer in map_gl.c. The kernel must export the GL layer API.
For comparisons with the older VBO renderer, build each ELF from its
matching source revision. Use the same model files, GPU grant and clocks.
The trace retains the old count of nondegenerate triangles intersecting
the viewport bounds for comparison. All triangles are sent to GL.
Collect elfgl.txt and p*.raw into separate before and after directories.
This shorter test uses a fixed 15-degree view, one warm-up and four timed
draws per variant, alternating order. Run:

```sh
python compare_elf.py "$LAB/before" "$LAB/after"
```

The script checks submission counts, backend statistics and output masks.
V3D ERRSTAT is recorded verbatim. Bits 12-14 are the known idle/cache
indications described in the CardputerOS V3D driver. Other bits fail
the comparison. Last-submit counters are sticky within a process.
The extended ELF firmware comparison is separate from the classic
eight-heading test. These are single-building times with a keyed blit,
excluding initial shader preparation, SD and LCD transfers.

Cardputer Zero, V3D target 250 MHz, 4d91b26ee4f6b060 to a03e886ef7deeb22.
All entries below are median ms per draw at 2 m/px. IoU compares the
CPU and V3D occupied pixels on the original geometry at this heading.

| Site | Original CPU → V3D | Simplified CPU → V3D | IoU |
|---|---:|---:|---:|
| Tokyo Station | 1243.262 → 1.986 | 846.155 → 1.790 | 99.17% |
| Tokyo Tower | 685.256 → 1.668 | 566.913 → 1.631 | 99.48% |
| Tokyo Skytree | 1701.144 → 2.005 | 1449.409 → 1.904 | 99.09% |
| Tokyo Metropolitan Government | 1568.211 → 1.962 | 1143.337 → 1.803 | 99.64% |
| Senso-ji main hall | 75.823 → 1.523 | 75.816 → 1.523 | 99.55% |

At 4 m/px the smallest IoU was 94.86% for the simplified station.
All 20 hardware images matched on a second launch. Pixel output differs
between renderers at boundaries and in colour quantization.

## Profiling composition on V3D

Add both `-D LM_EXTENDED -D LM_PROFILE` to mkelfapp on each revision
(use the same instrumented harness with the old map_gl.c). Retain the
trace and 20 captures per run. Compare with
`python compare_elf.py --profile old_dir new_dir`. This checks exact
RGB565 equality and records separate median submit and blit times in
comparison.json. The synchronous trial verifies the actual composite
against the source over a known background outside the timer during
warm-up. Error 6 indicates a bad composite.

The building layer keeps its projected envelope across retained batches
and intersects it with the caller's clip at flush. Road quads select
the full layer. No cropped copy is allocated. At 250 MHz on Cardputer
Zero the mean of the 20 per-condition medians fell from 1776 to 656 us
with the new OS and app. With just the app change it was 712 us and
with just the OS change 1710 us. These figures exclude LCD and SD.
The full road and building replay did not show a corresponding speedup.


## Driver-managed bounds

The application now hands the full image to the keyed compositor. The
GL implementation derives an envelope for supported position transforms
and preserves the caller's clip. Older drivers can still composite the
whole image. Black is transparent here, so a colour-replacing framebuffer
blit would change the result.

For the baseline use Maps 3d37e8f and OS 2be7788. For the new build
compile the same LM_EXTENDED and LM_PROFILE flags without LM_NC. To
measure the contribution of the cached output on the new kernel, also
build with LM_NC. Use separate output directories for each run.

Cardputer Zero, 250 MHz target, mean of 20 medians in microseconds.
All 20 reference images matched on both final launches.

| Configuration | Draw including keyed composition | Composition |
|---|---:|---:|
| Application bounds, uncached ELF buffers | 656.60 | 287.80 |
| GL bounds, cached vertex buffer, uncached output | 703.40 | 305.02 |
| GL bounds, cached vertex buffer and output | 469.85 | 53.00 |

The kernel's full-map replay already had a cached target. Including SD
and LCD, modes 6 and 9 each took about 0.35% longer over 96 frames
(one timed pass per mode). All verification frame hashes matched.
