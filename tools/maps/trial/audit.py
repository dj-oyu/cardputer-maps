"""Audit the private flat Tokyo pack."""
from collections import Counter
from pathlib import Path
import argparse
import struct
import zlib

if __package__:
    from .pack_tokyo import BOUNDS, ENTRY, N
else:
    from pack_tokyo import BOUNDS, ENTRY, N


def check(ok, reason):
    if not ok:
        raise ValueError(reason)


def records(data, layer, radius):
    magic, count, reserved = struct.unpack_from("<4sHH", data)
    check((magic, reserved) == ({1:b"GEO2",2:b"LBL2",7:b"B3D2"}[layer],0) and count, "header")
    pos = 8
    for _ in range(count):
        if layer == 1:
            uid, _, style, _, primitive, flags, nv, nt = struct.unpack_from("<QHBbBBBB",data,pos)
            check(uid>>62 == 1 and 1<=style<=6 and flags<=1, "source")
            check((primitive==1 and not nt and nv>=2) or (primitive==2 and nt and nv>=3), "primitive")
            check(nv<=128, "vertices")
            pos += 16
            xy = struct.unpack_from(f"<{nv*2}H",data,pos)
            check(max(xy)<=N, "coordinates")
            pos += nv*4
            check(all(v<nv for v in data[pos:pos+nt*3]), "fill index")
            pos += nt*3
        elif layer == 2:
            uid,x,y,_,_,size,reserved = struct.unpack_from("<QHHBBBB",data,pos)
            check(uid and max(x,y)<N and not reserved and 1<=size<=96, "label")
            pos += 16
            data[pos:pos+size].decode("utf-8")
            pos += size
        else:
            uid,x,y,nv,nt = struct.unpack_from("<QiiHH",data,pos)
            check(uid>>62==3 and count==1 and radius>0 and 0<nv<=2048 and nt, "mesh")
            pos += 20+nv*6
            for _ in range(nt):
                a,b,c,_,reserved = struct.unpack_from("<HHHBB",data,pos)
                check(max(a,b,c)<nv and not reserved, "mesh index")
                pos += 8
        pos += -pos%4
    check(pos==len(data), "trailing data")
    return count


def audit(path):
    data = (path/"d0000.bin").read_bytes()
    entries = list(ENTRY.iter_unpack((path/"map.idx").read_bytes()))
    bounds = list(BOUNDS.iter_unpack((path/"bounds.bin").read_bytes()))
    check(len(bounds)==len(entries) and len(entries)>0, "directory length")
    check(len(data)>256*1024 and not len(data)%4096, "payload size")
    stats = Counter()
    buildings = [set() for _ in range(4)]
    spans = {}
    previous = ()
    for e, b in zip(entries,bounds):
        block_e,block_n,layer,lod,leaf,r,ordinal,reserved,part,total,start,size,digest = e
        check(layer in (1,2,7) and (lod==255 if layer==2 else 0<=lod<=3), "layer")
        check(not r and not part and not reserved and ordinal<total, "key")
        check(e[:7]>previous, "order")
        previous = e[:7]
        check(start%8==0 and 8<size<=32768, "span")
        end = start+size
        span = start, end
        if span in spans:
            check(layer == 7 and spans[span] == (layer,b), "invalid alias")
        spans[span] = layer,b
        payload = data[start:end]
        check(end<=len(data) and zlib.crc32(payload)==digest, "CRC32")
        count = records(payload,layer,b[2])
        if layer == 7:
            uid, = struct.unpack_from("<Q",payload,8)
            check(uid not in buildings[lod], "duplicate building")
            buildings[lod].add(uid)
        stats[layer,lod] += count
    prev_end = 0
    for start, end in sorted(spans):
        check(start >= prev_end, "overlapping payloads")
        prev_end = end
    check(all(len(buildings[0]) in (4,180) and buildings[lod]==buildings[0] and stats[1,lod]>0 for lod in range(4)), "lod coverage")
    print("entries",len(entries),"max bytes",max(e[-2] for e in entries))
    print("records by layer and LOD",dict(sorted(stats.items())))


if __name__=="__main__":
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("directory",type=Path)
    audit(p.parse_args().directory)
