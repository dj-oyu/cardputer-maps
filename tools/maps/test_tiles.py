"""Run with python -B tools/maps/test_tiles.py. No map download required."""
import struct
import unittest

from tiles import HEADER, ENTRY, cell_mask, pack


def feature(kind, *points, value=0):
    return struct.pack("<BBH", kind, value, len(points)) + b"".join(
        struct.pack("<hh", *p) for p in points)


def visible(packed, bbox):
    magic, count = HEADER.unpack_from(packed)
    assert magic == b"CZT1"
    base = HEADER.size + count * ENTRY.size
    mask = cell_mask(*bbox)
    result = []
    for i in range(count):
        cells, pos = ENTRY.unpack_from(packed, HEADER.size + i * ENTRY.size)
        if cells & mask:
            start = base + pos
            n = struct.unpack_from("<H", packed, start + 2)[0]
            result.append(packed[start:start + 4 + 4 * n])
    return result


class TestTiles(unittest.TestCase):
    def test_shared_geometry_and_labels(self):
        park = feature(1, (-150, 0), (-20, 40), (-20, 0))
        road = feature(6, (-700, 0), (700, 0))
        label = feature(8, (40, 0), (40, 0), value=1)
        route = feature(7, (-42, 0), (42, 0))
        data = pack(label + road + park + route)
        self.assertEqual(HEADER.unpack_from(data)[1], 3)
        self.assertEqual(visible(data, (-100, 0, 100, 10)), [park, road, label])
        self.assertEqual(visible(data, (0, 0, 0, 0)), [road, label])
        self.assertEqual(visible(data, (680, -10, 700, 10)), [road])
        self.assertEqual(visible(data, (0, 300, 20, 500)), [])

    def test_edges(self):
        self.assertEqual(cell_mask(-700, -530, 700, 530), (1 << 30) - 1)
        self.assertEqual(cell_mask(-700, -530, -700, -530), 1)
        self.assertEqual(cell_mask(700, 530, 700, 530), 1 << 29)
        self.assertEqual(cell_mask(768, 0, 1000, 500), 0)

    def test_invalid(self):
        for bad in [b"", b"abc", feature(6, (0, 0), (1, 1))[:-1],
                    feature(0, (0, 0), (1, 1)), feature(3, (0, 0), (1, 1)),
                    feature(8, (0, 0), (0, 0)), feature(4, (0, 0), (1, 531)),
                    feature(6, *[(0, 0)] * 129)]:
            with self.assertRaises(ValueError):
                pack(bad)


if __name__ == "__main__":
    unittest.main()
