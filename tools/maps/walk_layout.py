"""Repack a JWA2 navigation set for SD. No network or map sources required.

python -B tools/maps/walk_layout.py --out build/region61/full build/region60/full
"""
import argparse
from contextlib import ExitStack
import hashlib
from itertools import groupby
import json
from pathlib import Path
import struct
import zlib

from japan_walk2 import INDEX, ROW, LIMIT, SHARD, SHARD_HEADER

PAGE = struct.Struct("<II")
PAGE_ROWS = 128
CAP = 4 << 20


def z_order(key):
    """Interleave grid x and y bits. Every consecutive 4-code block is a 2x2 square."""
    def spread(n):
        n = (n | n << 8) & 0x00ff00ff
        n = (n | n << 4) & 0x0f0f0f0f
        n = (n | n << 2) & 0x33333333
        return (n | n << 1) & 0x55555555
    return spread(key & 65535) | spread(key >> 16) << 1


def page_start(n):
    return (INDEX.size + PAGE.size*((n+PAGE_ROWS-1)//PAGE_ROWS) + 511) & ~511


def paged_index(rows):
    body = bytearray()
    for k, desc in sorted(rows.items()):
        body.extend(ROW.pack(k & 65535, k >> 16, *desc))
    directory = bytearray()
    for i in range(0, len(body), PAGE_ROWS*ROW.size):
        page = body[i:i+PAGE_ROWS*ROW.size]
        first, = struct.unpack_from("<I", page)
        directory.extend(PAGE.pack(first, zlib.crc32(page)))
    tag = struct.unpack_from("<II", hashlib.sha256(b"JWA3"+body).digest())
    header = INDEX.pack(b"JWA3", len(rows), ROW.size, zlib.crc32(directory),
                        INDEX.size, PAGE_ROWS, *tag)
    return (header + directory).ljust(page_start(len(rows)), b"\0") + body, tag


def read_index(data, paged):
    magic, n, stride, crc, offset, page_rows, lo, hi = INDEX.unpack_from(data)
    if (magic != (b"JWA3" if paged else b"JWA2") or not 0 < n <= 100000
            or stride != ROW.size or offset != INDEX.size or page_rows != (PAGE_ROWS if paged else 0)):
        raise ValueError("invalid index header")
    if paged:
        end = offset + ((n+PAGE_ROWS-1)//PAGE_ROWS)*PAGE.size
        directory = data[offset:end]
        offset = page_start(n)
        if zlib.crc32(directory) != crc or any(data[end:offset]):
            raise ValueError("invalid page directory")
        for i, (first, check) in enumerate(PAGE.iter_unpack(directory)):
            pos = offset + i*PAGE_ROWS*stride
            page = data[pos:pos+PAGE_ROWS*stride]
            if zlib.crc32(page) != check or struct.unpack_from("<I", page)[0] != first:
                raise ValueError("invalid index page")
    elif zlib.crc32(data[offset:]) != crc:
        raise ValueError("invalid source index CRC")
    if len(data) != offset+n*stride:
        raise ValueError("invalid index length")
    rows = {}
    last = -1
    for x, y, *desc in ROW.iter_unpack(data[offset:]):
        key = x | y << 16
        if key <= last or not any(desc):
            raise ValueError("invalid cell order or empty cell")
        last = key
        rows[key] = desc
    return rows, (lo, hi)


def plan(rows, cap):
    dest = {k: [0]*8 for k in rows}
    sequence = []
    shard, pos = 0, SHARD_HEADER.size
    for _, keys in groupby(sorted(rows, key=z_order), key=lambda k: z_order(k) >> 2):
        cluster = list(keys)
        blocks = [(k, i) for i in (0, 4) for k in cluster if any(rows[k][i:i+4])]
        size = sum(rows[k][i+1] % LIMIT for k, i in blocks)
        if pos > SHARD_HEADER.size and pos+size > cap:
            shard, pos = shard+1, SHARD_HEADER.size
        for key, i in blocks:
            off, code, raw, crc = rows[key][i:i+4]
            length = code % LIMIT
            if (not 0 < length <= cap-SHARD_HEADER.size or not 0 < raw <= LIMIT
                    or off < SHARD_HEADER.size or off+length > SHARD or code//LIMIT >= 1000):
                raise ValueError("invalid source descriptor")
            if pos + length > cap:
                shard, pos = shard+1, SHARD_HEADER.size
            if shard >= 1000:
                raise ValueError("too many shards")
            dest[key][i:i+4] = [pos, shard*LIMIT+length, raw, crc]
            sequence.append((key, i))
            pos += length
    return dest, sequence


def delta_graph(raw):
    """Group low bytes before high bytes in blocks of 128 coordinate pairs."""
    if len(raw)<16 or raw[:4] not in (b"NET2", b"CHN2"):
        raise ValueError("invalid graph")
    nv, = struct.unpack_from("<I",raw,4)
    if not 0<nv<=65535 or len(raw)<16+4*nv:
        raise ValueError("invalid vertices")
    out = bytearray(raw)
    out[:4] = b"DNT2" if raw[:4]==b"NET2" else b"DCH2"
    x0 = y0 = 0
    for start in range(16,16+nv*4,512):
        stop = min(16+nv*4,start+512)
        block = bytearray()
        for x,y in struct.iter_unpack("<hh",raw[start:stop]):
            block.extend(struct.pack("<HH",(x-x0)&65535,(y-y0)&65535))
            x0,y0 = x,y
        out[start:stop] = block[::2]+block[1::2]
    return out


def pack_graphs(src,rows,tag):
    packed = {}
    with ExitStack() as stack:
        files = {}
        for key,desc in rows.items():
            offset,code,size,crc = desc[4:]
            if not size:
                continue
            shard,length = divmod(code,LIMIT)
            if shard not in files:
                f = stack.enter_context((src/f"v{shard:03d}.bin").open("rb"))
                if f.read(16)!=SHARD_HEADER.pack(b"JWS2",shard,*tag):
                    raise ValueError("wrong source shard")
                files[shard] = f
            f = files[shard]
            f.seek(offset)
            stream = zlib.decompressobj(-15)
            raw = stream.decompress(f.read(length),size+1)
            if not stream.eof or stream.unused_data or len(raw)!=size or zlib.crc32(raw)!=crc:
                raise ValueError("bad source stream")
            data = delta_graph(raw)
            enc = zlib.compressobj(6,wbits=-15)
            blob = enc.compress(data)+enc.flush()
            if len(blob)<length:
                packed[key] = blob
                desc[5] = shard*LIMIT+len(blob)
                desc[7] = zlib.crc32(data)
    return packed


def transfer(src, out, rows, tag, dest, new_tag, sequence, verify, packed_graphs=None):
    files = {}
    current = -1
    with ExitStack() as stack:
        for key, i in sequence:
            offset, packed, size, crc = rows[key][i:i+4]
            shard, length = divmod(packed, LIMIT)
            if shard not in files:
                f = stack.enter_context((src/f"v{shard:03d}.bin").open("rb"))
                if f.read(SHARD_HEADER.size) != SHARD_HEADER.pack(b"JWS2", shard, *tag):
                    raise ValueError("wrong source shard")
                files[shard] = f
            f = files[shard]
            f.seek(offset)
            blob = packed_graphs[key] if i and packed_graphs and key in packed_graphs else f.read(length)
            if not verify:
                stream = zlib.decompressobj(-15)
                raw = stream.decompress(blob, size+1)
                if (len(blob) != length or not stream.eof or stream.unused_data
                        or len(raw) != size or zlib.crc32(raw) != crc
                        or not raw.startswith((b"NET2", b"CHN2", b"DNT2", b"DCH2") if i else b"POI2")):
                    raise ValueError("bad source stream")
            off, code, *rest = dest[key][i:i+4]
            target = code//LIMIT
            if current != target:
                if current >= 0:
                    if verify and g.read(1):
                        raise ValueError("trailing shard bytes")
                    g.close()
                current = target
                g = stack.enter_context((out/f"u{target:03d}.bin").open("rb" if verify else "xb"))
                header = SHARD_HEADER.pack(b"JWS3", target, *new_tag)
                if verify:
                    if g.read(len(header)) != header:
                        raise ValueError("wrong output shard")
                else:
                    g.write(header)
            if g.tell() != off or code % LIMIT != length or rest != [size, crc]:
                raise ValueError("unexpected output descriptor")
            if verify:
                if g.read(length) != blob:
                    raise ValueError("changed stream")
            else:
                g.write(blob)
        if verify and g.read(1):
            raise ValueError("trailing shard bytes")
    return current+1


def build(src, out, cap=CAP, compact=False):
    if not SHARD_HEADER.size < cap <= CAP:
        raise ValueError("invalid shard cap")
    rows, tag = read_index((src/"walk2.idx").read_bytes(), False)
    packed_graphs = {}
    if compact:
        plan(rows, cap)
        packed_graphs = pack_graphs(src, rows, tag)
    dest, sequence = plan(rows, cap)
    index, new_tag = paged_index(dest)
    meta = json.loads((src/"walk2-sources.json").read_text(encoding="utf8"))
    notice = (src/"walk2-license.txt").read_bytes()
    out.mkdir(parents=True)
    n = transfer(src, out, rows, tag, dest, new_tag, sequence, False, packed_graphs)
    pending = out/"walk3.idx.tmp"
    pending.write_bytes(index)
    check, check_tag = read_index(pending.read_bytes(), True)
    if check != dest or check_tag != new_tag:
        raise ValueError("changed index")
    transfer(src, out, rows, tag, check, check_tag, sequence, True, packed_graphs)
    stats = dict(delta_cells=len(packed_graphs), cells=len(rows), shards=n, blocks=len(sequence), index=len(index),
                 initial_index_bytes=page_start(len(rows)), shard_limit=cap)
    for i, name in ((0, "poi_bytes"), (4, "graph_bytes")):
        stats[name] = sum(desc[i+1] % LIMIT for desc in rows.values())
    stats["sd_bytes"] = len(index)+n*SHARD_HEADER.size+stats["poi_bytes"]+stats["graph_bytes"]
    meta.update(source_totals=meta.get("totals"), totals=stats)
    (out/"walk3-license.txt").write_bytes(notice)
    (out/"walk3-sources.json").write_text(json.dumps(meta, indent=2)+"\n", encoding="utf8")
    pending.rename(out/"walk3.idx")
    return stats


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("src", type=Path)
    parser.add_argument("--out", required=True, type=Path)
    parser.add_argument("--compact", action="store_true", help="use lossless DNT2/DCH2 on compatible readers")
    args = parser.parse_args()
    print(json.dumps(build(args.src, args.out, compact=args.compact)))
