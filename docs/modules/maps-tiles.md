# Offline street tiles

Run `python3 tools/maps/tiles.py build/maps/tokyo.bin build/maps/tiles.bin`
to index an existing local extract. Keep both files and the companion `trip.bin` from `tools/maps/fetch.py` in the same private SD
`maps/` directory. Rebuild all layers together when changing the extract.
See [Maps](maps.md) for data attribution and local setup. Keep generated
geometry and SD images out of the repository and release images.

The Tokyo window uses six columns and five rows of 256 m cells. Cell zero
starts at (−768, −640) metres and successive rows run west to east,
starting in the south. A feature occupies every cell intersecting its
bounding box. The viewport uses inclusive metre bounds. The caller includes
the margin for strokes and supplies a bounding box around a rotated view.

The little-endian CZT1 header contains the four ASCII magic bytes followed by
a 32-bit feature count. Each 8-byte index entry stores a 30-bit cell mask
in a 32-bit word and a 32-bit offset from the beginning of the payload.
The next offset or EOF gives the record length. Records use the street
format from Maps, grouped by kind and then by first overlapping cell.
The walk is omitted because the receiver reads the compact route in `trip.bin`. The full `tokyo.bin` is reserved for fallback.

Opening reads the header and validates the in-memory index. The renderer
visits a feature once if any of its cells is visible, including labels.
A least recently used cache holds eight 4 KiB pages of geometry read on
demand. A record that crosses a page boundary uses temporary storage.
Record pointers expire at the end of each callback. A read or validation
failure closes the packed layer and signals the caller to redraw from the
ordinary street file. The index and pages are released on app exit.

Run `python3 -B tools/maps/test_tiles.py` for synthetic tests covering shared
geometry, draw order, bounds, invalid records and labels. SD read cost and
cache efficiency require measurements on the board.
