## Maps

Open **Maps** or run `app maps`. Install a [city pack](modules/maps-cmp1.md)
on a PC, then reopen Maps. The app tries installed packs first, then the
[Tokyo preview](modules/maps.md#private-tokyo-test-image). Without local
data it tries the national index, then shows **No Data**. Roads start on GL. **3** shows or hides
buildings where available. Arrows pan, **I/O** zoom and **Enter** follows
your position again. The local map fills the 320 × 158 area below the OS
status bar. The title shows the pack and metres per pixel. The UI is in English.

* **A** opens the local map list. Choose **Japan...** for the
  [national index](modules/maps-japan.md). Select one of eleven cities or
  enter latitude followed by longitude in decimal degrees, e.g. `35.6812 139.7671`.
  The title uses a city or region name. Walking, search and address data are separate from geometry.
* **I/O** select 0.25, 0.5, 1, 2, 4 or 8 m/px in a local map. At maximum
  magnification, a north-up arrow step moves 8 m horizontally or 6 m vertically.
* **Tab** hides or restores the HUD. The route, pins, position, attribution
  and OS bar remain. **H** opens controls even when the HUD is hidden.

* Keep pressing **O** beyond 8 m/px for 16, 32, 64, 128, 250, 500, 1,000
  and 2,000 m/px. At 500 m/px the screen spans 160 km. Install regional
  files or japan.bin under /sd/maps/jp. **No atlas** indicates unavailable
  coverage. The teal outline marks the active detail pack. With a national
  index installed, pan beyond it and press **I** to zoom into the new area.
  **No detail** means the centre has no indexed cell. Clear a local pin with
  **W** before switching cells. **Enter** returns to your position.
  The atlas uses generalized shapes and labels. **S** still searches the
  active local pack. **A** changes the pack.
* **S** then **Enter** with an empty query lists nearby places. Select a
  result with **Enter**. The right pane identifies the pin and shows its
  straight-line distance from the start, simulated position or GPS fix.
  **Tab** hides the pane with the HUD. **W** clears the pin and route.
* **A** in the local view selects an installed city pack. The view resets and Maps carries the pin across when covered. **PLAN** marks offline browsing of a local pack. **SIM** means the
  virtual receiver is active. The Tokyo simulation walks towards Kokyo Gaien.
* **G** in a city pack or the Tokyo preview toggles the EXT 5V output. Open **H** to see the
  current output setting and GPS state together. **G** also works there.
  ON starts Cap LoRa reception, OFF ends it. N/A means no control is available. **GPS** identifies live reception. **NO FIX** means no current
  position yet, **FIX LOST** means a previously available position went
  stale and **OUTSIDE** means the fix lies beyond the map. **LOW ACCURACY**
  warns of poor satellite geometry. A connected receiver may need time
  outdoors. If no reports arrive, reception stops automatically.
* In **FOLLOW**, leaving the current area with a live fix can open another
  installed pack covering the new location. In **PAN**, the selected map
  stays open. Use **S** for places and **D** for a walk if the pack includes
  the corresponding files. While waiting for a fix the search origin is
  the map centre. A route from your current position requires a fix.
* With GPS on, select a walking destination and press **Enter** to follow
  your position after viewing the overview. Manual panning pauses centring.
  The national map carries your pin and route across cells. Use **K → Return to destination** when browsing a different pack.
  Within 20 m of the route, Maps updates the remaining walk. More than 30 m
  away for three successive readings triggers a new search. A lost fix or
  HDOP above 5 resets that count. Failed searches retry after 10 seconds.
  Unmapped gaps near the start or destination are not walking directions.
  Check signs at crossings, parallel paths and different floors.
* In **MAP** mode, **R** sets the walking start at the crosshair. The
  mint marker identifies that start. **S** selects a destination or **W**
  sets one at the crosshair. **B** shares bookmarks across the national map. Local packs keep separate lists for
  each pack ID. Keep the same origin when updating that ID. Simulation
  controls are disabled during live reception and offline planning.

* **M** opens the [regional atlas](modules/maps-regions.md) when installed.
  **S** from the
  overview opens Sapporo Station. Press **S** again for nearby places.
  In Sapporo, **A** sets the start at the crosshair. **W** sets or clears
  a destination and **D** fits the walk. The default start is the station.
  **Enter** returns to the local view, **Esc** restores the previous local view.
* **B** opens the active city’s bookmarks. **Y** remains an alias on city packs.
  On the national map, **B** shares up to 24 entries across all cells.
  **A** saves the pin or crosshair with a name or decimal coordinates.
  **Enter** loads the destination cell and pins the location. **Y** opens
  the old cell-local list. To copy a previous entry, select it there,
  then press **B**, **A**, Enter. The original entry stays in place.
  The shared file `/sd/maps/japan.fav` starts with `JPF1`, followed by
  40-byte entries (little-endian 32-bit latitude and longitude in E7,
  then a 32-byte NUL-terminated name). It survives map data replacement.
  Use Up/Down and Enter to jump to a saved point. **A** adds the pin or
  map centre. Type a name or address, or submit an empty name for the
  exact POI address, pin label or local coordinates, in that order. **D** or Delete requests confirmation
  before deleting. Esc returns to the map. Up to 24 entries per city.
* **No Data** marks uncovered areas or damaged chunks. A failed SD read
  for a whole view is reported separately. An empty street cell is valid.
* **L** opens walking details in either city. Select a bend to centre it.
  The estimated time assumes 80 metres per minute. The start and end gaps
  are straight-line offsets from the mapped path, excluded from the estimate.
* **P** starts a new Tokyo simulation along the selected walking path,
  from its first mapped point to its last. This resets the trail. **R**
  restores the original Tokyo walk. Changing the pin changes directions
  while the simulation continues until you press **P** again or reset.
* **Q/E** decrease or increase the bearing at the top of the local map by
  15 degrees. Turning manually leaves course tracking. **0** sets north up
  without moving or zooming. **U** toggles course up with a live position.
  The red dot points north. Panning follows the screen axes.
* **S** searches for a name or type such as `cafe`. Enter an empty query
  for nearby places. Empty city queries use the selected backend to compute
  squared distances. Use arrows and **Enter** to select a destination.
* **V** selects text, NEON or experimental QPU scoring for the current session.
  NEON is the default on a Tokyo card with matching `vectors.bin`. Try `snack`
  or `coffee break`. Literal matches come first. Unrecognized queries use
  text matching.
* **W** places a pin at the map centre or clears the existing destination.
  **D** switches between walking distance (WALK) and straight-line distance
  (PIN) with a Tokyo graph. Without a pin, **D** routes to the map centre.
  The purple path connects nearby graph vertices, excluding gaps between
  the endpoints and the walkable network. NO PATH means routing failed.
  The simulated receiver stays on its current trip until **P** or **R**.
* **TILE** indicates that the indexed street layer is active.
* **Space** pauses or resumes. **N** pauses and steps one simulated second.
  **T** cycles 8x, 32x and 1x. **R** restarts and clears the pin and track.
* **H** opens help and suspends playback. **H** or **Esc** closes help. **Esc** exits the local map.

The UTF-8 console accepts `mapvec neon こーひーでひとやすみ` and
`mapvec qpu coffee`. These commands show up to five results relative to
the map origin. On hardware, stop graphics jobs and run `mapvec bench coffee`
to compare five scans per worker limit. For street and building transforms
run `mapgeom tokyo`, `mapgeom sapporo` or `mapgeom plateau`. See the
[benchmark guide](modules/maps.md#vector-search-and-benchmark).
QEMU reports QPU unavailable.

### Diagnostic builds

With Maps closed and the LCD on, `mapbench gl stages` measures application drawing through display transfer
completion. See [setup and control runs](modules/maps.md#lcd-stage-timings-2026-12-29).
Use [serial and stream](modules/maps.md#continuous-lcd-benchmark) to compare LCD overlap across 30 consecutive frames.

## Nearby walks in Japan
In **A → Japan...**, select a city with [navigation files](modules/maps-japan.md#nearby-search-and-walking).
Use **R** to set a planning start, then **S** and Enter to find nearby places.
Try `cafe` or leave the query empty. Select a result with the arrows and Enter.
Use **D** to toggle routing and **L** to inspect steps. **Direct** measures a straight line.
**Path** covers only connected paths between nearby mapped nodes. **Gaps** adds up
the two straight-line offsets to those nodes. Check access at both ends yourself.
Station interiors and underground connections can be missing, so even nearby
destinations can have long detours. With JWA2, nearby search covers up to nine adjacent cells.
**Nearby (partial)** indicates missing or skipped data. **Detour** indicates
a long route relative to the direct distance. JWA1 covers only the active
cell and its overlap. The map remains usable without these files.

### Walking across map cells

In Japan planning mode, clear an old pin with **W**, place the crosshair at
your start and press **R**. Zoom out with **O**, pan to your destination and
press **W** to plan a walk. Use **L** to inspect turns. Select a turn to see
the detail map there. A saved bookmark within range can also be selected
after setting the start. Check **Gaps** and station access.

For longer walks in Japan, set the start with **R**, then choose a
destination with **K → Search Japan** or pan at atlas scale and press
**W**. [Long walks](modules/maps-japan.md#streaming-walks-beyond-the-cached-corridor)
use the same walking data. **Walk limit** means the search exceeded its
budget. **No path** can indicate disconnected data. Neither message proves
that the destination cannot be reached on foot.

The [paged SD layout](modules/maps-japan.md#jwa3-on-sd) can be generated
from an existing national walking package. The same controls and bookmarks
work with both layouts.


## Map tools and privacy

Press **K** in a local or national map, including the empty SD screen.

* **Check map data** checks installed indexes and file references. Check all
  compressed payloads on the [PC](modules/maps-japan.md) before ejecting the card.
* **Search Japan** uses the [optional search index](modules/maps-search.md).
  Try とうきょうえき or 札幌駅. Address results require actual address entries.
* **Save view on exit** defaults to on. Closing Maps normally stores the last
  map, centre, scale, orientation, HUD, buildings, planned start and destination
  under /sd/maps/view.dat. The view may reveal your location. One previous
  copy (.bak) can recover from corruption. The app rebuilds paths from the
  installed graph. A saved view never turns on the receiver. Disable saving
  and confirm to remove both views and any temporary file.
* **Return to destination** recalls a pin left on another map. Setting
  a new pin replaces the old destination.
* **Record GPS to SD** requires reception enabled with **G** and explicit
  confirmation. This overwrites /sd/maps/walk.log, a private file with
  coordinates and movement data. **K** stops recording. The maximum is
  86,400 samples of 40 bytes each. Menus and suspended operation can skip
  ticks. With reception off, **Replay GPS from SD** reads one sample per
  second, including lost fixes. **G** during replay stops playback.
  Use **Delete GPS log** when finished. Treat the card as private.
* **J** toggles [spoken Japanese walking cues](modules/maps-guidance.md).
  For an outdoor check, wait for a valid fix, set a destination, press
  Enter and walk a known route. Check the raw position against landmarks,
  verify that loss suppresses cues, and compare the recorded replay.
  Voice cues stay off during replay. Never assume that a gap crosses
  a road, connects two floors or permits entry. Arterial streets with
  incomplete sidewalk tags may appear in routes. Check crossings, signs
  and pedestrian access on site.
