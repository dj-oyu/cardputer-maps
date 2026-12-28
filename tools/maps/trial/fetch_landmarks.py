"""Fetch the five pinned PLATEAU 2025 LOD2 tiles for local shape tests.

Run python fetch_landmarks.py build/landmarks/src --fetch once, then omit
--fetch for offline validation. Keep raw tiles, textures and derived meshes
outside version control. Source: MLIT Project PLATEAU, Tokyo, 2025.
https://docs.plateauview.mlit.go.jp/datasets/3d-tiles/
The manifest records permanent tile URLs. Feature IDs are local to each
pinned tile. The lon/lat pairs are approximate search points, not anchors
for converting vertices. Draco decompression is a separate step.
"""
import argparse
import hashlib
import json
from pathlib import Path
import struct
from urllib.request import urlopen


def gml_id(data, index):
    if data[:4] == b"b3dm":
        ft, fb, bt = struct.unpack_from("<III", data, 12)
        start = 28 + ft + fb
        return json.loads(data[start:start+bt])["gml_id"][index]
    if data[:4] != b"glTF":
        raise ValueError("unknown tile format")
    # Taito uses 3D Tiles 1.1. Its single property table stores UTF-8
    # strings in a buffer view with UINT32 start and end offsets.
    size, = struct.unpack_from("<I", data, 12)
    doc = json.loads(data[20:20+size])
    table, = doc["extensions"]["EXT_structural_metadata"]["propertyTables"]
    prop = table["properties"]["gml_id"]
    if prop.get("stringOffsetType", "UINT32") != "UINT32" or index >= table["count"]:
        raise ValueError("unexpected GLB metadata layout")

    def view(key):
        item = doc["bufferViews"][prop[key]]
        start = 28 + size + item.get("byteOffset", 0)
        return data[start:start+item["byteLength"]]

    start, end = struct.unpack_from("<II", view("stringOffsets"), 4*index)
    return view("values")[start:end].decode("utf-8")


def ensure(out, name, info, fetch):
    path = out / info["file"]
    if path.name not in (name + ".b3dm", name + ".glb") or path.parent != out:
        raise ValueError("invalid tile path")
    size = info["size"]
    if not 0 < size <= 8 * 1024 * 1024:
        raise ValueError("unexpected tile size")
    cached = path.exists()
    if cached:
        with path.open("rb") as src:
            data = src.read(size + 1)
    elif fetch:
        url = info["url"]
        if not url.startswith("https://assets.cms.plateau.reearth.io/assets/"):
            raise ValueError("unexpected tile origin")
        with urlopen(url, timeout=60) as src:
            data = src.read(size + 1)
    else:
        raise FileNotFoundError(f"{path} missing, use --fetch")
    if len(data) != size or hashlib.sha256(data).hexdigest() != info["sha256"]:
        raise ValueError(f"{path} changed, check the snapshot")
    if gml_id(data, info["feature_id"]) != info["gml_id"]:
        raise ValueError(f"{path} feature identity mismatch")
    if not cached:
        out.mkdir(parents=True, exist_ok=True)
        with path.open("xb") as dest:
            dest.write(data)
    print(f"{name}: {size} bytes, feature {info['feature_id']} verified")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("out", type=Path)
    parser.add_argument("--fetch", action="store_true", help="download only missing tiles")
    args = parser.parse_args()
    manifest = Path(__file__).with_name("landmarks.json")
    for name, info in json.loads(manifest.read_text(encoding="utf-8")).items():
        ensure(args.out, name, info, args.fetch)


if __name__ == "__main__":
    main()
