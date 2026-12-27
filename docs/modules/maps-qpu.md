# Maps on VideoCore IV

`cz_map_qpu` scores 1–2,048 row-major 64-dimensional FP32 place vectors
against one query. With unit-length vectors the dot product gives cosine
similarity. The function returns zero on success. Discard all scores on a
negative result, including batches that completed before a later failure.
The backend is hardware-only and reports `-CZ_ENODEV` under QEMU.

Each launch packs up to eight groups of 16 places. The CPU transposes
each group into 64 rows in a non-cacheable DMA buffer, padding the tail
with zeroes. Up to eight workers share the groups. Each of eight
VPM loads per group transfers 512 bytes.
The uniform stream supplies the bus address of each block followed by eight
query coefficients. Each lane accumulates 64 separate FP32 products into
r0. The final uniform points to a guarded 64-byte output row. The store
wait precedes the host interrupt, thread end and two delay slots.

The driver serializes each job with the renderer. Maps yields between jobs.
An ambiguous completion or damaged guard retains the DMA allocation and
disables subsequent Maps QPU calls until reboot. See the CardputerOS QPU Lab documentation
for firmware prerequisites. The 1,238-place snapshot needs 10 mailbox calls.
`launch_us` sums the elapsed time inside `cz_vc_launch_group`, including
firmware, DMA and execution. Use the full scan time to compare with NEON,
including setup, transposition, output checks and CPU copies.

The Q key selects CPU, NEON or QPU transformation for city geometry
including roads, railways, polygons and PLATEAU footprints. Labels stay
on the CPU. The tile callback copies each record before returning so page
eviction cannot invalidate a batch. Each job transforms up to 256 points
on up to 12 workers. Two dot products per point use the same camera-relative
coordinates and Q14 rotation coefficients. Each axis produces a coordinate
and two plane bits. The CPU rejects a feature only when every point lies
outside a common plane. Conservative margins include line caps and raised
roofs. Final pixel bounds and roof extrusion remain on CPU.

The 4 key toggles the separate V3D road layer. The CPU expands a road
segment into two triangles using a perpendicular half-width and square
caps in 12.4 fixed point. A private queue retains at most 256 segments
across tile reads. The V3D buffer is filled at submission time. A failed
batch is redrawn with CPU lines and disables V3D roads. Railways and
navigation markings use CPU lines. Hardware coverage and cost are untested.
The renderer drains all prior V3D batches before launching a compute job.
Unavailable or failed projection falls back to CPU for the session until
the next manual selection. Set CZ_MAPS_BOXES=build/maps/plateau.bin for
the host suite to check the local boxes at four scales and ten headings.

An empty city search uses a two-row distance kernel on up to 12 workers.
The CPU centres place coordinates at the query origin. Each lane multiplies
each coordinate by itself and sums the squares. No coefficient uniforms
are needed. The result is one guarded row per group of 16 places.

## Worker layout

The private VC driver reads VPMBASE without writing it (AG100-R table 69).
The user reservation provides four 64-byte rows per unit, capped at 64 rows
and the reported physical capacity. A zero or insufficient reservation
prevents dispatch. Workers use aligned, disjoint stripes of eight rows for
search or two rows for geometry. Each worker has a control pair, instructions
and uniforms. Hardware mutex 51 protects DMA setup through completion.
Each nonfinal worker signals semaphore 15 after its last store. The final
worker consumes all signals before sending the only host interrupt. This
assumes a zero initial counter and exclusive use of semaphore 15 by Maps.
The legacy single-worker driver interface remains available for other jobs.
Hardware synchronization and initial firmware state still need verification.

The standalone host check decodes the emitted instructions and replays
the known arithmetic schedule with CPU floats. It exercises full and
partial batches, uniform order, output boundaries, timing aggregation
and timeout quarantine. Set CZ_MAPS_STREETS and CZ_MAPS_NORTH to the
Tokyo and Sapporo street files for the host suite. Run from the repository root.

```sh
mkdir -p build/maps-host
cc -std=gnu11 -Wall -Wextra -Werror -Iinclude -Idrivers/vc \
  tests/host/maps/qpu_verify.c apps/maps/view.c -lm -o build/maps-host/qpu_verify
build/maps-host/qpu_verify
```

On MSYS2 UCRT64 add `-D_SSIZE_T_DEFINED` for the project's local ssize_t.
Hardware VPM timing, firmware support, numerical agreement and performance
remain unverified. Compare the real scores against the scalar reference
before interpreting any hardware timings.
