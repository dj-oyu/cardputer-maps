"""Join compatible JWA2 regions or export a neighborhood without reading an OSM source."""
import argparse
import hashlib
import json
from pathlib import Path
import struct
import zlib

from japan_walk2 import INDEX, ROW, SHARD, SHARD_HEADER, LIMIT, NOTICE


def collect(sources, centers, radius):
    pieces, provenance = {}, []
    for src in sources:
        data = (src / "walk2.idx").read_bytes()
        magic, n, stride, crc, head, flags, lo, hi = INDEX.unpack_from(data)
        if ((magic, stride, head, flags) != (b"JWA2", ROW.size, INDEX.size, 0)
                or not 0 < n <= 100000 or len(data) != head + n * stride
                or zlib.crc32(data[head:]) != crc):
            raise ValueError(f"invalid directory in {src}")
        meta = json.loads((src / "walk2-sources.json").read_text(encoding="utf8"))
        provenance.extend(meta["inputs"])
        for x, y, *desc in ROW.iter_unpack(data[head:]):
            if centers and not any(max(abs(x-a),abs(y-b)) <= radius for a,b in centers):
                continue
            new = (src, lo, hi, desc)
            if (y, x) in pieces:
                old = pieces[y, x]
                # Extracts include remote ferry terminals. Only discard a
                # cell after proving every record is present in the other.
                if contained(new, old):
                    continue
                if not contained(old, new):
                    raise ValueError(f"overlap at {x}-{y}, rebuild together from the source PBFs")
            pieces[y, x] = new
    if not 0 < len(pieces) <= 100000:
        raise ValueError("empty or oversized selection")
    return pieces, provenance


def block(src, lo, hi, desc, graph):
    off, code, size, crc = desc
    if not any(desc):
        return b""
    shard, length = divmod(code, LIMIT)
    if not length or off < SHARD_HEADER.size or off + length > SHARD or not 0 < size <= LIMIT:
        raise ValueError("invalid block bounds")
    with (src / f"v{shard:03d}.bin").open("rb") as f:
        if f.read(16) != SHARD_HEADER.pack(b"JWS2", shard, lo, hi):
            raise ValueError("dataset mismatch")
        f.seek(off)
        blob = f.read(length)
    stream = zlib.decompressobj(-15)
    raw = stream.decompress(blob, size+1)
    if (len(blob) != length or not stream.eof or stream.unused_data or len(raw) != size
            or zlib.crc32(raw) != crc or not raw.startswith((b"NET2", b"CHN2") if graph else b"POI2")):
        raise ValueError("invalid payload")
    return blob


def records(piece, layer):
    src, lo, hi, desc = piece
    blob = block(src, lo, hi, desc[layer:layer+4], layer)
    if not blob:
        return set()
    data = zlib.decompress(blob, -15)
    if layer:
        return {data}  # Graphs require byte identity, including border IDs.
    count, = struct.unpack_from("<I", data, 4)
    out = set()
    pos = 8
    for _ in range(count):
        if pos+6 > len(data) or not data[pos+5]:
            raise ValueError("invalid place record")
        end = pos+6+data[pos+5]
        out.add(data[pos:end])
        pos = end
    if pos != len(data):
        raise ValueError("invalid place length")
    return out


def contained(left, right):
    return all(records(left, layer) <= records(right, layer) for layer in (0, 4))


def build(sources, out, centers=(), radius=1):
    pieces, provenance = collect(sources, centers, radius)
    stamp = hashlib.sha256(b"JWA2 subset")
    for (y,x), (_,lo,hi,desc) in sorted(pieces.items()):
        stamp.update(struct.pack("<HH10I", x,y,lo,hi,*desc))
    dataset = struct.unpack_from("<II", stamp.digest())
    out.mkdir(parents=True)
    rows = bytearray()
    shard, f = -1, None
    try:
        for (y,x), (src,lo,hi,desc) in sorted(pieces.items()):
            row = []
            for j in (0,4):
                blob = block(src,lo,hi,desc[j:j+4],j)
                if not blob:
                    row.extend((0,0,0,0))
                    continue
                if not f or f.tell()+len(blob) > SHARD:
                    if f:
                        f.close()
                    shard += 1
                    if shard >= 1000:
                        raise ValueError("too many shards")
                    f = (out / f"v{shard:03d}.bin").open("xb")
                    f.write(SHARD_HEADER.pack(b"JWS2", shard, *dataset))
                row.extend((f.tell(),len(blob) | shard << 22,*desc[j+2:j+4]))
                f.write(blob)
            rows.extend(ROW.pack(x,y,*row))
    finally:
        if f:
            f.close()
    (out / "walk2-license.txt").write_text(NOTICE,encoding="utf8")
    (out / "walk2-sources.json").write_text(json.dumps(dict(inputs=provenance,
        cells=len(pieces), centers=centers, radius=radius),indent=2)+"\n",encoding="utf8")
    (out / "walk2.idx").write_bytes(INDEX.pack(b"JWA2",len(pieces),ROW.size,
        zlib.crc32(rows),INDEX.size,0,*dataset)+rows)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--out", required=True, type=Path)
    parser.add_argument("--center", action="append", nargs=2, type=int, metavar=("X","Y"))
    parser.add_argument("--radius", type=int, default=1)
    parser.add_argument("sources", nargs="+", type=Path)
    a = parser.parse_args()
    build(a.sources, a.out, a.center or (), a.radius)
