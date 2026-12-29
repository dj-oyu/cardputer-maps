"""Generate independent B3D2 reference and LOD samples on the Maps grid."""
import argparse
import hashlib
import json
import math
from pathlib import Path
from struct import pack

from landmark_lod import _clean, simplify
from landmark_view import _mesh, render_report


def original(tris, lon, lat):
    lon, lat = map(math.radians, (lon, lat))
    c, s = math.cos(lon), math.sin(lon)
    u, v = math.cos(lat), math.sin(lat)
    points = []
    for tri in tris:
        if len(tri) != 3:
            raise ValueError("expected triangle")
        for x, y, z in tri:
            a = x*c + y*s
            points.append((y*c-x*s, z*u-a*v, a*u+z*v))
    x, y, z = zip(*points)
    center = ((max(x)+min(x))/2, (max(y)+min(y))/2, min(z))
    grid = [tuple(round((a-b)*8)/8 for a, b in zip(p, center)) for p in points]
    return _clean(grid, [(i, i+1, i+2) for i in range(0, len(grid), 3)])


def payload(uid, vertices, faces):
    points, ordered = _mesh(vertices, faces)
    if len(points) > 2048 or 28+6*len(points)+8*len(ordered)>32768:
        raise ValueError("split for the Maps vertex buffer")
    ident = int.from_bytes(hashlib.sha256(uid.encode()).digest()[:8], "little") | 3 << 62
    data = pack("<4sHHQiiHH", b"B3D2", 1, 0, ident, 0, 0, len(points), len(ordered))
    data += b"".join(pack("<hhh", *p) for p in points)
    data += b"".join(pack("<HHHBB", i, j, k, light, 0) for _, i, j, k, light in ordered)
    return data + bytes(-len(data) % 4)


def generate(src, out, screen=False):
    meta = json.loads(Path(__file__).with_name("landmarks.json").read_text(encoding="utf8"))
    out.mkdir(parents=True, exist_ok=True)
    report = {}
    for m in (2, 4, 1, 8):
        rows, stats = [], {}
        for i, (key, item) in enumerate(meta.items()):
            name = "Tokyo Metro Gov." if key == "tocho" else item["title"]
            tris = json.loads((src/(item["file"]+".json")).read_bytes())
            va, fa = original(tris, *item["reference_lon_lat"])
            vb, fb, info = simplify(va, fa, m, screen=screen)
            for suffix, verts, faces in [(0, va, fa), (m, vb, fb)]:
                data = payload(item["gml_id"], verts, faces)
                (out/f"m{i}_{suffix}.bin").write_bytes(data)
                info["bytes_out" if suffix else "bytes_in"] = len(data)
            rows.append((name, va, fa, vb, fb))
            stats[name] = info
            print(m, key, info["type"], len(va), len(vb), len(fa), len(fb),
                  info["bytes_in"], info["bytes_out"])
        metrics = render_report(rows, out/f"compare{m}.png", m)
        report[m] = dict(models=stats, metrics=metrics)
    (out/"metrics.json").write_text(json.dumps(report, indent=2), encoding="utf8")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--screen-lod", action="store_true",
                        help="try additional edge collapses with projected image checks")
    args = parser.parse_args()
    generate(args.source, args.output, args.screen_lod)
