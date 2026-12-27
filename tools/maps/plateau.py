"""Convert PLATEAU Chiyoda LOD1 building bounds to Maps records offline.

From the repository root, run python tools/maps/plateau.py --fetch to retrieve
the missing inputs into build/maps/plateau/ and produce build/maps/plateau.bin.
Omit --fetch for an offline rebuild. The source URL was discovered via
https://api.plateauview.mlit.go.jp/datacatalog/3dtiles/13101-bldg-lod1-latest/tileset.json
(root.children[0].content.uri). Use the pinned version even if latest changes.

These are all leaf tiles intersecting the Tokyo Station window. The meshes
are Draco-compressed. Use the per-building geographic bounding boxes in the
batch table as approximate roofs. Adjacent boxes may overlap. Heights are
measured metres where provided, otherwise the vertical span of the model.
"""
import argparse
import hashlib
import json
from pathlib import Path
import struct
from urllib.request import urlopen


CACHE = Path("build/maps/plateau")
OUTPUT = CACHE.parent / "plateau.bin"
BASE = ("https://assets.cms.plateau.reearth.io/assets/3f/e07412-5455-40c0-9f64-2ac43086a209/"
        "13101_chiyoda-ku_pref_2025_citygml_1_op_bldg_3dtiles_13101_chiyoda-ku_lod1/")
HASHES = {
    "tileset.json": "37eace6bc1c4cce14c7dab3d81fc221a584a284cce3cf4b905f254aeb09d54e9",
    "data10.b3dm": "861cbb13a7fa4cae378c217a1d1401e9fc55a2f3d6cc71f7c7ea8dca74ac8af5",
    "data11.b3dm": "ec2804c195b549ea69933d9844e09a93f61e91b78e11ab844171ea7b6488497f",
    "data12.b3dm": "696f57e85e5994b40d881c4a0be57da950c5df1f5585d7a09ac8bb125c270f29",
    "data14.b3dm": "499f41c1cce121941fc7667248b24fb2ecb22bd9b0ea23ee74a11108ffb997c7",
    "data16.b3dm": "e2efcaf7548b71736d0bd6c3b2e5537b984435f1cf86bf8422d357d53ed32dcd",
}
RECORD = struct.Struct("<BBH8h")


def buildings(data):
    magic, version, size, ft, fb, bt, bb = struct.unpack_from("<4s6I", data)
    if (magic, version, size) != (b"b3dm", 1, len(data)):
        raise ValueError("invalid b3dm header")
    count = json.loads(data[28:28 + ft])["BATCH_LENGTH"]
    start = 28 + ft + fb
    table = json.loads(data[start:start + bt])
    binary = memoryview(data)[start + bt:start + bt + bb]

    def column(name):
        prop = table[name]
        if isinstance(prop, list):
            return prop
        if prop["componentType"] != "DOUBLE" or prop["type"] != "SCALAR":
            raise ValueError(f"unexpected column type for {name}")
        return struct.unpack_from(f"<{count}d", binary, prop["byteOffset"])

    fields = ("gml_id", "_xmin", "_ymin", "_xmax", "_ymax", "bldg:measuredHeight",
              "_zmin", "_zmax")
    for uid, west, south, east, north, h, base, top in zip(*map(column, fields)):
        x0, x1 = [round((x - 139.7640) * 90400) for x in (west, east)]
        y0, y1 = [round((y - 35.6812) * 110940) for y in (south, north)]
        x0, x1 = max(x0, -700), min(x1, 700)
        y0, y1 = max(y0, -530), min(y1, 530)
        if x0 >= x1 or y0 >= y1:
            continue
        height = max(1, min(255, round(h or (top - base))))
        distance = (x0 + x1)**2 + (y0 + y1)**2
        yield uid, (distance, y0, RECORD.pack(10, height, 4, x0, y0, x1, y0, x1, y1, x0, y1))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--fetch", action="store_true", help="download missing pinned files")
    args = parser.parse_args()
    CACHE.mkdir(parents=True, exist_ok=True)
    roofs = {}
    for name, digest in HASHES.items():
        path = CACHE / name
        missing = not path.exists()
        if missing:
            if not args.fetch:
                parser.error(f"missing {path}, run with --fetch")
            url = BASE + ("data/" if name.endswith(".b3dm") else "") + name
            print(f"Fetching {url}")
            with urlopen(url, timeout=45) as response:
                data = response.read(4 * 1024 * 1024)
        else:
            data = path.read_bytes()
        if hashlib.sha256(data).hexdigest() != digest:
            raise ValueError(f"{name} differs from the pinned PLATEAU snapshot")
        if missing:
            path.write_bytes(data)
        if name.endswith(".b3dm"):
            roofs.update(buildings(data))
    if not roofs:
        raise ValueError("no buildings in window")
    selected = sorted(roofs.values())[:120_000 // RECORD.size]
    # Draw the more northerly south faces first, behind nearby buildings.
    selected.sort(key=lambda roof: roof[1], reverse=True)
    OUTPUT.write_bytes(b"".join(record for _, _, record in selected))
    manifest = "".join(f"{HASHES[name]}  {name}\n" for name in sorted(HASHES))
    (CACHE / "SHA256SUMS").write_bytes(manifest.encode("ascii"))
    print(f"{OUTPUT}: {len(selected)} building boxes, {OUTPUT.stat().st_size} bytes")


if __name__ == "__main__":
    main()
