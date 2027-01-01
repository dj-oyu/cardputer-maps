# Cardputer Maps

[日本語](README.ja.md) · [Controls](docs/USAGE.md) · [Local setup](docs/modules/maps.md)

A CardputerOS application for exploring offline maps on a 320 × 170 display.
The simulated receiver walks from Tokyo Station towards Kokyo Gaien while
you browse another area. Press M to choose a region and Enter on the map to return to the current position.

The optional local preview has eight regional overviews and two detailed
station areas. Both cities support place search, saved destinations and
walking directions. Tokyo also has route simulation and optional PLATEAU
building boxes. The
formats are experimental. Coverage and [limits](docs/modules/maps-regions.md)
vary by area.

## Build the module

On Linux with Make, GCC, Python 3.10+ and gcc-aarch64-linux-gnu installed:

```sh
make -j4
make test
```

The output is a relocatable AArch64 object for the OS linker. To build a
bootable system, copy the apps/maps directory into a compatible
[CardputerOS](https://github.com/dj-oyu/cardputerOS) source tree and build
that tree with its normal strict kernel build. Use the OS headers there.
The subset of MIT-licensed headers here supports independent compilation
and host tests. No OS binary or firmware is included.

Prepare [CMP1 city packs](docs/modules/maps-cmp1.md) on a PC and install
them under /maps/packs/ on the card. Close Maps before installing,
updating or removing packs. Reopen Maps to rescan. Use **A** to select
a pack. **G** toggles EXT 5V and Cap LoRa GNSS. **H** shows both states.
With a walking destination, **Enter** resumes GPS following. Maps reroutes after three consecutive fixes more than 30 m off the route.
Search and walking directions are available in packs with places and a walking graph.
Directions from your position require a fix inside the map.
Use an OS that isolates GPIO15 receiver traffic from the shell.

Roads and buildings use GL by default. **3** toggles buildings.
The local map fills 320 × 158 pixels below the OS title and scale.
**I/O** zoom from 0.25 to 2,000 m/px, using the offline atlas above 8 m/px. With the national index installed, pan across Japan and zoom in at the destination.
Select a search result with **S** and **Enter** to see its name and distance on the right.
**B** lists bookmarks. Use A to add, D to delete and Enter to jump. The national map shares one list across Japan. **Y** opens the old list for the current cell.
**W** clears the pin. **Q/E** rotate by 15°, **0** resets
north up and **U** toggles course up. **Tab** toggles the HUD.
Press **H** for controls and **H** or **Esc** to close them.
Vector search defaults to NEON. **V** selects the backend.
See [Tokyo hardware measurements](docs/modules/maps.md#rendering-benchmark).

## Prepare local data

[Convert a local OSM XML extract](docs/modules/maps-cmp1.md) and optional
[PLATEAU buildings](docs/modules/maps-plateau.md) for a neighbourhood.
In **MAP** mode, press **R** to set the walking start and **S** to search
for a destination. **Y** manages saved places per pack ID.

With a [national index](docs/modules/maps-japan.md) installed, press **A**,
choose **Japan...** and select a city or enter latitude and longitude.

To prepare the original regional overview, run the following command.

```sh
python3 -B tools/maps/fetch.py --japan
```

Follow the [SD layout](docs/modules/maps.md#regional-preview). Without installed data Maps shows **No Data**. For nationwide geometry see the
[Actions conversion and assembly guide](docs/modules/maps-japan.md).
The workflow retains public artifacts for one day. Map files stay out
of Git. Software is [MIT](LICENSE). Map data has separate terms.

* © [OpenStreetMap contributors](https://www.openstreetmap.org/copyright), ODbL
* [Natural Earth](https://www.naturalearthdata.com/about/terms-of-use/), public domain
* [Project PLATEAU](https://www.mlit.go.jp/plateau/faq/), MLIT building data for Tokyo and Sapporo adapted for the map

### Nearby search in Japan
Install the [optional navigation files](docs/modules/maps-japan.md#nearby-search-and-walking) to search for facilities and plan short walks across neighboring national map cells. Coverage depends on the installed extracts. Use **S** for search and **L** for directions.

Japan navigation supports longer city walks across cells. Use **R** to set the start, **O** to zoom out, pan and press **W** at the destination. See [walking across map cells](docs/USAGE.md#walking-across-map-cells).

## Navigation tools

Press **K** for map diagnostics, nationwide search, GPS recording and replay,
resume settings and return to destination. **J** enables Japanese walking
cues on systems with speech models. [Usage and privacy](docs/USAGE.md#map-tools-and-privacy)
covers the saved view and private recordings. See [search](docs/modules/maps-search.md)
and [SD installation](docs/modules/maps-japan.md).
