"""Measure separate compressed facility and graph streams on local OSM extracts."""
import argparse
from pathlib import Path
import struct
import tempfile
import zlib

import japan_walk as walk


def packed(data):
    stream = zlib.compressobj(9, wbits=-15)
    return len(stream.compress(data) + stream.flush())


def measure(root):
    facilities = graph = combined = cells = 0
    index = (root / "walk.idx").read_bytes()
    for _, _, offset, code, size, crc in walk.ROW.iter_unpack(index[walk.INDEX.size:]):
        with (root / f"w{code >> 22:03d}.bin").open("rb") as shard:
            shard.seek(offset)
            blob = shard.read(code & ((1 << 22) - 1))
        data = zlib.decompress(blob, -15)
        if len(data) != size or zlib.crc32(data) != crc:
            raise ValueError("invalid cell")
        _, count, vertices, edges = walk.CELL.unpack_from(data)
        cut = walk.CELL.size + 4 * (vertices + edges)
        if count:
            facilities += packed(struct.pack("<4sI", b"POI2", count) + data[cut:])
        if vertices:
            graph += packed(struct.pack("<4sII", b"NET2", vertices, edges)
                            + data[walk.CELL.size:cut])
        combined += len(blob)
        cells += 1
    # Two offset, packed size, raw size and CRC descriptors per shared key.
    return cells, combined + len(index), facilities, graph, facilities + graph + 16 + 36*cells


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("sources", nargs="+", type=Path)
    args = parser.parse_args()
    print("margin cells JWA1_bytes POI_payload graph_payload split_with_index")
    for margin in (0, 100, 200):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp) / "walk"
            walk.build(args.sources, root, margin)
            print(margin, *measure(root))
