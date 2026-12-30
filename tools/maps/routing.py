"""Build a local pedestrian graph for Maps. Run with INPUT.osm OUTPUT.bin."""
import argparse
from collections import defaultdict
import math
from pathlib import Path
import struct
import sys
import xml.etree.ElementTree as ET

sys.dont_write_bytecode = True
from osm import surface, tags


def walkable(t):
    return (surface(t) and t.get("highway") in ("footway", "pedestrian", "path", "steps")
            and t.get("area") != "yes" and "地下" not in t.get("name", "")
            and t.get("access") not in ("private", "no", "customers")
            and t.get("foot") not in ("no", "private")
            and not t.get("access:conditional") and not t.get("foot:conditional")
            and t.get("oneway:foot", "no") == "no")


def convert(path, sapporo=False, *, grid=None, bounds=(-700,-530,700,530), optional=False):
    lon, lat, dx = (141.3509,43.0686,81460) if sapporo else (139.764,35.6812,90400)
    if grid is not None:
        lon, lat, dx = grid
    west, south, east, north = bounds
    root = ET.parse(path).getroot()
    nodes = {}
    for node in root.findall("node"):
        x = round(math.remainder(float(node.get("lon")) - lon,360) * dx)
        y = round((float(node.get("lat")) - lat) * 110940)
        if not (west <= x <= east and south <= y <= north):
            continue
        t = tags(node)
        if t.get("access") in ("no", "private") or t.get("foot") == "no":
            continue
        nodes[node.get("id")] = x, y

    edges = defaultdict(set)
    for way in root.findall("way"):
        if not walkable(tags(way)):
            continue
        refs = [nd.get("ref") for nd in way.findall("nd")]
        for a, b in zip(refs, refs[1:]):
            if a != b and a in nodes and b in nodes:
                edges[a].add(b)
                edges[b].add(a)

    # Retain the largest connected network so independent endpoint snaps
    # cannot land on different isolated fragments in the extract.
    unseen = set(edges)
    network = []
    for seed in sorted(edges):
        if seed not in unseen:
            continue
        component = [seed]
        unseen.remove(seed)
        for v in component:
            for w in edges[v]:
                if w in unseen:
                    unseen.remove(w)
                    component.append(w)
        if len(component) > len(network):
            network = component

    ids = {node: i for i, node in enumerate(sorted(network))}
    arcs = sum(len(edges[node]) for node in ids)
    if optional and not ids:
        return None
    if not 2 <= len(ids) <= 8192 or arcs > 65535:
        raise ValueError("pedestrian graph empty or too large")
    data = bytearray(struct.pack("<4sHH", b"WRK1", len(ids), arcs))
    links = bytearray()
    for v in ids:
        data.extend(struct.pack("<hhHH", *nodes[v], len(links)//4, len(edges[v])))
        for w in sorted(edges[v]):
            cost = max(1, round(10 * math.dist(nodes[v], nodes[w])))
            links.extend(struct.pack("<HH", ids[w], cost))
    print(f"Maps graph: {len(ids)}/{len(edges)} vertices, {arcs} arcs, {len(data)+len(links)} bytes")
    return data + links


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    args.output.write_bytes(convert(args.source))
