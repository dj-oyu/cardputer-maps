# PLATEAU geometry in CMP1

Run from the Maps repository on the PC. Keep source data, decoded sidecars
and generated packs under ignored build directories. Use local OSM XML
covering the same area. See the [CMP1 specification](maps-cmp1.md) for
installation, verification and data limits.

## Local CityGML

For a new district, pass one or more local building .gml files from the
PLATEAU udx/bldg directory. A directory is searched recursively. The
example below uses decimal origin latitude and longitude and local metre
bounds in west, south, east, north order.

```sh
python3 -B tools/maps/region.py build/area.osm build/my-city \
  --id my-city --origin 35.6812 139.764 --bounds -700 -530 700 530 \
  --plateau build/city/udx/bldg
python3 -B tools/maps/pack.py check build/my-city
```

The direct reader expects inline LOD1 solids with XYZ exterior posLists
in latitude, longitude, elevation order. It handles geographic EPSG 6697,
6668 and 4979 and assumes PLATEAU axis order if no CRS is specified.
It triangulates simple concave faces in their dominant plane, including
vertical walls. For inner rings, linked geometry, projected coordinates
or other LOD profiles, use triangulated B3DM leaves as below or preprocess
the source. Unsupported input can abort a build. Use a single source
edition. If multiple tiles contain the same GML ID the first selected
record wins.

## Reproduce the station inputs

The pinned station examples use MLIT Project PLATEAU LOD1 building data,
Tokyo Chiyoda and Chuo wards (2025) and Sapporo Chuo, Kita and Higashi
wards (2020, edition 7). The tile list comes from the
[PLATEAU catalog](https://api.plateauview.mlit.go.jp/datacatalog/3dtiles/01100-bldg-lod1-latest/tileset.json).
Use a trusted local copy of the Three.js glTF Draco JavaScript decoder,
supplied separately. Set DECODER to the path of the CommonJS factory
draco/gltf/draco_decoder.js. The adapter loads this file as code on the
host. It never downloads a decoder. In environments prohibiting upstream
code execution, use the CityGML path or previously decoded sidecars.

```sh
python3 -B tools/maps/fetch_area.py tokyo --fetch
python3 -B tools/maps/fetch_area.py chuo --fetch
python3 -B tools/maps/fetch_area.py sapporo --fetch
node tools/maps/decode_area.cjs "$DECODER" build/maps/plateau
node tools/maps/decode_area.cjs "$DECODER" build/maps/plateau-chuo
node tools/maps/decode_area.cjs "$DECODER" build/maps/plateau-sapporo
python3 -B tools/maps/region.py build/maps/tokyo.osm build/tokyo-both \
  --id tokyo-local --revision 2 --origin 35.6812 139.764 \
  --plateau build/maps/plateau --plateau build/maps/plateau-chuo
python3 -B tools/maps/region.py build/maps/jp/sapporo.osm build/sapporo-full \
  --id sapporo --origin 43.0686 141.3509 \
  --plateau build/maps/plateau-sapporo
```

Omit --fetch to check an existing cache. The decoder expects SHA256SUMS
in each directory, with one SHA-256 hex digest, two spaces and a leaf
filename per line. Use a dedicated directory for other local LOD1 B3DM
leaves and verify their hashes against your source inventory. Only the
single-primitive CESIUM_RTC profile with Draco POSITION and _BATCHID is
supported. Each .b3dm.json sidecar is paired to the source digest. The
converter transforms the Y-up offsets into ECEF, then geographic coordinates.

## Geometry and verification

Building centres must fall in the requested rectangle. Keep the original
triangulation at 1 and 2 m/px, weld on the 1/8 metre grid, drop collapsed
faces, and shade by surface normal. The minimum elevation becomes ground
level. At 4 and 8 m/px the existing B3D2 reducer uses a convex footprint
and maximum height. Each source building must fit 2,048 vertices and a
32 KiB chunk. Textures and source building attributes are excluded.

The local station runs used the default 1,400 × 1,060 m window. Tokyo had
626 building records from 13 leaves and Sapporo had 1,199 from 19 leaves.
Counts refer to distinct selected buildings before zoom duplication.
The direct CityGML reader has synthetic coverage. The station runs verify
the B3DM path against actual data.

```sh
python3 -B tools/maps/test_plateau_area.py
```

Keep attribution for © OpenStreetMap contributors (ODbL), MLIT Project
PLATEAU, the relevant edition and municipalities, and note local processing
when sharing permitted results. No source tiles are included here.
