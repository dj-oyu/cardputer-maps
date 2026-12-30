"""Build a private Maps POI index from local OSM XML (OpenStreetMap contributors)."""
import argparse
import math
from pathlib import Path
import struct
import xml.etree.ElementTree as ET


def field(text, size):
    return " ".join(text.split()).encode("utf-8")[:size-1].decode("utf-8", "ignore").encode()


def convert(path, sapporo=False, *, grid=None, bounds=(-700,-530,700,530), optional=False):
    lon,lat,dx = (141.3509,43.0686,81460) if sapporo else (139.764,35.6812,90400)
    if grid is not None:
        lon, lat, dx = grid
    west, south, east, north = bounds
    root = ET.parse(path).getroot()
    nodes = {e.get("id"): (round(math.remainder(float(e.get("lon"))-lon,360)*dx),
                           round((float(e.get("lat"))-lat)*110940))
             for e in root.findall("node")}
    found = set()
    for feature in root:
        if feature.tag not in ("node", "way"):
            continue
        tags = {t.get("k"): t.get("v") for t in feature.findall("tag")}
        name = tags.get("name:en") or tags.get("name") or tags.get("brand")
        if not name or tags.get("access") in ("private", "no"):
            continue
        category = next((k for k in ("amenity", "shop", "tourism", "leisure",
                                      "railway", "public_transport", "office",
                                      "historic", "building", "place") if k in tags), None)
        if not category:
            continue
        if feature.tag == "node":
            x, y = nodes[feature.get("id")]
        else:
            points = [nodes[e.get("ref")] for e in feature.findall("nd") if e.get("ref") in nodes]
            if not points:
                continue
            xs, ys = zip(*points)
            x, y = (max(xs)+min(xs))//2, (max(ys)+min(ys))//2
        if not (west <= x <= east and south <= y <= north):
            continue
        keywords = [tags[category].replace("_", " "), category]
        # Preserve phonetic aliases before less important metadata. Only
        # derive a reading from kana, never guess the reading of kanji.
        reading = tags.get("name:ja-Hira") or tags.get("alt_name:ja-Hira")
        if not reading:
            jp = tags.get("name:ja") or tags.get("name", "")
            if any(0x30A1 <= ord(c) <= 0x30F6 for c in jp):
                reading = "".join(chr(ord(c)-96) if 0x30A1 <= ord(c) <= 0x30F6
                                  else c for c in jp)
        if reading and reading != name:
            keywords.append(reading)
        for key in ("cuisine", "brand:en", "name", "name:ja", "operator:en"):
            if tags.get(key) and tags[key] not in keywords and tags[key] != name:
                keywords.append(tags[key])
        display = field(name, 60)
        if display:
            # Preserve an exact OSM address as a tab-delimited suffix.
            # field() normalizes whitespace, so legacy keywords have no tab.
            address = tags.get("addr:full")
            if not address and tags.get("addr:housenumber"):
                parts = [tags.get(k) for k in ("addr:city", "addr:suburb",
                         "addr:quarter", "addr:street", "addr:block_number")]
                if any(parts):
                    address = " ".join(p for p in parts if p) + " " + tags["addr:housenumber"]
            addr = " ".join((address or "").split()).encode()
            suffix = b"\t"+addr if 0 < len(addr) <= 31 else b""
            found.add((x, y, display, field(" ".join(keywords), 64-len(suffix))+suffix))
    if optional and not found:
        return None
    if not found or len(found) > 2048:
        raise ValueError(f"Unsupported POI count {len(found)}")
    data = bytearray(b"POI1")
    for record in sorted(found):
        data.extend(struct.pack("<hh60s64s", *record))
    print(f"Maps: {len(found)} places ({len(data)} bytes)")
    return data


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    args.output.write_bytes(convert(args.source))
