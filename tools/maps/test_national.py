"""Offline checks for the national conversion workflow."""
from pathlib import Path
import sqlite3
import struct
import tempfile
import unittest
from contextlib import closing

import national as jp
import assemble
from test_plateau_area import SAMPLE


class Coverage(unittest.TestCase):
    def test_boundary(self):
        with tempfile.TemporaryDirectory() as tmp, closing(sqlite3.connect(":memory:")) as db:
            root = Path(tmp)/"out"
            root.mkdir()
            db.execute("create table ways(x integer,y integer,body blob)")
            jp.stage(db, 1, {"highway":"primary"}, [(139.99,35.01), (140.04,35.01)])
            self.assertEqual(jp.convert_roads(db, root, "kanto", 2), 3)
            for path in (root/"packs").iterdir():
                self.assertEqual(jp.pack.verify(path).revision, 2)

    def test_combined(self):
        with tempfile.TemporaryDirectory() as tmp, closing(sqlite3.connect(":memory:")) as db:
            root = Path(tmp)
            db.execute("create table ways(x integer,y integer,body blob)")
            jp.stage(db, 2, {"highway":"primary"}, [(140.001,35.01),(140.01,35.01)])
            jp.convert_roads(db, root, "kanto", 2)
            gml = root/"input.gml"
            gml.write_text(SAMPLE)
            jp.convert_gml(gml, root, jp.Counter())
            road = next((root/"packs").iterdir())
            assemble.combine(road, root, root/"combined", 3)
            self.assertEqual(jp.pack.verify(root/"combined").revision, 3)

    def test_city(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            source = root/"building.gml"
            source.write_text(SAMPLE)
            counts = jp.Counter()
            jp.convert_gml(source, root, counts)
            self.assertEqual(counts["buildings"], 1)
            data = (root/"5600-1400.b3d").read_bytes()
            self.assertEqual(struct.unpack_from("<I", data)[0], len(data)-4)
            self.assertEqual(data[4:8], b"B3D2")


if __name__ == "__main__":
    unittest.main()
