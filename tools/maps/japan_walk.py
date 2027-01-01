"""Build optional Japan POI and walking data from local OSM XML or regional PBF.

python -B tools/maps/japan_walk.py --out build/walk tokyo.osm sapporo.osm
python -B tools/maps/japan_walk.py --out build/walk-jp build/osm/*.osm.pbf

PBF input uses the same optional pyosmium dependency as national.py.
Keep the OSM notices with distributed data. No map ZIP is read or changed.
"""
import argparse
from collections import Counter
from contextlib import closing
import hashlib
import json
import math
from pathlib import Path
import sqlite3
import struct
import tempfile
import xml.etree.ElementTree as ET
import zlib

from osm import tags, surface
from places import field

INDEX = struct.Struct("<4sIII")
ROW = struct.Struct("<HHIIII")
CELL = struct.Struct("<4sIII")
SHARD = 512 << 20
LIMIT = 4 << 20
NOTICE = """Derived from © OpenStreetMap contributors, https://www.openstreetmap.org/copyright
Database licensed under ODbL 1.0, https://opendatacommons.org/licenses/odbl/1-0/
Changes include POI and walkway selection, projection, quantization and compression.
Only supported features in the supplied extracts are included. Verify access on site.
"""
DENY = {"private", "no", "customers", "permit", "delivery", "agricultural", "forestry"}
WALK = {"footway", "pedestrian", "path", "steps", "living_street", "residential", "unclassified"}
BARRIERS = {"wall", "fence", "hedge", "retaining_wall", "guard_rail", "block"}


def allowed(t):
    return (t.get("access") not in DENY and t.get("foot") not in DENY
            and not t.get("access:conditional") and not t.get("foot:conditional")
            and t.get("barrier") not in BARRIERS)


def walkable(t):
    road = t.get("highway")
    if not road or road in ("construction", "proposed", "motorway", "motorway_link"):
        return False
    return ((road in WALK or t.get("foot") in ("yes", "designated"))
            and allowed(t) and surface(t) and t.get("area") != "yes"
            and t.get("oneway:foot", "no") == "no"
            and t.get("foot:forward") not in DENY and t.get("foot:backward") not in DENY
            and "地下" not in t.get("name", ""))


def category(t):
    if t.get("railway") in ("station", "halt", "subway_entrance") or t.get("public_transport") == "station":
        return 1
    amenity = t.get("amenity")
    if amenity == "cafe":
        return 2
    if amenity in ("restaurant", "fast_food", "food_court"):
        return 3
    if t.get("shop") == "convenience":
        return 9
    if t.get("shop") not in (None, "no", "vacant"):
        return 4
    if t.get("leisure") in ("park", "garden"):
        return 5
    if t.get("tourism") in ("hotel", "hostel", "motel", "guest_house", "ryokan"):
        return 6
    if amenity == "toilets":
        return 7
    if amenity in ("hospital", "clinic"):
        return 8
    if amenity == "bus_station" or t.get("highway") == "bus_stop":
        return 10
    if t.get("tourism") in ("attraction", "museum", "viewpoint", "zoo", "theme_park") or t.get("historic"):
        return 11
    if any(k in t for k in ("amenity", "tourism", "leisure", "office", "place", "healthcare")):
        return 0
    return None


def poi(t):
    if not allowed(t):
        return None
    name = t.get("name:en") or t.get("name") or t.get("name:ja") or t.get("brand")
    if not name and t.get("amenity") != "toilets":
        return None
    kind = category(t)
    if kind is None:
        return None
    label = field((name or "Toilets").replace("\x00", " "), 96)
    if not label:
        return None
    words = []
    for key in ("name", "name:ja", "name:ja-Hira", "alt_name:ja-Hira", "name:ja_kana",
                "shop", "amenity", "tourism", "leisure", "historic", "healthcare", "cuisine"):
        word = t.get(key, "").replace("\x00", " ").replace("_", " ")
        if word and word != name and word not in words and word not in (
                "yes", "no", "cafe", "restaurant", "hotel", "park", "hospital",
                "toilets", "convenience", "attraction"):
            words.append(word)
    alias = field(" ".join(words), 255-len(label))
    return kind, label + (b"\t"+alias if alias else b"")


def cells(lon, lat, margin):
    """Include the same metre margin on either side of a 0.025-degree seam."""
    if not (120 <= lon <= 155 and 19 <= lat <= 47):
        return
    ex = margin/(111320*math.cos(math.radians(lat)))
    ey = margin/110940
    for y in range(math.floor((lat-ey)*40), math.floor((lat+ey)*40)+1):
        for x in range(math.floor((lon-ex)*40), math.floor((lon+ex)*40)+1):
            yield x, y


def schema(db):
    db.executescript("""
        PRAGMA journal_mode=OFF;
        PRAGMA synchronous=OFF;
        PRAGMA cache_size=-65536;
        CREATE TABLE features(y INTEGER, x INTEGER, data BLOB);
    """)


# Temporary edge records retain actual node identities. Equal metre coordinates
# need not denote connected paths (for example a bridge and a path below).
EDGE = struct.Struct("<qiiqii")
PLACE = struct.Struct("<iiB")


class Stage:
    def __init__(self, db, margin):
        self.db = db
        self.margin = margin
        self.restricted = set()

    def add(self, lon, lat, blob):
        self.db.executemany("INSERT INTO features VALUES (?,?,?)",
                            ((y, x, blob) for x, y in cells(lon, lat, self.margin)))

    def place(self, lon, lat, record):
        kind, text = record
        self.add(lon, lat, b"P"+PLACE.pack(round(lon*1e7), round(lat*1e7), kind)+text)

    def node(self, uid, lon, lat, t):
        if not allowed(t):
            self.restricted.add(uid)
        entry = poi(t)
        if entry:
            self.place(lon, lat, entry)

    def way(self, t, points):
        entry = poi(t)
        if entry and points and all(p is not None for p in points):
            _, xs, ys = zip(*points)
            self.place((min(xs)+max(xs))/2, (min(ys)+max(ys))/2, entry)
        if not walkable(t):
            return
        for a, b in zip(points, points[1:]):
            if not a or not b or a[0] == b[0] or a[0] in self.restricted or b[0] in self.restricted:
                continue
            if a[0] > b[0]:
                a, b = b, a
            payload = EDGE.pack(a[0], round(a[1]*1e7), round(a[2]*1e7),
                                b[0], round(b[1]*1e7), round(b[2]*1e7))
            self.add((a[1]+b[1])/2, (a[2]+b[2])/2, b"E"+payload)


def xml_input(path, stage):
    root = ET.parse(path).getroot()
    nodes = {}
    for n in root.iterfind("node"):
        uid = int(n.get("id"))
        lon, lat = float(n.get("lon")), float(n.get("lat"))
        nodes[uid] = uid, lon, lat
        stage.node(uid, lon, lat, tags(n))
    for w in root.iterfind("way"):
        stage.way(tags(w), [nodes.get(int(n.get("ref"))) for n in w.iterfind("nd")])


def pbf_input(path, stage):
    import osmium

    class Reader(osmium.SimpleHandler):
        def node(self, n):
            if n.tags:
                stage.node(n.id, n.location.lon, n.location.lat, dict(n.tags))

        def way(self, w):
            t = dict(w.tags)
            if walkable(t) or poi(t):
                stage.way(t, [(p.ref, p.lon, p.lat) if p.location.valid() else None for p in w.nodes])

    Reader().apply_file(str(path), locations=True, idx="sparse_mem_array")


def encode(x, y, rows, stats):
    lon0, lat0 = x*250000+125000, y*250000+125000
    dx = 111320*math.cos(math.radians(lat0/1e7))

    def project(lon, lat):
        return round((lon-lon0)*dx/1e7), round((lat-lat0)*110940/1e7)

    labels = set()
    ids, edges = {}, set()
    vertices = bytearray()
    for data, in rows:
        if data[0] == ord("P"):
            lon, lat, kind = PLACE.unpack_from(data, 1)
            labels.add((*project(lon, lat), kind, data[1+PLACE.size:]))
        else:
            a, ax, ay, b, bx, by = EDGE.unpack_from(data, 1)
            p, q = project(ax, ay), project(bx, by)
            if any(abs(v)>2048 for v in (*p, *q)):
                stats["long_edge_skips"] += 1
                continue
            for uid, pt in ((a, p), (b, q)):
                if uid not in ids:
                    ids[uid] = len(ids)
                    vertices.extend(struct.pack("<hh", *pt))
            edges.add((ids[a], ids[b]))
    if len(ids)>65535:
        raise ValueError(f"{x}-{y}: too many walking vertices ({len(ids)})")
    if len(edges)>524288:
        raise ValueError(f"{x}-{y}: too many walking edges ({len(edges)})")
    if not labels and not edges:
        return None
    data = bytearray(CELL.pack(b"WPC1", len(labels), len(ids), len(edges)))
    data.extend(vertices)
    for a, b in sorted(edges):
        data.extend(struct.pack("<HH", a, b))
    for east, north, kind, text in sorted(labels, key=lambda p: (p[3], p[2], p[0], p[1])):
        data.extend(struct.pack("<hhBB", east, north, kind, len(text)))
        data.extend(text)
    stats.update(pois=len(labels), vertices=len(ids), edges=len(edges), raw=len(data))
    return data


def write(db, out, stats):
    db.execute("CREATE INDEX by_cell ON features(y,x)")
    index = bytearray()
    shard = -1
    file = None
    try:
        for y, x in db.execute("SELECT DISTINCT y,x FROM features ORDER BY y,x"):
            # Keep adjacent OSM segments adjacent in the vertex array.
            # SQLite can use by_cell directly, with rowid as its final key.
            rows = db.execute("SELECT data FROM features WHERE y=? AND x=? ORDER BY rowid", (y,x))
            data = encode(x, y, rows, stats)
            if not data:
                continue
            encoder = zlib.compressobj(9, wbits=-15)
            compressed = encoder.compress(data)+encoder.flush()
            if len(data)>LIMIT or len(compressed)>=LIMIT:
                raise ValueError(f"{x}-{y}: cell exceeds 4 MiB")
            if not file or file.tell()+len(compressed)>SHARD:
                if file:
                    file.close()
                shard += 1
                if shard >= 1000:
                    raise ValueError("too many shards")
                file = (out/f"w{shard:03d}.bin").open("xb")
            index.extend(ROW.pack(x, y, file.tell(), len(compressed) | shard<<22,
                                  len(data), zlib.crc32(data)))
            file.write(compressed)
            stats.update(cells=1, compressed=len(compressed))
    finally:
        if file:
            file.close()
    if not index:
        raise ValueError("no facilities or walking paths found")
    if len(index)//ROW.size>100000:
        raise ValueError("too many cells for navigation index")
    stats["index"] = len(index)+INDEX.size
    (out/"walk.idx").write_bytes(INDEX.pack(b"JWA1", len(index)//ROW.size,
                                             ROW.size, zlib.crc32(index))+index)


def build(sources, out, margin=200, tmp=None):
    if not 0 <= margin <= 500:
        raise ValueError("margin must be between 0 and 500 metres")
    if out.exists():
        raise FileExistsError(out)
    stats = Counter()
    hashes = []
    with tempfile.TemporaryDirectory(dir=tmp) as scratch, closing(
            sqlite3.connect(Path(scratch)/"features.db")) as db:
        schema(db)
        for path in sources:
            digest = hashlib.sha256()
            with path.open("rb") as f:
                for block in iter(lambda:f.read(1<<20), b""):
                    digest.update(block)
            hashes.append({"file":path.name, "sha256":digest.hexdigest()})
            reader = pbf_input if path.suffix.lower()==".pbf" else xml_input
            reader(path, Stage(db, margin))
            db.commit()
        out.mkdir(parents=True)
        (out/"walk-license.txt").write_text(NOTICE, encoding="utf-8")
        write(db, out, stats)
        (out/"walk-sources.json").write_text(json.dumps(
            dict(inputs=hashes, margin=margin, totals=stats), indent=2)+"\n", encoding="utf-8")
    return stats


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("sources", type=Path, nargs="+")
    parser.add_argument("--out", type=Path, required=True)
    parser.add_argument("--tmp", type=Path)
    parser.add_argument("--margin", type=int, default=200)
    args = parser.parse_args()
    print(json.dumps(build(args.sources, args.out, args.margin, args.tmp)))
