## Maps

Open **Maps** or run `app maps`. The **SIM** badge identifies the built-in
receiver simulation. The default town is fictional. Blue marks the
planned route and teal shows received fixes. The small stem indicates heading.
E and N are metres from the map origin. The default view is north up.

For Tokyo Station, follow the [local setup](modules/maps.md#private-tokyo-test-image).
The private SD image uses OpenStreetMap streets with a simulated walk towards
Kokyo Gaien. Press **3** to cycle through approximate PLATEAU building boxes
when loaded. The sequence is GPU (Tokyo GL or Tokyo V3D), Tokyo CPU, then off.
QEMU and devices without V3D skip the first mode. **Q** in Tokyo or Sapporo
cycles city geometry and visibility checks through NEON, QPU and CPU.
The small NEON or QPU label indicates acceleration. **3** controls building
drawing independently. **4** toggles GPU road triangles in either city.
**5** selects OpenGL (default) or direct V3D for both GPU layers.
Switching the renderer does not enable hidden layers. In Tokyo, G or V
indicates GPU roads. Sapporo shows GL or V3D.
Road drawing starts on CPU. QEMU keeps road drawing on CPU and falls back
to CPU when QPU is selected.

* **M** opens the [regional atlas](modules/maps-regions.md) when installed.
  **J**, **K** and **B** jump to Japan, Kanto and Hokkaido. **S** from the
  overview opens Sapporo Station. Press **S** again for nearby places.
  In Sapporo, **A** sets the start at the crosshair. **W** sets or clears
  a destination and **D** fits the walk. The default start is the station.
  **Enter** returns to the Tokyo fix, **Esc** restores the previous local view.
* **Y** opens saved places in either city. Save the destination or, with
  no pin, the map centre. Enter a name, then select a saved item to use
  it as a destination or remove it. These files stay on the SD card.
* **L** opens walking details in either city. Select a bend to centre it.
  The estimated time assumes 80 metres per minute. The start and end gaps
  are straight-line offsets from the mapped path, excluded from the estimate.
* **P** starts a new Tokyo simulation along the selected walking path,
  from its first mapped point to its last. This resets the trail. **R**
  restores the original Tokyo walk. Changing the pin changes directions
  while the simulation continues until you press **P** again or reset.
* Pan with the arrows, zoom in/out with **I/O** and press **Enter** to follow again.
* **U** switches between north up and course up (H-UP). The red dot on the
  compass points north. Panning follows the screen axes in either mode.
* **S** searches for a name or type such as `cafe`. Enter an empty query
  for nearby places. Empty city queries use the selected backend to compute
  squared distances. Use arrows and **Enter** to select a destination.
* **V** selects text, NEON or experimental QPU scoring for the current session.
  NEON is the default on a Tokyo card with matching `vectors.bin`. Try `snack`
  or `coffee break`. Literal matches come first. Unrecognized queries use
  text matching. The fictional map only supports text search.
* **W** places a pin at the map centre or clears the existing destination.
  **D** switches between walking distance (WALK) and straight-line distance
  (PIN) with a Tokyo graph. Without a pin, **D** routes to the map centre.
  The purple path connects nearby graph vertices, excluding gaps between
  the endpoints and the walkable network. NO PATH means routing failed.
  The simulated receiver stays on its current trip until **P** or **R**.
* **TILE** indicates that the indexed street layer is active.
* **Space** pauses or resumes. **N** pauses and steps one simulated second.
  **T** cycles 8x, 32x and 1x. **R** restarts and clears the pin and track.
* **G** cuts or restores the virtual signal. After three simulated seconds
  the last known position turns red. Missing fixes leave gaps in the track.
* **H** opens help and suspends playback. **Esc** closes help or exits Maps.

The UTF-8 console accepts `mapvec neon こーひーでひとやすみ` and
`mapvec qpu coffee`. These commands show up to five results relative to
the map origin. On hardware, stop graphics jobs and run `mapvec bench coffee`
to compare five scans per worker limit. For street and building transforms
run `mapgeom tokyo`, `mapgeom sapporo` or `mapgeom plateau`. See the
[benchmark guide](modules/maps.md#vector-search-and-benchmark).
QEMU reports QPU unavailable.

### Diagnostic builds

With Maps closed and the LCD on, `mapbench native stages` and
`mapbench gl stages` measure application drawing through display transfer
completion. See [setup and control runs](modules/maps.md#lcd-stage-timings-2026-12-29).
Use [serial and stream](modules/maps.md#continuous-lcd-benchmark) to compare LCD overlap across 30 consecutive frames.
