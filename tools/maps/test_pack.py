"""CMP1 round trips on synthetic fixtures. No downloads or physical SD."""
from pathlib import Path
import struct
import tempfile
import unittest
from unittest.mock import patch
from zlib import crc32

from dataclasses import replace
import pack
from pack_header import probe, Unsupported
from trial.pack_tokyo import emit, key, OX, OY
from vectors import convert


def fixture(root, tokyo=False):
    origin = (OX, OY) if tokyo else (0, 0)
    x, y = (v//2048 for v in origin)
    road = struct.pack("<QHBbBBBB4H", 1<<62, 0, 1, 0, 1, 0, 2, 0, 0, 0, 10, 20)
    # emit() writes a single aligned GEO2 chunk at each of the four scales.
    chunks = {key(x,y,1,lod): [road] for lod in range(4)}
    emit(root, chunks, {}, struct.pack("<BBH4h", 7, 0, 2, 0, 0, 2, 3))


class TestPack(unittest.TestCase):
    def setUp(self):
        t = tempfile.TemporaryDirectory()
        self.addCleanup(t.cleanup)
        self.sd = Path(t.name)
        self.src = self.sd/"source"
        self.out = self.sd/"new"
        self.info = pack.Info("north", 1, (430000000, 1410000000),
                              (-128, -128, 128, 128), 0, (0, 0))
        with patch("builtins.print"):
            fixture(self.src)
        pack.build(self.src, self.out, self.info)
        self.live = self.sd/"maps"/"packs"/"north"

    def test_v2(self):
        poi = b"POI1"+struct.pack("<hh60s64s", 0, 0, b"Park", b"park")
        (self.src/"places.bin").write_bytes(poi)
        out = self.sd/"v2"
        info = replace(self.info, version=2, revision=2)
        pack.build(self.src, out, info, self.src)
        self.assertEqual(pack.verify(out), info)
        self.assertEqual(probe(out/"pack.bin"), ("north", 2, 2, 0))
        pack.install(self.out, self.sd)
        pack.install(out, self.sd)
        self.assertEqual(pack.verify(self.live), info)
        (out/"places.bin").write_bytes(poi.replace(b"Park", b"Cafe"))
        with self.assertRaisesRegex(ValueError, "metadata"):
            pack.verify(out)

    def test_recover(self):
        pack.install(self.out, self.sd)
        backup = self.live.with_name(".prev-north")
        self.live.rename(backup)
        with self.assertRaisesRegex(ValueError, "recover"):
            pack.install(self.out, self.sd)
        self.assertEqual(pack.recover(self.sd,"north"), self.info)
        self.live.rename(backup)
        self.live.mkdir()
        (self.live/"pack.bin").write_bytes(b"bad")
        self.assertEqual(pack.recover(self.sd,"north"), self.info)
        self.assertEqual((backup.with_name(".bad-north")/"pack.bin").read_bytes(), b"bad")
        with self.assertRaisesRegex(ValueError,"coordinate"):
            pack.compatible(self.info,replace(self.info,revision=2,origin=(0,0)))

    def test_layout(self):
        h = (self.out/"pack.bin").read_bytes()
        self.assertEqual(len(h), 96)
        self.assertEqual(h[:8], b"CMP1\x01\x00\x60\x00")
        self.assertEqual(h[72:88], b"north"+bytes(11))
        self.assertEqual(struct.unpack_from("<II", h, 8), (4, 4096))
        self.assertEqual(h[28:36], bytes(8))
        self.assertFalse((self.out/"trip.bin").exists())
        self.assertEqual(struct.unpack_from("<I", h, 92)[0], crc32(h[:92]))
        self.assertEqual(pack.verify(self.out), self.info)

    def test_header_only(self):
        path = self.sd / "pack.bin"
        v1 = (self.out / "pack.bin").read_bytes()
        path.write_bytes(v1)
        self.assertEqual(probe(path), ("north", 1, 1, 0))

        def header(profile=0, places=0, vectors=0, flags=0):
            body = v1[:4] + struct.pack("<HH", 2, 128) + v1[8:92]
            body += struct.pack("<8I", places, 0, vectors, 0, 0, 0, profile, flags)
            return body + struct.pack("<I", crc32(body))

        v2 = header(places=132)
        for profile, raw in enumerate((v2, header(1))):
            path.write_bytes(raw)
            self.assertEqual(probe(path), ("north", 2, 1, profile))
        for raw in (v2[:-1], v2+b"x", v2[:68]+bytes(4)+v2[72:],
                    v1[:92]+bytes(4), header(vectors=128), header(1, places=132)):
            path.write_bytes(raw)
            with self.assertRaises(ValueError):
                probe(path)
        for raw in (v2[:4]+b"\\x03"+v2[5:], header(2), header(flags=1)):
            path.write_bytes(raw)
            with self.assertRaises(Unsupported):
                probe(path)

    def test_install_update_remove(self):
        pack.install(self.out, self.sd)
        with self.assertRaisesRegex(ValueError, "revision"):
            pack.install(self.out, self.sd)
        next_pack = self.sd/"second"
        pack.build(self.src, next_pack, pack.Info("north", 2, self.info.origin, self.info.bounds, 0))
        real = Path.rename
        def interrupted(path, other):
            if path.name.startswith(".cmp-"):
                raise OSError("interrupted")
            return real(path, other)
        with patch.object(Path, "rename", interrupted), self.assertRaises(OSError):
            pack.install(next_pack, self.sd)
        self.assertEqual(pack.verify(self.live).revision, 1)
        pack.install(next_pack, self.sd)
        self.assertEqual(pack.verify(self.live).revision, 2)
        pack.remove(self.sd, "north")
        self.assertFalse(self.live.exists())

    def test_refuse_unmanaged_content(self):
        pack.install(self.out, self.sd)
        data = self.live/"user.txt"
        data.write_bytes(b"preserve")
        with self.assertRaisesRegex(ValueError, "unmanaged"):
            pack.remove(self.sd, "north")
        self.assertEqual(data.read_bytes(), b"preserve")

    def test_corruption(self):
        for name in (*pack.FILES, "pack.bin"):
            f = self.out/name
            data = f.read_bytes()
            f.write_bytes(data[:-1]+bytes([data[-1] ^ 1]))
            with self.subTest(name=name), self.assertRaises((ValueError, struct.error)):
                pack.verify(self.out)
            f.write_bytes(data)

    def test_incomplete_group(self):
        path = self.src/"map.idx"
        index = bytearray(path.read_bytes())
        struct.pack_into("<H", index, 18, 2)
        path.write_bytes(index)
        with self.assertRaisesRegex(ValueError, "incomplete chunk group"):
            pack.build(self.src, self.sd/"partial", self.info)
        self.assertFalse((self.sd/"partial").exists())

    def test_id(self):
        for value in ["", "../bad", "A", "con", "x"*16]:
            with self.subTest(value=value), self.assertRaises(ValueError):
                pack.identifier(value)

    def test_tokyo(self):
        with patch("builtins.print"):
            fixture(self.src, True)
        tokyo = self.sd/"tokyo"
        poi = b"POI1"+struct.pack("<hh60s64s", 0, 0, b"Park", b"park")
        (self.src/"places.bin").write_bytes(poi)
        (self.src/"vectors.bin").write_bytes(convert(poi))
        graph = struct.pack("<4sHHhhHHhhHH4H", b"WRK1", 2, 2, 0, 0, 0, 1,
                            3, 4, 1, 1, 1, 5, 0, 5)
        (self.src/"graph.bin").write_bytes(graph)
        pack.build(self.src, tokyo, pack.Info("tokyo", 2), self.src)
        self.assertEqual(pack.verify(tokyo).grid, (OX, OY))
        for f in (*pack.EXTRAS, "trip.bin"):
            self.assertEqual((tokyo/f).read_bytes(), (self.src/f).read_bytes())
        (tokyo/"places.bin").write_bytes(poi.replace(b"Park", b"Cafe"))
        with self.assertRaisesRegex(ValueError, "vectors"):
            pack.verify(tokyo)


if __name__ == "__main__":
    unittest.main()
