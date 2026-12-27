# Walking routes

On a PC, run `python3 tools/maps/routing.py build/maps/tokyo.osm build/maps/graph.bin`.
The XML and generated graph are local OpenStreetMap data. Keep both under ignored
`build/` and follow the [Maps data instructions](maps.md) for attribution and transfer.

The builder retains the largest connected component of surface footways, pedestrian
streets, paths and steps inside each station window. It uses shared OSM node IDs
for intersections and excludes private, restricted, indoor and underground ways
when tagged. This simulation does not model all access rules, opening hours,
stairs accessibility, entrances, closures or crossing safety.

The little-endian WRK1 header contains two unsigned 16-bit counts for vertices
and directed arcs. Each vertex holds two signed 16-bit metre coordinates, a
16-bit first arc index and a 16-bit degree. Each arc holds a 16-bit destination
and positive 16-bit distance in decimetres. The PC writes both directions.
The graph is limited to 8192 vertices and 65535 arcs.

`cz_map_graph` validates and borrows the file buffer. Reset with `(NULL, 0)`
before releasing it. The app owns a single bounded Dijkstra workspace with an
indexed binary heap. Each endpoint snaps to the nearest retained vertex within
125 metres. Returned distance excludes the gaps to each requested endpoint.
Distant points, unreachable destinations and undersized result buffers fail
without returning a partial route.

The Japan converter builds a separate Sapporo graph. Route preview
temporarily borrows it, restoring the Tokyo graph on success or error.
Only the active Tokyo route receives automatic position updates.

The steps list describes bends of at least 45 degrees, comparing points
roughly four metres either side, with at least six metres between cues.
Distances to bends follow the path geometry. The estimated duration uses
80 m/min and excludes both endpoint gaps. A bend need not be a junction.
This is a map preview, with no verification of access or crossing safety.

The Maps host suite covers a weighted detour, endpoint snapping, disconnection,
short buffers, graph reset and malformed records. The optional local graph
test also checks walking distance in both directions. Hardware performance
has not been measured.
