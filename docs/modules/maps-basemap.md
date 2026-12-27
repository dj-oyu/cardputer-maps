# Maps background

Port Azure is a fictional test town. All geometry and place names are part of
the application. No tiles, network connection or SD files are needed.

`cz_map_basemap()` uses the shared camera to project local metres onto
a 320 × 170 canvas in north-up or course-up mode. The centre is pixel (160, 87). Supported scales are 1, 2,
4 and 8 metres per pixel, with centres up to 1600 m east or west and 1200 m
north or south of the origin. The caller sets the graphics clip and draws
the track, position and controls over the background.

`apps/maps/basemap.c` draws lots, parks and the river before roads so that
major crossings form bridges. It shares road geometry with the simulated
loop in `atlas.c`. Smaller landmarks and buildings appear as you zoom in.
The renderer has no timers and allocates no map buffers.

When checking screenshots, follow the loop across the river at 180 m north
and 300 m south. Zoom at a bend and verify the route stays on its road.
Check label clipping near the controls. Physical LCD readability and
rendering cost on hardware remain unverified.
