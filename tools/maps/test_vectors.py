"""Offline vector generator tests. All example places are synthetic."""
import math
import unittest
import vectors as v


def score(query, category):
    row = v.features("Example", category)
    words = [v.WORDS[v.fold(token).encode()] for token in query.split()]
    vector = v.normalize([sum(values) for values in zip(*words)])
    return sum(x*y for x, y in zip(row, vector))


class VectorTests(unittest.TestCase):
    def test_layout(self):
        data = b"POI1" + v.POI.pack(-2, 3, b"Example", b"cafe amenity")
        data += v.POI.pack(0, 0, b"Other", b"unknown")
        packed = v.convert(data)
        self.assertEqual(packed, v.convert(data))
        self.assertEqual(v.fnv1a(b"hello"), 0x4f9f2cab)
        self.assertEqual(v.HEADER.unpack_from(packed),
                         (b"VEC1", 2, len(v.WORDS), v.fnv1a(data)))
        self.assertEqual(len(packed), 16+2*256+len(v.WORDS)*304)
        row = v.VECTOR.unpack_from(packed, 16)
        self.assertAlmostEqual(math.hypot(*row), 1, places=6)
        self.assertFalse(any(v.VECTOR.unpack_from(packed, 272)))
        for i, word in enumerate(sorted(v.WORDS)):
            offset = 528+304*i
            self.assertEqual(packed[offset:offset+48], word.ljust(48, b"\0"))
            vector = v.VECTOR.unpack_from(packed, offset+48)
            self.assertAlmostEqual(math.hypot(*vector), 1, places=6)

    def test_aliases(self):
        for alias in ("かふぇ", "こーひー", "こおひい", "きっさてん", "こーひーや"):
            self.assertEqual(v.WORDS[alias.encode()], v.WORDS[b"coffee"])
        self.assertEqual(v.fold("コーヒー"), "こーひー")
        self.assertGreater(score("やすみたい", "park leisure"), .4)
        self.assertGreater(score("ひとやすみ", "cafe amenity"), .4)
        self.assertGreater(score("おなかすいた", "restaurant amenity"), .9)
        self.assertGreater(score("おみやげ", "gift shop"), .8)
        self.assertEqual(v.VECTOR.pack(*v.features("ヤマ カフェ", "")),
                         v.VECTOR.pack(*v.features("", "cafe")))

    def test_intents(self):
        for category in ("bakery shop", "confectionery shop", "cafe amenity"):
            self.assertGreater(score("snack", category), .25)
        self.assertGreater(score("coffee break", "cafe amenity"),
                           score("coffee break", "park leisure"))
        self.assertGreater(score("souvenir", "confectionery shop"),
                           score("souvenir", "bank amenity"))
        self.assertEqual(score("bar", "barber"), 0)
        self.assertFalse(any(v.features("Carpet", "bookkeeping")))

    def test_invalid(self):
        for data in (b"", b"POI1", b"POI1x", b"POI1"+bytes(128),
                     b"POI1"+v.POI.pack(701,0,b"Example",b"cafe"),
                     b"POI1"+v.POI.pack(0,0,b"X"*60,b"cafe"),
                     b"POI1"+v.POI.pack(0,0,b"Example",b"X"*64)):
            with self.assertRaises(ValueError):
                v.convert(data)


if __name__ == "__main__":
    unittest.main()
