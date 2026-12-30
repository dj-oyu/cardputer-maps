"""Build seekable Japan geometry from local national.py Actions artifacts."""
from collections import defaultdict
from concurrent.futures import ProcessPoolExecutor
from pathlib import Path
import argparse
import json
import math
import struct
import zipfile
from zlib import crc32

from trial.pack_tokyo import BOUNDS, ENTRY, key

ROW = struct.Struct("<HH7I")
HEAD = struct.Struct("<4sIII")
PAGE = 4096
REGIONS = "hokkaido tohoku kanto chubu kansai chugoku shikoku kyushu".split()


def catalog(source):
    cells = defaultdict(list)
    for path in sorted(source.glob("japan-*.zip")):
        with zipfile.ZipFile(path) as z:
            if not z.read("LICENSE.txt"):
                raise ValueError("missing license")
            report = json.loads(z.read("sources.jsonl").splitlines()[-1])
            if not report["complete"]:
                print("Partial source:", path.name, report["failed"])
            for f in z.infolist():
                s = f.filename
                if s.endswith("/pack.bin"):
                    name = s.split("/")[1]
                    region, x, y = name.split("-")
                    cells[int(x), int(y)].append((path, s[:-8], int(region[1:])))
                elif s.endswith(".b3d"):
                    x, y = map(int, Path(s).stem.split("-"))
                    cells[x, y].append((path, s, -1))
    return cells


def read_buildings(buf, records):
    pos = 0
    while pos < len(buf):
        n, = struct.unpack_from("<I", buf, pos)
        pos += 4
        data = buf[pos:pos+n]
        pos += n
        magic, count, _, uid, x, y, nv, nt = struct.unpack_from("<4sHHQiiHH", data)
        if (magic != b"B3D2" or count != 1 or len(data) != n or n > 32768
                or n < 28+nv*6+nt*8 or not 3 <= nv <= 2048 or not nt):
            raise ValueError("invalid B3D2")
        if uid in records:
            continue
        # An L1 bound also covers the renderer's oblique height projection.
        extent = max(abs(a)+abs(b)+abs(c) for a,b,c in
                     struct.iter_unpack("<hhh", data[28:28+nv*6]))
        radius = min(32767, (extent+7)//8+2)
        records[uid] = (x//1024, y//1024, x, y, radius, data)


def cell(items, archives):
    roads, buildings = [], {}
    for path, name, region in items:
        if path not in archives:
            archives[path] = zipfile.ZipFile(path)
        z = archives[path]
        if region < 0:
            read_buildings(z.read(name), buildings)
        else:
            roads.append((region, z.read(name+"map.idx"), z.read(name+"bounds.bin"),
                          z.read(name+"d0000.bin")))
    idx, bounds, payload = bytearray(), bytearray(), bytearray()
    regions = 0
    seen = set()
    for region, ix, side, raw in roads:
        regions |= 1 << region
        if len(ix)*6 != len(side)*32:
            raise ValueError("bad road index")
        for i, row in enumerate(ENTRY.iter_unpack(ix)):
            off, size, crc = row[-3:]
            part = raw[off:off+size]
            if row[2] != 1 or len(part) != size or crc32(part) != crc:
                raise ValueError("bad GEO2")
            identity = (row[:5],part)
            if identity in seen:
                continue
            seen.add(identity)
            payload.extend(bytes(-len(payload)%8))
            idx.extend(ENTRY.pack(*row[:-3],len(payload),size,crc))
            bounds.extend(side[6*i:6*i+6])
            payload.extend(part)
    payload.extend(bytes(-len(payload)%PAGE))
    for _,_,x,y,r,data in sorted(buildings.values()):
        payload.extend(bytes(-len(payload)%8))
        idx.extend(ENTRY.pack(*key(x//2048,y//2048,7,255),0,0,0,0,1,len(payload),len(data),crc32(data)))
        bounds.extend(BOUNDS.pack(x//8,y//8,r))
        payload.extend(data)
    payload.extend(bytes(-len(payload)%PAGE))
    return idx,bounds,payload,regions,len(buildings)


def shard(args):
    directory, number, group = args
    archives, entries, total = {}, [], 0
    try:
        with (directory/f"g{number:03d}.bin").open("wb") as out:
            for (x,y),items in group:
                idx,bounds,data,mask,count = cell(items,archives)
                n = len(idx)//32
                if not 0 < n <= 65535 or not data:
                    raise ValueError((x,y,n))
                entries.append(ROW.pack(x,y,number,out.tell(),n,len(data),crc32(idx),crc32(bounds),mask))
                out.write(idx)
                out.write(bounds)
                out.write(bytes(-out.tell()%PAGE))
                out.write(data)
                total += count
            if out.tell() >= 2**31:
                raise ValueError("split shard")
    finally:
        for z in archives.values():
            z.close()
    return b"".join(entries),total


def build(source, directory, workers):
    directory.mkdir(parents=True,exist_ok=False)
    cells = catalog(source)
    groups = [[] for _ in range(64)]
    for i, item in enumerate(sorted(cells.items(), key=lambda k:k[0][::-1])):
        groups[i%64].append(item)
    groups = [g for g in groups if g]
    rows, total = [], 0
    with ProcessPoolExecutor(workers) as pool:
        for i,(data,n) in enumerate(pool.map(shard,[(directory,i,g) for i,g in enumerate(groups)])):
            rows.extend(ROW.iter_unpack(data))
            total += n
            print(i,n,total,flush=True)
    index = b"".join(ROW.pack(*r) for r in sorted(rows,key=lambda r:(r[1],r[0])))
    (directory/"japan.idx").write_bytes(HEAD.pack(b"JPN1",len(rows),ROW.size,crc32(index))+index)
    print("Cells",len(rows),"buildings",total)


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("source",type=Path)
    p.add_argument("output",type=Path)
    p.add_argument("--workers",type=int,default=4)
    args = p.parse_args()
    build(args.source,args.output,args.workers)
