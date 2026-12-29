"""Convert local PLATEAU CityGML or decoded B3DM leaves to CMP1 mesh records.

B3DM requires a matching .b3dm.json from decode_area.cjs. Project returns
integer eighth-metres relative to the pack origin. No network access.
"""
from collections import defaultdict
from hashlib import sha256
import json
import math
from pathlib import Path
from struct import pack, unpack_from
import xml.etree.ElementTree as ET


def _ecef(x, y, z):
    """WGS84 geocentric to geographic degrees and ellipsoid metres."""
    a, b = 6378137.0, 6356752.314245
    e2 = 1 - (b/a)**2
    r = math.hypot(x, y)
    theta = math.atan2(z*a, r*b)
    lat = math.atan2(z + (a*a/b-b)*math.sin(theta)**3, r-a*e2*math.cos(theta)**3)
    alt = r/math.cos(lat)-a/math.sqrt(1-e2*math.sin(lat)**2)
    return math.degrees(math.atan2(y, x)), math.degrees(lat), alt


def _batches(path):
    raw = path.read_bytes()
    magic, version, size, ft, fb, bt, bb = unpack_from('<4s6I', raw)
    if (magic, version, size) != (b'b3dm', 1, len(raw)):
        raise ValueError(f'invalid B3DM header in {path}')
    start = 28 + ft + fb
    ids = json.loads(raw[start:start+bt])['gml_id']
    start += bt + bb
    glb, version, size, count = unpack_from('<4sIII', raw, start)
    if glb != b'glTF' or version != 2 or size + start != len(raw):
        raise ValueError(f'invalid glTF in {path}')
    g = json.loads(raw[start+20:start+20+count])
    mesh, = g['meshes']
    primitive, = mesh['primitives']
    sidecar = path.with_suffix('.b3dm.json')
    if not sidecar.is_file():
        raise ValueError(f'missing {sidecar}, decode B3DM leaves with decode_area.cjs first')
    data = json.loads(sidecar.read_bytes())
    xyz, batches, faces = data['xyz'], data['id'], data['faces']
    cx, cy, cz = data['center']
    if (data['sha'] != sha256(raw).hexdigest() or
            data['center'] != g['extensions']['CESIUM_RTC']['center'] or
            len(xyz) != len(batches)*3 or
            len(batches) != g['accessors'][primitive['attributes']['POSITION']]['count'] or
            len(faces)*3 != g['accessors'][primitive['indices']]['count']):
        raise ValueError(f'mismatched Draco data in {sidecar}')
    # glTF Y-up coordinates in the CESIUM_RTC frame.
    points = [_ecef(cx+x, cy-z, cz+y) for x, y, z in zip(*[iter(xyz)]*3)]
    groups = defaultdict(list)
    for face in faces:
        if len(face) != 3 or min(face) < 0 or max(face) >= len(points):
            raise ValueError('bad Draco index')
        batch, = {batches[i] for i in face}
        if not isinstance(batch, int) or not 0 <= batch < len(ids):
            raise ValueError('bad Draco batch')
        groups[batch].append(tuple(points[i] for i in face))
    for batch in sorted(groups):
        yield ids[batch], groups[batch]


def _normal(a, b, c):
    x, y, z = (v-u for u, v in zip(a, b))
    i, j, k = (v-u for u, v in zip(a, c))
    return y*k-z*j, z*i-x*k, x*j-y*i


def _triangles(points):
    # Ear clipping in the dominant plane also handles vertical walls.
    ring = []
    for p in points:
        if not ring or ring[-1] != p:
            ring.append(p)
    if len(ring) < 4 or ring[0] != ring[-1]:
        raise ValueError('invalid or unclosed CityGML exterior')
    ring.pop()
    if len(ring) > 2048:
        raise ValueError('CityGML ring exceeds CMP1 capacity')
    normals = [_normal(ring[0], a, b) for a, b in zip(ring[1:], ring[2:])]
    area = [sum(values) for values in zip(*normals)]
    axis = max(range(3), key=lambda k: abs(area[k]))
    sign = 1 if area[axis] > 0 else -1

    def side(a, b, c):
        return sign*_normal(a, b, c)[axis]

    while len(ring) > 3:
        for j, b in enumerate(ring):
            a, c = ring[j-1], ring[(j+1) % len(ring)]
            if side(a, b, c) < 0:
                continue
            if side(a, b, c) == 0:
                del ring[j]
                break
            if any(p not in (a, b, c) and side(a, b, p) >= 0 and
                   side(b, c, p) >= 0 and side(c, a, p) >= 0 for p in ring):
                continue
            yield a, b, c
            del ring[j]
            break
        else:
            raise ValueError('non-simple CityGML ring')
    yield tuple(ring)


def _citygml(path):
    with path.open('rb') as stream:
        yield from _models(stream, path)


def _models(stream, path, rejected=None):
    # PLATEAU CityGML LOD1 solids use geographic latitude,longitude,height.
    # Never silently treat a projected city file as geographic coordinates.
    for event, el in ET.iterparse(stream, events=('start', 'end')):
        if event == 'start':
            crs = el.get('srsName')
            if crs and crs.split('/')[-1].split(':')[-1] not in ('6697', '6668', '4979'):
                raise ValueError(f'unsupported CityGML CRS: {crs}')
            continue
        if el.tag.endswith('}cityObjectMember'):
            el.clear()
        if not el.tag.endswith('}Building'):
            continue
        try:
            model = _building(el, path)
        except ValueError as exc:
            if rejected is None:
                raise
            rejected(exc)
        else:
            yield model
        el.clear()


def _building(el, path):
    uid = el.get('{http://www.opengis.net/gml}id')
    if not uid:
        raise ValueError(f'building without gml:id in {path}')
    triangles = []
    for solid in el.iterfind('.//{*}lod1Solid'):
        for polygon in solid.iterfind('.//{*}Polygon'):
            if polygon.find('{*}interior') is not None:
                raise ValueError(f'{uid}: inner rings require triangulated B3DM')
            coords = polygon.find('./{*}exterior/{*}LinearRing/{*}posList')
            if coords is None or not coords.text or coords.get('srsDimension', '3') != '3':
                raise ValueError(f'{uid}: expected exterior XYZ posList')
            values = list(map(float, coords.text.split()))
            if len(values) % 3 or not all(map(math.isfinite, values)):
                raise ValueError(f'{uid}: invalid XYZ list')
            points = [(lon, lat, z) for lat, lon, z in zip(*[iter(values)]*3)]
            triangles.extend(_triangles(points))
    if not triangles:
        raise ValueError(f'{uid}: no inline LOD1 solid in {path}')
    return uid, triangles


def _record(uid, triangles, project, bounds):
    """Weld on the final quantized grid. Preserve source winding and stable IDs."""
    points = {}
    for tri in triangles:
        for q in tri:
            if q not in points:
                lon, lat, z = q
                if not (-180 <= lon <= 180 and -90 <= lat <= 90 and math.isfinite(z)):
                    raise ValueError(f'invalid geographic point in {uid}')
                points[q] = (*project(lon, lat), z)
    if not points:
        return
    xs, ys, zs = zip(*points.values())
    x, y = (min(xs)+max(xs))//2, (min(ys)+max(ys))//2
    west, south, east, north = bounds
    if not (west*8 <= x <= east*8 and south*8 <= y <= north*8):
        return
    ground = min(zs)
    points = {q: (e-x, n-y, round(8*(z-ground))) for q, (e, n, z) in points.items()}
    vertices, faces = {}, []
    for tri in triangles:
        pts = [points[q] for q in tri]
        u, v, w = _normal(*pts)
        length = math.hypot(u, v, w)
        if not length:
            continue
        shade = 91 + round(122*max(0, (-.48*u+.36*v+.8*w)/length))
        indices = tuple(vertices.setdefault(p, len(vertices)) for p in pts)
        faces.append((sum(p[2] for p in pts), indices, shade))
    if not faces or len({p[:2] for p in vertices}) < 3:
        return
    if len(vertices) > 2048 or 28+6*len(vertices)+8*len(faces) > 32768:
        raise ValueError(f'{uid}: building exceeds CMP1 limits, supply a lower LOD')
    if any(not -32768 <= c <= 32767 for p in vertices for c in p):
        raise ValueError(f'{uid}: building exceeds CMP1 coordinate range')
    ident = (3 << 62) | (int.from_bytes(sha256(uid.encode()).digest()[:8], 'little') >> 2)
    out = pack('<QiiHH', ident, x, y, len(vertices), len(faces))
    out += b''.join(pack('<hhh', *p) for p in vertices)
    out += b''.join(pack('<HHHBB', *indices, shade, 0) for _, indices, shade in sorted(faces))
    return out+bytes(-len(out)%4)


def buildings(paths, project, bounds):
    """Yield B3D2 records for building centres in the requested area."""
    seen = set()
    for path in map(Path, paths):
        files = sorted(f for f in path.rglob('*') if f.suffix.lower() in ('.gml', '.b3dm')) if path.is_dir() else [path]
        if not files:
            raise ValueError(f'no PLATEAU buildings in {path}')
        for src in files:
            if src.suffix.lower() not in ('.gml', '.b3dm'):
                raise ValueError(f'expected CityGML or B3DM leaf, got {src}')
            models = _batches(src) if src.suffix.lower() == '.b3dm' else _citygml(src)
            for uid, triangles in models:
                if uid in seen:
                    continue
                record = _record(uid, triangles, project, bounds)
                if record:
                    seen.add(uid)
                    yield record

