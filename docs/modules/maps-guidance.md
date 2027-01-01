# Walking guidance

The GPS badge shows satellites, horizontal dilution of precision (HDOP), speed and a star when the marker is aligned to the path. HDOP is a unitless indicator of satellite geometry. A missing value appears as `--`. No metre accuracy is inferred from it.

While following a live fix, Maps may display the marker at the start of the remaining path. This requires an established match by the existing route tracker, at least one segment left, a raw offset up to 8 m and HDOP in (0, 2.5]. The underlying fix, trail, rerouting and off-path checks keep the original coordinates. The heading arrow starts at 2 km/h, stops below 1 km/h or on an invalid course, and hides above HDOP 5. Heading-up mode retains the last orientation when stopped. Each new RMC course moves the display halfway along the shorter arc, ignoring jitter below 5 degrees and accepting turns of 60 degrees or more immediately.

The route badge shows the next mapped bend or path end, remaining mapped length and an approximate walking time at 80 m/min. Start and end gaps are not walking instructions. A pin near a station may lie on another floor. Check signs and access restrictions locally.

Press **J** to toggle Japanese voice cues in the current session. The default is off. Both CardputerOS speech models (reading and voice) are required. The OS only verifies voice model availability at toggle time. Turns are announced at 6–25 m while matched and following. An arrival cue means the raw fix and mapped endpoint are both within 8 m of the pin and the route has at most 8 m left. Repeated cues at the same bend are suppressed. Replay stays silent. Muting stops new cues and leaves the system speech channel alone.

## Station passages and detours

The JWA converter includes walkable stairs, corridors and elevator ways, and can select a mapped entrance for a POI. Links use explicit node identities. The current routing record has no stair, level or wheelchair fields. Maps cannot guarantee a step-free route or infer a connection from overlapping coordinates.

The normal local search includes 250 m of padding. In addition to retrying disconnected routes, Maps requests the wider neighborhood for paths of at least 500 m exceeding 2.5 times the direct distance plus 50 m. It only replaces an existing path with a shorter mapped path having exactly the same endpoint positions. The original remains available if the expanded graph clips an entrance or a temporary allocation fails. This extra search can cost SD reads on genuine long detours.

The host tests in `tests/host/maps/jp_walk_verify.c` exercise a synthetic two-entrance barrier with an explicit southern link, a direct path requiring no retry and a clipped entrance. The fixture changes from 1,600 m to 700 m only with the explicit link and unchanged endpoints. `tests/host/maps/guidance_verify.c` checks wraparound, speed thresholds, matching, route gaps, voice suppression and arrival using a stub speech service.
