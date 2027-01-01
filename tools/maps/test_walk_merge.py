"""Region joins with mapped seams, shared IDs, split chains and damaged inputs."""
import json
from pathlib import Path
import struct
import tempfile
import unittest
import zlib

import japan_walk2 as walk
from test_walk2 import layers
from walk_merge import build, decode_edges


class MergeTests(unittest.TestCase):
    def regional(self, root, name, nodes, ways):
        src = root/f"{name}.osm"
        xml = ["<osm>"]
        for uid, lon in nodes:
            xml.append(f'<node id="{uid}" lon="{lon}" lat="35.002">')
            if uid == 12:
                xml.append('<tag k="amenity" v="cafe"/><tag k="name" v="Common"/>')
            xml.append('</node>')
        for i, way in enumerate(ways):
            xml.append(f'<way id="{i+1}">')
            xml.extend(f'<nd ref="{n}"/>' for n in way)
            xml.append('<tag k="highway" v="footway"/></way>')
        xml.append("</osm>")
        src.write_text("".join(xml), encoding="utf8")
        walk.build([src], root/name, merge_ids=True)
        return root/name

    def test_merge_identity(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            # 11 crosses from the west. 12 is a shared cafe, 13 and 14
            # overlap in plan only. The 12 -> 13 link is present twice.
            a = self.regional(root, "a", [(11, 139.999), (12, 140.001), (13, 140.002)],
                              [[11, 12, 13]])
            b = self.regional(root, "b", [(12, 140.001), (13, 140.002), (14, 140.002),
                                          (15, 140.003), (16, 140.004)],
                              [[15, 13, 12], [14, 16]])
            out = root/"joined"
            stats = build([a, b], out)
            self.assertEqual(stats["overlap_cells"], 1)
            self.assertFalse((out/"merge.ids").exists())
            self.assertEqual(len(json.loads((out/"walk2-sources.json").read_text())["inputs"]), 2)
            west, (places, graph) = layers(out)
            self.assertEqual(west, next(layers(a)))
            self.assertEqual(walk.POI.unpack_from(places), (b"POI2", 1))
            magic, nv, ne, nb = walk.NET.unpack_from(graph)
            self.assertEqual((nv, ne, nb), (6, 4, 2))
            end = len(graph)-nb*walk.BORDER.size
            self.assertEqual(set(walk.BORDER.iter_unpack(graph[end:])), {(0, 11), (1, 12)})
            edges = decode_edges(graph[:end], walk.NET.size+4*nv, ne, magic == b"CHN2")
            self.assertCountEqual(map(sorted, edges), [[0, 1], [1, 2], [2, 3], [4, 5]])
            side = a/"merge.ids"
            side.write_bytes(side.read_bytes()[:-1])
            with self.assertRaises(ValueError):
                build([a, b], root/"broken")
            self.assertFalse((root/"broken"/"walk2.idx").exists())

    def test_chain(self):
        raw = struct.pack("<7H", 2, 3, 4, 5, 1, 6, 5)
        self.assertEqual(list(decode_edges(raw, 0, 3, True)), [(3, 4), (4, 5), (6, 5)])
        for bad in (raw[:-1], raw+b"!", b"\0\0", struct.pack("<H", 4)):
            with self.assertRaises(ValueError):
                list(decode_edges(bad, 0, 3, True))

    def test_bad_identity(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            a = self.regional(root, "a", [(11, 140.001), (12, 140.002)], [[11, 12]])
            b = self.regional(root, "b", [(11, 140.001), (12, 140.003)], [[11, 12]])
            with self.assertRaisesRegex(ValueError, "inconsistent coordinates"):
                build([a, b], root/"mixed")
            packed = zlib.compress(struct.pack("<QQ", 11, 11))
            (b/"merge.ids").write_bytes(struct.pack("<HHI", 5600, 1400, len(packed))+packed)
            with self.assertRaisesRegex(ValueError, "invalid OSM identity"):
                build([a, b], root/"forged")
            (b/"v000.bin").write_bytes((a/"v000.bin").read_bytes())
            with self.assertRaisesRegex(ValueError, "dataset mismatch"):
                build([b], root/"wrong")


if __name__ == "__main__":
    unittest.main()
