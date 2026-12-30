# Offline Maps release checklist

See the [accepted storage contract](maps-format.md) for versioning and migration.

Planning notes, not a format specification. The installed detailed maps use
[CMP1 v1](maps-cmp1.md). The [catalogue proposal](maps-pack.md) and
[regional preview](maps-regions.md) have different scopes. Keep PC conversion
local. Preserve the existing 4 KiB reader, B3D2 and four zoom levels unless
a test demonstrates a reason to change them.

## S — daily use in installed neighbourhoods

1. **Keep saved locations stable across updates.** The installer checks a
   higher revision but bookmarks store local metres. Reject a change of
   coordinate frame under the same ID until migration is defined. Test a
   changed origin, a reduced extent and an interrupted replacement. Retain
   the old bookmark, flag out-of-coverage entries and offer recovery.
   See [installer](../../tools/maps/pack.py) and [bookmarks](../../apps/maps/saved.c).
2. **Make installed coverage and failures visible.** Use one entry point
   for overview and detail selection. Show a human name, coverage, revision,
   available buildings, places and walking graph. Distinguish missing data,
   incompatible metadata and an unreadable tile from an empty search.
   Associate auxiliary files with the same build and grid. Test shuffled
   POI/vector files, a stale graph and a damaged index. Keep usable layers
   available and show how to repair the pack on a PC.
3. **Preserve the destination independently of the camera and receiver.**
   In [Maps](../../apps/maps/maps.c), switching packs can reset navigation.
   Store a geographic destination, reproject on a switch, and recompute only
   where the graph is usable. Keep an off-map destination visible as such.
   Verify adjacent packs, noisy boundary fixes, loss and reacquisition,
   manual browsing of Sapporo with a Tokyo fix, and return to follow mode.
   Never show a simulated fix as live. Keep simulation controls out of GPS
   and planning help.

## A — find a destination and walk to it

- Test Japanese names, kana, aliases and English for the same station and
  nearby facilities. Check truncation on the LCD, distance origin and
  a preview before replacing a pin. Keep search backend controls in settings.
- Prioritize the next turn, distance and positioning state in the 320 x 170
  layout. Preserve attribution. Distinguish a missing graph, a failed snap,
  disconnected paths and a destination outside the installed area.
- Review missing pedestrian links, entrances, crossings, stairs, OSM area
  holes and the largest-component filter against both station areas.
  Expose conversion losses before copying the pack to SD.

## B — expand coverage

Use adjacent neighbourhoods before nationwide conversion. Test stable IDs,
cross-pack graph links, search deduplication, and a paged catalogue beyond
32 packs. Compare cache misses, SD bytes, peak RAM and p95 frame times on
hardware with cold and warm caches. Keep Tokyo and Sapporo as distant-switch
tests. They cannot exercise continuous travel across a common edge.

## UI requirements and proposed controls

The requirements below apply to the main map. The key assignments are
proposals. Keep the full, context-sensitive key list behind H. Use H or
Esc to close help. Show only the help hint during ordinary use.

- Replace the permanent top and bottom bands with a map filling the app
  area (320 x 158 under the 12 px OS bar, previously 320 x 106). Use
  cz_ui_set_title for a short locality and scale when either changes.
  Leave system indicators intact. Fit the available width, abbreviating
  the name before losing the scale. Test Japanese glyphs in the 6x8 bar.
  Use a human locality name, falling back to the pack ID. Check GL layer
  bounds, CPU fallback, projection centre, visibility, picking, label
  collision, route fitting and SD page budgets again at the new height.
- Q/E rotate in 15 degree steps, entering manual rotation from the current
  visible bearing. 0 resets to north up without moving the centre or
  changing zoom. U selects course up or north up. Show north and bearing
  during rotation. Do not snap to an invalid GNSS course. Keep panning
  screen-relative and separate from rotation.
- I/O retain the existing 1, 2, 4 and 8 m/px and add 0.5 and 0.25 m/px.
  Preserve the same geographic focus across levels. Represent fractional
  scales explicitly. Reuse the finest geometry. Verify all projections and
  the scale bar. At 0.25 m/px a 32 x 24 px pan is 8 x 6 metres.
- Continue zooming out into the atlas at the same geographic centre.
  Bridge the 8 to 250 m/px gap with generalized roads, shorelines and city
  labels. Provide a prefecture-scale view (e.g. 500 m/px, 160 km wide)
  and return to installed detail on zoom-in. Test missing coverage,
  boundary transitions and no accidental GNSS or destination changes.
- Keep 3 for PLATEAU on/off, independent of the HUD. Indicate absent
  building data. Tab toggles map overlays including the pin detail pane;
  preserve geographic markers, route, required attribution and OS bar.
  Retain a way to reopen help. Distinguish simulation from a real fix.
- Follow the OS display locale for Japanese and English UI, including help,
  units and errors. Confirm the shared setting/API with the OS. Avoid
  a separate app preference. Keep original place names as fallback.
- On search selection, copy the UTF-8 display name before releasing the
  result buffer. Show name, distance with origin, and optional category in
  a small right-hand pane. Reserve space in route fitting so that neither
  the pin nor the current position is obscured. Clear stale names on a new
  manual pin. Test long Japanese names and switching HUD off and back on.

Test both cities, cardinal and oblique bearings, all scales, both languages,
with and without buildings, a pin and a usable GNSS fix. Compare full-view
SD reads, peak cache pages and draw times against the 320 x 106 baseline.
