# Japan conversion on GitHub Actions

Use the Japan map conversion workflow on the default branch after merge.
The initial branch run uses a push limited to the workflow file and a specific
commit subject. No conversion runs on pull requests. The workflow takes
`all`, one of the eight Geofabrik regions or a hyphen-separated list of
five-digit municipality codes. Up to five jobs run at once. Outputs are
public Actions artifacts with one-day retention per job. No Release is
created. Preserve LICENSE.txt and sources.jsonl alongside each output.
The report identifies upstream URLs, download SHA-256 values and coverage
losses. Upstream latest URLs can change between runs. A job that failed,
timed out or lacks a final complete=true record is incomplete. Inspect
building rejection counts even when all files were processed.

## Data products

* [OpenStreetMap via Geofabrik](https://download.geofabrik.de/asia/japan.html)
  is converted by region to CMP1 v1 geometry packs compatible with the
  current reader. Each 0.025 degree cell has a zone 0 origin at its centre.
  For longitude L and latitude B, x=floor(40L), y=floor(40B).
  Directory IDs are jR-X-Y, with R the zero-based index in national.REGIONS.
  Use the prefix from the artifact. Adjacent region extracts can overlap.
  These packs cover supported surface roads, railways and simple water
  and green polygons. They omit multipolygons, large rings, OSM buildings,
  POI search and pedestrian graphs. This is a geometry conversion, not a
  full national routing database or a v2 catalogue.
* [Project PLATEAU](https://docs.plateauview.mlit.go.jp/datasets/citygml/)
  uses the latest available municipal CityGML building files. Each
  CITY/FILE/X-Y.b3d is a sequence of little-endian u32 lengths followed
  by individual B3D2 chunks on that same grid. The lengths exclude their
  own four bytes. The geometry reader handles inline LOD1 solids only.
  Unsupported features such as interior rings are counted separately.
  It does not extrapolate buildings into cities without data.

## Assemble a local selection

Extract a road artifact and one or more matching building artifacts under
separate directories. Do not overwrite one city's attribution with another.
For example, Tokyo Station lies in x=5590, y=1427. Check the road ID and
the presence of matching .b3d files in the downloaded set. Replace REV with
a positive integer above the road and installed revisions.

```sh
python3 -B tools/maps/assemble.py build/roads/packs/j2-5590-1427 build/buildings build/tokyo-merged --revision REV
python3 -B tools/maps/pack.py check build/tokyo-merged
python3 -B tools/maps/pack.py install build/tokyo-merged "$SD"
```

The assembler validates the input, deduplicates building IDs, generates
the detail and footprint levels and checks the SD page budget. For dense
cells use --max-buildings N to limit the set explicitly. The current app
accepts 32 installed packs at once. A road-only pack can be installed
directly. Keep generated data outside Git.
