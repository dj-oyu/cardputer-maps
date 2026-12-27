"""Convert a local Tokyo Station OSM XML extract into the Maps demo layer.

    python tools/maps/osm.py build/maps/tokyo.osm build/maps/tokyo.bin

Coordinates are local metres. The binary contains geometry only, with walking
speed controlled by the player. Keep OSM attribution with the resulting file.
"""

import argparse
from collections import Counter, defaultdict
import heapq
from itertools import groupby
import math
from pathlib import Path
import struct
import xml.etree.ElementTree as ET


def tags(element):
    return {t.attrib["k"]: t.attrib["v"] for t in element.findall("tag")}


def surface(t):
    return (not t.get("layer", "").startswith("-")
            and t.get("level", "0") == "0"
            and t.get("location") != "underground"
            and t.get("tunnel", "no") == "no"
            and t.get("indoor", "no") == "no")


def classify(t):
    if not surface(t):
        return None
    if t.get("building") not in (None, "no", "roof", "construction"):
        return 3
    if t.get("natural") == "water":
        return 2
    if (t.get("leisure") in ("park", "garden", "common")
            or t.get("landuse") in ("grass", "forest")
            or t.get("natural") == "wood"):
        return 1
    if t.get("railway") == "rail":
        return 4
    road = t.get("highway", "").removesuffix("_link")
    if road in ("motorway", "trunk", "primary", "secondary"):
        return 6
    if road in ("tertiary", "residential", "unclassified", "pedestrian"):
        return 5
    return None


def outer_rings(relation, ways):
    # Moat boundaries may span several ways, some oriented backwards.
    # Drop incomplete rings at the extract edge. The device has no hole type.
    parts = [ways[m.get("ref")] for m in relation.findall("member")
             if m.get("role") == "outer" and m.get("ref") in ways]
    while parts:
        ring = parts.pop().copy()
        while ring[-1] != ring[0]:
            for i, part in enumerate(parts):
                if ring[-1] == part[0]:
                    ring.extend(part[1:])
                elif ring[-1] == part[-1]:
                    ring.extend(part[-2::-1])
                else:
                    continue
                parts.pop(i)
                break
            else:
                break
        if ring[-1] == ring[0]:
            yield ring


def clip(points, polygon):
    """Clip a ring or open path against four half-planes, splitting open paths."""
    paths = [points]
    for axis, limit in ((0, -700), (0, 700), (1, -530), (1, 530)):
        result = []
        for path in paths:
            a = path[-1] if polygon else path[0]
            line = []
            for b in path:
                inside = (b[axis] - limit) * limit <= 0
                if inside != ((a[axis] - limit) * limit <= 0):
                    t = (limit - a[axis]) / (b[axis] - a[axis])
                    line.append(tuple(x + t * (y - x) for x, y in zip(a, b)))
                    if not polygon and not inside:
                        result.append(line)
                        line = []
                if inside:
                    line.append(b)
                a = b
            if line:
                result.append(line)
        paths = result
    for path in paths:
        points = [pt for pt, _ in groupby((round(x), round(y)) for x, y in path)]
        if polygon and points[0] != points[-1]:
            points.append(points[0])
        if len(points) >= (4 if polygon else 2):
            yield points


def simplify(points, tolerance):
    """Douglas-Peucker simplification in local metres."""
    if len(points) <= 2:
        return points
    x, y = points[0]
    dx, dy = points[-1][0] - x, points[-1][1] - y
    length2 = dx * dx + dy * dy

    def error(i):
        u, v = points[i][0] - x, points[i][1] - y
        t = max(0, min(1, (u * dx + v * dy) / (length2 or 1)))
        return math.hypot(u - t * dx, v - t * dy)

    pivot = max(range(1, len(points) - 1), key=error)
    if error(pivot) <= tolerance:
        return [points[0], points[-1]]
    return (simplify(points[:pivot + 1], tolerance)[:-1]
            + simplify(points[pivot:], tolerance))


def walk(graph, nodes, start, gaien):
    # Approach Kokyo Gaien on the northwest (palace) side of the place marker.
    candidates = (n for n in graph if nodes[n][0] < gaien[0] and nodes[n][1] > gaien[1])
    end = min(candidates, key=lambda n: math.dist(nodes[n], gaien))
    queue = [(0, start)]
    cost, previous = {start: 0}, {}
    while queue:
        distance, a = heapq.heappop(queue)
        if distance != cost[a]:
            continue
        if a == end:
            route = [nodes[a]]
            while a != start:
                a = previous[a]
                route.append(nodes[a])
            return simplify(route[::-1], 2)
        for b in graph[a]:
            d = distance + math.dist(nodes[a], nodes[b])
            if d < cost.get(b, math.inf):
                cost[b], previous[b] = d, a
                heapq.heappush(queue, (d, b))
    raise ValueError("missing or disconnected Tokyo walk endpoints")


def convert(source, sapporo=False):
    lon,lat,dx = (141.3509,43.0686,81460) if sapporo else (139.764,35.6812,90400)
    root = ET.parse(source).getroot()
    nodes = {n.get("id"): (round((float(n.get("lon")) - lon) * dx),
                           round((float(n.get("lat")) - lat) * 110940))
             for n in root.findall("node")}
    ways, graph, records = {}, defaultdict(list), []
    landmarks = {}
    start = None
    for node in root.findall("node"):
        t = tags(node)
        if t.get("railway") == "station" and t.get("ref") == "TYO":
            landmarks[1] = nodes[node.get("id")]
        if t.get("name") == "皇居外苑" and t.get("place") == "neighbourhood":
            landmarks[5] = nodes[node.get("id")]
    labels = {"JPタワー": 2, "丸の内ビルディング": 3, "和田倉噴水公園": 4,
              "東京国際フォーラム": 6, "丸の内オアゾ": 7}

    def add(kind, refs):
        polygon = kind <= 3
        if polygon and refs[0] != refs[-1]:
            return
        for path in clip([nodes[n] for n in refs], polygon):
            if polygon:
                area2 = sum(a * d - b * c for (a, b), (c, d) in zip(path, path[1:]))
                if abs(area2) < 150:
                    continue
            if len(path) > 128:
                path = simplify(path, 1)
            records.append((kind, 0, path))

    for way in root.findall("way"):
        refs = [n.attrib["ref"] for n in way.findall("nd")]
        if len(refs) < 2 or any(n not in nodes for n in refs):
            continue
        ways[way.get("id")] = refs
        t = tags(way)
        kind = classify(t)
        if kind:
            add(kind, refs)
        label = labels.get(t.get("name"))
        if label and (kind in (1, 3) or label == 7):
            x, y = zip(*(nodes[n] for n in refs))
            landmarks[label] = ((min(x) + max(x)) // 2, (min(y) + max(y)) // 2)
        if (surface(t) and t.get("highway") in ("footway", "pedestrian", "path")
                and t.get("access") not in ("private", "no") and t.get("foot") != "no"
                and t.get("area") != "yes" and "地下" not in t.get("name", "")):
            if "丸の内中央口" in t.get("name", ""):
                start = min(refs, key=lambda n: nodes[n][0])
            for a, b in zip(refs, refs[1:]):
                graph[a].append(b)
                graph[b].append(a)

    for relation in root.findall("relation"):
        t = tags(relation)
        kind = classify(t)
        if kind in (1, 2, 3) and t.get("type") == "multipolygon":
            for ring in outer_rings(relation, ways):
                add(kind, ring)

    if sapporo:
        landmarks = {1: (0,0)}
        route = []
    elif not start or 5 not in landmarks:
        raise ValueError("missing Marunouchi gate or Kokyo Gaien")
    else:
        route = walk(graph, nodes, start, landmarks[5])
        records.append((7, 0, route))
    for label, point in landmarks.items():
        records.append((8, label, [point, point]))
    data = bytearray()
    for kind, label, points in sorted(records):
        if not (4 if kind <= 3 else 2) <= len(points) <= 128:
            raise ValueError(f"invalid point count for kind {kind}: {len(points)}")
        data.extend(struct.pack("<BBH", kind, label, len(points)))
        for x, y in points:
            if abs(x) > 700 or abs(y) > 530:
                raise ValueError("outside map bounds")
            data.extend(struct.pack("<hh", x, y))
    if len(data) > 192 * 1024:
        raise ValueError("map exceeds 192 KiB")
    print(len(data), "bytes", Counter(k for k, _, _ in records))
    print("landmarks", landmarks)
    print(round(sum(map(math.dist, route, route[1:]))), "m", route)
    return data


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    args.output.write_bytes(convert(args.source))
