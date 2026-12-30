"""National batch conversion. Local downloads and results belong in build/."""
import argparse
from collections import Counter, defaultdict
from contextlib import closing, redirect_stdout
import io
from hashlib import sha256
import json
import math
from pathlib import Path
import re
import sqlite3
import struct
import tempfile
import time
from urllib.parse import urlsplit
from urllib.request import Request, urlopen
import zlib

import osm
import pack
import plateau_area
from trial import pack_tokyo as tiles
from trial.audit import records

API = "https://api.plateauview.mlit.go.jp/datacatalog/"
BASE = "https://download.geofabrik.de/asia/japan/"
REGIONS = "hokkaido tohoku kanto chubu kansai chugoku shikoku kyushu".split()
HOSTS = {"api.plateauview.mlit.go.jp", "assets.cms.plateau.reearth.io", "download.geofabrik.de"}
NOTICE = """Map data only. Keep this notice and sources.jsonl with the output.
Road, railway, water and green space geometry derived from © OpenStreetMap contributors via Geofabrik.
https://www.openstreetmap.org/copyright  https://download.geofabrik.de/asia/japan.html
Database licensed under ODbL 1.0 https://opendatacommons.org/licenses/odbl/1-0/
Building geometry derived from Project PLATEAU, MLIT and the municipalities
listed in sources.jsonl. https://www.mlit.go.jp/plateau/faq/
CC BY 4.0 https://creativecommons.org/licenses/by/4.0/
Changes: selection, reprojection, triangulation, quantization and tiling.
Coverage is limited to supported features in each source. See the conversion report.
"""


def fetch(url, target, limit=2**30):
    parsed = urlsplit(url)
    if parsed.scheme != 'https' or parsed.hostname not in HOSTS:
        raise ValueError("unexpected source host")
    for attempt in range(4):
        digest = sha256()
        try:
            req = Request(url, headers={"User-Agent": "cardputer-maps/1 (github.com/dj-oyu/cardputer-maps)"})
            with urlopen(req, timeout=90) as src, target.open("wb") as dest:
                if src.status != 200:
                    raise ValueError("partial response")
                while block := src.read(1024*1024):
                    if dest.tell()+len(block) > limit:
                        raise ValueError("source too large")
                    digest.update(block)
                    dest.write(block)
                if not dest.tell() or int(src.headers.get("Content-Length", dest.tell())) != dest.tell():
                    raise OSError("short read")
            return digest.hexdigest()
        except OSError:
            if attempt == 3:
                raise
            time.sleep(3 * 2**attempt)


def plan():
    with tempfile.TemporaryDirectory() as tmp:
        path = Path(tmp)/"catalog.json"
        fetch(API+"plateau-datasets", path, 64 << 20)
        entries = json.loads(path.read_bytes())["latest_citygml"]
    ids = sorted({item["city_code"] for item in entries if "bldg" in item["feature_types"]})
    if not ids or not all(re.fullmatch("[0-9]{5}", i) for i in ids):
        raise ValueError("invalid municipality list")
    groups = min(64, len(ids))
    return REGIONS + ["-".join(ids[i::groups]) for i in range(groups)]


# A shared 0.025 degree grid. E7 origins are exact and independent of coverage.
def cell(lon, lat):
    return math.floor(lon*40), math.floor(lat*40)


def grid(x, y):
    lat, lon = (y+.5)/40, (x+.5)/40
    dx = 111320*math.cos(math.radians(lat))
    def project(a, b):
        return round((a-lon)*dx*8), round((b-lat)*110940*8)
    w = math.ceil(dx/80)
    return (y*250000+125000, x*250000+125000), (-w, -1387, w, 1387), project


def log(out, **row):
    with (out/"sources.jsonl").open("a", encoding="utf-8") as f:
        print(json.dumps(row, ensure_ascii=False), file=f)


def convert_gml(path, folder, counts):
    # Write individual native chunks. Folders are per input file so failures
    # cannot leave a partial tile mixed into another municipality.
    def reject(exc):
        counts[str(exc).split(": ")[-1].split(" in /")[0][:80]] += 1
    with path.open("rb") as source:
        for uid, triangles in plateau_area._models(source, path, reject):
            pts = [p for t in triangles for p in t]
            a, b, _ = zip(*pts)
            x, y = cell((min(a)+max(a))/2, (min(b)+max(b))/2)
            _, bounds, project = grid(x, y)
            try:
                mesh = plateau_area._record(uid, triangles, project, bounds)
            except ValueError as exc:
                reject(exc)
                continue
            if not mesh:
                counts["degenerate"] += 1
                continue
            chunk = b"B3D2\1\0\0\0"+mesh
            records(chunk, 7, 1)
            key = folder/f"{x}-{y}.b3d"
            with key.open("ab") as dst:
                dst.write(struct.pack("<I", len(chunk)))
                dst.write(chunk)
            counts["buildings"] += 1


def city(code, out, tmp):
    catalog = tmp/"city.json"
    url = API+"citygml/"+code+"?types=bldg"
    digest = fetch(url, catalog, 64 << 20)
    cities = [c for c in json.loads(catalog.read_bytes())["cities"] if c["cityCode"] == code]
    if len(cities) != 1 or not cities[0]["files"].get("bldg"):
        raise ValueError("no unique building source")
    c = cities[0]
    files = c["files"]["bldg"]
    log(out, city=code, name=c["cityName"], year=c["year"], url=url, sha256=digest, files=len(files))
    print(code, len(files), "files", flush=True)
    failed = 0
    total = Counter()
    for i, item in enumerate(files):
        path = tmp/"model.gml"
        counts = Counter()
        try:
            with tempfile.TemporaryDirectory(dir=tmp) as folder:
                digest = fetch(item["url"], path, 3 << 30)
                convert_gml(path, Path(folder), counts)
                result = out/code/str(i)
                result.parent.mkdir(exist_ok=True)
                Path(folder).rename(result)
                total.update(counts)
                log(out, city=code, file=i, url=item["url"], sha256=digest, counts=counts)
        except Exception as exc:
            failed += 1
            log(out, city=code, file=i, url=item["url"], error=str(exc)[:240])
        finally:
            path.unlink(missing_ok=True)
        time.sleep(.25)
    log(out, city=code, total=total, failed=failed)
    return failed + int(not total["buildings"])


def stage(db, uid, tags, points):
    style = osm.classify(tags)
    if style not in (1, 2, 4, 5, 6) or len(points) < 2 or (style <= 2 and (len(points)>300 or points[0]!=points[-1])):
        return
    payload = zlib.compress(json.dumps([uid, style, tags, points]).encode(), 1)
    # Include cells crossed by segments with both endpoints outside.
    touched = set()
    x, y = cell(*points[0])
    for p in points[1:]:
        a, b = cell(*p)
        for i in range(min(x, a), max(x, a)+1):
            for j in range(min(y, b), max(y, b)+1):
                touched.add((i, j))
        x, y = a, b
    db.executemany("insert into ways values(?,?,?)", ((i, j, payload) for i, j in touched))


def convert_roads(db, out, region, revision):
    db.execute("create index cells on ways(x,y)")
    stats = Counter()
    for x, y in db.execute("select distinct x,y from ways order by x,y"):
        origin, bounds, project = grid(x, y)
        chunks = defaultdict(list)
        for row, in db.execute("select body from ways where x=? and y=?", (x, y)):
            uid, style, tags, points = json.loads(zlib.decompress(row))
            tiles.encode_way(uid, style, tags, [project(*p) for p in points],
                             chunks, bounds, (0, 0), True, stats)
        if not chunks:
            continue
        # Very short lines can disappear on coarse levels. Preserve the
        # corresponding fine geometry if an entire level would be empty.
        levels = {k[3] for k in chunks}
        for lod in set(range(4))-levels:
            for k, group in list(chunks.items()):
                if k[3] == min(levels):
                    chunks[k[:3]+(lod,)+k[4:]] = group
        name = f"j{REGIONS.index(region)}-{x}-{y}"
        info = pack.Info(name, revision, origin, bounds, 0, (0, 0))
        with tempfile.TemporaryDirectory(dir=out.parent) as folder:
            with redirect_stdout(io.StringIO()):
                tiles.emit(Path(folder), chunks, {}, None)
            pack.build(Path(folder), out/"packs"/name, info)
        stats["packs"] += 1
    log(out, region=region, counts=stats)
    return stats["packs"]


def roads(region, out, tmp, revision):
    import osmium
    source = tmp/"region.osm.pbf"
    url = BASE+region+"/"+region+"-latest.osm.pbf"
    digest = fetch(url, source, 3 << 30)
    log(out, region=region, url=url, sha256=digest)
    with closing(sqlite3.connect(tmp/"ways.db")) as db:
        db.execute("pragma journal_mode=off")
        db.execute("pragma synchronous=off")
        db.execute("create table ways(x integer,y integer,body blob)")
        class Reader(osmium.SimpleHandler):
            def way(self, way):
                if not any(k in way.tags for k in ('highway', 'railway', 'natural', 'leisure', 'landuse')):
                    return
                if any(not n.location.valid() for n in way.nodes):
                    raise ValueError(f"missing reference on way {way.id}")
                stage(db, way.id, dict(way.tags), [(n.lon, n.lat) for n in way.nodes])
        Reader().apply_file(str(source), locations=True, idx="sparse_mem_array")
        db.commit()
        source.unlink()
        print("Indexed", region, flush=True)
        return int(not convert_roads(db, out, region, revision))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("batch")
    parser.add_argument("--out", type=Path, default=Path("build/national"))
    parser.add_argument("--revision", type=int, default=1)
    args = parser.parse_args()
    if args.batch == "plan":
        print(json.dumps(plan(), separators=(",", ":")))
        return
    out = args.out
    out.mkdir(parents=True)
    (out/"LICENSE.txt").write_text(NOTICE, encoding="utf-8")
    log(out, batch=args.batch, revision=args.revision)
    failed = 0
    with tempfile.TemporaryDirectory(dir=out.parent) as folder:
        tmp = Path(folder)
        if args.batch in REGIONS:
            failed = roads(args.batch, out, tmp, args.revision)
        elif re.fullmatch(r"[0-9]{5}(-[0-9]{5})*", args.batch):
            for code in args.batch.split("-"):
                try:
                    failed += city(code, out, tmp)
                except Exception as exc:
                    log(out, city=code, error=str(exc)[:240])
                    failed += 1
        else:
            parser.error("unknown batch")
    log(out, complete=not failed, failed=failed)
    if failed:
        raise SystemExit(f"{failed} incomplete sources, see sources.jsonl")


if __name__ == "__main__":
    main()
