"""SD repacking tests use tiny generated fixtures, no downloaded map data."""
import json
from pathlib import Path
import tempfile
import unittest

import japan_walk2 as walk
import walk_layout as layout


class LayoutTests(unittest.TestCase):
    def fixture(self, root):
        src = root/"input.osm"
        records = []
        for n in range(129):
            x = 139 + (n % 20)*0.025
            y = 35 + (n // 20)*0.025
            records.append(f'<node id="{2*n+1}" lon="{x+.001}" lat="{y+.001}">'
                           f'<tag k="amenity" v="cafe"/><tag k="name" v="Test{n}"/></node>')
            records.append(f'<node id="{2*n+2}" lon="{x+.002}" lat="{y+.002}"/>')
            records.append(f'<way id="{n+1}"><nd ref="{2*n+1}"/><nd ref="{2*n+2}"/>'
                           '<tag k="highway" v="footway"/></way>')
        src.write_text("<osm>"+"".join(records)+"</osm>", encoding="utf8")
        walk.build([src], root/"src")
        return root/"src"

    def test_partial_page_and_roundtrip(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            src, out = self.fixture(root), root/"layout"
            stats = layout.build(src, out, cap=512)
            self.assertGreater(stats["shards"], 1)
            self.assertEqual(stats["cells"], 129)
            self.assertEqual(stats["blocks"], 258)
            self.assertEqual(stats["index"], 512+129*36)
            for path in out.glob("u*.bin"):
                self.assertLessEqual(path.stat().st_size, 512)
            self.assertEqual((src/"walk2-license.txt").read_bytes(), (out/"walk3-license.txt").read_bytes())
            old = json.loads((src/"walk2-sources.json").read_text())
            new = json.loads((out/"walk3-sources.json").read_text())
            self.assertEqual(old["inputs"], new["inputs"])
            idx = (out/"walk3.idx").read_bytes()
            rows, tag = layout.read_index(idx, True)
            self.assertEqual(len(rows), 129)
            first_block = [rows[((1400+dy)<<16) | (5560+dx)] for dy in range(2) for dx in range(2)]
            self.assertTrue(all(row[1] < walk.LIMIT and row[5] < walk.LIMIT for row in first_block))
            self.assertLess(max(row[0] for row in first_block), min(row[4] for row in first_block))
            for i in (0, 8, 32, 48, 512, len(idx)-1):
                damaged = bytearray(idx)
                damaged[i] ^= 1
                with self.assertRaises(ValueError):
                    layout.read_index(damaged, True)
            shard = out/"u000.bin"
            data = bytearray(shard.read_bytes())
            data[-1] ^= 1
            shard.write_bytes(data)
            original, old_tag = layout.read_index((src/"walk2.idx").read_bytes(), False)
            _, order = layout.plan(original, 512)
            with self.assertRaisesRegex(ValueError, "changed stream"):
                layout.transfer(src, out, original, old_tag, rows, tag, order, True)

    def test_bad_source(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            src = self.fixture(root)
            shard = src/"v000.bin"
            data = bytearray(shard.read_bytes())
            data[12] ^= 1
            shard.write_bytes(data)
            with self.assertRaisesRegex(ValueError, "wrong source shard"):
                layout.build(src, root/"bad")
            self.assertFalse((root/"bad"/"walk3.idx").exists())

    def test_delta_vertices(self):
        import struct
        for magic, expected in ((b"NET2",b"DNT2"),(b"CHN2",b"DCH2")):
            vertices = b"".join(struct.pack("<hh",x-50,3*x) for x in range(129))
            raw = struct.pack("<4sIII",magic,129,1,0)+vertices+b"tail"
            enc = layout.delta_graph(raw)
            self.assertEqual(enc[:4],expected)
            self.assertEqual(enc[16:20],bytes([206,0,1,3]))
            self.assertEqual(enc[16+256:16+258],bytes([255,0]))
            self.assertEqual(enc[16+512:],bytes([1,3,0,0])+b"tail")
            with self.assertRaises(ValueError):
                layout.delta_graph(raw[:20])
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            layout.build(self.fixture(root), root/"delta", compact=True)

    def test_boundaries(self):
        self.assertEqual(layout.page_start(60*128), 512)
        self.assertEqual(layout.page_start(60*128+1), 1024)
        self.assertEqual(layout.page_start(60812), 4096)
        self.assertEqual([layout.z_order(k) for k in [0, 1, 65536, 65537, 2]], list(range(5)))
        with self.assertRaises(ValueError):
            layout.plan({1: [16, 100, 30, 2, 0, 0, 0, 0]}, 115)


if __name__ == "__main__":
    unittest.main()
