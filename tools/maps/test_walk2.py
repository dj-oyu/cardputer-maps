"""Format and graph checks for the optional JWA2 converter."""
from collections import Counter
import random
import tempfile
import unittest
from pathlib import Path
import struct
import zlib

import japan_walk2 as walk
import walk_subset


def layers(root):
    raw = (root / "walk2.idx").read_bytes()
    magic, count, stride, crc, size, flags, lo, hi = walk.INDEX.unpack_from(raw)
    assert (magic, stride, size, flags) == (b"JWA2", 36, 32, 0)
    assert len(raw) == size + count*stride and zlib.crc32(raw[size:]) == crc
    last = -1
    for x, y, *row in walk.ROW.iter_unpack(raw[size:]):
        key = (y << 16) | x
        assert last < key
        last = key
        blobs = []
        for pos in (0, 4):
            offset, packed, length, expected = row[pos:pos+4]
            if not packed:
                assert not (offset or length or expected)
                blobs.append(b"")
                continue
            shard = packed >> 22
            file = (root / f"v{shard:03d}.bin").read_bytes()
            assert walk.SHARD_HEADER.unpack_from(file) == (b"JWS2", shard, lo, hi)
            data = zlib.decompress(file[offset:offset+(packed & ((1 << 22)-1))], -15)
            assert len(data) == length and zlib.crc32(data) == expected
            blobs.append(data)
        yield blobs


class TestWalk2(unittest.TestCase):
    def test_boundary(self):
        # Distinct, overlapping grade-separated ways with coincident vertices.
        xml = """<osm>
          <node id="9000000001" lon="139.99999" lat="35.001">
            <tag k="entrance" v="main"/></node>
          <node id="2" lon="140.00001" lat="35.001"/>
          <node id="3" lon="139.99999" lat="35.001"/>
          <node id="4" lon="140.00001" lat="35.001"/>
          <node id="5" lon="140.00002" lat="35.001">
            <tag k="foot" v="no"/></node>
          <way id="10"><nd ref="9000000001"/><nd ref="2"/>
            <tag k="highway" v="steps"/><tag k="level" v="-1"/></way>
          <way id="11"><nd ref="3"/><nd ref="4"/><nd ref="5"/>
            <tag k="highway" v="footway"/><tag k="indoor" v="yes"/></way>
          <way id="12"><nd ref="9000000001"/><nd ref="2"/>
            <tag k="amenity" v="cafe"/><tag k="name" v="Seam"/></way>
        </osm>"""
        with tempfile.TemporaryDirectory() as tmp:
            source = Path(tmp)/"test.osm"
            source.write_text(xml, encoding="utf-8")
            out = Path(tmp)/"pack"
            stats = walk.build([source, source], out)
            self.assertEqual(stats["cells"], 2)
            self.assertEqual(stats["pois"], 1)
            self.assertEqual(stats["sd_bytes"], sum(p.stat().st_size for p in out.iterdir()
                                                   if p.suffix in (".idx", ".bin")))
            west, east = layers(out)
            self.assertEqual(walk.POI.unpack_from(west[0]), (b"POI2", 1))
            self.assertIn(b"Seam", west[0])
            self.assertFalse(east[0])
            for _, graph in (west, east):
                self.assertEqual(walk.NET.unpack_from(graph), (b"NET2", 4, 2, 4))
                edges = list(struct.iter_unpack("<HH", graph[32:40]))
                self.assertEqual(len({v for pair in edges for v in pair}), 4)
                self.assertEqual({uid for _, uid in walk.BORDER.iter_unpack(graph[40:])},
                                 {9000000001, 2, 3, 4})

    def test_chain_topology(self):
        # A loop, a fork and a long chain with a reverse-numbered middle.
        pairs = [(0, 1), (1, 2), (2, 0), (3, 4), (4, 5), (4, 6), (6, 7),
                 (8, 9), (9, 10), (10, 11), (12, 8), (13, 12)]
        path = list(range(14, 2015))
        random.Random(58).shuffle(path)
        pairs.extend(sorted(zip(path, path[1:])))
        nv = 2015
        vertices = b"".join(struct.pack("<hh", i, 0) for i in range(nv))
        border = walk.BORDER.pack(6, 1 << 33)
        graph = (walk.NET.pack(b"NET2", nv, len(pairs), 1) + vertices
                 + b"".join(struct.pack("<HH", *p) for p in pairs) + border)
        stats = Counter()
        data, blob = walk.compress_layer(graph, stats)
        self.assertEqual(zlib.decompress(blob, -15), data)
        self.assertLess(len(blob), len(walk.deflate(graph)))
        self.assertEqual(stats["chain_savings"], len(walk.deflate(graph))-len(blob))
        self.assertEqual(walk.NET.unpack_from(data), (b"CHN2", nv, len(pairs), 1))
        pos = walk.NET.size + 4*nv
        self.assertEqual(data[walk.NET.size:pos], vertices)
        decoded = []
        while len(decoded) < len(pairs):
            count, = struct.unpack_from("<H", data, pos)
            self.assertGreater(count, 0)
            ids = struct.unpack_from(f"<{count+1}H", data, pos+2)
            decoded.extend(zip(ids, ids[1:]))
            pos += 4 + count*2
        self.assertEqual(data[pos:], border)
        self.assertCountEqual(map(sorted, pairs), map(sorted, decoded))

    def test_keep_net_when_smaller(self):
        pairs = b"".join(struct.pack("<HH", 0, i) for i in range(1, 1000))
        graph = walk.NET.pack(b"NET2", 1000, 999, 0) + bytes(4000) + pairs
        data, blob = walk.compress_layer(graph, Counter())
        self.assertEqual(data, graph)
        self.assertLessEqual(len(blob), len(walk.deflate(walk.chains(graph))))

    def test_station_and_sidecar(self):
        xml = """<osm>
          <node id="11" lon="140.001" lat="35.001"><tag k="entrance" v="yes"/></node>
          <node id="12" lon="140.0125" lat="35.0125"><tag k="entrance" v="main"/></node>
          <node id="13" lon="140.0125" lat="35.0125"/>
          <node id="14" lon="140.0126" lat="35.0125"><tag k="railway" v="ticket_gate"/></node>
          <node id="15" lon="140.0127" lat="35.0125"/>
          <way id="1"><nd ref="11"/><nd ref="12"/><tag k="amenity" v="cafe"/>
            <tag k="name" v="Station Cafe"/></way>
          <way id="2"><nd ref="11"/><nd ref="12"/><tag k="highway" v="corridor"/>
            <tag k="indoor" v="yes"/></way>
          <way id="3"><nd ref="12"/><nd ref="13"/><tag k="highway" v="elevator"/></way>
          <way id="4"><nd ref="13"/><nd ref="14"/><nd ref="15"/>
            <tag k="highway" v="footway"/></way>
          <way id="5"><nd ref="13"/><nd ref="15"/><nd ref="13"/>
            <tag k="highway" v="elevator"/></way>
        </osm>"""
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            source = root/"test.osm"
            source.write_text(xml, encoding="utf-8")
            stats = walk.build([source], root/"regional", merge_ids=True)
            walk.build([source], root/"device")
            self.assertFalse((root/"device"/"merge.ids").exists())
            self.assertEqual(stats["edges"], 2)
            self.assertEqual(stats["station_ways"], 2)
            (places, graph), = layers(root/"regional")
            self.assertEqual(struct.unpack_from("<hh", places, walk.POI.size), (0, 0))
            self.assertEqual([places, graph], next(layers(root/"device")))
            sidecar = (root/"regional"/"merge.ids").read_bytes()
            self.assertEqual(stats["merge_bytes"], len(sidecar))
            self.assertEqual(struct.unpack_from("<HHI", sidecar), (5600, 1400, len(sidecar)-8))
            self.assertEqual(struct.unpack("<3Q", zlib.decompress(sidecar[8:])), (11, 12, 13))

    def test_access(self):
        base = {"highway": "footway", "tunnel": "yes"}
        self.assertTrue(walk.walkable(base))
        for k, value in (("foot", "no"), ("access", "private"), ("fee", "yes"),
                         ("oneway:foot", "yes"), ("foot:conditional", "yes @ (Mo)"),
                         ("conveying", "forward"), ("highway", "motorway")):
            self.assertFalse(walk.walkable({**base, k: value}))

    def test_arterial_policy(self):
        for road in walk.ARTERIAL:
            self.assertTrue(walk.walkable({"highway": road}))
            self.assertTrue(walk.walkable({"highway": road, "bridge": "yes", "maxspeed": "60"}))
            self.assertFalse(walk.walkable({"highway": road, "maxspeed": "70"}))
            self.assertFalse(walk.walkable({"highway": road, "tunnel": "yes"}))
            self.assertFalse(walk.walkable({"highway": road, "sidewalk:right": "separate"}))
            self.assertFalse(walk.walkable({"highway": road, "sidewalk": "no"}))
        for road in walk.MAJOR-walk.ARTERIAL:
            self.assertFalse(walk.walkable({"highway": road}))
            self.assertTrue(walk.walkable({"highway": road, "sidewalk:left": "yes"}))
            self.assertTrue(walk.walkable({"highway": road, "foot": "designated"}))
        for road in ("motorway", "motorway_link", "service", "track", "construction"):
            self.assertFalse(walk.walkable({"highway": road, "sidewalk": "both"}))
        for road in walk.MAJOR:
            base = {"highway": road, "sidewalk": "both", "foot": "yes"}
            for key, value in (("motorroad", "yes"), ("expressway", "yes"), ("toll", "yes"),
                               ("access", "private"), ("access", "delivery"), ("access", "destination"),
                               ("access:conditional", "no @ (Mo)"), ("foot:conditional", "no @ (Tu)"),
                               ("oneway:foot", "-1"), ("foot:forward", "use_sidepath"),
                               ("foot:backward", "private"), ("foot:forward:conditional", "no @ (Tu)"),
                               ("barrier", "wall"), ("area", "yes"), ("foot", "no")):
                with self.subTest(road=road, key=key, value=value):
                    self.assertFalse(walk.walkable({**base, key: value}))

    def test_arterial_crossing_preserves_node_identity(self):
        # The only connection across the seam is a primary bridge. The
        # path with the same coordinates but different node IDs stays apart.
        xml = """<osm>
          <node id="1" lon="139.999" lat="35.001"/>
          <node id="2" lon="139.9999" lat="35.001"/>
          <node id="3" lon="140.0001" lat="35.001"/>
          <node id="4" lon="140.001" lat="35.001"/>
          <node id="5" lon="140.0001" lat="35.001"/>
          <node id="6" lon="140.002" lat="35.001"/>
          <node id="7" lon="140.003" lat="35.001"><tag k="foot" v="no"/></node>
          <way id="10"><nd ref="1"/><nd ref="2"/><tag k="highway" v="residential"/></way>
          <way id="11"><nd ref="2"/><nd ref="3"/><tag k="highway" v="primary"/>
            <tag k="bridge" v="yes"/></way>
          <way id="12"><nd ref="3"/><nd ref="4"/><tag k="highway" v="tertiary"/></way>
          <way id="13"><nd ref="5"/><nd ref="6"/><tag k="highway" v="path"/></way>
          <way id="14"><nd ref="6"/><nd ref="7"/><nd ref="3"/>
            <tag k="highway" v="secondary"/></way>
          <way id="15"><nd ref="6"/><nd ref="3"/><tag k="highway" v="trunk"/></way>
        </osm>"""
        with tempfile.TemporaryDirectory() as tmp:
            source = Path(tmp)/"bridge.osm"
            source.write_text(xml, encoding="utf8")
            out = Path(tmp)/"pack"
            stats = walk.build([source], out)
            self.assertEqual(stats["arterial_primary_added"], 1)
            self.assertEqual(stats["arterial_tertiary_added"], 1)
            self.assertEqual(stats["arterial_trunk_reject"], 1)
            west, east = layers(out)
            for (_, data), nv, ne in ((west, 3, 2), (east, 5, 3)):
                self.assertEqual(walk.NET.unpack_from(data), (b"NET2", nv, ne, 2))
                seam = walk.NET.size+4*(nv+ne)
                self.assertEqual({uid for _, uid in walk.BORDER.iter_unpack(data[seam:])}, {2, 3})
            edges = list(struct.iter_unpack("<HH", east[1][36:48]))
            self.assertEqual(edges, [(0, 1), (1, 2), (3, 4)])

    def test_join_extract_and_reject_mix(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            parts = []
            for n in (0, 1):
                source = root/f"{n}.osm"
                source.write_text(f'<osm><node id="{n+2}" lon="{140+n}" lat="35">'
                                  '<tag k="amenity" v="toilets"/></node></osm>', encoding="utf8")
                part = root/f"region{n}"
                walk.build([source], part)
                parts.append(part)
            walk_subset.build(parts, root/"both")
            self.assertEqual(len(list(layers(root/"both"))), 2)
            walk_subset.build([root/"both"], root/"near", [(5600,1400)])
            self.assertEqual(list(layers(root/"near")), list(layers(parts[0])))
            walk_subset.build(parts+parts, root/"overlap")
            self.assertEqual(list(layers(root/"overlap")), list(layers(root/"both")))
            source.write_text('<osm><node id="7" lon="140" lat="35"><tag k="name" v="Coffee"/>'
                              '<tag k="amenity" v="cafe"/></node></osm>', encoding="utf8")
            walk.build([source], root/"different")
            with self.assertRaises(ValueError):
                walk_subset.build(parts+[root/"different"], root/"incompatible")
            blob = parts[1]/"v000.bin"
            blob.write_bytes((parts[0]/"v000.bin").read_bytes())
            with self.assertRaises(ValueError):
                walk_subset.build(parts, root/"bad")
            self.assertFalse((root/"bad"/"walk2.idx").exists())

    def test_poi_only(self):
        with tempfile.TemporaryDirectory() as tmp:
            source = Path(tmp)/"test.osm"
            source.write_text("""<osm><node id="2" lon="140" lat="35">
              <tag k="amenity" v="toilets"/></node></osm>""", encoding="utf-8")
            out = Path(tmp)/"pack"
            walk.build([source], out)
            (places, graph), = layers(out)
            self.assertIn(b"Toilets", places)
            self.assertFalse(graph)


if __name__ == "__main__":
    unittest.main()
