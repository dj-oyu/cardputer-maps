"""Build JWA2 navigation alongside JPZ1. Pass overlapping extracts together.

python3 -B tools/maps/japan_walk2.py --out build/walk2 build/osm/*.osm.pbf
"""
import argparse
from collections import Counter, defaultdict, deque
from contextlib import ExitStack
import hashlib
import json
import math
from pathlib import Path
import struct
import tempfile
import time
import xml.etree.ElementTree as ET
import zlib

from japan_walk import (DENY, EDGE, LIMIT, NOTICE, PLACE, SHARD, WALK, allowed,
                        poi, tags)

INDEX = struct.Struct("<4s7I")
ROW = struct.Struct("<HH8I")
SHARD_HEADER = struct.Struct("<4sIII")
POI = struct.Struct("<4sI")
NET = struct.Struct("<4sIII")
BORDER = struct.Struct("<HQ")
# Staging files partition cells, keeping RAM independent of the node count
# after pyosmium releases the location index. Each record stays in one bucket.
ENTRY = struct.Struct("<IH")
IDENTITY = struct.Struct("<q")
BUCKETS = 128
EXTRA = {"steps", "pedestrian", "footway", "path", "corridor", "elevator"}
ARTERIAL = {"primary", "secondary", "tertiary"}
MAJOR = ARTERIAL | {"trunk", "trunk_link", "primary_link", "secondary_link", "tertiary_link"}
SIDEWALKS = ("sidewalk", "sidewalk:left", "sidewalk:right", "sidewalk:both")
RESTRICTED = {"ticket", "restricted", "use_sidepath", "members", "employees"}


def public(t):
    return (allowed(t) and t.get("access") not in RESTRICTED and t.get("foot") not in RESTRICTED
            and t.get("fee") != "yes" and t.get("barrier") not in (
                "ticket_gate", "turnstile", "full-height_turnstile", "full_height_turnstile")
            and t.get("railway") != "ticket_gate")


def arterial(t, explicit):
    # JWA has no information about sidewalk sides or time of day. Do not
    # reuse the carriageway for a separately mapped path, or infer links
    # to a path nearby. Existing OSM node identities are the only joins.
    if (t.get("motorroad", "no") != "no" or t.get("expressway", "no") != "no"
            or t.get("toll") == "yes" or t.get("foot") not in (None, "yes", "designated", "permissive")
            or t.get("access") not in (None, "yes", "permissive", "public")
            or t.get("foot:forward") not in (None, "yes", "designated", "permissive")
            or t.get("foot:backward") not in (None, "yes", "designated", "permissive")
            or any(k.startswith("foot:") and k.endswith(":conditional") for k in t)):
        return False
    if explicit:
        return True
    # A road tunnel or indoor link needs explicit pedestrian permission.
    if (t.get("tunnel", "no") != "no" or t.get("indoor", "no") != "no"
            or t.get("level", "0") != "0" or t.get("location") == "underground"):
        return False
    if t.get("sidewalk") in ("separate", "no", "none") or t.get("sidewalk:both") in ("separate", "no"):
        return False
    if any(t.get(k) in ("both", "left", "right", "yes") for k in SIDEWALKS):
        return True
    if any(k in t for k in SIDEWALKS):
        return False
    # Plain surface arterials can carry the only link between residential
    # streets. No implicit ramps, trunk roads, service roads or expressways.
    speed = t.get("maxspeed", "")
    return t["highway"] in ARTERIAL and (not speed or (speed.isdecimal() and int(speed) <= 60))


def walkable(t):
    road = t.get("highway")
    if not road or road in ("construction", "proposed", "motorway", "motorway_link"):
        return False
    if not public(t) or t.get("area") == "yes":
        return False
    # NET2 represents undirected walks only. Do not reverse a one-way path.
    if (t.get("oneway:foot", "no") != "no" or t.get("conveying", "no") != "no"
            or t.get("foot:forward") in DENY or t.get("foot:backward") in DENY):
        return False
    explicit = t.get("foot") in ("yes", "designated")
    if road in MAJOR:
        return arterial(t, explicit)
    if (t.get("tunnel", "no") != "no" or t.get("indoor", "no") != "no"
            or t.get("level", "0") != "0" or t.get("location") == "underground"):
        return explicit or road in EXTRA
    return explicit or road in WALK or road in EXTRA


def home(x, y):
    return (y // 250000 << 16) | (x // 250000)


def point(uid, lon, lat):
    if not (120 <= lon <= 155 and 19 <= lat <= 47):
        return None
    x, y = round(lon * 1e7), round(lat * 1e7)
    return uid, x, y, home(x, y)


class Stage:
    def __init__(self, files, stats):
        self.files, self.stats = files, stats
        self.restricted = set()
        self.entrances = {}

    def add(self, key, data):
        bucket = ((key & 65535) + 17 * (key >> 16)) % BUCKETS
        self.files[bucket].write(ENTRY.pack(key, len(data)) + data)

    def place(self, identity, x, y, record):
        kind, text = record
        self.add(home(x, y), b"P" + IDENTITY.pack(identity) + PLACE.pack(x, y, kind) + text)

    def node(self, p, t):
        if not p:
            return
        uid, x, y, _ = p
        # Never connect different OSM nodes by geographic proximity, even
        # for a lift or an entrance. Only shared references provide access.
        if not public(t):
            self.restricted.add(uid)
        elif t.get("entrance") in ("main", "yes", "shop", "secondary"):
            self.entrances[uid] = {"main": 0, "shop": 1, "yes": 2, "secondary": 3}[t["entrance"]]
        record = poi(t)
        if record:
            self.place(uid, x, y, record)

    def way(self, uid, t, get_points):
        record = poi(t)
        walking = walkable(t)
        road = t.get("highway")
        if road in MAJOR:
            # Count input ways, before duplicate removal in overlapping PBFs.
            decision = "reject" if not walking else (
                "explicit" if t.get("foot") in ("yes", "designated") else "added")
            self.stats[f"arterial_{road}_{decision}"] += 1
        if not walking and not record:
            return
        points = get_points()
        if record and points and all(points):
            entrance = min((p for p in points if p[0] in self.entrances),
                           key=lambda p: self.entrances[p[0]], default=None)
            if entrance:
                _, x, y, _ = entrance
                self.stats["mapped_entrances"] += 1
            else:
                _, xs, ys, _ = zip(*points)
                x, y = (min(xs)+max(xs))//2, (min(ys)+max(ys))//2
            self.place(-uid, x, y, record)
        if not walking:
            return
        if t.get("highway") in ("corridor", "elevator"):
            if not points or not points[0] or not points[-1] or points[0][0] == points[-1][0]:
                # Do not route around a lift shaft or a concourse polygon.
                return
            self.stats["station_ways"] += 1
        for a, b in zip(points, points[1:]):
            if not a or not b:
                self.stats["missing_segments"] += 1
                continue
            if a[0] == b[0] or a[0] in self.restricted or b[0] in self.restricted:
                continue
            if a[0] > b[0]:
                a, b = b, a
            crossing = a[3] != b[3]
            if crossing and (abs((a[3] >> 16)-(b[3] >> 16)) > 1
                             or abs((a[3] & 65535)-(b[3] & 65535)) > 1):
                self.stats["long_edge_skips"] += 1
                continue
            data = (b"B" if crossing else b"E") + EDGE.pack(*a[:3], *b[:3])
            self.add(a[3], data)
            if crossing:
                self.add(b[3], data)


def xml_input(path, stage):
    root = ET.parse(path).getroot()
    nodes = {}
    for n in root.iterfind("node"):
        uid = int(n.get("id"))
        p = point(uid, float(n.get("lon")), float(n.get("lat")))
        nodes[uid] = p
        stage.node(p, tags(n))
    for w in root.iterfind("way"):
        stage.way(int(w.get("id")), tags(w),
                  lambda: [nodes.get(int(n.get("ref"))) for n in w.iterfind("nd")])


def pbf_input(path, stage):
    import osmium

    class Reader(osmium.SimpleHandler):
        def node(self, n):
            if n.tags and n.location.valid():
                stage.node(point(n.id, n.location.lon, n.location.lat), dict(n.tags))

        def way(self, w):
            # Avoid building Python lists for the many anonymous buildings.
            t = w.tags
            if ("highway" in t or "name" in t or "name:en" in t or "name:ja" in t
                    or "brand" in t or t.get("amenity") == "toilets"):
                stage.way(w.id, dict(t), lambda: [
                    point(p.ref, p.lon, p.lat) if p.location.valid() else None for p in w.nodes])

    Reader().apply_file(str(path), locations=True, idx="sparse_mem_array")


def encode(x, y, records, stats, node_ids=None):
    lon0, lat0 = x*250000+125000, y*250000+125000
    dx = 111320 * math.cos(math.radians(lat0/1e7))

    def project(lon, lat):
        return round((lon-lon0)*dx/1e7), round((lat-lat0)*110940/1e7)

    facilities, ids, edges, border = {}, {}, set(), set()
    vertices = bytearray()
    for data in records:
        if data[0] == ord("P"):
            uid, = IDENTITY.unpack_from(data, 1)
            lon, lat, kind = PLACE.unpack_from(data, 1+IDENTITY.size)
            facilities[uid] = (*project(lon, lat), kind, data[1+IDENTITY.size+PLACE.size:])
            continue
        a, ax, ay, b, bx, by = EDGE.unpack_from(data, 1)
        for uid, lon, lat in ((a, ax, ay), (b, bx, by)):
            if uid not in ids:
                p, q = project(lon, lat)
                if abs(p) > 4200 or abs(q) > 4200:
                    raise ValueError(f"{x}-{y}: out of range vertex")
                ids[uid] = len(ids)
                vertices.extend(struct.pack("<hh", p, q))
        edges.add((ids[a], ids[b]))
        if data[0] == ord("B"):
            border.update((a, b))
    if len(ids) > 65535 or len(edges) > 524288:
        raise ValueError(f"{x}-{y}: too many walking nodes or edges")
    places, graph = bytearray(), bytearray()
    if facilities:
        labels = sorted(set(facilities.values()), key=lambda p: (p[3], p[2], p[0], p[1]))
        places.extend(POI.pack(b"POI2", len(labels)))
        for east, north, kind, text in labels:
            places.extend(struct.pack("<hhBB", east, north, kind, len(text)))
            places.extend(text)
        stats["pois"] += len(labels)
    if edges:
        graph.extend(NET.pack(b"NET2", len(ids), len(edges), len(border)))
        graph.extend(vertices)
        for a, b in sorted(edges):
            graph.extend(struct.pack("<HH", a, b))
        for uid in sorted(border):
            graph.extend(BORDER.pack(ids[uid], uid))
        stats.update(vertices=len(ids), edges=len(edges), border_vertices=len(border))
        stats["max_vertices"] = max(stats["max_vertices"], len(ids))
        stats["max_edges"] = max(stats["max_edges"], len(edges))
    if node_ids is not None:
        node_ids.extend(ids.keys())
    return places, graph


def read_bucket(path):
    rows = defaultdict(list)
    with path.open("rb") as f:
        while header := f.read(ENTRY.size):
            key, size = ENTRY.unpack(header)
            data = f.read(size)
            if len(data) != size:
                raise ValueError("truncated staging record")
            rows[key].append(data)
    return rows


def chains(graph):
    """Encode undirected degree-two runs without dropping any snap target.

    Each run has an edge count followed by count+1 local vertex IDs. Keeping
    the vertices and border table verbatim also preserves isolated loops.
    """
    _, nv, ne, _ = NET.unpack_from(graph)
    start = NET.size + nv*4
    end = start + ne*4
    edges = list(struct.iter_unpack("<HH", graph[start:end]))
    incident = [[] for _ in range(nv)]
    for i, (a, b) in enumerate(edges):
        incident[a].append(i)
        incident[b].append(i)
    used = bytearray(ne)
    data = bytearray(b"CHN2")
    data.extend(graph[4:start])
    for i, pair in enumerate(edges):
        if used[i]:
            continue
        used[i] = 1
        path = deque(pair)
        for side, append in ((-1, path.append), (0, path.appendleft)):
            while len(path) <= 65535:
                v = path[side]
                if len(incident[v]) != 2:
                    break
                first, second = incident[v]
                j = second if used[first] else first
                if used[j]:
                    break
                used[j] = 1
                a, b = edges[j]
                append(b if a == v else a)
        data.extend(struct.pack(f"<H{len(path)}H", len(path)-1, *path))
    data.extend(graph[end:])
    return data


def deflate(data):
    stream = zlib.compressobj(6, wbits=-15)
    return stream.compress(data) + stream.flush()


def compress_layer(data, stats):
    blob = deflate(data)
    if data.startswith(b"NET2"):
        chained = chains(data)
        if len(chained) <= LIMIT:
            candidate = deflate(chained)
            if len(candidate) < len(blob):
                stats["chain_cells"] += 1
                stats["chain_savings"] += len(blob) - len(candidate)
                return chained, candidate
    return data, blob


def write(paths, out, dataset, stats, merge_ids=False):
    rows, sizes = {}, []
    shard, file = -1, None

    def store(data, layer):
        nonlocal shard, file
        if not data:
            return (0, 0, 0, 0)
        data, blob = compress_layer(data, stats)
        if len(data) > LIMIT or len(blob) >= LIMIT:
            raise ValueError("cell exceeds 4 MiB")
        if file is None or file.tell()+len(blob) > SHARD:
            if file:
                file.close()
            shard += 1
            if shard >= 1000:
                raise ValueError("too many shards")
            file = (out/f"v{shard:03d}.bin").open("xb")
            file.write(SHARD_HEADER.pack(b"JWS2", shard, *dataset))
        offset = file.tell()
        file.write(blob)
        stats[layer] += len(blob)
        stats["raw"] += len(data)
        return offset, len(blob) | shard << 22, len(data), zlib.crc32(data)

    sidecar = (out/"merge.ids").open("xb") if merge_ids else None
    try:
        for path in paths:
            for key, records in read_bucket(path).items():
                x, y = key & 65535, key >> 16
                node_ids = [] if sidecar else None
                places, graph = encode(x, y, records, stats, node_ids)
                if node_ids:
                    packed = zlib.compress(struct.pack(f"<{len(node_ids)}Q", *node_ids), 1)
                    sidecar.write(struct.pack("<HHI", x, y, len(packed)))
                    sidecar.write(packed)
                    stats["merge_bytes"] += len(packed) + 8
                p, g = store(places, "poi_bytes"), store(graph, "graph_bytes")
                rows[key] = ROW.pack(x, y, *p, *g)
                sizes.append((p[1] & (LIMIT-1)) + (g[1] & (LIMIT-1)))
            path.unlink()
    finally:
        if sidecar:
            sidecar.close()
        if file:
            file.close()
    if not 0 < len(rows) <= 100000:
        raise ValueError(f"invalid cell count {len(rows)}")
    index = b"".join(rows[key] for key in sorted(rows))
    (out/"walk2.idx").write_bytes(INDEX.pack(b"JWA2", len(rows), ROW.size, zlib.crc32(index),
                                              INDEX.size, 0, *dataset) + index)
    sizes.sort()
    stats.update(cells=len(rows), index=len(index)+INDEX.size, compressed=sum(sizes),
                 p95=sizes[math.ceil(len(sizes)*0.95)-1], maximum=sizes[-1],
                 sd_bytes=len(index)+INDEX.size+sum(sizes)+(shard+1)*SHARD_HEADER.size)


def build(sources, out, tmp=None, merge_ids=False):
    if out.exists():
        raise FileExistsError(out)
    stats = Counter()
    hashes = []
    start = time.monotonic()
    with tempfile.TemporaryDirectory(dir=tmp) as scratch:
        paths = [Path(scratch)/str(i) for i in range(BUCKETS)]
        with ExitStack() as stack:
            files = [stack.enter_context(p.open("wb", buffering=131072)) for p in paths]
            for path in sources:
                digest = hashlib.sha256()
                with path.open("rb") as f:
                    for block in iter(lambda: f.read(1 << 20), b""):
                        digest.update(block)
                hashes.append({"file": path.name, "sha256": digest.hexdigest()})
                reader = pbf_input if path.suffix.lower() == ".pbf" else xml_input
                reader(path, Stage(files, stats))
        stats["scratch_bytes"] = sum(p.stat().st_size for p in paths)
        stats["stage_s"] = round(time.monotonic()-start, 3)
        stamp = hashlib.sha256(b"JWA2-CHN2-arterial-v1" + b"".join(bytes.fromhex(h["sha256"]) for h in hashes))
        dataset = struct.unpack("<II", stamp.digest()[:8])
        out.mkdir(parents=True)
        (out/"walk2-license.txt").write_text(NOTICE, encoding="utf-8")
        write(paths, out, dataset, stats, merge_ids)
        stats["total_s"] = round(time.monotonic()-start, 3)
        (out/"walk2-sources.json").write_text(json.dumps(
            dict(inputs=hashes, totals=stats), indent=2)+"\n", encoding="utf-8")
    return stats


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("sources", type=Path, nargs="+")
    parser.add_argument("--out", type=Path, required=True)
    parser.add_argument("--tmp", type=Path)
    parser.add_argument("--merge-ids", action="store_true",
                        help="emit merge.ids for regional reconciliation on PC only")
    args = parser.parse_args()
    print(json.dumps(build(args.sources, args.out, args.tmp, args.merge_ids)))
