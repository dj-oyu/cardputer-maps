"""Add the PLATEAU LOD1 leaves covering the station viewport to a trial pack."""
import hashlib
import collections
import json
import math
from pathlib import Path
import struct

# GML identities of the four detailed local LOD2 overrides in the seed.
OVERRIDES = (
    "bldg_6af58cef-669e-4aca-bc01-355e870d1ad5",
    "bldg_f0028aa3-e666-4608-8b70-4e981a45d6b5",
    "bldg_ee9399f7-2000-42f7-b2d3-1442504b4374",
    "bldg_df8321c4-9ace-487f-9610-841f61b3d2b0",
)
LEAVES = {
    10: "861cbb13a7fa4cae378c217a1d1401e9fc55a2f3d6cc71f7c7ea8dca74ac8af5",
    11: "ec2804c195b549ea69933d9844e09a93f61e91b78e11ab844171ea7b6488497f",
    25: "2526b29335e8f9e8bea211d59bc05a328a099aec6c462c37eb7cf968e753aa90",
}
# Leaves selected by their content bounds, not the parent LOD proxies.
WINDOW = (-260, -270, 550, 235)


def local(center, x, y, z):
    # glTF Y-up -> ECEF, then the local east/north/up frame at Tokyo Station.
    lon, lat = map(math.radians, (139.764, 35.6812))
    c, s = math.cos(lat), math.sin(lat)
    co, si = math.cos(lon), math.sin(lon)
    e2 = 0.00669437999014
    n = 6378137 / math.sqrt(1-e2*s*s)
    x, y, z = (center[0]+x-n*c*co, center[1]-z-n*c*si, center[2]+y-n*(1-e2)*s)
    a = x*co+y*si
    return -x*si+y*co, z*c-a*s, a*c+z*s


def models(root):
    seen = set()
    for tile, digest in LEAVES.items():
        path = root / f"data{tile}.b3dm"
        b = path.read_bytes()
        if hashlib.sha256(b).hexdigest() != digest:
            raise ValueError(f"source changed: {tile}")
        ft, fb, bt = struct.unpack_from("<3I", b, 12)
        start = 28+ft+fb
        ids = json.loads(b[start:start+bt])["gml_id"]
        mesh = json.loads(path.with_suffix(".b3dm.json").read_bytes())
        offset = start+bt+struct.unpack_from("<I", b, 24)[0]
        size, = struct.unpack_from("<I", b, offset+12)
        gltf = json.loads(b[offset+20:offset+20+size])
        prim, = gltf["meshes"][0]["primitives"]
        points = gltf["accessors"][prim["attributes"]["POSITION"]]["count"]
        indices = gltf["accessors"][prim["indices"]]["count"]
        if (mesh["center"] != gltf["extensions"]["CESIUM_RTC"]["center"]
                or len(mesh["xyz"]) != 3*points or len(mesh["id"]) != points
                or len(mesh["faces"])*3 != indices):
            raise ValueError(f"wrong Draco output for {tile}")
        xyz = mesh["xyz"]
        vertices = [local(mesh["center"], *xyz[i:i+3]) for i in range(0, len(xyz), 3)]
        groups = collections.defaultdict(list)
        for face in mesh["faces"]:
            if len(face)!=3 or min(face)<0 or max(face)>=points:
                raise ValueError("bad face")
            batch, = {int(mesh["id"][i]) for i in face}
            groups[batch].append([vertices[i] for i in face])
        if set(groups) != set(range(len(ids))):
            raise ValueError("missing batch")
        for batch, uid in enumerate(ids):
            tris = groups[batch]
            xs, ys, zs = zip(*(v for t in tris for v in t))
            west, south, east, north = WINDOW
            if max(xs)<west or min(xs)>east or max(ys)<south or min(ys)>north:
                continue
            if uid in seen:
                raise ValueError(f"duplicate {uid}")
            seen.add(uid)
            yield uid, tile, tris


def encode(uid, tris, proj):
    xs, ys, zs = zip(*(v for t in tris for v in t))
    ex, ny, ground = (min(xs)+max(xs))/2, (min(ys)+max(ys))/2, min(zs)
    x, y = proj(139.764+ex/90525, 35.6812+ny/110950)
    vertices, faces = {}, []
    for t in tris:
        a, b, c = t
        u, v, w = (q-p for p,q in zip(a,b))
        i, j, k = (q-p for p,q in zip(a,c))
        nx, nyy, nz = v*k-w*j, w*i-u*k, u*j-v*i
        shade = 91 + round(122*max(0, (-.48*nx+.36*nyy+.8*nz)/max(1e-9,math.hypot(nx,nyy,nz))))
        pts = [(round(8*(e-ex)), round(8*(n-ny)), round(8*(z-ground))) for e,n,z in t]
        if len(set(pts)) < 3:
            continue
        indices = [vertices.setdefault(p,len(vertices)) for p in pts]
        faces.append((sum(p[2] for p in pts), struct.pack("<HHHBB",*indices,shade,0)))
    if not faces or len(vertices)>2048:
        raise ValueError(uid)
    ident = (3<<62) | (int.from_bytes(hashlib.sha256(uid.encode()).digest()[:8],"little") & ((1<<62)-1))
    rec = struct.pack("<QiiHH",ident,x,y,len(vertices),len(faces))
    rec += b"".join(struct.pack("<hhh",*p) for p in vertices)
    rec += b"".join(f for _,f in sorted(faces))
    return rec+bytes(-len(rec)%4)

