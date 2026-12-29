# Maps regional preview

This is an experimental layout. Rebuild the application and the data
together. No compatibility guarantee is made across preview versions.

## Coverage and controls

The national atlas and eight regional overviews use public-domain
[Natural Earth 1:10m](https://www.naturalearthdata.com/about/terms-of-use/)
boundaries, populated places, roads and railroads. Generalization omits
small islands, minor roads and labels. The national view rotates the
archipelago clockwise to fit the LCD. Regional views are north-up.

Use M to choose a map, J for Japan, K for Kanto or B for Hokkaido. In an
overview press S to inspect Sapporo Station. Press S there again to search
near the cursor. I/O change scale and the arrows pan. Enter returns to
the local view in follow mode. Esc restores the local view. The
regional overview does not change the receiver origin. The A marker is a planning origin, independent of GNSS. Move the cursor
and press A to change it. Search or use W for the destination. D fits
the path and L shows bends. Use V to choose a search backend in either city.

## Draft layout

All paths below are relative to the SD card's maps directory. Binary
numbers are little endian. A missing regional file leaves the current
view and GNSS session intact. One regional file is loaded at a time.

| File | Role |
|---|---|
| jp/japan.bin | National overview |
| jp/kanto.bin, jp/hokkaido.bin, jp/tohoku.bin, jp/chubu.bin, jp/kansai.bin, jp/chugoku.bin, jp/shikoku.bin, jp/kyushu.bin | Regional overviews, including Okinawa in the last pack |
| jp/sapporo.bin | OSM streets near Sapporo Station |
| jp/graph.bin | Sapporo pedestrian network for route previews |
| jp/places.bin, jp/vectors.bin | Sapporo POI1 and VEC1 files |
| Top-level files | Tokyo detail, trip, graph, POIs and optional PLATEAU |

Each overview starts with JPM1, u16 area ID (0 through 8 in table order),
u16 initial metres per pixel and i16 east and north centre coordinates.
Project longitude and latitude as round((lon-136)*904) and
round((lat-36)*1110). Units approximate 100 metres at the reference
latitude. Never use these coordinates to estimate walking distances.

Records consist of a u8 kind, u8 flag and u16 count followed by 1–128
pairs of signed 16-bit coordinates. Polygon kind 1 uses the prefecture
number for focus and 0 for surrounding land. Rail and road polylines
use kinds 2 and 3. City labels use kind 4 with one point and 24 bytes
of NUL-terminated ASCII. Files are capped at 512 KiB.

Street views use the local metre format in [Maps](maps.md). The Sapporo
origin is 43.0686 N, 141.3509 E with 81,460 east and 110,940 north metres
per degree. The Tokyo graph, trip and pin always use the Tokyo origin.

## Before a stable national street format

See the [SD storage design study](maps-storage.md) for the proposed catalogue,
tile geometry, POI search and routing contracts. The following items still
require implementation and validation.

* Move area IDs, projections, bounds and available layers into a versioned
  catalogue shared by converters and readers.
* Replace the 30-bit street cell mask with a multi-level tile directory,
  stable feature IDs and indexed blocks addressable without loading them all.
* Define routing links between neighbours and POI/vector shards. Test
  border crossings, missing packs, interrupted updates and mixed versions.
* Measure SD reads, cache eviction, peak memory and frame time on the board.
  QEMU is for correctness only.
