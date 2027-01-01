"""Build a local CMP1 city pack from an OSM XML extract and optional PLATEAU inputs.

Use a neighbourhood-sized extract. No downloads or device operations.
© OpenStreetMap contributors, ODbL. PLATEAU inputs require MLIT credits.
"""
import argparse
import collections
import math
from pathlib import Path
import struct
import tempfile
import xml.etree.ElementTree as ET

import pack
import places
import routing
import vectors
from trial import pack_tokyo as tiles
from trial.repack import repack


def add_labels(data, chunks):
    # One station or other landmark per cell. Full names remain searchable.
    cells = {}
    for i, (x, y, field, tags) in enumerate(vectors.POI.iter_unpack(data[4:]), 1):
        category = tags.split(b"\0", 1)[0].split()
        if not (b"station" in category or b"place" in category):
            continue
        name = field.split(b"\0", 1)[0]
        x, y = x*8, y*8
        k = tiles.key(x//tiles.N, y//tiles.N, 2, 255)
        priority = 100 if b"station" in category else 80
        cells[k] = max(cells.get(k, ()), (priority, -len(name), name, i, x, y))
    for k, (priority, _, name, i, x, y) in sorted(cells.items()):
        rec = struct.pack("<QHHBBBB", (3<<62)+i, x % tiles.N, y % tiles.N,
                          priority, 1, len(name), 0)
        chunks[k].append(tiles.pad(rec+name, 4))


def add_buildings(records, chunks, side, limit):
    def distance(record):
        uid, x, y = struct.unpack_from("<Qii", record)
        return x*x+y*y, uid

    candidates = sorted(records, key=distance)
    if not candidates:
        raise ValueError("No PLATEAU buildings in the selected area")
    if limit is not None and len(candidates) > limit:
        print(f"PLATEAU: keeping nearest {limit} of {len(candidates)} buildings")
        candidates = candidates[:limit]
    for record in candidates:
        coarse = tiles.simplify_building(record, 2)
        for lod, mesh in enumerate((record, record, coarse, coarse)):
            uid, x, y, n, nt = struct.unpack_from("<QiiHH", mesh)
            if not (3 <= n <= 2048 and nt and len(mesh)+8 <= 32768):
                raise ValueError(f"Unsupported mesh {uid}: {n} vertices and {nt} triangles")
            vertices = struct.iter_unpack("<hhh", mesh[20:20+6*n])
            radius = math.ceil(max(math.hypot(a,b)+.54*abs(c) for a,b,c in vertices)/8)+2
            k = tiles.key(x//tiles.N, y//tiles.N, 7, lod)
            side[k+(len(chunks[k]),)] = tiles.BOUNDS.pack(x//8, y//8, radius)
            chunks[k].append(mesh)
    print("Buildings", len(candidates))


def page_bounds(payload, bounds):
    """Conservative number of pinned 4 KiB pages per draw at each zoom.

    Bound the rotated viewport by its circumradius. Bucket all possible
    camera centres into 256 m squares, unioning pages within each bucket.
    Streaming hints do not consume pinned slots. Layer 7 positions use the
    side index so that building parts crossing a tile edge are included.
    """
    w, s, e, n = bounds
    idx = tiles.ENTRY.iter_unpack((payload/"map.idx").read_bytes())
    side = tiles.BOUNDS.iter_unpack((payload/"bounds.bin").read_bytes())
    # Match select_tiles: 320x158 pixels, plus eight pixels of overscan.
    # The two closer zooms share LOD 0 and fit inside its 1 m/px bound.
    radius_px = math.ceil(math.hypot(160 + 8, 79 + 8))
    bins = [collections.defaultdict(set) for _ in range(4)]
    for row, (x, y, pad) in zip(idx, side):
        east, north, layer, lod, leaf = row[:5]
        offset, size = row[-3:-1]
        pages = range(offset//4096, (offset+size-1)//4096+1)
        span = 0 if layer == 7 else 256
        if layer != 7:
            def axis(i):
                cell = sum(((leaf >> (2*k+i)) & 1) << k for k in range(4))
                return (16*row[i]+cell)*256
            x, y = axis(0), axis(1)
            pad = 2
        for z in (range(4) if layer == 2 else (lod,)):
            d = pad + (radius_px + (64 if layer == 2 else 0))*(1 << z)
            for a in range(max(w, x-d)//256, min(e, x+span+d)//256+1):
                for b in range(max(s, y-d)//256, min(n, y+span+d)//256+1):
                    bins[z][a,b].update(pages)
    return [max(map(len, cells.values()), default=0) for cells in bins]


def create(source, target, info, plateau=(), limit=None):
    """Use the same local metre projection as cz_map_grid_project zone 0."""
    info.fields()
    if info.zone != 0 or info.grid not in (None, (0, 0)):
        raise ValueError("Local OSM generation requires a zone 0 origin at grid (0,0)")
    if target.exists() or target.is_symlink():
        raise ValueError("Use a new output directory")
    if limit is not None and limit < 1:
        raise ValueError("Building limit must be positive")
    lat, lon = (v/1e7 for v in info.origin)
    dx = 111320*math.cos(math.radians(lat))
    grid = (lon, lat, dx)

    def project(x, y):
        return round(math.remainder(x-lon,360)*dx*8), round((y-lat)*110940*8)

    chunks = collections.defaultdict(list)
    side = {}
    tiles.geometry([source.read_bytes()], chunks, project=project, extent=info.bounds,
                   origin=(0,0), keep_minor=True)
    if not chunks:
        raise ValueError("No drawable OSM ways in the selected area")
    if plateau:
        from plateau_area import buildings
        add_buildings(buildings(plateau, project, info.bounds), chunks, side, limit)
    poi = places.convert(source, grid=grid, bounds=info.bounds, optional=True)
    graph = routing.convert(source, grid=grid, bounds=info.bounds, optional=True)
    target.parent.mkdir(exist_ok=True, parents=True)
    with tempfile.TemporaryDirectory(dir=target.parent, prefix=".region-") as folder:
        stage = Path(folder)
        if poi:
            add_labels(poi, chunks)
            (stage/"places.bin").write_bytes(poi)
            (stage/"vectors.bin").write_bytes(vectors.convert(poi, bounds=info.bounds))
        if graph:
            (stage/"graph.bin").write_bytes(graph)
        tiles.emit(stage, chunks, side, None)
        payload = stage
        if side:
            payload = stage/"compact"
            repack(stage, payload)
        pages = page_bounds(payload, info.bounds)
        print("Conservative 4 KiB page counts (1/2/4/8 m per pixel)", pages)
        if max(pages) > 256:
            raise ValueError("View may exceed 256 pages. Reduce --bounds or --max-buildings.")
        pack.build(payload, target, info, stage if poi or graph else None)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path, help="Local OSM XML file")
    parser.add_argument("target", type=Path, help="New CMP1 output directory")
    parser.add_argument("--id", required=True)
    parser.add_argument("--format", type=int, choices=(1,2), default=1)
    parser.add_argument("--revision", type=int, default=1)
    parser.add_argument("--origin", type=float, nargs=2, required=True, metavar=("LAT", "LON"),
                        help="Centre in decimal degrees")
    parser.add_argument("--bounds", type=int, nargs=4, default=(-700,-530,700,530),
                        metavar=("WEST","SOUTH","EAST","NORTH"), help="Local metre offsets")
    parser.add_argument("--plateau", type=Path, action="append", default=[],
                        help="Local PLATEAU source, repeat for more than one file")
    parser.add_argument("--max-buildings", type=int,
                        help="Only keep this many buildings nearest the pack origin")
    args = parser.parse_args()
    try:
        info = pack.Info(args.id, args.revision, tuple(round(x*1e7) for x in args.origin),
                         tuple(args.bounds), 0, version=args.format)
        create(args.source, args.target, info, args.plateau, args.max_buildings)
        print(pack.verify(args.target))
    except (OSError, ValueError, OverflowError, struct.error, ET.ParseError) as exc:
        parser.error(str(exc))


if __name__ == "__main__":
    main()
