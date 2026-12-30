"""Local synthetic tests. No external tiles, network or Draco decoder."""
from hashlib import sha256
import json
from pathlib import Path
import struct
from tempfile import TemporaryDirectory
import unittest

from plateau_area import buildings, _ecef, _triangles
from trial.audit import records


def project(lon, lat):
    return round((lon-140)*800000), round((lat-35)*880000)


EXTENT = (-100, -100, 100, 100)
SAMPLE = """<core:CityModel xmlns:core="core" xmlns:bldg="building" xmlns:gml="http://www.opengis.net/gml">
  <gml:Envelope srsName="http://www.opengis.net/def/crs/EPSG/0/6697"/>
  <core:cityObjectMember><bldg:Building gml:id="test">
    <bldg:lod1Solid><gml:Solid><gml:exterior><gml:CompositeSurface>
    <gml:surfaceMember><gml:Polygon><gml:exterior><gml:LinearRing>
      <gml:posList>35 140 11 35 140.0001 11 35.0001 140.0001 11 35.0001 140 11 35 140 11</gml:posList>
    </gml:LinearRing></gml:exterior></gml:Polygon></gml:surfaceMember>
    <gml:surfaceMember><gml:Polygon><gml:exterior><gml:LinearRing>
      <gml:posList>35 140 1 35 140.0001 1 35 140.0001 11 35 140 11 35 140 1</gml:posList>
    </gml:LinearRing></gml:exterior></gml:Polygon></gml:surfaceMember>
    </gml:CompositeSurface></gml:exterior></gml:Solid></bldg:lod1Solid>
  </bldg:Building></core:cityObjectMember>
</core:CityModel>"""


class MeshTest(unittest.TestCase):
    def setUp(self):
        directory = TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.path = Path(directory.name)/'fixture.gml'
        self.path.write_text(SAMPLE, encoding='utf-8')

    def test_pack(self):
        mesh, = buildings([self.path, self.path.parent], project, EXTENT)
        self.assertEqual(records(b'B3D2\1\0\0\0'+mesh, 7, 50), 1)
        uid, x, y, nv, nt = struct.unpack_from('<QiiHH', mesh)
        self.assertEqual((uid>>62, x, y, nv, nt), (3, 40, 44, 6, 4))
        xyz = list(struct.iter_unpack('<hhh', mesh[20:20+6*nv]))
        self.assertEqual({v[2] for v in xyz}, {0, 80})
        self.assertFalse(list(buildings([self.path], project, (100, 100, 200, 200))))

    def test_invalid_input(self):
        for bad in (SAMPLE.replace('6697','3857'), SAMPLE.replace('>35 140 11', '>35 140 9'),
                    SAMPLE.replace('lod1Solid', 'lod3Solid'),
                    SAMPLE.replace('<gml:Polygon>', '<gml:Polygon><gml:interior/>')):
            self.path.write_text(bad, encoding='utf-8')
            with self.assertRaises(ValueError):
                list(buildings([self.path], project, EXTENT))

    def test_concave(self):
        p = [(0,0,0),(2,0,0),(2,1,0),(1,1,0),(1,2,0),(0,2,0),(0,0,0)]
        for pts in (p, p[::-1]):
            faces = list(_triangles(pts))
            self.assertEqual(sum(abs((b[0]-a[0])*(c[1]-a[1])-(b[1]-a[1])*(c[0]-a[0]))
                                 for a,b,c in faces), 6)

    def test_ecef(self):
        self.assertEqual(_ecef(6378137.,0.,0.), (0.,0.,0.))
        self.assertEqual(_ecef(0.,6378137.,0.), (90.,0.,0.))

    def test_decoded_tile(self):
        tile = self.path.with_suffix('.b3dm')
        center = [6378137., 0., 0.]
        g = json.dumps({'meshes':[{'primitives':[{'attributes':{'POSITION':0},'indices':1}]}],
                        'accessors':[{'count':3},{'count':3}],
                        'extensions':{'CESIUM_RTC':{'center':center}}}).encode()
        glb = struct.pack('<4s3I4s',b'glTF',2,20+len(g),len(g),b'JSON')+g
        batch = b'{"gml_id":["synthetic"]}'
        raw = struct.pack('<4s6I',b'b3dm',1,28+len(batch)+len(glb),0,0,len(batch),0)+batch+glb
        tile.write_bytes(raw)
        sidecar = tile.with_suffix('.b3dm.json')
        mesh = {'center':center,'xyz':[0,0,0,0,0,-10,0,10,0], 'id':[0]*3,
                'faces':[[0,1,2]], 'sha':sha256(raw).hexdigest()}
        sidecar.write_text(json.dumps(mesh), encoding='utf-8')
        def local(lon,lat):
            return round(lon*888000), round(lat*888000)
        record, = buildings([tile],local,EXTENT)
        self.assertEqual(struct.unpack_from('<HH',record,16),(3,1))
        mesh['sha']='bad'
        sidecar.write_text(json.dumps(mesh), encoding='utf-8')
        with self.assertRaises(ValueError):
            list(buildings([tile],local,EXTENT))


if __name__ == '__main__':
    unittest.main()
