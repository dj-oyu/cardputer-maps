# Cardputer Maps

[日本語](README.ja.md) · [Controls](docs/USAGE.md) · [Local setup](docs/modules/maps.md)

A CardputerOS application for exploring offline maps on a 320 × 170 display.
The simulated receiver walks from Tokyo Station towards Kokyo Gaien while
you browse another area. Press K for Kanto, B for Hokkaido, S for Sapporo
Station and Enter to return to the Tokyo fix. J opens Japan and M lists maps.

The optional local preview has eight regional overviews and two detailed
station areas. Both cities support place search, saved destinations and
walking directions. Tokyo also has route simulation and optional PLATEAU
building boxes. The
formats are experimental. Coverage and [limits](docs/modules/maps-regions.md)
vary by area. The receiver is simulated even on the physical device.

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

Press **3** to cycle buildings through GPU, CPU and hidden, **4** to toggle
road triangles and **5** to switch between OpenGL (default GPU renderer)
and direct V3D. Roads start on CPU. QEMU skips GPU rendering. Press **Q** to cycle city geometry through NEON, QPU and CPU.
Multi-worker projection and search require the matching CardputerOS VC
driver. Search defaults to NEON and geometry defaults to CPU. The QEMU
integration script belongs in the OS tests/integration directory.
See [Tokyo hardware measurements](docs/modules/maps.md#rendering-benchmark).

## Prepare local data

```sh
python3 -B tools/maps/fetch.py --japan
```

Follow the [SD layout](docs/modules/maps.md#regional-preview). The
fictional town works without downloads. Map generation is local only.
CI compiles the app and tests synthetic fixtures. Map files stay out
of Git. Software is [MIT](LICENSE). Map data has separate terms.

* © [OpenStreetMap contributors](https://www.openstreetmap.org/copyright), ODbL
* [Natural Earth](https://www.naturalearthdata.com/about/terms-of-use/), public domain
* [Project PLATEAU](https://www.mlit.go.jp/plateau/faq/), Chiyoda 2025 LOD1 metadata, adapted to approximate boxes
