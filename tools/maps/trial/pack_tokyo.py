"""Build a local Tokyo streaming experiment from OSM XML and a previous B3D2 trial.

No SD access. The four trial files contain third-party data. Keep them local.
© OpenStreetMap contributors, ODbL. Building geometry derived from Project PLATEAU,
MLIT Chiyoda 2025. This flat leaf directory is not a national pack.
"""
import argparse
import collections
import hashlib
import math
from math import sin, cos, tan, radians
from pathlib import Path
import struct
import sys
import xml.etree.ElementTree as ET
from urllib.request import Request, urlopen
import zlib

sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import osm

BBOX = {
    "139.773,35.676,139.786,35.687": "2bfee0cc448795bb8e139f92229f7043b72077e738ed08603870b2f5ca96d527",
    "139.786,35.676,139.799,35.687": "aab85b013e039b4f9bae918dbf6471ce988f4c462897cb8b7eda627f8ceb982a",
}
ENTRY = struct.Struct("<iiBBBBHHHHIII")
BOUNDS = struct.Struct("<hhh")
N = 2048  # 256m in 1/8m units
EXTENT = (-700, -530, 3100, 530)


def verified(data, digest):
    actual = hashlib.sha256(data).hexdigest()
    if actual != digest:
        raise ValueError("snapshot changed, review the input first: " + actual)
    return data


def load_sources(base, fetch):
    yield verified((base / "tokyo.osm").read_bytes(),
                   "60caa86bc07dc268510960d1ab0247a7a6eefac7eba45156525cf150abd7426e")
    for bbox, digest in BBOX.items():
        path = base / "tokyo-east" / (bbox[:7] + ".osm")
        if path.exists():
            yield verified(path.read_bytes(), digest)
        elif fetch:
            req = Request("https://api.openstreetmap.org/api/0.6/map?bbox=" + bbox,
                          headers={"User-Agent": "CardputerOS-Maps/1.0 (local extract)"})
            with urlopen(req, timeout=35) as response:
                raw = response.read(32 << 20)
            # The generator includes the serving host and process ID.
            raw = verified(b'<osm version="0.6">\n' + raw[raw.index(b' <bounds '):], digest)
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(raw)
            yield raw
        else:
            raise FileNotFoundError(f"{path} missing. Supply a pinned cache or pass --fetch")


def proj(lon, lat):
    """Short transverse Mercator series near the Zone IX origin only."""
    a, e = 6378137, 0.0066943800229
    p = radians(lat)

    def arc(t):
        return a * ((1-e/4-3*e**2/64-5*e**3/256)*t
                    -(3*e/8+3*e**2/32+45*e**3/1024)*sin(2*t)
                    +(15*e**2/256+45*e**3/1024)*sin(4*t)-35*e**3/3072*sin(6*t))

    n = a/math.sqrt(1-e*sin(p)**2)
    t, c = tan(p)**2, e/(1-e)*cos(p)**2
    delta = radians(lon-(139+50/60))*cos(p)
    east = n*(delta+(1-t+c)*delta**3/6)
    north = arc(p)-arc(radians(36))+n*tan(p)*(delta**2/2+(5-t+9*c+4*c*c)*delta**4/24)
    return round(8*.9999*east), round(8*.9999*north)


OX, OY = proj(139.764, 35.6812)


def key(x, y, layer, lod):
    morton = sum(((x >> i & 1) + 2*(y >> i & 1)) << (2*i) for i in range(4))
    return x//16, y//16, layer, lod, morton


def pack(fmt, *args):
    return struct.pack("<" + fmt, *args)


def pad(s, n):
    return s + bytes(-len(s) % n)


def orient(a, b, c):
    return (b[0]-a[0])*(c[1]-a[1]) - (b[1]-a[1])*(c[0]-a[0])


def double_area(p):
    return sum(a[0]*b[1]-a[1]*b[0] for a, b in zip(p, p[1:]+p[:1]))


def ears(p):
    p = p[:]
    if double_area(p) < 0:
        p.reverse()
    out = []
    while len(p) > 2:
        for i in range(len(p)):
            a, b, c = p[i-2], p[i-1], p[i]
            v = orient(a, b, c)
            if v < 0 or (v and any(q not in (a,b,c) and min(orient(a,b,q), orient(b,c,q),
                                       orient(c,a,q)) >= 0 for q in p)):
                continue
            if v:
                out.append((a,b,c))
            p.pop(i-1)
            break
        else:
            return []
    return out


def cut(p, k, lo, hi, fill):
    for edge, sign in [(lo, 1), (hi, -1)]:
        result = []
        for i, b in enumerate(p):
            a = p[i-1]
            u, v = (a[k]-edge)*sign, (b[k]-edge)*sign
            if (i or fill) and (u < 0) != (v < 0):
                result.append(tuple(round(x+(y-x)*u/(u-v)) for x,y in zip(a,b)))
            if v >= 0:
                result.append(b)
        p = result
    return p


def split(parts, fill):
    by = collections.defaultdict(list)
    west, south, east, north = EXTENT
    for part in parts:
        xs, ys = zip(*part)
        for x in range(max(min(xs),OX+west*8)//N, min(max(xs),OX+east*8)//N+1):
            for y in range(max(min(ys),OY+south*8)//N, min(max(ys),OY+north*8)//N+1):
                l, b = x*N, y*N
                r = cut(cut(part, 0, l, l+N, fill), 1, b, b+N, fill)
                r = list(dict.fromkeys((a-l,c-b) for a,c in r))
                if fill:
                    for i in range(2,len(r)):
                        if orient(r[0],r[i-1],r[i]) > 0:
                            by[x,y].append((r[0],r[i-1],r[i]))
                elif len(r)==2:
                    seq = by[x,y]
                    if seq and seq[-1][-1] == r[0] and len(seq[-1]) < 128:
                        seq[-1].append(r[1])
                    else:
                        seq.append(r)
    return by


def geometry(sources, chunks):
    pts, ways = {}, {}
    for raw in sources:
        root = ET.fromstring(raw)
        for node in root.findall("node"):
            pts[node.get("id")] = proj(float(node.get("lon")), float(node.get("lat")))
        for way in root.findall("way"):
            t = osm.tags(way)
            style = osm.classify(t)
            if style:
                ways[int(way.get("id"))] = style, t, [n.get("ref") for n in way.findall("nd")]
    omitted = collections.Counter()
    for ref, (style,t,refs) in sorted(ways.items()):
        if len(refs)<2 or not all(r in pts for r in refs):
            omitted["incomplete"] += 1
            continue
        p = [pts[r] for r in refs]
        uid, fill = ref+(1<<62), style <= 3
        if fill and (p[0]!=p[-1] or len(p)>300):
            omitted["open_or_large"] += 1
            continue
        bridge = int(t.get("bridge","no")!="no")
        level = t.get("layer", str(bridge))
        layer = int(level) if level.lstrip("-").isdigit() else 0
        for lod in range(4):
            if lod==3 and style==5:
                continue
            if fill:
                threshold = (0, 20, 160, 1600)[lod] if style==3 else (0,4,12,50)[lod]
                if abs(double_area(p)) < threshold*128:
                    continue
                simple = osm.simplify(p, 2<<lod)
                parts = ears(simple[:-1]) or ears(p[:-1])
                if not parts:
                    omitted["bad_polygon"] += 1
                    continue
            else:
                simple = osm.simplify(p, 2<<lod)
                parts = zip(simple, simple[1:])
            for (x,y), seq in split(parts, fill).items():
                for j,start in enumerate(range(0,len(seq),40 if fill else 1)):
                    ss = seq[start:start+40] if fill else [seq[start]]
                    vs = list(dict.fromkeys(v for tri in ss for v in tri)) if fill else ss[0]
                    idx = bytes(vs.index(v) for tri in ss for v in tri) if fill else b''
                    rec = pack('QHBbBBBB',uid,j,style,layer,2 if fill else 1,
                               bridge,len(vs),len(idx)//3)
                    rec += b''.join(pack('HH',*v) for v in vs)+idx
                    chunks[key(x,y,1,lod)].append(pad(rec,4))
    print("OSM nodes, ways, omissions",len(pts),len(ways),dict(omitted))

def hull(points):
    def half(seq):
        chain = []
        for pt in seq:
            while len(chain)>=2 and orient(chain[-2],chain[-1],pt)<=0:
                chain.pop()
            chain.append(pt)
        return chain[:-1]
    seq = sorted(set(points))
    return half(seq)+half(reversed(seq))


def simplify_building(rec, lod):
    if lod==0:
        return rec
    uid,x,y,nv,nt = struct.unpack_from('<QiiHH',rec)
    vertices = list(struct.iter_unpack('<hhh',rec[20:20+nv*6]))
    faces = list(struct.iter_unpack('<HHHBB',rec[20+nv*6:20+nv*6+nt*8]))
    if lod==1:
        # Keep the largest connected body, including the station domes.
        graph = collections.defaultdict(set)
        for a,b,c,_,_ in faces:
            for i in (a,b,c):
                graph[i].update((a,b,c))
        free = set(graph)
        components = []
        while free:
            q = [min(free)]
            keep = set()
            while q:
                i = q.pop()
                if i in free:
                    free.remove(i)
                    keep.add(i)
                    q.extend(graph[i])
            components.append(keep)
        size = lambda g: max(max(s)-min(s) for s in zip(*(vertices[i] for i in g)))
        remap = {i:j for j,i in enumerate(sorted(max(components,key=size)))}
        vs = [vertices[i] for i in remap]
        fs = [(remap[a],remap[b],remap[c],shade,0) for a,b,c,shade,_ in faces if a in remap]
    else:
        # A conservative footprint proxy for distant views.
        ring = hull((a,b) for a,b,_ in vertices)
        h = max(v[2] for v in vertices)
        vs = [(a,b,z) for z in (0,h) for a,b in ring]
        n = len(ring)
        fs = []
        for i in range(n):
            j = (i+1)%n
            fs.extend([(i,j,j+n,106,0),(i,j+n,i+n,106,0)])
        fs.extend((n,n+i-1,n+i,204,0) for i in range(2,n))
    out = pack("QiiHH",uid,x,y,len(vs),len(fs))
    return pad(out + b''.join(pack("hhh",*p) for p in vs)
               + b''.join(pack("HHHBB",*t) for t in fs),4)


def typed_building(record, lod, screen=False):
    """Keep the stored centre, ID and grid. Recompute shade on changed faces."""
    from landmark_lod import simplify, _normal
    uid, x, y, nv, nt = struct.unpack_from('<QiiHH', record)
    points = [tuple(c / 8 for c in p) for p in
              struct.iter_unpack('<hhh', record[20:20+6*nv])]
    faces = [f[:3] for f in struct.iter_unpack('<HHHBB', record[20+6*nv:20+6*nv+8*nt])]
    if nt <= 24:
        return record
    vertices, faces, _ = simplify(points, faces, 1 << lod, screen=screen)
    if len(vertices) == nv and len(faces) == nt:
        return record
    out = pack("QiiHH", uid, x, y, len(vertices), len(faces))
    grid = [tuple(round(c * 8) for c in p) for p in vertices]
    out += b"".join(pack("hhh", *p) for p in grid)
    for face in sorted(faces, key=lambda f: sum(grid[i][2] for i in f)):
        a, b, c = _normal(*(grid[i] for i in face))
        shade = 91 + round(122 * max(0, (-.48*a+.36*b+.8*c)/math.hypot(a,b,c)))
        out += pack("HHHBB", *face, shade, 0)
    return pad(out, 4)


def overlays(seed,chunks,bounds,typed=False,screen=False):
    idx = verified((seed/'map.idx').read_bytes(),
                   "d77320544e8bee58eef256ee7754092336bf1980acb33e3e6ffdcb382439ace8")
    data = verified((seed/'d0000.bin').read_bytes(),
                    "16b09599b1be5059aabbd5975843c7308a9f2f9edce1c438b32593e7a7496bfd")
    count = struct.unpack_from('<H',idx,4106)[0]
    for e in ENTRY.iter_unpack(idx[4128:4128+count*32]):
        if e[2]!=7:
            continue
        off,size,digest = e[-3:]
        payload = data[off:off+size]
        if zlib.crc32(payload)!=digest or payload[:8]!=pack('4sHH',b'B3D2',1,0):
            raise ValueError("invalid seed mesh")
        for lod in range(4):
            rec = (typed_building(payload[8:], lod, screen) if typed else
                   simplify_building(payload[8:], lod))
            uid,x,y,nv,nt = struct.unpack_from('<QiiHH',rec)
            vertices = struct.iter_unpack('<hhh',rec[20:20+nv*6])
            radius = math.ceil(max(math.hypot(a,b)+.54*abs(c) for a,b,c in vertices)/8)+2
            k = key(x//N,y//N,7,lod)
            bounds[k+(len(chunks[k]),)] = BOUNDS.pack((x-OX)//8,(y-OY)//8,radius)
            chunks[k].append(rec)
    for i,(x,y,label) in enumerate([(285,0,'Tokyo Sta'),(65,-225,'JP Tower'),(-265,234,'Marunouchi')]):
        x,y = OX+8*x,OY+8*y
        rec = pack('QHHBBBB',(3<<62)+1+i,x%N,y%N,99-i,1,len(label),0)+label.encode()
        chunks[key(x//N,y//N,2,255)].append(pad(rec,4))


def dense_station(source, chunks, bounds, typed=False, screen=False):
    from station import models, encode, OVERRIDES
    sources = list(models(source))
    if len(sources) != 180 or not set(OVERRIDES) <= {u for u,_,_ in sources}:
        raise ValueError("station coverage changed")
    for uid, _, tris in sources:
        if uid in OVERRIDES:
            continue
        original = encode(uid, tris, proj)
        for lod in range(4):
            rec = (typed_building(original, lod, screen) if typed else
                   original if lod < 2 else simplify_building(original, lod))
            _, x, y, nv, nt = struct.unpack_from("<QiiHH", rec)
            if not nt or nv < 3:
                raise ValueError(uid)
            vs = struct.iter_unpack("<hhh", rec[20:20+nv*6])
            radius = math.ceil(max(math.hypot(a,b)+.54*abs(c) for a,b,c in vs)/8)+2
            k = key(x//N, y//N, 7, lod)
            bounds[k+(len(chunks[k]),)] = BOUNDS.pack((x-OX)//8,(y-OY)//8,radius)
            chunks[k].append(rec)
    print("station source buildings",len(sources),"including detailed overrides",len(OVERRIDES))


def emit(out,chunks,bounds,trip):
    data,idx,side = bytearray(),bytearray(),bytearray()
    stats = collections.Counter()
    for k,recs in sorted(chunks.items()):
        groups = [[]]
        size = 8
        for rec in recs:
            if size+len(rec)>32768 or (k[2]==7 and size>8):
                groups.append([])
                size = 8
            groups[-1].append(rec)
            size += len(rec)
        for ordinal,rs in enumerate(groups):
            magic = {1:b'GEO2',2:b'LBL2',7:b'B3D2'}[k[2]]
            payload = pack('4sHH',magic,len(rs),0)+b''.join(rs)
            if not 8<len(payload)<=32768:
                raise ValueError("chunk overflow")
            data.extend(bytes(-len(data)%8))
            idx.extend(ENTRY.pack(*k,0,ordinal,0,0,len(groups),len(data),len(payload),zlib.crc32(payload)))
            side.extend(bounds.get(k+(ordinal,),bytes(6)))
            stats[k[2],k[3]] += len(payload)
            data.extend(payload)
    data.extend(bytes(-len(data)%4096))
    out.mkdir(exist_ok=True,parents=True)
    for name,v in [('map.idx',idx),('d0000.bin',data),('trip.bin',trip),('bounds.bin',side)]:
        (out/name).write_bytes(v)
        print(name,len(v),hex(zlib.crc32(v)))
    print('chunks',len(idx)//32,'payload bytes by layer and LOD',dict(sorted(stats.items())))


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--base',type=Path,default=Path('build/maps'))
    p.add_argument('--seed',type=Path,required=True)
    p.add_argument('--out',type=Path,required=True)
    p.add_argument('--station',type=Path,help="directory of verified station leaves and decoded meshes")
    p.add_argument('--screen-lod', action='store_true',
                   help='include typed LOD and extra projected edge checks (requires Pillow)')
    p.add_argument('--typed-lod', action='store_true',
                   help='use type-aware mesh simplification for all four zooms')
    p.add_argument('--fetch',action='store_true')
    args = p.parse_args()
    if args.seed.resolve() == args.out.resolve():
        p.error("Use a separate destination, not the seed directory")
    chunks,bounds = collections.defaultdict(list),{}
    overlays(args.seed, chunks, bounds, args.typed_lod or args.screen_lod, args.screen_lod)
    if args.station:
        dense_station(args.station, chunks, bounds, args.typed_lod or args.screen_lod, args.screen_lod)
    geometry(load_sources(args.base,args.fetch),chunks)
    trip = verified((args.base/'trip.bin').read_bytes(),
                    "f0f2fc56d045a0f652d398b9df8c7dbe68be169da97e2863240c6ffbc25ff63f")
    emit(args.out,chunks,bounds,trip)


if __name__=='__main__':
    main()

