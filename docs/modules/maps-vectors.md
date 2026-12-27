# Offline place vectors

On a PC, build the sidecar from the exact [places file](maps-places.md)
that will go on the card. Rebuild both files together when updating a map.
Keep both in ignored storage and follow the [Maps data rules](maps.md).

```sh
python3 -B tools/maps/vectors.py build/maps/places.bin build/maps/vectors.bin
python3 -B tools/maps/test_vectors.py
```

The converter uses a fixed vocabulary of 64 concepts. Each concept has one
primary axis and a short list of weaker associations. Category cues receive
more weight than English names. Japanese names support embedded words.
For example, a bakery has a strong bread component and a weaker snack
component. A snack query can therefore find bakeries, confectioners and
cafes. English and Japanese aliases share profiles, including `coffee`,
`こーひー`, `こおひい`, `きっさてん` and `かふぇ`. Try `ひとやすみ`,
`おなかすいた` or `おみやげ` for broader intents. Kana aliases use
hiragana in the file.

This is a hand-authored vocabulary. Unknown facilities get zero vectors.
Similarity can suggest places to explore. It cannot confirm services,
availability, access or opening hours. No model download or training is
required.

The little-endian header consists of four ASCII bytes `VEC1`, a 32-bit
place count, a 32-bit alias count and the FNV-1a 32-bit checksum of the
entire POI1 file. Next come 64 FP32 components per place in POI1 order,
then one 48-byte NUL-padded UTF-8 alias and 64 FP32 components per
dictionary entry. All nonzero vectors have unit length before rounding.
The checksum detects stale pairings. It does not authenticate data.

The Python tests cover binary layout, normalization, aliases, ranking
examples and invalid inputs. Backend agreement and timings on physical
hardware require separate device tests.
