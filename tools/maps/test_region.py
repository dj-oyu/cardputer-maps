"""Synthetic CMP1 city generation. No third-party data or network."""
from pathlib import Path
import struct
import tempfile
import unittest
from unittest.mock import patch

import pack
import region
from trial import pack_tokyo as tiles

BAY = """<osm version="0.6">
<node id="1" lat="-33" lon="150.99995"/>
<node id="2" lat="-33" lon="151.009">
<tag k="name" v="Pier"/><tag k="railway" v="station"/></node>
<node id="3" lat="-33.001" lon="151.0089"/>
<way id="4"><nd ref="1"/><nd ref="2"/><tag k="highway" v="residential"/></way>
<way id="5"><nd ref="2"/><nd ref="3"/><tag k="highway" v="footway"/></way>
</osm>"""


class TestRegion(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        root = Path(temp.name)
        self.source = root/"bay.osm"
        self.source.write_text(BAY)
        self.target = root/"bay"
        self.info = pack.Info("bay",1,(-330000000,1510000000),(-500,-400,1000,400),0)

    @patch("builtins.print")
    def test_detail_v2(self, _):
        from dataclasses import replace
        region.create(self.source, self.target, replace(self.info,version=2))
        self.assertEqual(pack.verify(self.target).version,2)
        self.assertTrue(all((self.target/name).exists() for name in pack.EXTRAS))

    @patch("builtins.print")
    def test_address(self, _):
        self.source.write_text(BAY.replace('v="Pier"/>',
            'v="Pier"/><tag k="addr:full" v="1 Station Road"/>'))
        region.create(self.source, self.target, self.info)
        self.assertIn(b"\t1 Station Road\0", (self.target/"places.bin").read_bytes())
        pack.verify(self.target)

    @patch("builtins.print")
    def test_project(self, _):
        region.create(self.source, self.target, self.info)
        self.assertEqual(pack.verify(self.target).grid, (0,0))
        self.assertFalse((self.target/"trip.bin").exists())
        self.assertTrue(all((self.target/name).exists() for name in pack.EXTRAS))
        poi = (self.target/"places.bin").read_bytes()
        self.assertEqual(struct.unpack_from("<hh",poi,4), (840,0))
        graph = (self.target/"graph.bin").read_bytes()
        self.assertEqual(struct.unpack_from("<hh",graph,8), (840,0))
        entries = list(tiles.ENTRY.iter_unpack((self.target/"map.idx").read_bytes()))
        self.assertTrue(any(r[0] == -1 for r in entries))
        self.assertTrue(any(r[2] == 2 for r in entries))
        self.assertLessEqual(max(region.page_bounds(self.target, self.info.bounds)), 64)
        with self.assertRaises(ValueError):
            region.create(self.source, self.target, self.info)

    @patch("builtins.print")
    def test_sparse(self, _):
        info = pack.Info("bay", 2, self.info.origin, (-250,-250,250,250), 0)
        region.create(self.source, self.target, info)
        pack.verify(self.target)
        self.assertFalse(any((self.target/name).exists() for name in pack.EXTRAS))

    @patch("builtins.print")
    def test_empty(self, _):
        self.source.write_text("<osm/>")
        with self.assertRaisesRegex(ValueError,"No drawable"):
            region.create(self.source, self.target, self.info)
        self.assertFalse(self.target.exists())

    @patch("builtins.print")
    def test_cache_bound(self, _):
        with patch.object(region, "page_bounds", return_value=[12, 257, 13, 44]):
            with self.assertRaisesRegex(ValueError,"256 pages"):
                region.create(self.source, self.target, self.info)
        self.assertFalse(self.target.exists())
        with patch.object(region, "page_bounds", return_value=[67, 256, 123, 55]):
            region.create(self.source, self.target, self.info)
        pack.verify(self.target)

    def test_building_lods(self):
        vs = [(0,0,0), (100,0,0), (50,50,24)]
        rec = (struct.pack("<QiiHH",3<<62,-8,16,3,1) +
               b"".join(struct.pack("<hhh",*v) for v in vs) +
               struct.pack("<HHHBB",0,1,2,99,0))
        side = {}
        chunks = region.collections.defaultdict(list)
        region.add_buildings([tiles.pad(rec,4)],chunks,side,None)
        self.assertEqual(set(k[3] for k in chunks),set(range(4)))
        for value in side.values():
            self.assertEqual(tiles.BOUNDS.unpack(value)[:2],(-1,2))


if __name__ == "__main__":
    unittest.main()
