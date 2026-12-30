"""Hosted regional conversion with disk, CPU and wall-time accounting."""
import json
import os
from pathlib import Path
import resource
import shutil
import struct
import subprocess
import sys
import tempfile
import time
import zlib

from national import BASE, REGIONS, fetch


def verify(out):
    data = (out / "walk2.idx").read_bytes()
    magic, count, row, crc, header, flags, lo, hi = struct.unpack_from("<4s7I", data)
    if (magic, row, header, flags) != (b"JWA2", 36, 32, 0) or not count or len(data) != 32+36*count or zlib.crc32(data[32:]) != crc:
        raise ValueError("bad index")
    last = -1
    sizes = [[], []]
    for x, y, *descriptors in struct.iter_unpack("<HH8I", data[32:]):
        key = (y << 16) | x
        if key <= last:
            raise ValueError("unsorted cells")
        last = key
        for i, kind in enumerate((b"POI2", b"NET2")):
            offset, packed, raw, check = descriptors[4*i:4*i+4]
            if not (offset or packed or raw or check):
                continue
            shard, size = divmod(packed, 1 << 22)
            with (out / f"v{shard:03d}.bin").open("rb") as f:
                if f.read(16) != struct.pack("<4sIII", b"JWS2", shard, lo, hi):
                    raise ValueError("wrong dataset")
                f.seek(offset)
                block = zlib.decompress(f.read(size), -15)
            if len(block) != raw or raw > 4 << 20 or not block.startswith((kind, b'CHN2') if i else kind) or zlib.crc32(block) != check:
                raise ValueError("bad data stream")
            sizes[i].append(size)
    stats = dict(cells=count, index_bytes=len(data))
    for name, values in zip(("poi", "graph"), sizes):
        values.sort()
        stats[name] = dict(bytes=sum(values), p95=values[len(values)*95//100], maximum=max(values))
    return stats


def main(region):
    if region not in REGIONS:
        raise ValueError(region)
    out = Path("build/walk")
    out.parent.mkdir(exist_ok=True)
    start = time.monotonic()
    url = BASE + region + "/" + region + "-latest.osm.pbf"
    with tempfile.TemporaryDirectory(dir=out.parent) as tmp:
        src = Path(tmp) / (region + ".osm.pbf")
        sha = fetch(url, src, 3 << 30)
        t = time.monotonic()
        stats = dict(region=region, url=url, sha256=sha, input_bytes=src.stat().st_size,
                     download_s=round(t-start, 2))
        print(stats)
        before = shutil.disk_usage(tmp).free
        peak = 0
        job = subprocess.Popen([sys.executable, "-uB", "tools/maps/japan_walk2.py", "--merge-ids",
                                "--out", str(out), str(src)], env=dict(os.environ, TMPDIR=str(Path(tmp).resolve())))
        while True:
            try:
                code = job.wait(timeout=5)
            except subprocess.TimeoutExpired:
                code = None
            peak = max(peak, before-shutil.disk_usage(tmp).free)
            if code is not None:
                if code:
                    raise SystemExit(code)
                break
        end = time.monotonic()
        r = resource.getrusage(resource.RUSAGE_CHILDREN)
        stats.update(convert_s=round(end-t, 2), peak_rss_kib=r.ru_maxrss,
                     cpu_s=round(r.ru_utime+r.ru_stime, 2), disk_growth_bytes=peak,
                     merge_bytes=(out/"merge.ids").stat().st_size,
                     output_bytes=sum(p.stat().st_size for p in out.iterdir() if p.name!="merge.ids"))
        stats.update(verify(out))
        stats["verify_s"] = round(time.monotonic()-end, 2)
        result = json.dumps(stats, sort_keys=True)
        (out / "cost.json").write_text(result+"\n")
        print("WALK_COST", result)


if __name__ == "__main__":
    main(sys.argv[1])
