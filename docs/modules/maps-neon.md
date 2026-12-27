# Maps CPU vector search

`cz_map_vectors` borrows an aligned VEC1 image with little-endian FP32
components and checks its length, POI1 row count and FNV-1a checksum.
Keep the image alive while searching. Each row must be normalized or zero.
Dictionary entries must have a terminated key and a unit vector.

`cz_map_query` accepts UTF-8 text, including an unsegmented hiragana
transcript such as `こーひーでひとやすみ`. It matches the longest known
Japanese alias at each position, folds full-width katakana into hiragana
and skips unrecognized characters. Latin tokens match whole aliases with
ASCII case folding. The query is the normalized sum of the matched vectors.
The return value counts matches. Zero means the caller should keep literal
search. This is a controlled vocabulary. Unknown shop names, homophones,
negation and transcription errors may lead to irrelevant matches.

`cz_map_scalar` and `cz_map_neon` score the same row-major FP32 matrix.
Each dot product has 64 terms. On AArch64, the NEON path uses four
independent 128-bit accumulators. Reduction order differs from the scalar
loop, so compare with a tolerance. Other hosts run the scalar fallback.

The stand-alone host tests cover corrupt headers and vectors, kana aliases,
longest matching, a 17-row tail and score buffer bounds. To also check the
locally prepared POI1 and VEC1 pair, run

```sh
sh tests/host/maps/run.sh build/maps/tokyo.bin build/maps/graph.bin \
  build/maps/places.bin build/maps/vectors.bin
```

Use the target board for timing. An x86 host cannot exercise the NEON
instructions and QEMU timing includes emulation overhead.
