"""End-to-end national SD install with synthetic, local data."""
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch
import zipfile
import zlib

import sd_install as sd
import test_walk_layout
import walk_layout


class Installation(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)
        self.card = self.root/"card"
        self.card.mkdir()
        self.walk = self.root/"walk"
        with patch("builtins.print"):
            walk_layout.build(test_walk_layout.LayoutTests().fixture(self.root), self.walk)
        with zipfile.ZipFile(self.root/"g000.zip", "x", zipfile.ZIP_DEFLATED) as z:
            name = "5588-1401"
            z.writestr(name, bytes(4096+38))
            m = z.getinfo(name)
            body = sd.ROW.pack(5588,1401,0,0,1,4096,m.CRC,m.compress_size,1)
        self.crc = zlib.crc32(body)
        (self.root/"japan.idx").write_bytes(sd.HEAD.pack(b"JPZ1",1,32,self.crc)+body)

    def test_install(self):
        expected = sd.install(self.card,self.root,self.walk)
        self.assertEqual(expected[:2], (1,129))
        live = sd.installation(self.card)
        self.assertEqual(sd.verify(live,live)[0], expected)
        with (live/"u000.bin").open("r+b") as f:
            f.seek(8)
            f.write(bytes(8))
        with self.assertRaisesRegex(ValueError,"u000"):
            sd.verify(live,live,False)

    def test_search(self):
        from search_index import build
        search = self.root/"search"
        build(search, self.walk)
        sd.install(self.card,self.root,self.walk,search)
        live = sd.installation(self.card)
        self.assertTrue((live/"search-license.txt").is_file())
        with (live/"search.idx").open("r+b") as f:
            f.seek(4096)
            f.write(b"bad")
        with self.assertRaisesRegex(ValueError,"page 1"):
            sd.verify(live,live)

    def test_preserve(self):
        live = sd.installation(self.card)
        live.mkdir(parents=True)
        (live/"private.txt").write_text("preserve")
        sd.install(self.card,self.root,self.walk)
        self.assertEqual((live.with_name(".japan-prev")/"private.txt").read_text(),"preserve")
        with self.assertRaisesRegex(ValueError,"prev"):
            sd.install(self.card,self.root,self.walk)

    def test_corrupt_stream(self):
        with (self.root/"g000.zip").open("r+b") as f:
            f.seek(39)
            f.write(b"\xff")
        with self.assertRaises((ValueError,zlib.error)):
            sd.install(self.card,self.root,self.walk)
        self.assertFalse(sd.installation(self.card).exists())

    def test_bad_edges(self):
        (self.root/"japan.edg").write_bytes(sd.HEAD.pack(b"JPE1",1,self.crc+1,0)+bytes(2))
        with self.assertRaisesRegex(ValueError,"edg"):
            sd.verify(self.root,self.walk)


if __name__ == "__main__":
    unittest.main()
