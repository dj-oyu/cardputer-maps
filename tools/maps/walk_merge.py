"""Consolidate regional JWA2 downloads for SD, using merge.ids only at overlaps.

python -B tools/maps/walk_merge.py --out build/full build/kanto build/hokkaido
Pass extracts from the same OSM snapshot. Only vertex IDs join graphs.
"""
import argparse
from collections import Counter, defaultdict
from contextlib import ExitStack
import hashlib
import json
from pathlib import Path
import struct
import zlib

from japan_walk2 import (BORDER, INDEX, LIMIT, NET, NOTICE, POI, ROW, SHARD,
                         SHARD_HEADER, compress_layer)
from walk_subset import block, collect, records

PAIR = struct.Struct("<HH")
POINT = struct.Struct("<hh")
SIDE = struct.Struct("<HHI")


class NodeIDs:
    """Stream offsets only. Avoid loading a regional or national graph in RAM."""
    def __init__(self, file):
        self.file = file
        self.rows = {}
        size = file.seek(0, 2)
        file.seek(0)
        while header := file.read(SIDE.size):
            if len(header) != SIDE.size:
                raise ValueError("truncated merge.ids")
            x, y, n = SIDE.unpack(header)
            if (y, x) in self.rows or not 0 < n <= LIMIT or file.tell()+n > size:
                raise ValueError("invalid merge.ids record")
            self.rows[y, x] = file.tell(), n
            file.seek(n, 1)

    def read(self, key, count):
        if key not in self.rows or not 0 < count <= 65535:
            raise ValueError(f"missing or invalid node list at {key}")
        offset, n = self.rows[key]
        self.file.seek(offset)
        stream = zlib.decompressobj()
        raw = stream.decompress(self.file.read(n), count*8+1)
        if not stream.eof or stream.unused_data or len(raw) != count*8:
            raise ValueError(f"invalid merge IDs at {key}")
        ids = struct.unpack(f"<{count}Q", raw)
        if not all(ids) or len(set(ids)) != count:
            raise ValueError(f"invalid OSM identity at {key}")
        return ids


def decode_edges(data, start, count, chained):
    if not chained:
        if len(data) != start + count*PAIR.size:
            raise ValueError("invalid NET2 edge count")
        yield from PAIR.iter_unpack(data[start:])
        return
    pos = start
    while count:
        if pos+2 > len(data):
            raise ValueError("missing chain")
        n, = struct.unpack_from("<H", data, pos)
        pos += 2
        if not 0 < n <= count or pos+2*(n+1) > len(data):
            raise ValueError("invalid chain")
        ids = struct.unpack_from(f"<{n+1}H", data, pos)
        yield from zip(ids, ids[1:])
        pos += 2*(n+1)
        count -= n
    if pos != len(data):
        raise ValueError("extra chain data")


def merge_graph(key, parts, ids, stack, stats):
    points, edges, border = {}, set(), set()
    for src, lo, hi, desc in parts:
        blob = block(src, lo, hi, desc[4:], True)
        data = zlib.decompress(blob, -15)
        magic, nv, ne, nb = NET.unpack_from(data)
        start = NET.size + nv*POINT.size
        end = len(data) - nb*BORDER.size
        if not 0 < ne <= 524288 or nb > nv or start > end:
            raise ValueError(f"invalid graph at {key}")
        if src not in ids:
            ids[src] = NodeIDs(stack.enter_context((src/"merge.ids").open("rb")))
        nodes = ids[src].read(key, nv)
        for uid, loc in zip(nodes, POINT.iter_unpack(data[NET.size:start])):
            if points.setdefault(uid, loc) != loc:
                raise ValueError(f"inconsistent coordinates for OSM node {uid} at {key}")
        for i, uid in BORDER.iter_unpack(data[end:]):
            if i >= nv or uid != nodes[i]:
                raise ValueError(f"inconsistent border node at {key}")
            border.add(uid)
        for a, b in decode_edges(data[:end], start, ne, magic == b"CHN2"):
            if a >= nv or b >= nv or a == b:
                raise ValueError(f"invalid edge at {key}")
            edges.add((min(nodes[a], nodes[b]), max(nodes[a], nodes[b])))
    if len(points) > 65535 or len(edges) > 524288:
        raise ValueError(f"merged graph too large at {key}")
    local = {uid: i for i, uid in enumerate(points)}
    data = bytearray(NET.pack(b"NET2", len(points), len(edges), len(border)))
    for point in points.values():
        data.extend(POINT.pack(*point))
    for a, b in sorted((local[a], local[b]) for a, b in edges):
        data.extend(PAIR.pack(a, b))
    for uid in sorted(border):
        data.extend(BORDER.pack(local[uid], uid))
    stats["graph_unions"] += 1
    return data


def payload(key, pieces, layer, ids, stack, stats):
    parts = [p for p in pieces if any(p[3][layer:layer+4])]
    if not parts:
        return b"", 0, 0
    if len(parts) == 1:
        src, lo, hi, desc = parts[0]
        d = desc[layer:layer+4]
        return block(src, lo, hi, d, layer), d[2], d[3]
    if layer:
        data = merge_graph(key, parts, ids, stack, stats)
    else:
        labels = set().union(*(records(p, 0) for p in parts))
        data = POI.pack(b"POI2", len(labels)) + b"".join(sorted(labels, key=lambda p: (p[6:], p[:6])))
        stats["poi_unions"] += 1
    data, blob = compress_layer(data, stats)
    if len(blob) >= LIMIT or len(data) > LIMIT:
        raise ValueError(f"merged block too large at {key}")
    return blob, len(data), zlib.crc32(data)


def build(sources, out):
    cells, inputs = defaultdict(list), []
    stamp = hashlib.sha256(b"JWA2 regional merge v1")
    for src in sources:
        pieces, provenance = collect([src], (), 0)
        inputs.extend(provenance)
        stamp.update((src/"walk2.idx").read_bytes())
        for key, part in pieces.items():
            cells[key].append(part)
    if not 0 < len(cells) <= 100000:
        raise ValueError("invalid cell count")
    out.mkdir(parents=True)
    rows, ids, stats = bytearray(), {}, Counter()
    shard, file = -1, None
    # The payloads at shared cells also depend on the OSM ID files.
    # Derive the final dataset tag from verified output rows after reassembly.
    with ExitStack() as stack:
        for (y, x), parts in sorted(cells.items()):
            if len(parts) > 1:
                stats["overlap_cells"] += 1
            row = []
            for layer in (0, 4):
                blob, size, crc = payload((y, x), parts, layer, ids, stack, stats)
                if not blob:
                    row.extend((0, 0, 0, 0))
                    continue
                if file is None or file.tell() + len(blob) > SHARD:
                    if file:
                        file.close()
                    shard += 1
                    if shard >= 1000:
                        raise ValueError("too many shards")
                    file = stack.enter_context((out/f"v{shard:03d}.bin").open("xb"))
                    file.write(bytes(SHARD_HEADER.size))
                row.extend((file.tell(), len(blob) | (shard << 22), size, crc))
                file.write(blob)
                stats["graph_bytes" if layer else "poi_bytes"] += len(blob)
            rows.extend(ROW.pack(x, y, *row))
    stamp.update(rows)
    dataset = struct.unpack_from("<II", stamp.digest())
    for i in range(shard+1):
        with (out/f"v{i:03d}.bin").open("r+b") as f:
            f.write(SHARD_HEADER.pack(b"JWS2", i, *dataset))
    stats.update(cells=len(cells), index=INDEX.size+len(rows))
    stats["sd_bytes"] = stats["index"] + (shard+1)*SHARD_HEADER.size + stats["graph_bytes"] + stats["poi_bytes"]
    (out/"walk2-license.txt").write_text(NOTICE, encoding="utf8")
    (out/"walk2-sources.json").write_text(json.dumps(
        dict(inputs=inputs, totals=stats), indent=2)+"\n", encoding="utf8")
    (out/"walk2.idx").write_bytes(INDEX.pack(b"JWA2", len(cells), ROW.size,
        zlib.crc32(rows), INDEX.size, 0, *dataset) + rows)
    return stats


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("sources", type=Path, nargs="+")
    parser.add_argument("--out", type=Path, required=True)
    args = parser.parse_args()
    print(json.dumps(build(args.sources, args.out)))
