# Maps on VideoCore IV

`cz_map_qpu` scores 1–2,048 row-major 64-dimensional FP32 place vectors
against one query. With unit-length vectors the dot product gives cosine
similarity. The function returns zero on success. Discard all scores on a
negative result, including batches that completed before a later failure.
The backend is hardware-only and reports `-CZ_ENODEV` under QEMU.

The CPU transposes 16 places into 64 rows of 16 lanes in a non-cacheable
DMA buffer, padding the final batch with zeroes. A single QPU executes
258 instructions per batch. Each of eight VPM loads transfers 512 bytes.
The uniform stream supplies the bus address of each block followed by eight
query coefficients. Each lane accumulates 64 separate FP32 products into
r0. The final uniform points to a guarded 64-byte output row. The store
wait precedes the host interrupt, thread end and two delay slots.

The driver serializes each job with the renderer. Maps yields between jobs.
An ambiguous completion or damaged guard retains the DMA allocation and
disables subsequent Maps QPU calls until reboot. See the CardputerOS QPU Lab documentation
for firmware prerequisites. The 1,238-place snapshot needs 78 mailbox calls.
`launch_us` sums the elapsed time inside `cz_vc_launch_one`, including
firmware, DMA and execution. Use the full scan time to compare with NEON,
including setup, transposition, output checks and CPU copies.

The standalone host check decodes the emitted instructions and replays
the known arithmetic schedule with CPU floats. It exercises full and
partial batches, uniform order, output boundaries, timing aggregation
and timeout quarantine. Run from the repository root.

```sh
mkdir -p build/maps-host
cc -std=gnu11 -Wall -Wextra -Werror -Iinclude -Idrivers/vc \
  tests/host/maps/qpu_verify.c -lm -o build/maps-host/qpu_verify
build/maps-host/qpu_verify
```

On MSYS2 UCRT64 add `-D_SSIZE_T_DEFINED` for the project's local ssize_t.
Hardware VPM timing, firmware support, numerical agreement and performance
remain unverified. Compare the real scores against the scalar reference
before interpreting any hardware timings.
