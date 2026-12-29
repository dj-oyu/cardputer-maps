"""Combine an Actions road pack with its matching municipal building chunks."""
import argparse
from collections import defaultdict
from dataclasses import replace
from pathlib import Path
import struct
from tempfile import TemporaryDirectory

import national
import pack
import region
from trial.audit import records
from trial.pack_tokyo import ENTRY, emit
from trial.repack import repack


def meshes(root, key):
    seen = set()
    for path in sorted(root.rglob(key+".b3d")):
        with path.open("rb") as f:
            while size := f.read(4):
                if len(size) != 4 or not 8 < int.from_bytes(size, "little") <= 32768:
                    raise ValueError("bad building length")
                chunk = f.read(int.from_bytes(size, "little"))
                if len(chunk) != int.from_bytes(size, "little"):
                    raise ValueError("truncated building")
                records(chunk, 7, 1)
                uid = chunk[8:16]
                if uid not in seen:
                    seen.add(uid)
                    yield chunk[8:]


def combine(roads, buildings, target, revision, limit=None):
    info = pack.verify(roads)
    if revision <= info.revision or (limit is not None and limit < 1):
        raise ValueError("increase the revision and use a positive building limit")
    _, key = info.name.split("-", 1)
    x, y = map(int, key.split("-"))
    origin, bounds, _ = national.grid(x, y)
    if (info.origin, info.bounds, info.grid, info.zone) != (origin, bounds, (0, 0), 0):
        raise ValueError("wrong grid")
    chunks = defaultdict(list)
    side = {}
    data = (roads/"d0000.bin").read_bytes()
    for row in ENTRY.iter_unpack((roads/"map.idx").read_bytes()):
        if row[2] != 1:
            raise ValueError("expected national geometry pack")
        start, size = row[-3:-1]
        body = data[start+8:start+size]
        pos = 0
        while pos < len(body):
            nv, nt = struct.unpack_from("<BB", body, pos+14)
            end = (pos+16+nv*4+nt*3+3) & ~3
            chunks[row[:5]].append(body[pos:end])
            pos = end
    region.add_buildings(meshes(buildings, key), chunks, side, limit)
    with TemporaryDirectory() as tmp:
        raw = Path(tmp)
        emit(raw, chunks, side, None)
        compact = raw/"compact"
        repack(raw, compact)
        if max(region.page_bounds(compact, bounds)) > 256:
            raise ValueError("SD working set too large, reduce --max-buildings")
        pack.build(compact, target, replace(info, revision=revision))


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("roads", type=Path)
    p.add_argument("buildings", type=Path)
    p.add_argument("target", type=Path)
    p.add_argument("--revision", required=True, type=int)
    p.add_argument("--max-buildings", type=int)
    a = p.parse_args()
    combine(a.roads, a.buildings, a.target, a.revision, a.max_buildings)
