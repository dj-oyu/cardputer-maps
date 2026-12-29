"""Run directly with python -B test_landmark_lod.py. No tile data required."""
import math
import unittest
from collections import Counter

from landmark_lod import simplify


def prism(width, height, sides=48, pitched=0):
    points = [(round(.5*width*math.cos(2*math.pi*i/sides)*8)/8,
               round(.5*width*math.sin(2*math.pi*i/sides)*8)/8, z)
              for z in (0, height) for i in range(sides)]
    points.extend([(0, 0, 0), (0, 0, height+pitched)])
    faces = []
    for i in range(sides):
        j = (i+1) % sides
        faces.extend([(i, j, i+sides), (j, j+sides, i+sides),
                      (j, i, 2*sides), (i+sides, j+sides, 2*sides+1)])
    return points, faces


class LandmarkLODTest(unittest.TestCase):
    def test_screen_lod(self):
        mesh = prism(12, 24)
        base = simplify(*mesh, 2)
        v, f, stats = simplify(*mesh, 2, screen=True)
        self.assertEqual(base, simplify(*mesh, 2))
        self.assertEqual(stats["typed_triangles"], len(base[1]))
        self.assertLess(len(f), len(base[1]))
        self.assertTrue(set(v) <= set(base[0]))
        self.assertGreaterEqual(stats["screen_worst_iou"], .995)
        self.assertLessEqual(stats["screen_shade_mae"], 1.)
        edges = Counter(tuple(sorted(e)) for t in f for e in zip(t, t[1:]+t[:1]))
        self.assertEqual(set(edges.values()), {2})

    def test_screen_rejects_lost_detail(self):
        from unittest.mock import patch
        mesh = prism(12, 24)
        bad = dict(full=dict(worst_iou=.8, shade_mae=0., empty_pairs=0))
        with patch("landmark_view._evaluate", return_value=(bad, None)) as check:
            result = simplify(*mesh, 2, screen=True)
        self.assertTrue(check.called)
        self.assertEqual(result[:2], simplify(*mesh, 2)[:2])

    def test_kinds(self):
        for expected, mesh in (("spire", prism(24, 200)),
                               ("highrise", prism(65, 100)),
                               ("roof", prism(40, 12, pitched=14)),
                               ("strip", prism(80, 8)),
                               ("plain", prism(24, 10))):
            self.assertEqual(simplify(*mesh)[2]["type"], expected)

    def test_closed_grid_and_envelope(self):
        v, f = prism(30, 180, 64)
        previous = len(f)
        for mpp in (1, 2, 4, 8):
            x, y, info = simplify(v, f, mpp)
            self.assertEqual((x, y, info), simplify(v, f, mpp))
            self.assertEqual(info["vertices_in"], len(v))
            self.assertEqual(info["triangles_out"], len(y))
            self.assertLessEqual(len(y), previous)
            previous = len(y)
            self.assertTrue(set(x) <= set(v))
            for a, b in zip(zip(*x), zip(*v)):
                self.assertEqual((min(a), max(a)), (min(b), max(b)))
            edges = Counter((i, j) for t in y for i, j in zip(t, t[1:]+t[:1]))
            for (i, j), count in edges.items():
                self.assertEqual(count, 1)
                self.assertEqual(edges[j, i], 1)
                self.assertTrue(0 <= i < len(x))
        self.assertLess(previous, len(f))

    def test_open_edge_and_winding(self):
        v, f = prism(20, 10, 4)
        self.assertEqual(simplify(v, f)[:2], (v, f))
        i, j, k = f[0]
        _, y, _ = simplify(v, f + [(j, k, i), (j, i, k), (i, i, i)])
        self.assertEqual(y, f + [(j, i, k)])
        # A large connected open fan has no removable boundary vertices.
        v = [(0, 0, 0)] + [(i, 1, 0) for i in range(40)]
        f = [(0, i+1, i) for i in range(1, 40)]
        self.assertEqual(simplify(v, f)[:2], (v, f))

    def test_seam_repair_and_crown(self):
        v, f = prism(20, 12, 12)
        # One ground vertex belongs to two independently quantized faces.
        x, y, z = v[0]
        f[0] = (len(v), *f[0][1:])
        v.append((x+.125, y, z))
        points, _, info = simplify(v, f, 1)
        self.assertLess(len(points), info["vertices_in"])
        self.assertFalse(v[0] in points and v[-1] in points)
        self.assertEqual(max(z for _, _, z in points), 12)

    def test_invalid(self):
        for v, f in (([], []), ([(0, 0, 0)], [(0, 0, -1)]),
                     ([(0, 0, 0)], [(0, 0, 2)]),
                     ([(0, 0, 0)], [(0, 0, 0)]),
                     ([(0, math.inf, 0)], [(0, 0, 0)])):
            with self.assertRaises(ValueError):
                simplify(v, f)
        for mpp in (0, -1, math.nan):
            with self.assertRaises(ValueError):
                simplify(*prism(24, 10), mpp)


if __name__ == "__main__":
    unittest.main()
