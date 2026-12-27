## Maps

Open **Maps** or run `app maps`. The **SIM** badge identifies the built-in
receiver simulation. The default town is fictional. Blue marks the
planned route and teal shows received fixes. The small stem indicates heading.
E and N are metres from the map origin. The default view is north up.

For Tokyo Station, follow the [local setup](modules/maps.md#private-tokyo-test-image).
The private SD image uses OpenStreetMap streets with a simulated walk towards
Kokyo Gaien. Press **3** to toggle approximate PLATEAU building boxes when loaded.
Tokyo / GL indicates the TinyGL overlay. Tokyo / 3D indicates CPU drawing.

* **M** opens the [regional atlas](modules/maps-regions.md) when installed.
  **J**, **K** and **B** jump to Japan, Kanto and Hokkaido. **S** from the
  overview opens Sapporo Station. Press **S** again for nearby places.
  **Enter** returns to the Tokyo fix, **Esc** restores the previous local view.
* Pan with the arrows, zoom in/out with **I/O** and press **Enter** to follow again.
* **U** switches between north up and course up (H-UP). The red dot on the
  compass points north. Panning follows the screen axes in either mode.
* **S** searches for a name or type such as `cafe`. Enter an empty query
  for nearby places. Use arrows and **Enter** to select a destination.
* **V** selects text, NEON or experimental QPU scoring for the current session.
  NEON is the default on a Tokyo card with matching `vectors.bin`. Try `snack`
  or `coffee break`. Literal matches come first. Unrecognized queries use
  text matching. The fictional map only supports text search.
* **W** places a pin at the map centre or clears the existing destination.
  **D** switches between walking distance (WALK) and straight-line distance
  (PIN) with a Tokyo graph. Without a pin, **D** routes to the map centre.
  The purple path connects nearby graph vertices, excluding gaps between
  the endpoints and the walkable network. NO PATH means routing failed.
  The simulated receiver continues on its original trip.
* **TILE** indicates that the indexed street layer is active.
* **Space** pauses or resumes. **N** pauses and steps one simulated second.
  **T** cycles 8x, 32x and 1x. **R** restarts and clears the pin and track.
* **G** cuts or restores the virtual signal. After three simulated seconds
  the last known position turns red. Missing fixes leave gaps in the track.
* **H** opens help and suspends playback. **Esc** closes help or exits Maps.

The UTF-8 console accepts `mapvec neon こーひーでひとやすみ` and
`mapvec qpu coffee`. These commands show up to five results relative to
the map origin. On hardware, stop graphics jobs and run `mapvec bench coffee`
to check all scores and compare five scans per backend. See the
[benchmark guide](modules/maps.md#vector-search-and-benchmark).
QEMU reports QPU unavailable.
