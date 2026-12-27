"""Create the optional on-demand street layer from a local Maps extract."""
import argparse
from pathlib import Path
import struct

HEADER = struct.Struct("<4sI")
ENTRY = struct.Struct("<II")
GRID = (6, 5)
SIDE = 256


def cell_mask(west, south, east, north):
    """One bit per intersecting 256 m cell, southwest cell first."""
    mask = 0
    for y in range(GRID[1]):
        bottom = y * SIDE - 640
        if north < bottom or south >= bottom + SIDE:
            continue
        for x in range(GRID[0]):
            left = x * SIDE - 768
            if east >= left and west < left + SIDE:
                mask |= 1 << (y * GRID[0] + x)
    return mask


def pack(source):
    if len(source) > 192 * 1024:
        raise ValueError("oversize input")
    records = []
    pos = 0
    while pos < len(source):
        if len(source) - pos < 4:
            raise ValueError("truncated header")
        kind, value, n = struct.unpack_from("<BBH", source, pos)
        end = pos + 4 + 4 * n
        if kind not in range(1, 9) or not 2 <= n <= 128 or end > len(source):
            raise ValueError("invalid record")
        if kind <= 3 and n < 3:
            raise ValueError("short polygon")
        if kind == 8 and (n != 2 or not 1 <= value <= 7):
            raise ValueError("invalid landmark")
        xs, ys = zip(*struct.iter_unpack("<hh", source[pos + 4:end]))
        if min(xs) < -700 or max(xs) > 700 or min(ys) < -530 or max(ys) > 530:
            raise ValueError("geometry outside the Tokyo layer")
        if kind != 7:  # the GNSS walk lives in tokyo.bin
            mask = cell_mask(min(xs), min(ys), max(xs), max(ys))
            records.append((kind, mask, source[pos:end]))
        pos = end
    if not records:
        raise ValueError("no map geometry")
    # Group adjacent features within each pass to improve cache locality.
    records.sort(key=lambda r: (r[0], r[1] & -r[1]))
    index = bytearray(HEADER.pack(b"CZT1", len(records)))
    data = bytearray()
    for _, mask, record in records:
        index.extend(ENTRY.pack(mask, len(data)))
        data.extend(record)
    return index + data


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    result = pack(args.source.read_bytes())
    args.output.write_bytes(result)
    print(f"{args.output}: {HEADER.unpack_from(result)[1]} indexed features, {len(result)} bytes")
