"""Reorder local Tokyo trial payloads without changing the logical tile index.

Run python -B repack.py INPUT OUTPUT after pack_tokyo.py. Distinct output and
input directories are required. No decoding, downloads or device access.
"""
import argparse
from pathlib import Path
import struct
from zlib import crc32

if __package__:
    from .pack_tokyo import BOUNDS, ENTRY
else:
    from pack_tokyo import BOUNDS, ENTRY

PAGE = 4096
BUILDINGS = 7


def morton(x, y):
    # Bias by the local lower corner before interleaving signed coordinates.
    return sum((((x >> i) & 1) | (((y >> i) & 1) << 1)) << (2*i) for i in range(16))


def repack(source, destination):
    if source.resolve() == destination.resolve():
        raise ValueError("use a separate output directory")
    idx = bytearray((source / "map.idx").read_bytes())
    raw = (source / "d0000.bin").read_bytes()
    side = (source / "bounds.bin").read_bytes()
    trip = (source / "trip.bin").read_bytes() if (source / "trip.bin").exists() else None
    entries = list(ENTRY.iter_unpack(idx))
    bounds = list(BOUNDS.iter_unpack(side))
    if not entries or len(entries) != len(bounds):
        raise ValueError("inconsistent index and bounds")

    data = bytearray()

    def append(payload, references):
        data.extend(bytes(-len(data) % 8))
        for i in references:
            struct.pack_into("<I", idx, i * ENTRY.size + 20, len(data))
        data.extend(payload)

    # Compare the complete records, including building ID, geometry and shading.
    # The CRC alone is not an identity. Roads and labels keep their relative order.
    shared = {}
    for i, entry in enumerate(entries):
        offset, size, digest = entry[-3:]
        payload = raw[offset:offset + size]
        if size <= 8 or size > 32768 or len(payload) != size or crc32(payload) != digest:
            raise ValueError(f"bad chunk {i}")
        if entry[2] == BUILDINGS:
            if payload[:4] != b"B3D2" or entry[3] > 3:
                raise ValueError(f"bad building {i}")
            shared.setdefault(payload, []).append(i)
        else:
            append(payload, [i])
    if not shared:
        raise ValueError("no buildings")

    # LOD0 only | shared 0+1 | LOD1 only | shared 2+3. This keeps the
    # working sets of both nearby levels contiguous when zoom changes.
    left = min(bounds[refs[0]][0] for refs in shared.values())
    bottom = min(bounds[refs[0]][1] for refs in shared.values())

    def order(item):
        _, refs = item
        levels = {entries[i][3] for i in refs}
        x, y, _ = bounds[refs[0]]
        return min(levels), max(levels), morton(x-left, y-bottom), refs[0]

    data.extend(bytes(-len(data) % PAGE))
    near = len(data)
    far = None
    for payload, refs in sorted(shared.items(), key=order):
        if far is None and min(entries[i][3] for i in refs) >= 2:
            data.extend(bytes(-len(data) % PAGE))
            far = len(data)
        append(payload, refs)
    data.extend(bytes(-len(data) % PAGE))

    for i, entry in enumerate(ENTRY.iter_unpack(idx)):
        off, size = entry[-3:-1]
        start = entries[i][-3]
        if raw[start:start+size] != data[off:off+size]:
            raise ValueError(f"changed payload {i}")
    destination.mkdir(parents=True, exist_ok=True)
    for name, buf in (("d0000.bin", data), ("trip.bin", trip), ("bounds.bin", side),
                      ("map.idx", idx)):
        if buf is not None:
            (destination / name).write_bytes(buf)
    print(f"SD bytes {len(raw)} -> {len(data)}; "
          f"unique B3D2 {len(shared)}/{sum(map(len, shared.values()))}; "
          f"building pages {(len(data)-near)//PAGE}")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("destination", type=Path)
    args = parser.parse_args()
    repack(args.source, args.destination)
