"""Repack JPN1 geometry into directly addressable ZIP members for Cardputer."""
from concurrent.futures import ProcessPoolExecutor
from pathlib import Path
import argparse
import math
import struct
import zipfile
import zlib

HEAD = struct.Struct("<4sIII")
ROW = struct.Struct("<HH7I")


def margins(y, index, n):
    """Bound every in_view rectangle, including the GEO2 chunk padding."""
    east = north = 0
    for i, (bx, by, radius) in enumerate(struct.iter_unpack("<hhH", memoryview(index)[32*n:])):
        base = 32*i
        if index[base+8] == 7:
            east = max(east, abs(bx)+radius)
            north = max(north, abs(by)+radius)
        else:
            x0, y0 = struct.unpack_from("<ii", index, base)
            sub = index[base+10]
            x = (x0*16 + MORTON[sub])*256
            y0 = (y0*16 + MORTON[sub >> 1])*256
            east = max(east, abs(x+128)+130)
            north = max(north, abs(y0+128)+130)
    half = 111320*math.cos(math.radians((y+0.5)/40))/80
    # Include rounding of both origins and the latitude-dependent width
    # change for diagonal neighbours. 255 means always consider this axis.
    return tuple(min(255,max(2,math.ceil((v+8)/4))) for v in (east-half,north-1386))


MORTON = [sum(((v >> (i*2)) & 1) << i for i in range(4)) for v in range(256)]


def write_edges(dest, body, bounds):
    payload = b"".join(bytes(bounds[x,y]) for x,y,*_ in ROW.iter_unpack(body))
    (dest/"japan.edg").write_bytes(HEAD.pack(b"JPE1", len(payload)//2,
        zlib.crc32(body), zlib.crc32(payload)) + payload)


def compress(task):
    src, dest, i, rows = task
    result = []
    with (src / f"g{i:03}.bin").open("rb") as f, zipfile.ZipFile(
            dest / f"g{i:03}.zip", "x", zipfile.ZIP_DEFLATED, compresslevel=6) as z:
        for x, y, shard, off, n, size, ci, cb, mask in rows:
            f.seek(off)
            index = f.read(38*n)
            if zlib.crc32(index[:32*n]) != ci or zlib.crc32(index[32*n:]) != cb:
                raise ValueError("bad cell metadata")
            f.seek(off + ((38*n + 4095) & ~4095))
            data = f.read(size)
            if len(data) != size or not 0 < size <= 16*1024**2 or n > 65535:
                raise ValueError("unsupported cell")
            name = f"{x:04}-{y:04}"
            z.writestr(name, index + data)
            m = z.getinfo(name)
            result.append((x, y, shard, m.header_offset, n, size, m.CRC, m.compress_size, mask, margins(y,index,n)))
    return result


def build(src, dest, workers=4):
    raw = (src / "japan.idx").read_bytes()
    magic, count, stride, crc = HEAD.unpack_from(raw)
    if (magic != b"JPN1" or stride != ROW.size or len(raw) != 16+count*stride
            or zlib.crc32(raw[16:]) != crc):
        raise ValueError("invalid JPN1")
    groups = [[] for _ in range(64)]
    for row in ROW.iter_unpack(raw[16:]):
        groups[row[2]].append(row)
    dest.mkdir(parents=True, exist_ok=False)
    jobs = [(src, dest, i, g) for i, g in enumerate(groups) if g]
    with ProcessPoolExecutor(workers) as pool:
        rows = [row for group in pool.map(compress, jobs) for row in group]
    body = b"".join(ROW.pack(*r[:-1]) for r in sorted(rows, key=lambda r:(r[1],r[0])))
    write_edges(dest, body, {(r[0],r[1]):r[-1] for r in rows})
    (dest / "japan.idx").write_bytes(HEAD.pack(b"JPZ1", count, stride, zlib.crc32(body)) + body)
    print(count, "cells,", sum(p.stat().st_size for p in dest.iterdir()), "bytes")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("src", type=Path)
    parser.add_argument("dest", type=Path)
    args = parser.parse_args()
    build(args.src, args.dest)
