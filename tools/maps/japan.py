"""Create the national and eight regional atlas files from Natural Earth 1:10m."""
import argparse
import hashlib
from osm import convert as streets
from places import convert as pois
from routing import convert as pedestrian_graph
from vectors import convert as vectors
from pathlib import Path
import struct
from urllib.request import Request, urlopen
from zipfile import ZipFile

from osm import simplify

CACHE = Path("build/maps/jp")
HASHES = {
    "admin_1_states_provinces": "efc59726337323058f9446210adc96673179cd344e053666ee3d28cb58ba2b05",
    "populated_places": "cd149186f03d2603e0410da399b980a4357d0ac32d3a2305a49ed3dffcc41d7b",
    "roads": "880b235383a1e1ccf33f4ea6f82b6755a2ffbce07e3974e412b43e88fe954ae9",
    "railroads": "0bce64d1bb7ce1178810f0a341322b0459acb0689a61016259ef38f75abed0a4",
}
# Map centre (longitude, latitude), initial metres/pixel and selected prefectures.
AREAS = [
    ("Japan", 137, 35.6, 11500, range(1,48)),
    ("Kanto", 139.7, 36.03, 2700, range(8,15)),
    ("Hokkaido", 142.8, 43.45, 4900, [1]),
    ("Tohoku", 140.7, 39.3, 5400, range(2,8)),
    ("Chubu", 137.7, 36.45, 4700, range(15,24)),
    ("Kansai", 135.7, 34.85, 3400, range(24,31)),
    ("Chugoku", 132.8, 34.9, 2800, range(31,36)),
    ("Shikoku", 133.6, 33.65, 2100, range(36,40)),
    ("Kyushu", 130.7, 29.55, 11900, range(40,48)),
]


def download(path, url, digest, offline):
    if not path.exists():
        if offline:
            raise FileNotFoundError(path)
        with urlopen(Request(url, headers={"User-Agent": "CardputerMaps/1.0"}),timeout=90) as r:
            data = r.read(40*1024*1024)
        if hashlib.sha256(data).hexdigest() != digest:
            raise ValueError(f"Changed source {url}, verify before updating pin")
        path.write_bytes(data)
    if hashlib.sha256(path.read_bytes()).hexdigest() != digest:
        raise ValueError(f"Bad digest for {path}")


def shapes(name, offline):
    path = CACHE / (name+".zip")
    download(path, "https://naturalearth.s3.amazonaws.com/10m_cultural/ne_10m_"+path.name,
             HASHES[name], offline)
    with ZipFile(path) as z:
        db, shp = [z.read(next(n for n in z.namelist() if n.endswith(ext))) for ext in (".dbf",".shp")]
    count, base, size = struct.unpack_from("<IHH",db,4)
    fields, off = {}, 1
    for i in range(32,base-1,32):
        key = db[i:i+11].strip(b"\0").decode().lower()
        fields[key] = (off,off+db[i+16])
        off += db[i+16]
    pos = 100
    for j in range(count):
        length = struct.unpack_from(">I",shp,pos+4)[0]*2
        a = pos+8
        pos = a+length
        kind = struct.unpack_from("<i",shp,a)[0]
        if not kind:
            continue
        x,y = struct.unpack_from("<dd",shp,a+4)
        if not (120 < x < 155 and 19 < y < 47):
            continue
        row = db[base+j*size:base+(j+1)*size]
        tags = {k:row[u:v].strip(b" \0").decode("utf-8","replace") for k,(u,v) in fields.items()}
        if tags.get("iso_a2","JP") != "JP":
            continue
        if kind == 1:
            yield tags, [(x,y)]
            continue
        parts,n = struct.unpack_from("<ii",shp,a+36)
        starts = (*struct.unpack_from(f"<{parts}i",shp,a+44),n)
        a += 44+parts*4
        for first,end in zip(starts,starts[1:]):
            yield tags,list(struct.iter_unpack("<dd",shp[a+16*first:a+16*end]))


def project(x,y):
    return round((x-136)*904),round((y-36)*1110)


def record(kind,flag,points):
    return struct.pack("<BBH",kind,flag,len(points))+b"".join(struct.pack("<hh",*p) for p in points)


def prepare_city(offline):
    source = CACHE / "sapporo.osm"
    if not source.exists():
        if offline:
            raise FileNotFoundError(source)
        url = "https://api.openstreetmap.org/api/0.6/map?bbox=141.341,43.062,141.36,43.074"
        with urlopen(Request(url,headers={"User-Agent":"CardputerMaps/1.0"}),timeout=90) as r:
            source.write_bytes(r.read(32*1024*1024))
    data = streets(source,True)
    places = pois(source,True)
    if hashlib.sha256(data).hexdigest() != "ae2d42f2a9935477e55058afb8bf34b74bb5c5d87c7f704ee5886060d2dc6cae":
        raise ValueError("Sapporo geometry changed, review and update pin")
    if hashlib.sha256(places).hexdigest() != "31303c3f4237853a4b6bb5af483734d5a0f6fde9b7e83d721d60d0c37670a750":
        raise ValueError("Sapporo places changed, review and update pin")
    (CACHE/"graph.bin").write_bytes(pedestrian_graph(source, sapporo=True))
    (CACHE/"sapporo.bin").write_bytes(data)
    (CACHE/"places.bin").write_bytes(places)
    (CACHE/"vectors.bin").write_bytes(vectors(places))


def prepare(offline):
    CACHE.mkdir(parents=True,exist_ok=True)
    prepare_city(offline)
    land = [(int(t["iso_3166_2"][-2:]),[project(*p) for p in points])
            for t,points in shapes("admin_1_states_provinces",offline)]
    if {i for i,_ in land} != set(range(1,48)):
        raise ValueError("Incomplete prefectures")
    cities = sorted([(int(t["pop_max"]), t["nameascii"], project(*p[0]))
                     for t,p in shapes("populated_places",offline)], reverse=True)
    # Filter out neighbouring countries' road/rail networks. Natural Earth
    # transport records do not consistently carry a country code.
    from functools import lru_cache
    @lru_cache(maxsize=1024)
    def banks(y):
        xs = []
        for _,ring in land:
            a,b = ring[-1]
            for x2,y2 in ring:
                if (b>y) != (y2>y):
                    xs.append(a+(x2-a)*(y-b)/(y2-b))
                a,b = x2,y2
        return sorted(xs)

    def domestic(point):
        x,y = point
        xs = banks(round(y/10)*10)
        return any(l-20 <= x <= r+20 for l,r in zip(xs[::2],xs[1::2]))

    lines = []
    for k,source in [(2,"railroads"),(3,"roads")]:
        for t,p in shapes(source,offline):
            if t.get("type") in ("Ferry Route","Ferry") or len(p)<2:
                continue
            points = [project(*v) for v in p]
            if domestic(points[len(points)//2]):
                lines.append((k,points))
    for idx,(name,x,y,scale,ids) in enumerate(AREAS):
        cx,cy = project(x,y)
        header = struct.pack("<4sHHhh",b"JPM1",idx,scale,cx,cy)
        data = bytearray()
        def visible(p):
            return (abs(p[0]-cx) <= scale*1.8 and abs(p[1]-cy) <= scale*.85) or idx == 0
        for code,pts in land:
            if code not in ids and not any(map(visible,pts)):
                continue
            tol = 3 if idx else 14
            ring = simplify(pts,tol)
            while len(ring)>128:
                tol *= 1.3
                ring = simplify(pts,tol)
            if len(ring)>=4:
                data.extend(record(1,code if code in ids else 0,ring))
        if idx:
            for k,pts in lines:
                if not any(map(visible,pts)):
                    continue
                path = simplify(pts,5)
                for start in range(0,len(path)-1,127):
                    data.extend(record(k,0,path[start:start+128]))
        for _,city,point in cities:
            if visible(point):
                data.extend(record(4,0,[point])+struct.pack("24s",city.encode("ascii")[:23]))
        if len(data)>512*1024:
            raise ValueError("Map too large")
        (CACHE/f"{name.lower()}.bin").write_bytes(header+data)
        print(name,len(data)+12)


if __name__ == "__main__":
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--offline",action="store_true")
    prepare(parser.parse_args().offline)
