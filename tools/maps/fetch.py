"""Prepare private Tokyo layers. No release or default SD image is modified."""
import argparse
import hashlib
import os
from pathlib import Path
import subprocess
import sys
import struct
from urllib.request import Request, urlopen

sys.dont_write_bytecode = True
from osm import convert

ROOT = Path(__file__).resolve().parents[2]
CACHE = Path("build/maps")
OSM = "https://api.openstreetmap.org/api/0.6/map?bbox=139.756,35.676,139.773,35.687"
SNAPSHOT = "60caa86bc07dc268510960d1ab0247a7a6eefac7eba45156525cf150abd7426e"
GEOMETRY = "80aef19f853079474a03d7eda6f4be969728c9595d3ddf6226f433971fe5cdb0"


def prepare_osm(pin, offline):
    source = CACHE / "tokyo.osm"
    if not source.exists():
        if offline:
            raise SystemExit("Missing local tokyo.osm. Run without --offline to fetch.")
        request = Request(OSM, headers={"User-Agent": "CardputerOS-Maps/1.0 (local extract)"})
        with urlopen(request, timeout=60) as response:
            raw = response.read(32 * 1024 * 1024)
        if len(raw) >= 32 * 1024 * 1024:
            raise SystemExit("OSM response too large")
        source.write_bytes(raw)
    digest = hashlib.sha256(source.read_bytes()).hexdigest()
    print("OSM SHA256", digest)
    if pin and digest != pin.lower():
        raise SystemExit("Input differs from --osm-sha256")
    # The live XML includes server-specific metadata. An identical map may
    # have a different raw hash. Check the derived geometry in that case.
    data = convert(source)
    if digest != SNAPSHOT and not pin and hashlib.sha256(data).hexdigest() != GEOMETRY:
        raise SystemExit("OSM changed. Review build/maps/tokyo.osm and pin the reviewed "
                         "snapshot with --osm-sha256 " + digest)
    (CACHE / "tokyo.sha256").write_text(digest + "  tokyo.osm\n", encoding="ascii")
    (CACHE / "tokyo.bin").write_bytes(data)
    offset = 0
    while offset < len(data):
        kind, _, count = struct.unpack_from("<BBH", data, offset)
        end = offset + 4 + count*4
        if kind == 7:
            (CACHE / "trip.bin").write_bytes(data[offset:end])
            return
        offset = end
    raise ValueError("Missing Tokyo replay")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--offline", action="store_true", help="only use cached inputs")
    parser.add_argument("--osm-sha256", help="pin a reviewed replacement OSM snapshot")
    parser.add_argument("--osm-only", action="store_true", help="omit the PLATEAU layer")
    parser.add_argument("--japan",action="store_true",help="include national, regional and Sapporo maps")
    parser.add_argument("--image", action="store_true", help="create build/maps/local.img")
    args = parser.parse_args()
    os.chdir(ROOT)
    CACHE.mkdir(parents=True, exist_ok=True)
    prepare_osm(args.osm_sha256, args.offline)
    layers = ["tokyo", "trip"]
    for tool, src, dest in (("tiles", "tokyo.bin", "tiles"),
                            ("routing", "tokyo.osm", "graph"),
                            ("places", "tokyo.osm", "places"),
                            ("vectors", "places.bin", "vectors")):
        subprocess.run([sys.executable, "-B", f"tools/maps/{tool}.py",
                        str(CACHE / src), str(CACHE / (dest + ".bin"))], check=True)
        layers.append(dest)
    if not args.osm_only:
        cmd = [sys.executable, "tools/maps/plateau.py"]
        subprocess.run(cmd if args.offline else cmd + ["--fetch"], check=True)
        layers.append("plateau")
    if args.japan:
        from japan import prepare, AREAS
        prepare(args.offline)
        layers.extend("jp/"+area[0].lower() for area in AREAS)
        layers.extend(["jp/sapporo", "jp/places", "jp/vectors", "jp/graph"])
    if args.image:
        cmd = [sys.executable, "tools/mkimage.py", "--emu", "-B", str(CACHE),
               "-o", str(CACHE / "local.img")]
        for name in layers:
            cmd.extend(["--extra", f"{CACHE.as_posix()}/{name}.bin=maps/{name}.bin"])
        subprocess.run(cmd, check=True)
    print("Map data (c) OpenStreetMap contributors, ODbL, "
          "https://www.openstreetmap.org/copyright")
    if not args.osm_only:
        print("Adapted PLATEAU Chiyoda 2025 LOD1 building bounds, "
              "https://www.mlit.go.jp/plateau/")


if __name__ == "__main__":
    main()
