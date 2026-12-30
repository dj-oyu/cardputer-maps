"""Offline checks for the national conversion workflow."""
from pathlib import Path
import sqlite3
import struct
import tempfile
import unittest
from contextlib import closing

import national as jp
import assemble
import japan_sd
import japan_zip
import zipfile
import zlib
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

    def test_sd_index(self):
        with tempfile.TemporaryDirectory() as tmp, closing(sqlite3.connect(":memory:")) as db:
            root = Path(tmp)
            db.execute("create table ways(x integer,y integer,body blob)")
            jp.stage(db, 2, {"highway":"primary"}, [(140.001,35.01),(140.01,35.01)])
            jp.convert_roads(db, root, "kanto", 2)
            gml = root/"input.gml"
            gml.write_text(SAMPLE)
            jp.convert_gml(gml, root, jp.Counter())
            with zipfile.ZipFile(root/"japan-sample.zip","w") as z:
                z.writestr("LICENSE.txt",jp.NOTICE)
                z.writestr("sources.jsonl",'{"complete":true}')
                for p in next((root/"packs").iterdir()).iterdir():
                    z.write(p,p.relative_to(root).as_posix())
                for town in ("001","002"):
                    z.write(root/"5600-1400.b3d",town+"/5600-1400.b3d")
            result=root/"sd"
            japan_sd.build(root,result,1)
            data=(result/"japan.idx").read_bytes()
            self.assertEqual(japan_sd.HEAD.unpack_from(data),
                             (b"JPN1",1,32,zlib.crc32(data[16:])))
            x,y,shard,offset,n,size,c1,c2,mask=japan_sd.ROW.unpack_from(data,16)
            self.assertEqual((x,y,shard,offset,mask),(5600,1400,0,0,4))
            buf=(result/"g000.bin").read_bytes()
            self.assertEqual(zlib.crc32(buf[:32*n]),c1)
            self.assertEqual(zlib.crc32(buf[32*n:38*n]),c2)
            self.assertEqual(len(buf),((38*n+4095)//4096)*4096+size)
            self.assertEqual(sum(buf[i*32+8]==7 for i in range(n)),1)
            dest=root/"zip"
            japan_zip.build(result,dest,1)
            header=(dest/"japan.idx").read_bytes()
            self.assertEqual(header[:4],b"JPZ1")
            edges=(dest/"japan.edg").read_bytes()
            self.assertEqual(japan_zip.HEAD.unpack_from(edges),
                (b"JPE1",1,zlib.crc32(header[16:]),zlib.crc32(edges[16:])))
            self.assertEqual(len(edges),18)
            row=japan_zip.ROW.unpack_from(header,16)
            with zipfile.ZipFile(dest/"g000.zip") as z:
                m=z.getinfo("5600-1400")
                self.assertEqual(row[3:8],(m.header_offset,n,size,m.CRC,m.compress_size))
                self.assertEqual(z.read(m),buf[:38*n]+buf[-size:])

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
